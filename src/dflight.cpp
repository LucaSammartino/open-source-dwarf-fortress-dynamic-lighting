// df-lighting: open-source lighting for Dwarf Fortress, as a DFHack plugin.
//
// Threads: the map is read and lit in plugin_onupdate (core thread). The render
// thread only draws from the last published snapshot.
//
// The glow pass uses Direct3D 9 or SDL2 over the same map snapshot.

#include "ColorText.h"
#include "Core.h"
#include "PluginManager.h"
#include "TileTypes.h"
#include "VTableInterpose.h"
#include "modules/DFSDL.h"
#include "modules/Maps.h"

#include "df/building_bridgest.h"
#include "df/building_def.h"
#include "df/building_doorst.h"
#include "df/building_floodgatest.h"
#include "df/building_hatchst.h"
#include "df/building_workshopst.h"
#include "df/enabler.h"
#include "df/flow_info.h"
#include "df/global_objects.h"
#include "df/graphic.h"
#include "df/graphic_viewportst.h"
#include "df/block_square_event_grassst.h"
#include "df/map_block.h"
#include "df/map_block_column.h"
#include "df/plant.h"
#include "df/plant_growth.h"
#include "df/plant_raw.h"
#include "df/plant_tree_info.h"
#include "df/plant_tree_tile.h"
#include "df/region_map_entry.h"
#include "df/renderer.h"
#include "df/renderer_2d.h"
#include "df/weather_type.h"
#include "df/world.h"

#include "bounce.h"
#include "clouds_sdl.h"
#include "fixtures.h"
#include "fungi.h"
#include "gameplay.h"
#include "glow.h"
#include "glow_d3d9.h"
#include "glow_sdl.h"
#include "icons.h"
#include "light.h"
#include "precip_sdl.h"
#include "settings.h"
#include "sky.h"
#include "sun_shadow_sdl.h"
#include "vertical.h"
#include "water_sdl.h"

#include <SDL_render.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

using namespace DFHack;

DFHACK_PLUGIN("dflight");
DFHACK_PLUGIN_IS_ENABLED(is_enabled);

REQUIRE_GLOBAL(enabler);
REQUIRE_GLOBAL(gps);
REQUIRE_GLOBAL(window_x);
REQUIRE_GLOBAL(window_y);
REQUIRE_GLOBAL(window_z);
REQUIRE_GLOBAL(world);

namespace {

// The few SDL2 calls we need, looked up in the SDL2 library the game ships.
decltype(&SDL_GetRenderDrawBlendMode) get_blend_mode = nullptr;
decltype(&SDL_SetRenderDrawBlendMode) set_blend_mode = nullptr;
decltype(&SDL_RenderGeometry) render_geometry = nullptr;

DFLibrary *sdl = nullptr;

// For the chandelier sprite.
decltype(&SDL_CreateTextureFromSurface) create_texture = nullptr;
decltype(&SDL_DestroyTexture) destroy_texture = nullptr;
decltype(&SDL_SetTextureBlendMode) set_texture_blend = nullptr;
decltype(&SDL_RenderCopy) render_copy = nullptr;
decltype(&SDL_RenderSetClipRect) set_clip_rect = nullptr;

#ifdef _WIN32
using GetD3D9Device = IDirect3DDevice9 *(SDLCALL *)(SDL_Renderer *);
GetD3D9Device get_d3d9_device = nullptr;
decltype(&SDL_RenderFlush) render_flush = nullptr;
decltype(&SDL_RenderGetScale) get_scale = nullptr;
decltype(&SDL_RenderGetViewport) get_viewport = nullptr;
#endif
decltype(&SDL_RenderIsClipEnabled) is_clip_enabled = nullptr;
decltype(&SDL_RenderGetClipRect) get_clip_rect = nullptr;

// Light for a rectangle of world tiles on one z-level. Immutable once published.
struct Snapshot {
    int x0, y0, z, w, h;
    std::vector<light::Rgb> light;
    std::vector<char> rock; // walls and undiscovered tiles not open to the sky
    std::vector<char> contact; // for contact shading: 1 wall, 2 floor under a roof
    std::vector<std::pair<int, int>> chandeliers; // world x, y
    glow::Scene glow; // empty while the glow pass is off
    std::shared_ptr<const sun_shadow::Image> shadows;
    std::shared_ptr<const clouds::Scene> atmosphere;
    precip::Field particles;
    water::Scene water;

    bool operator==(const Snapshot &o) const {
        return x0 == o.x0 && y0 == o.y0 && z == o.z && w == o.w && h == o.h && light == o.light &&
               rock == o.rock && contact == o.contact && chandeliers == o.chandeliers && glow == o.glow &&
               shadows == o.shadows && atmosphere == o.atmosphere && particles == o.particles &&
               water == o.water;
    }
};

std::mutex snapshot_mutex;
std::shared_ptr<const Snapshot> snapshot; // guarded by snapshot_mutex

// Written by the core thread, read by the render thread.
std::atomic<bool> map_loaded{false};
std::atomic<int> ambient_percent{25};
std::atomic<bool> test_pattern{false};
std::atomic<bool> glow_on{false};
std::atomic<int> bounce_percent{50}; // shown only while the glow is on
using settings::GlowBackend;
std::atomic<GlowBackend> glow_backend{GlowBackend::Auto};
std::atomic<GlowBackend> active_backend{GlowBackend::Auto}; // Auto means no active pass
std::atomic<bool> glow_failed{false}; // runtime failure leaves the user's preference intact
bool sdl_glow_ready = false;
bool sdl_clouds_ready = false, sdl_precip_ready = false, sdl_water_ready = false;
std::atomic<bool> water_failed{false};
SDL_Renderer *weather_renderer = nullptr; // render thread only
#ifdef _WIN32
bool d3d9_ready = false;
// Render thread only. Avoid probing a failed backend on every frame.
SDL_Renderer *d3d9_failed_renderer = nullptr;
#endif

std::mutex glow_error_mutex;
std::string glow_error; // from the render thread; guarded by glow_error_mutex
std::string sprite_error; // likewise
std::string water_error; // likewise

std::string chandelier_path; // set once in plugin_init
std::filesystem::path config_path;
settings::Values config;
std::optional<double> time_override;
std::optional<sky::Weather> weather_override;

// Render thread only. The texture belongs to the SDL renderer that made it.
struct Sprite {
    SDL_Renderer *owner = nullptr;
    SDL_Texture *texture = nullptr; // null with an owner: loading failed
} sprite;

// Core thread only.
std::atomic<bool> render_used{false}; // the render thread may hold device resources
std::chrono::steady_clock::time_point last_animation;
constexpr auto ANIMATION_INTERVAL = std::chrono::milliseconds(50);
constexpr auto PARTICLE_INTERVAL = std::chrono::milliseconds(33);

// Core thread only: what the last snapshot was built for.
struct View {
    int x = 0, y = 0, z = 0, w = 0, h = 0;
    bool operator==(const View &o) const {
        return x == o.x && y == o.y && z == o.z && w == o.w && h == o.h;
    }
};
View last_view;
bool dirty = true;
std::chrono::steady_clock::time_point last_update;
double last_build_ms = 0, worst_build_ms = 0;
constexpr auto UPDATE_INTERVAL = std::chrono::milliseconds(100);

// One more than the longest light, so emitters just off screen are complete.
constexpr int MARGIN = light::MAX_RADIUS + 1;
constexpr int MAGMA_LOOK_DOWN = 3;

// Core thread only: the last bounce solution and the tiles it was made from.
struct BounceCache {
    int w = 0, h = 0;
    float reach = 0;
    std::vector<light::Cell> cells;
    std::vector<light::Rgb> direct, field;
} bounce_cache;

// Core thread only. Reuse the raster across lighting updates and glow flicker.
struct ShadowCache {
    int z = -1;
    sun_shadow::Step sun;
    sun_shadow::Geometry geometry{};
    std::shared_ptr<const sun_shadow::Image> image;
} shadow_cache;
std::shared_ptr<const clouds::Scene> atmosphere_cache; // core thread only

// Core thread only: fixtures made by "dflight testlight", kept in memory.
struct TestLight {
    fixtures::Kind kind;
    df::coord pos;
};
std::vector<TestLight> test_lights;

bool load_sdl(color_ostream &out) {
    sdl = DFSDL::obtain_library_handle();
    if (!sdl) {
        out.printerr("dflight: could not open SDL2\n");
        return false;
    }
#define BIND(var, name) \
    var = reinterpret_cast<decltype(var)>(LookupPlugin(sdl, #name)); \
    if (!var) { out.printerr("dflight: missing " #name "\n"); return false; }
    BIND(get_blend_mode, SDL_GetRenderDrawBlendMode);
    BIND(set_blend_mode, SDL_SetRenderDrawBlendMode);
    BIND(render_geometry, SDL_RenderGeometry);
    BIND(create_texture, SDL_CreateTextureFromSurface);
    BIND(destroy_texture, SDL_DestroyTexture);
    BIND(set_texture_blend, SDL_SetTextureBlendMode);
    BIND(render_copy, SDL_RenderCopy);
    BIND(set_clip_rect, SDL_RenderSetClipRect);
    BIND(is_clip_enabled, SDL_RenderIsClipEnabled);
    BIND(get_clip_rect, SDL_RenderGetClipRect);
#undef BIND
    const auto lookup = [](const char *name, void *lib) {
        return LookupPlugin(static_cast<DFLibrary *>(lib), name);
    };
    if (!sun_shadow_sdl::init(lookup, sdl)) {
        out.printerr("dflight: SDL2 is missing sun shadow texture support\n");
        return false;
    }
    sdl_clouds_ready = clouds_sdl::init(lookup, sdl);
    sdl_precip_ready = precip_sdl::init(lookup, sdl);
    std::string error;
    sdl_water_ready = water_sdl::init(lookup, sdl, error);
    if (!sdl_clouds_ready)
        out.printerr("dflight: SDL2 cloud and fog rendering unavailable\n");
    if (!sdl_precip_ready)
        out.printerr("dflight: SDL2 precipitation and firefly rendering unavailable\n");
    if (!sdl_water_ready)
        out.printerr("dflight: SDL2 water rendering unavailable: {}\n", error);
    return true;
}

void init_glow() {
    std::string error;
    sdl_glow_ready = glow_sdl::init(
        [](const char *name, void *lib) {
            return LookupPlugin(static_cast<DFLibrary *>(lib), name);
        }, sdl, error);
#ifdef _WIN32
#define BIND(var, name) \
    var = reinterpret_cast<decltype(var)>(LookupPlugin(sdl, #name));
    BIND(get_d3d9_device, SDL_RenderGetD3D9Device);
    BIND(render_flush, SDL_RenderFlush);
    BIND(get_scale, SDL_RenderGetScale);
    BIND(get_viewport, SDL_RenderGetViewport);
#undef BIND
    d3d9_ready = get_d3d9_device && render_flush && get_scale && get_viewport && glow::compile(error);
#endif
}

SDL_Renderer *current_renderer() {
    const auto renderer = virtual_cast<df::renderer_2d>(enabler->renderer);
    return renderer ? reinterpret_cast<SDL_Renderer *>(renderer->sdl_renderer) : nullptr;
}

// Render thread. SDL frees a renderer's textures when that renderer is destroyed.
void release_weather(SDL_Renderer *target) {
    clouds_sdl::release(target);
    precip_sdl::release(target);
    water_sdl::release(target);
    water_failed = false;
}

void release_resources() {
    auto *target = current_renderer();
    glow::release();
    glow_sdl::release(target);
    sun_shadow_sdl::release(target);
    release_weather(target);
    weather_renderer = nullptr;
    active_backend = GlowBackend::Auto;
#ifdef _WIN32
    d3d9_failed_renderer = nullptr;
#endif
    if (sprite.texture && target == sprite.owner)
        destroy_texture(sprite.texture);
    sprite = {};
}

// Device resources belong to the render thread. With wait, this returns only
// when it is safe to unload the plugin.
bool release_render(bool wait) {
    if (!render_used)
        return true;
    if (Core::getInstance().isRenderThread()) {
        release_resources();
        return true;
    }
    auto done = std::make_shared<std::promise<void>>();
    std::future<void> finished = done->get_future();
    runOnRenderThread([done] {
        release_resources();
        done->set_value();
    });
    if (!wait)
        return true;
    if (finished.wait_for(std::chrono::milliseconds(500)) != std::future_status::ready)
        return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(20)); // queue drops the callback
    return true;
}

void request_redraw() {
    ++gps->force_full_display_count;
}

void publish(std::shared_ptr<const Snapshot> next) {
    std::lock_guard<std::mutex> lock(snapshot_mutex);
    snapshot = std::move(next);
}

std::shared_ptr<const Snapshot> current_snapshot() {
    std::lock_guard<std::mutex> lock(snapshot_mutex);
    return snapshot;
}

// ---- Reading the map (core thread) -----------------------------------------

bool is_magma(const df::tile_designation &des) {
    return des.bits.flow_size > 0 && des.bits.liquid_type == df::tile_liquid::Magma;
}

bool is_built(df::building *b) { return b->getBuildStage() >= b->getMaxBuildStage(); }

const df::region_map_entry *embark_region(df::coord2d &pos) {
    const auto &map = world->map;
    const df::coord center(map.x_count / 2, map.y_count / 2, map.z_count / 2);
    pos = Maps::getTileBiomeRgn(center);
    return Maps::getRegionBiome(pos);
}

sky::Weather read_weather(const df::region_map_entry *region, const df::coord2d &pos) {
    if (!region)
        return {};
    const int wx = pos.x - world->map.region_x / 16 + 1;
    const int wy = pos.y - world->map.region_y / 16 + 1;
    if (df::global::current_weather && wx >= 0 && wx < 5 && wy >= 0 && wy < 5) {
        switch ((*df::global::current_weather)[wx][wy]) {
        case df::weather_type::Rain: return {sky::WeatherKind::Rain};
        case df::weather_type::Snow: return {sky::WeatherKind::Snow};
        default: break;
        }
    }
    const auto clouds = region->clouds.bits;
    if (clouds.fog != df::fog_type::fog_none)
        return {sky::WeatherKind::Fog};
    constexpr float cumulus[] = {0, 0.35f, 0.65f, 1};
    constexpr float stratus[] = {0, 0.55f, 1, 1};
    const float coverage = std::max({cumulus[static_cast<unsigned>(clouds.cumulus)],
                                     stratus[static_cast<unsigned>(clouds.stratus)],
                                     clouds.cirrus ? 0.20f : 0.0f});
    return coverage > 0 ? sky::Weather{sky::WeatherKind::Cloudy, coverage} : sky::Weather{};
}

// Built floors that can be shut over a hole: closed hatches and lowered bridges.
// Only those on the floors that light from other levels, or the sight of magma,
// can pass when level z is viewed.
std::set<df::coord> find_covers(int z, int span, bool water_enabled) {
    std::set<df::coord> covers;
    const int down = std::max({MAGMA_LOOK_DOWN, span, water_enabled ? water::MAX_DEPTH_BELOW + 1 : 0});
    const auto near = [z, down, span](const df::building *b) {
        return b->z <= z + span && b->z > z - down;
    };
    for (df::building_hatchst *b : world->buildings.other.HATCH)
        if (near(b) && b->door_flags.bits.closed && is_built(b))
            covers.insert(df::coord(b->x1, b->y1, b->z));
    for (df::building_bridgest *b : world->buildings.other.BRIDGE)
        if (near(b) && !b->gate_flags.bits.raised && is_built(b))
            for (int y = b->y1; y <= b->y2; ++y)
                for (int x = b->x1; x <= b->x2; ++x)
                    covers.insert(df::coord(x, y, b->z));
    return covers;
}

vertical::Shape shape_of(df::tiletype tt) {
    switch (tileShape(tt)) {
    case df::tiletype_shape::FORTIFICATION:
        return vertical::Shape::Fortification;
    case df::tiletype_shape::STAIR_DOWN:
    case df::tiletype_shape::STAIR_UPDOWN:
        return vertical::Shape::DownStair;
    default:
        break;
    }
    switch (tileShapeBasic(tileShape(tt))) {
    case df::tiletype_shape_basic::Wall:
        return vertical::Shape::Wall;
    case df::tiletype_shape_basic::Open:
        return vertical::Shape::Open;
    default:
        return vertical::Shape::Other;
    }
}

bool live_flow(const df::flow_info *flow) {
    return flow && !flow->flags.bits.DEAD && flow->density > 0;
}

// Only the viewed level projects visible magma upward. Cache flow factors for
// the lower blocks reached by those columns.
using FlowFactors = std::unordered_map<const df::map_block *, std::array<float, 256>>;

float lower_transmission(const df::map_block *block, int x, int y, FlowFactors &cache) {
    const float water = gameplay::water_transmission(block->designation[x & 15][y & 15]);
    if (block->flows.empty())
        return water;
    auto [entry, added] = cache.try_emplace(block);
    auto &factors = entry->second;
    if (added) {
        factors.fill(1);
        for (const auto *flow : block->flows) {
            if (live_flow(flow) && flow->pos.z == block->map_pos.z &&
                (flow->pos.x >> 4) == (block->map_pos.x >> 4) &&
                (flow->pos.y >> 4) == (block->map_pos.y >> 4))
                factors[(flow->pos.y & 15) * 16 + (flow->pos.x & 15)] *=
                    gameplay::flow_transmission(*flow);
        }
    }
    return water * factors[(y & 15) * 16 + (x & 15)];
}

// DF flags trees, and the ground under them, as not outside, yet no roof is there.
bool open_sky(df::tile_designation des, df::tiletype tt, int x, int y, int z) {
    if (des.bits.outside)
        return true;
    if (des.bits.subterranean)
        return false;
    if (tileMaterial(tt) == df::tiletype_material::TREE)
        return true;
    const df::tiletype *above = Maps::getTileType(x, y, z + 1);
    return above && tileMaterial(*above) == df::tiletype_material::TREE;
}

light::Cell read_cell(int x, int y, int z, const std::set<df::coord> &covers,
                      FlowFactors *below_factors) {
    light::Cell cell;
    df::map_block *block = Maps::getTileBlock(x, y, z);
    if (!block) {
        cell.hidden = true;
        return cell;
    }
    const df::tiletype tt = block->tiletype[x & 15][y & 15];
    const df::tile_designation des = block->designation[x & 15][y & 15];
    cell.hidden = des.bits.hidden;
    if (cell.hidden)
        return cell;

    const auto shape = shape_of(tt);
    cell.opaque = vertical::opaque(shape);
    cell.sky = open_sky(des, tt, x, y, z);
    cell.transmission = gameplay::water_transmission(des);
    const auto material = tileMaterial(tt);
    if (material == df::tiletype_material::FIRE || material == df::tiletype_material::CAMPFIRE) {
        cell.emitter = light::fire();
    } else if (is_magma(des)) {
        cell.emitter = light::magma();
    } else if (below_factors && shape == vertical::Shape::Open) {
        // Magma seen from above, through open space.
        float transmission = 1;
        for (int depth = 1; depth <= MAGMA_LOOK_DOWN; ++depth) {
            if (covers.count(df::coord(x, y, z - depth + 1)))
                break;
            df::map_block *below = Maps::getTileBlock(x, y, z - depth);
            if (!below)
                break;
            const df::tile_designation below_des = below->designation[x & 15][y & 15];
            if (below_des.bits.hidden)
                break;
            transmission *= lower_transmission(below, x, y, *below_factors);
            if (is_magma(below_des)) {
                cell.emitter = light::magma(depth);
                cell.emitter.color = light::scaled(cell.emitter.color, transmission);
                break;
            }
            if (tileShapeBasic(tileShape(below->tiletype[x & 15][y & 15])) !=
                df::tiletype_shape_basic::Open)
                break;
        }
    }
    return cell;
}

// A rectangle of world tiles on one z-level.
struct Area {
    int x0, y0, z, w, h;
};

// One pass for fires and light-absorbing flows.
void add_flows(std::vector<light::Cell> &cells, const Area &s) {
    for (int by = std::max(0, s.y0) >> 4; by <= (s.y0 + s.h - 1) >> 4; ++by) {
        for (int bx = std::max(0, s.x0) >> 4; bx <= (s.x0 + s.w - 1) >> 4; ++bx) {
            df::map_block *block = Maps::getTileBlock(bx << 4, by << 4, s.z);
            if (!block)
                continue;
            for (const df::flow_info *flow : block->flows) {
                if (!live_flow(flow))
                    continue;
                const int x = flow->pos.x - s.x0, y = flow->pos.y - s.y0;
                if (flow->pos.z != s.z || x < 0 || y < 0 || x >= s.w || y >= s.h)
                    continue;
                auto &cell = cells[y * s.w + x];
                if (cell.hidden)
                    continue;
                cell.transmission *= gameplay::flow_transmission(*flow);
                if (flow->type == df::flow_type::Fire || flow->type == df::flow_type::Dragonfire)
                    cell.emitter = light::fire();
            }
        }
    }
}

// The cell of a world tile, or null outside the area.
light::Cell *cell_at(std::vector<light::Cell> &cells, const Area &s, int wx, int wy) {
    const int x = wx - s.x0, y = wy - s.y0;
    return x >= 0 && y >= 0 && x < s.w && y < s.h ? &cells[y * s.w + x] : nullptr;
}

// Closed doors, closed floodgates and raised bridges stop light. Windows, grates
// and bars do not, and need nothing here: their tiles read as open.
template <typename Mark>
void visit_blockers(int z, const Mark &block) {
    for (df::building_doorst *b : world->buildings.other.DOOR)
        if (b->z == z && b->door_flags.bits.closed && is_built(b))
            block(b->x1, b->y1);
    for (df::building_floodgatest *b : world->buildings.other.FLOODGATE)
        if (b->z == z && b->gate_flags.bits.closed && is_built(b))
            block(b->x1, b->y1);
    for (df::building_bridgest *b : world->buildings.other.BRIDGE) {
        if (b->z != z || !b->gate_flags.bits.raised || !is_built(b))
            continue;
        for (int y = b->y1; y <= b->y2; ++y)
            for (int x = b->x1; x <= b->x2; ++x)
                if (fixtures::raised_bridge_wall(static_cast<int>(b->direction), b->x1, b->y1,
                                                 b->x2, b->y2, x, y))
                    block(x, y);
    }
}

// Cache both present and absent blocks during this geometry read. Upper levels
// are fetched only at the positions of a wall stack or a tree body.
class ShadowBlocks {
    struct Entry {
        const df::map_block *block = nullptr;
        bool looked_up = false;
    };
    int x0, y0, width, z0;
    std::vector<std::array<Entry, sun_shadow::MAX_LEVELS + 1>> columns;

public:
    ShadowBlocks(const sun_shadow::Rect &r, int z)
        : x0(r.x / 16), y0(r.y / 16), width((r.x + r.w - 1) / 16 - x0 + 1), z0(z),
          columns(static_cast<size_t>(width) * ((r.y + r.h - 1) / 16 - y0 + 1)) {}

    const df::map_block *get(int x, int y, int dz) {
        const int bx = x / 16, by = y / 16;
        auto &entry = columns[(by - y0) * width + bx - x0][dz];
        if (!entry.looked_up) {
            entry.block = Maps::getBlock(bx, by, z0 + dz);
            entry.looked_up = true;
        }
        return entry.block;
    }
};

bool shadow_wall(df::tiletype tile) {
    if (!vertical::opaque(shape_of(tile)))
        return false;
    const auto material = tileMaterial(tile);
    return material != df::tiletype_material::TREE && material != df::tiletype_material::MUSHROOM;
}

// A tree's silhouette, from its condition and what its species' raws say.
sun_shadow::Habit shadow_habit(const df::plant &plant, int year_tick) {
    using sun_shadow::Habit;
    const df::tiletype *trunk = Maps::getTileType(plant.pos);
    if (plant.damage_flags.bits.dead ||
        (trunk && tileSpecial(*trunk) == df::tiletype_special::DEAD))
        return Habit::Bare;
    const auto *raw = df::plant_raw::find(plant.material);
    if (!raw)
        return Habit::Broad;
    if (raw->flags.is_set(df::plant_raw_flags::TREE_HAS_MUSHROOM_CAP))
        return Habit::Mushroom;
    bool leaves = false, cones = false;
    for (const auto *growth : raw->growths) {
        if (!growth)
            continue;
        cones |= growth->id.find("CONE") != std::string::npos;
        if (growth->id != "LEAVES")
            continue;
        leaves = true;
        // Deciduous species (larches included) stand bare out of leaf season.
        if (growth->timing_1 >= 0 && growth->timing_2 > growth->timing_1 &&
            (year_tick < growth->timing_1 || year_tick > growth->timing_2))
            return Habit::Bare;
    }
    if (cones)
        return Habit::Conifer;
    if (leaves && raw->light_branch_density == 0 && raw->heavy_branch_density == 0)
        return Habit::Palm;
    if (raw->heavy_branch_density == 0 && raw->trunk_branching == 0)
        return Habit::Columnar;
    // The raws give most broadleaf trees the same numbers, so name the wide ones.
    static const std::set<std::string> wide{"ACACIA", "CHESTNUT", "MAHOGANY", "MANGO",
        "MANGROVE", "OAK", "PECAN", "WALNUT", "WILLOW"};
    return raw->max_trunk_diameter > 1 || wide.count(raw->id) ? Habit::Spreading : Habit::Broad;
}

// Each visible tree above ground becomes one soft crown, sized from the
// plant's own branch and leaf layout.
void read_shadow_trees(sun_shadow::Geometry &scene, const sun_shadow::Rect &bounds, int z) {
    if (!world->map.column_index)
        return;
    // DF stores plants on the first block column of each 48x48 region tile.
    constexpr int region_tile = 48;
    constexpr auto crown_mask = df::plant_tree_tile::mask_branches |
        df::plant_tree_tile::mask_branch_n | df::plant_tree_tile::mask_branch_s |
        df::plant_tree_tile::mask_branch_e | df::plant_tree_tile::mask_branch_w |
        df::plant_tree_tile::mask_leaves;
    std::vector<std::uint8_t> covered;
    const int year_tick = DF_GLOBAL_VALUE(cur_year_tick, 0);
    for (int cy = bounds.y / region_tile * region_tile; cy < bounds.y + bounds.h; cy += region_tile) {
        for (int cx = bounds.x / region_tile * region_tile; cx < bounds.x + bounds.w; cx += region_tile) {
            const auto *column = Maps::getBlockColumn(cx / 16, cy / 16);
            if (!column)
                continue;
            for (const auto *plant : column->plants) {
                const auto *tree = plant ? plant->tree_info : nullptr;
                if (!tree || !tree->body || tree->dim_x <= 0 || tree->dim_y <= 0)
                    continue;
                const int x = plant->pos.x, y = plant->pos.y, base = plant->pos.z - z;
                const sun_shadow::Rect here{x, y, 1, 1};
                if (sun_shadow::intersect(here, bounds).w <= 0 || base < 0 ||
                    base >= sun_shadow::MAX_LEVELS)
                    continue;
                const auto *des = Maps::getTileDesignation(plant->pos);
                if (!des || des->bits.hidden || des->bits.subterranean)
                    continue;
                covered.assign(static_cast<size_t>(tree->dim_x) * tree->dim_y, 0);
                int top = 0;
                for (int level = 0; level < tree->body_height; ++level) {
                    const auto *body = tree->body[level];
                    if (!body)
                        continue;
                    for (size_t i = 0; i < covered.size(); ++i) {
                        if ((body[i].whole & crown_mask) && !body[i].bits.blocked) {
                            covered[i] = 1;
                            top = level;
                        }
                    }
                }
                const auto area = std::count(covered.begin(), covered.end(), std::uint8_t{1});
                // Saplings and bare trunks still get a small shadow.
                const float radius = std::max(0.7f, std::min(2.6f,
                    0.5f * std::sqrt(static_cast<float>(area) / 3.14159f) + 0.3f));
                scene.trees.push_back({x, y, radius, std::min(base + top, sun_shadow::MAX_LEVELS),
                                       shadow_habit(*plant, year_tick)});
            }
        }
    }
}

sun_shadow::Geometry read_shadow_geometry(const View &view) {
    using sun_shadow::Rect;
    const Rect map{0, 0, world->map.x_count, world->map.y_count};
    const Rect screen{view.x, view.y, view.w, view.h};
    // An extra tile of texture keeps filtering world-aligned at clipping edges.
    sun_shadow::Geometry scene{{view.x - 1, view.y - 1, view.w + 2, view.h + 2}, {}, {}};
    const Rect visible = sun_shadow::intersect(map, screen);
    if (visible.w <= 0 || visible.h <= 0)
        return scene;

    constexpr int pad = sun_shadow::HALO;
    const Rect bounds = sun_shadow::intersect(map, {scene.view.x - pad, scene.view.y - pad,
        scene.view.w + 2 * pad, scene.view.h + 2 * pad});
    ShadowBlocks blocks(bounds, view.z);
    std::vector<std::uint8_t> receivers(static_cast<size_t>(visible.w) * visible.h);
    const auto receiver_at = [&](int x, int y) -> std::uint8_t & {
        return receivers[(y - visible.y) * visible.w + x - visible.x];
    };
    bool outdoors = false;
    for (int y = visible.y; y < visible.y + visible.h; ++y) {
        for (int x = visible.x; x < visible.x + visible.w; ++x) {
            const auto *block = blocks.get(x, y, 0);
            if (!block)
                continue;
            const auto des = block->designation[x & 15][y & 15];
            const auto tt = block->tiletype[x & 15][y & 15];
            // Trunks take shadows too, or they show as bright squares inside them.
            const bool tree = tileMaterial(tt) == df::tiletype_material::TREE;
            if (open_sky(des, tt, x, y, view.z) && !des.bits.hidden && !des.bits.subterranean) {
                const auto shape = tileShape(tt);
                receiver_at(x, y) = tree || tileShapeBasic(shape) != df::tiletype_shape_basic::Wall ||
                                    shape == df::tiletype_shape::FORTIFICATION;
                outdoors |= receiver_at(x, y) != 0;
            }
        }
    }
    if (!outdoors)
        return scene;

    std::vector<std::uint8_t> walls(static_cast<size_t>(bounds.w) * bounds.h);
    visit_blockers(view.z, [&](int x, int y) {
        if (x >= bounds.x && y >= bounds.y && x < bounds.x + bounds.w && y < bounds.y + bounds.h &&
            Maps::isTileVisible(x, y, view.z)) {
            walls[(y - bounds.y) * bounds.w + x - bounds.x] = 1;
            if (x >= visible.x && y >= visible.y && x < visible.x + visible.w && y < visible.y + visible.h)
                receiver_at(x, y) = 0;
        }
    });
    sun_shadow::rectangles(visible, receivers, [&](const Rect &r, std::uint8_t) {
        scene.receivers.push_back(r);
    });
    if (scene.receivers.empty())
        return scene;

    for (int by = bounds.y & ~15; by < bounds.y + bounds.h; by += 16) {
        for (int bx = bounds.x & ~15; bx < bounds.x + bounds.w; bx += 16) {
            const Rect scan = sun_shadow::intersect(bounds, {bx, by, 16, 16});
            const auto *block = blocks.get(scan.x, scan.y, 0);
            if (!block)
                continue;
            // DF stores block columns contiguously in y.
            for (int x = scan.x; x < scan.x + scan.w; ++x) {
                for (int y = scan.y; y < scan.y + scan.h; ++y) {
                    if (block->designation[x & 15][y & 15].bits.hidden ||
                        !shadow_wall(block->tiletype[x & 15][y & 15]))
                        continue;
                    int height = 1;
                    for (; height <= sun_shadow::MAX_LEVELS; ++height) {
                        const auto *upper = blocks.get(x, y, height);
                        if (!upper || upper->designation[x & 15][y & 15].bits.hidden ||
                            !shadow_wall(upper->tiletype[x & 15][y & 15]))
                            break;
                    }
                    walls[(y - bounds.y) * bounds.w + x - bounds.x] = static_cast<std::uint8_t>(height);
                }
            }
        }
    }
    sun_shadow::rectangles(bounds, walls, [&](const Rect &r, std::uint8_t height) {
        scene.casters.push_back({r, 0, 2 * height});
    });
    read_shadow_trees(scene, bounds, view.z);
    return scene;
}

std::shared_ptr<const sun_shadow::Image> update_shadows(const View &view, const sky::State &sun) {
    const auto step = sun_shadow::quantize(sun);
    if (!step.opacity) {
        shadow_cache = {};
        return nullptr;
    }
    auto geometry = read_shadow_geometry(view);
    if (shadow_cache.z != view.z || !(shadow_cache.sun == step) ||
        !(shadow_cache.geometry == geometry)) {
        shadow_cache.z = view.z;
        shadow_cache.sun = step;
        shadow_cache.geometry = std::move(geometry);
        auto image = sun_shadow::rasterize(shadow_cache.geometry, step);
        shadow_cache.image = image.pixels.empty() ? nullptr :
            std::make_shared<const sun_shadow::Image>(std::move(image));
    }
    return shadow_cache.image;
}

// KINDS for other workshops, and when the world has no such building definition.
fixtures::Kind fixture_kind(const df::building_workshopst *b) {
    const df::building_def *def = df::building_def::find(b->custom_type);
    return def ? fixtures::from_code(def->code) : fixtures::KINDS;
}

// Magma or fire on the same tile takes precedence. Also lists the chandeliers to
// draw.
void add_fixtures(std::vector<light::Cell> &cells, const Area &s,
                  std::vector<std::pair<int, int>> *chandeliers) {
    const auto add = [&](int x, int y, fixtures::Kind kind) {
        light::Cell *c = cell_at(cells, s, x, y);
        if (!c || c->hidden)
            return;
        if (kind == fixtures::CHANDELIER && chandeliers)
            chandeliers->emplace_back(x, y);
        if (c->emitter.radius == 0)
            c->emitter = fixtures::emitter(kind);
    };
    for (df::building_workshopst *b : world->buildings.other.WORKSHOP_CUSTOM) {
        if (!b || b->z != s.z || !cell_at(cells, s, b->centerx, b->centery))
            continue;
        const fixtures::Kind kind = fixture_kind(b);
        if (kind != fixtures::KINDS &&
            gameplay::fixture_status(*b, kind) == gameplay::FixtureStatus::Lit)
            add(b->centerx, b->centery, kind);
    }
    for (const TestLight &t : test_lights)
        if (t.pos.z == s.z)
            add(t.pos.x, t.pos.y, t.kind);
}

// Everything on one level; chandeliers lists those to draw there.
std::vector<light::Cell> read_level(const Area &a, const std::set<df::coord> &covers,
                                    std::vector<std::pair<int, int>> *chandeliers,
                                    const gameplay::Sources &sources, const sky::State &sun) {
    std::vector<light::Cell> cells(static_cast<size_t>(a.w) * a.h);
    FlowFactors below_factors;
    const auto outside = sky::outdoor_color(sun);
    const auto spill = sky::spill_daylight(outside);
    for (int y = 0; y < a.h; ++y)
        for (int x = 0; x < a.w; ++x) {
            auto &cell = cells[y * a.w + x];
            cell = read_cell(a.x0 + x, a.y0 + y, a.z, covers,
                             chandeliers ? &below_factors : nullptr);
            if (config.daynight && cell.sky) {
                cell.sky_color = outside;
                if (!cell.opaque)
                    cell.sky_spill = spill;
            }
        }
    add_flows(cells, a);
    visit_blockers(a.z, [&](int x, int y) {
        if (auto *cell = cell_at(cells, a, x, y))
            cell->opaque = true;
    });
    sources.add_emitters(a.z, cells);
    add_fixtures(cells, a, chandeliers);
    return cells;
}

// Where a level has no floor, for vertical::apply.
std::vector<char> read_holes(const Area &a, const std::set<df::coord> &covers) {
    std::vector<char> holes(static_cast<size_t>(a.w) * a.h, 0);
    for (int y = 0; y < a.h; ++y)
        for (int x = 0; x < a.w; ++x) {
            const int wx = a.x0 + x, wy = a.y0 + y;
            df::map_block *block = Maps::getTileBlock(wx, wy, a.z);
            if (block && !block->designation[wx & 15][wy & 15].bits.hidden &&
                vertical::open_floor(shape_of(block->tiletype[wx & 15][wy & 15])) &&
                !covers.count(df::coord(wx, wy, a.z)))
                holes[y * a.w + x] = 1;
        }
    return holes;
}

void fill_rock(Snapshot &s, const std::vector<light::Cell> &cells) {
    s.rock.resize(cells.size());
    s.contact.resize(cells.size());
    for (size_t i = 0; i < cells.size(); ++i) {
        const light::Cell &c = cells[i];
        s.rock[i] = (c.opaque || c.hidden) && !c.sky;
        s.contact[i] = c.hidden ? 0 : c.opaque ? 1 : c.sky ? 0 : 2;
    }
}

// Air temperature in DF units (10000 = 0 C) at the first outdoor tile in view.
// region_map_entry::temperature is on another scale and must not be used here.
int outdoor_temperature(const Snapshot &s) {
    for (int y = std::max(0, s.y0); y < s.y0 + s.h; ++y)
        for (int x = std::max(0, s.x0); x < s.x0 + s.w; ++x) {
            const auto *block = Maps::getTileBlock(x, y, s.z);
            if (block && block->designation[x & 15][y & 15].bits.outside)
                return block->temperature_1[x & 15][y & 15];
        }
    return 10030;
}

precip::Conditions particle_conditions(std::int64_t tick, const sky::State &sun,
                                        const sky::Weather &weather,
                                        const df::region_map_entry *region, int temperature) {
    auto conditions = precip::make_conditions(
        tick, sun, weather, config.daynight,
        region ? static_cast<int>(region->clouds.bits.cumulus) : 0,
        region ? static_cast<int>(region->clouds.bits.stratus) : 0,
        region ? static_cast<int>(region->clouds.bits.front) : 0,
        region ? region->rainfall : 50,
        region ? precip::wind_from_bits(region->wind.bits.east_1, region->wind.bits.west_1,
                                       region->wind.bits.east_2, region->wind.bits.west_2) : 0.28f,
        temperature, weather_override.has_value());
    if (!config.rain)
        conditions.precip_intensity = 0;
    if (!config.fireflies)
        conditions.firefly_intensity = 0;
    return conditions;
}

bool firefly_habitat(df::tiletype tt, df::tile_designation des) {
    if (des.bits.flow_size > 0 && des.bits.liquid_type == df::tile_liquid::Water)
        return true;
    switch (tileMaterial(tt)) {
    case df::tiletype_material::GRASS_LIGHT:
    case df::tiletype_material::GRASS_DARK:
    case df::tiletype_material::GRASS_DRY:
    case df::tiletype_material::PLANT:
    case df::tiletype_material::TREE:
    case df::tiletype_material::POOL:
    case df::tiletype_material::BROOK:
    case df::tiletype_material::RIVER:
        return true;
    default:
        return false;
    }
}

template <typename Direction>
bool water_direction(Direction dir, water::Cell &cell) {
    switch (dir) {
    case Direction::north: cell.flow_dy = -1; return true;
    case Direction::south: cell.flow_dy = 1; return true;
    case Direction::east: cell.flow_dx = 1; return true;
    case Direction::west: cell.flow_dx = -1; return true;
    case Direction::northeast: cell.flow_dx = 1; cell.flow_dy = -1; return true;
    case Direction::northwest: cell.flow_dx = -1; cell.flow_dy = -1; return true;
    case Direction::southeast: cell.flow_dx = 1; cell.flow_dy = 1; return true;
    case Direction::southwest: cell.flow_dx = -1; cell.flow_dy = 1; return true;
    default: return false;
    }
}

bool visible_water(df::tile_designation des) {
    return !des.bits.hidden && des.bits.flow_size > 0 && des.bits.liquid_type == df::tile_liquid::Water;
}

bool occupied(df::tile_occupancy occ) {
    return occ.bits.unit || occ.bits.unit_grounded || occ.bits.item;
}

// One lazy lookup per block and depth, even across a full ocean.
class WaterBlocks {
    const df::coord origin;
    std::array<std::optional<const df::map_block *>, water::MAX_DEPTH_BELOW + 2> blocks;

public:
    explicit WaterBlocks(const df::map_block *surface) : origin(surface->map_pos) {
        blocks[0] = surface;
    }

    const df::map_block *at(int depth) {
        auto &block = blocks[depth];
        if (!block)
            block = Maps::getTileBlock(origin.x, origin.y, origin.z - depth);
        return *block;
    }
};

water::Cell read_water(WaterBlocks &blocks, df::tiletype tt, df::tile_designation des,
                       int x, int y, int z, const std::set<df::coord> &covers) {
    const int lx = x & 15, ly = y & 15;
    const auto *block = blocks.at(0);
    const auto occ = block->occupancy[lx][ly];
    water::Cell cell;
    if (is_magma(des))
        return cell;
    const bool surface_here = visible_water(des);
    const bool brook = tileShape(tt) == df::tiletype_shape::BROOK_TOP;
    if ((!surface_here && !brook && (shape_of(tt) != vertical::Shape::Open ||
                                     occ.bits.building != df::tile_building_occ::None)) ||
        covers.count(df::coord(x, y, z)))
        return cell;

    bool has_sprite = occupied(occ);
    bool outdoors = des.bits.outside && !des.bits.subterranean;
    const int surface_depth = surface_here ? 0 : 1;
    if (!surface_here) {
        block = blocks.at(surface_depth);
        if (!block)
            return cell;
        des = block->designation[lx][ly];
        tt = block->tiletype[lx][ly];
        if (!visible_water(des) || vertical::opaque(shape_of(tt)) ||
            covers.count(df::coord(x, y, z - surface_depth)))
            return cell;
        has_sprite |= occupied(block->occupancy[lx][ly]);
        outdoors &= des.bits.outside && !des.bits.subterranean;
        cell.drop = brook ? 0 : 1;
    }
    cell.flow = brook ? 3 : static_cast<std::uint8_t>(des.bits.flow_size);
    if (brook) cell.flags |= water::FLAG_BROOK;
    if (has_sprite) cell.flags |= water::FLAG_OCCUPIED;
    if (outdoors) cell.flags |= water::FLAG_OUTSIDE;
    if (des.bits.water_salt) cell.flags |= water::FLAG_SALT;
    if (des.bits.water_stagnant) cell.flags |= water::FLAG_STAGNANT;
    const auto flow = block->liquid_flow[lx][ly].bits;
    if (!water_direction(flow.perm_flow_dir, cell) && flow.temp_flow_timer > 0)
        water_direction(flow.temp_dir, cell);

    if (!brook) {
        for (int depth = surface_depth + 1; depth <= surface_depth + water::MAX_DEPTH_BELOW &&
                            vertical::open_floor(shape_of(tt)); ++depth) {
            const int below_z = z - depth;
            if (covers.count(df::coord(x, y, below_z + 1)))
                break;
            const auto *below = blocks.at(depth);
            if (!below || !visible_water(below->designation[lx][ly]))
                break;
            tt = below->tiletype[lx][ly];
            if (vertical::opaque(shape_of(tt)))
                break;
            cell.below_water += static_cast<std::uint8_t>(below->designation[lx][ly].bits.flow_size);
        }
    }
    return cell;
}

void build_effects(Snapshot &s, const std::vector<light::Cell> &inner,
                   const std::set<df::coord> &covers, const sky::State &sun,
                   const sky::Weather &weather, const precip::Conditions &conditions,
                   const light::Rgb &ambient, bool water_enabled) {
    const bool particles = conditions.precip_intensity > 0 || conditions.firefly_intensity > 0;
    const bool atmosphere = sdl_clouds_ready &&
        (weather.kind == sky::WeatherKind::Fog ? config.fog :
         weather.kind != sky::WeatherKind::Clear && config.clouds);
    std::vector<std::uint8_t> outdoor;
    std::vector<water::Cell> water_cells;
    // Tree trunks block lamp light but stand under the same weather as the ground.
    std::vector<light::Cell> open_air = inner;
    if (particles || atmosphere || water_enabled) {
        const int x0 = std::max(0, s.x0), y0 = std::max(0, s.y0);
        const int x1 = std::min<int>(world->map.x_count, s.x0 + s.w);
        const int y1 = std::min<int>(world->map.y_count, s.y0 + s.h);
        for (int by = y0 & ~15; by < y1; by += 16) {
            for (int bx = x0 & ~15; bx < x1; bx += 16) {
                const auto *block = Maps::getTileBlock(bx, by, s.z);
                if (!block)
                    continue;
                WaterBlocks water_blocks(block);
                for (int y = std::max(by, y0); y < std::min(by + 16, y1); ++y) {
                    for (int x = std::max(bx, x0); x < std::min(bx + 16, x1); ++x) {
                        const size_t i = static_cast<size_t>(y - s.y0) * s.w + (x - s.x0);
                        if (inner[i].hidden)
                            continue;
                        const auto des = block->designation[x & 15][y & 15];
                        const auto tt = block->tiletype[x & 15][y & 15];
                        if (inner[i].opaque) {
                            if (!des.bits.subterranean &&
                                tileMaterial(tt) == df::tiletype_material::TREE) {
                                open_air[i].opaque = false;
                                if (particles || atmosphere) {
                                    if (outdoor.empty())
                                        outdoor.resize(inner.size());
                                    outdoor[i] = precip::TILE_OUTDOOR;
                                }
                            }
                            continue;
                        }
                        if ((particles || atmosphere) && !des.bits.subterranean &&
                            open_sky(des, tt, x, y, s.z)) {
                            if (outdoor.empty())
                                outdoor.resize(inner.size());
                            std::uint8_t flags = precip::TILE_OUTDOOR;
                            if (conditions.precip_intensity > 0 &&
                                (tileShapeBasic(tileShape(tt)) != df::tiletype_shape_basic::Open ||
                                 des.bits.flow_size > 0))
                                flags |= precip::TILE_GROUND;
                            if (conditions.firefly_intensity > 0 && firefly_habitat(tt, des)) {
                                flags |= precip::TILE_HABITAT;
                                s.particles.any_habitat = true;
                            }
                            outdoor[i] = flags;
                        }
                        if (water_enabled) {
                            const auto cell = read_water(water_blocks, tt, des, x, y, s.z, covers);
                            if (cell.is_water()) {
                                if (water_cells.empty())
                                    water_cells.resize(inner.size());
                                water_cells[i] = cell;
                            }
                        }
                    }
                }
            }
        }
    }
    if (atmosphere && !outdoor.empty()) {
        auto scene = clouds::build(s.w, s.h, open_air,s.x0, s.y0, weather, sun, nullptr, &outdoor);
        if (!atmosphere_cache || !(*atmosphere_cache == scene))
            atmosphere_cache = std::make_shared<const clouds::Scene>(std::move(scene));
        s.atmosphere = atmosphere_cache;
    } else {
        atmosphere_cache.reset();
    }
    if (!outdoor.empty() && (conditions.precip_intensity > 0 || s.particles.any_habitat)) {
        s.particles.x0 = s.x0;
        s.particles.y0 = s.y0;
        s.particles.z = s.z;
        s.particles.w = s.w;
        s.particles.h = s.h;
        s.particles.tiles = std::move(outdoor);
        s.particles.conditions = conditions;
        s.particles.any_outdoor = true;
    }
    if (!water_cells.empty())
        s.water = water::build(s.x0, s.y0, s.w, s.h, std::move(water_cells), inner,
                               water::from_sky(sun, config.daynight), ambient);
}

// The glow of discovered cavern plants: trees, saplings, shrubs and floor
// growth. Empty when there is none.
std::vector<fungi::Tile> read_fungi(const Snapshot &s, const std::vector<light::Cell> &inner) {
    std::vector<fungi::Tile> glowing;
    if (!world->map.column_index)
        return glowing;
    const auto mark = [&](int x, int y, const fungi::Tile &tile) {
        if (glowing.empty())
            glowing.resize(inner.size());
        glowing[(y - s.y0) * s.w + (x - s.x0)] = tile;
    };
    // The tile's type, if it is in the snapshot, discovered and alive.
    const auto living = [&](int x, int y) -> const df::tiletype * {
        const int dx = x - s.x0, dy = y - s.y0;
        if (dx < 0 || dy < 0 || dx >= s.w || dy >= s.h || inner[dy * s.w + dx].hidden)
            return nullptr;
        const df::tiletype *tt = Maps::getTileType(x, y, s.z);
        return tt && tileSpecial(*tt) != df::tiletype_special::DEAD ? tt : nullptr;
    };
    const int x0 = std::max(0, s.x0), y0 = std::max(0, s.y0);
    const int x1 = std::min<int>(world->map.x_count, s.x0 + s.w);
    const int y1 = std::min<int>(world->map.y_count, s.y0 + s.h);

    // Floor growth first, so that plants standing on it win.
    for (int by = y0 & ~15; by < y1; by += 16) {
        for (int bx = x0 & ~15; bx < x1; bx += 16) {
            auto *block = Maps::getTileBlock(bx, by, s.z);
            if (!block)
                continue;
            for (auto *event : block->block_events) {
                const auto *grass = virtual_cast<df::block_square_event_grassst>(event);
                if (!grass)
                    continue;
                const auto *raw = df::plant_raw::find(grass->plant_index);
                const auto *species = raw ? fungi::find(raw->id.c_str()) : nullptr;
                if (!species)
                    continue;
                for (int y = std::max(by, y0); y < std::min(by + 16, y1); ++y)
                    for (int x = std::max(bx, x0); x < std::min(bx + 16, x1); ++x) {
                        if (!grass->amount[x & 15][y & 15])
                            continue;
                        const df::tiletype *tt = living(x, y);
                        if (!tt)
                            continue;
                        const auto material = tileMaterial(*tt);
                        if (material != df::tiletype_material::GRASS_LIGHT &&
                            material != df::tiletype_material::GRASS_DARK)
                            continue;
                        const auto tile = fungi::individual(*species, x, y, s.z);
                        if (tile.level > 0)
                            mark(x, y, tile);
                    }
            }
        }
    }

    // DF stores plants on the first block column of each 48x48 region tile, and
    // trees never cross its edges.
    for (int cy = y0 / 48 * 48; cy < y1; cy += 48) {
        for (int cx = x0 / 48 * 48; cx < x1; cx += 48) {
            const auto *column = Maps::getBlockColumn(cx / 16, cy / 16);
            if (!column)
                continue;
            for (const auto *plant : column->plants) {
                if (!plant || plant->damage_flags.bits.dead)
                    continue;
                const auto *raw = df::plant_raw::find(plant->material);
                const auto *species = raw ? fungi::find(raw->id.c_str()) : nullptr;
                if (!species)
                    continue;
                const auto *tree = plant->tree_info;
                const int level = s.z - plant->pos.z;
                // The whole plant shares one brightness and shade.
                const auto tile = fungi::individual(*species, plant->pos.x, plant->pos.y,
                                                    plant->pos.z);
                if (tile.level <= 0)
                    continue;
                if (!tree) { // sapling or shrub
                    if (level != 0)
                        continue;
                    const df::tiletype *tt = living(plant->pos.x, plant->pos.y);
                    if (tt && (tileShape(*tt) == df::tiletype_shape::SAPLING ||
                               tileShape(*tt) == df::tiletype_shape::SHRUB))
                        mark(plant->pos.x, plant->pos.y, tile);
                    continue;
                }
                if (!tree->body || level < 0 || level >= tree->body_height || !tree->body[level])
                    continue;
                for (int i = 0; i < tree->dim_x * tree->dim_y; ++i) {
                    const auto part = tree->body[level][i];
                    if (!(part.whole & 0x7F) || part.bits.blocked)
                        continue;
                    const int x = plant->pos.x - tree->dim_x / 2 + i % tree->dim_x;
                    const int y = plant->pos.y - tree->dim_y / 2 + i / tree->dim_x;
                    const df::tiletype *tt = living(x, y);
                    if (tt && (tileMaterial(*tt) == df::tiletype_material::TREE ||
                               tileMaterial(*tt) == df::tiletype_material::MUSHROOM))
                        mark(x, y, tile);
                }
            }
        }
    }
    return glowing;
}

std::shared_ptr<Snapshot> build_snapshot(const View &view) {
    auto s = std::make_shared<Snapshot>();
    s->x0 = view.x - MARGIN;
    s->y0 = view.y - MARGIN;
    s->z = view.z;
    s->w = view.w + 2 * MARGIN;
    s->h = view.h + 2 * MARGIN;

    // Bounce light needs to see further than the snapshot, which is cut out of
    // this larger area afterwards.
    const auto tick = static_cast<std::int64_t>(DF_GLOBAL_VALUE(cur_year, 0)) * sky::TICKS_PER_YEAR +
                      DF_GLOBAL_VALUE(cur_year_tick, 0);
    df::coord2d region_pos;
    const auto *region = embark_region(region_pos);
    const auto weather = weather_override ? *weather_override : read_weather(region, region_pos);
    auto sun = sky::sample(tick, weather, config.daylength,
                           config.daynight ? time_override : std::optional<double>{0.5},
                           config.night / 100.0f);
    if (!config.daynight)
        sun.shadow_strength = 0;
    s->shadows = update_shadows(view, sun);
    const float strength = bounce_percent.load() / 100.0f;
    const bool glowing = glow_on && !glow_failed;
    const bool bouncing = glowing && strength > 0;
    const int pad = std::max(vertical::PAD, bouncing ? bounce::pad(strength) - MARGIN : 0);
    const float reach = bounce::reach(strength);
    const Area area{s->x0 - pad, s->y0 - pad, s->z, s->w + 2 * pad, s->h + 2 * pad};

    const int span = vertical::LEVELS * (config.visitors ? 2 : 1);
    const gameplay::Sources sources(area.x0, area.y0, area.w, area.h,
                                    area.z - span, area.z + span,
                                    config.daynight && sun.elevation <= 0);
    const bool water_enabled = config.water && sdl_water_ready;
    const auto covers = find_covers(area.z, sources.has_visitors() ? span : vertical::LEVELS,
                                    water_enabled);
    const auto level = [&](int z) {
        Area a = area;
        a.z = z;
        return a;
    };
    const auto read = [&](int z) {
        return read_level(level(z), covers, z == area.z ? &s->chandeliers : nullptr, sources, sun);
    };
    using Cells = std::vector<light::Cell>;
    Cells cells;
    if (!sources.has_visitors()) {
        cells = read(area.z);
        vertical::apply(area.w, area.h, cells,
            [&](int dz) { return read_holes(level(area.z + dz), covers); },
            [&](int dz) { return read(area.z + dz); });
    } else {
        std::map<int, Cells> base;
        std::map<int, std::vector<char>> holes;
        const auto get_base = [&](int z) -> const Cells & {
            auto [entry, inserted] = base.try_emplace(z);
            if (inserted)
                entry->second = read(z);
            return entry->second;
        };
        const auto get_holes = [&](int z) -> const std::vector<char> & {
            auto [entry, inserted] = holes.try_emplace(z);
            if (inserted)
                entry->second = read_holes(level(z), covers);
            return entry->second;
        };
        const auto with_visitors = [&](int z) {
            Cells local = get_base(z);
            if (!sources.has_visitors(z))
                return local;
            std::vector<light::Rgb> direct;
            if (sources.has_underground_visitors(z)) {
                Cells baseline = local;
                vertical::apply(area.w, area.h, baseline,
                    [&](int dz) -> const auto & { return get_holes(z + dz); },
                    [&](int dz) -> const auto & { return get_base(z + dz); });
                direct = light::solve(area.w, area.h, baseline, {});
            }
            sources.add_visitor_torches(z, local, direct);
            return local;
        };
        cells = with_visitors(area.z);
        vertical::apply(area.w, area.h, cells,
            [&](int dz) -> const auto & { return get_holes(area.z + dz); },
            [&](int dz) { return with_visitors(area.z + dz); });
    }

    const light::Rgb ambient = light::ambient_color(ambient_percent.load() / 100.0f);
    std::vector<light::Cell> inner(static_cast<size_t>(s->w) * s->h);
    for (int y = 0; y < s->h; ++y)
        for (int x = 0; x < s->w; ++x)
            inner[y * s->w + x] = cells[(y + pad) * area.w + x + pad];

    const auto conditions = sdl_precip_ready && (config.rain || config.fireflies) ?
        particle_conditions(tick, sun, weather, region, outdoor_temperature(*s)) :
        precip::Conditions{};
    build_effects(*s, inner, covers, sun, weather, conditions, ambient, water_enabled);
    const auto fungus = config.fungi ? read_fungi(*s, inner) : std::vector<fungi::Tile>{};
    const auto add_fungi = [&] { // after the tile light and glow scene are made
        if (fungus.empty())
            return;
        fungi::apply(s->w, s->h, inner, fungus, s->x0, s->y0, s->light,
                     glowing ? &s->glow : nullptr,
                     sdl_precip_ready ? &s->particles.motes : nullptr);
        if (s->particles.motes.empty())
            return;
        auto &field = s->particles;
        field.x0 = s->x0;
        field.y0 = s->y0;
        field.z = s->z;
        field.w = s->w;
        field.h = s->h;
        field.tiles.resize(inner.size());
        for (size_t i = 0; i < inner.size(); ++i)
            if (!inner[i].hidden && !inner[i].opaque)
                field.tiles[i] |= precip::TILE_SEEN;
    };

    if (!bouncing) {
        bounce_cache = {};
        s->light = light::solve(s->w, s->h, inner, ambient);
        fill_rock(*s, inner);
        if (glowing) {
            s->glow = glow::build(s->w, s->h, inner, s->x0, s->y0);
            if (config.daynight)
                s->glow.sky_dimming = 1.0f - 0.7f * sun.strength;
        }
        add_fungi();
        return s;
    }

    // Solve again only when the tiles differ from last time.
    if (bounce_cache.w != area.w || bounce_cache.h != area.h || bounce_cache.reach != reach ||
        bounce_cache.cells != cells) {
        bounce_cache.w = area.w;
        bounce_cache.h = area.h;
        bounce_cache.reach = reach;
        bounce_cache.direct = light::solve(area.w, area.h, cells, light::Rgb{});
        bounce_cache.field = bounce::solve(area.w, area.h, cells, bounce_cache.direct, reach);
        bounce_cache.cells = cells;
    }

    // Light combines by max, so the ambient level can be applied afterwards.
    s->light.resize(inner.size());
    for (int y = 0; y < s->h; ++y)
        for (int x = 0; x < s->w; ++x) {
            const int from = (y + pad) * area.w + x + pad;
            const light::Rgb &d = bounce_cache.direct[from];
            s->light[y * s->w + x] = cells[from].sky ? d :
                light::Rgb{std::max(d.r, ambient.r), std::max(d.g, ambient.g),
                           std::max(d.b, ambient.b)};
        }
    fill_rock(*s, inner);
    s->glow = glow::build(s->w, s->h, inner, s->x0, s->y0);
    if (config.daynight)
        s->glow.sky_dimming = 1.0f - 0.7f * sun.strength;
    if (!s->glow.texels.empty())
        s->glow.bounce =
            bounce::pack(area.w, cells, bounce_cache.field, pad, pad, s->w, s->h);
    add_fungi();
    return s;
}

void unload() {
    map_loaded = false;
    publish(nullptr);
    bounce_cache = {};
    shadow_cache = {};
    atmosphere_cache.reset();
    dirty = true;
}

void update_lighting() {
    if (!Maps::IsValid()) {
        if (map_loaded) {
            unload();
            release_render(false);
        }
        return;
    }
    map_loaded = true;

    const df::graphic_viewportst *vp = gps->main_viewport;
    if (!vp || vp->dim_x <= 0 || vp->dim_y <= 0)
        return;
    const View view{*window_x, *window_y, *window_z, vp->dim_x, vp->dim_y};
    const auto now = std::chrono::steady_clock::now();
    if (!dirty && view == last_view && now - last_update < UPDATE_INTERVAL)
        return;
    last_view = view;
    last_update = now;
    dirty = false;

    std::shared_ptr<Snapshot> next = build_snapshot(view);
    last_build_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - now).count();
    worst_build_ms = std::max(worst_build_ms, last_build_ms);
    const auto previous = current_snapshot();
    if (previous && *previous == *next)
        return;
    publish(std::move(next));
    request_redraw();
}

// ---- Drawing (render thread) -----------------------------------------------

SDL_Vertex vertex(float x, float y, const light::Rgb &c) {
    const auto byte = [](float v) {
        return static_cast<Uint8>(std::min(1.0f, std::max(0.0f, v)) * 255.0f + 0.5f);
    };
    return SDL_Vertex{{x, y}, {byte(c.r), byte(c.g), byte(c.b), 255}, {0.0f, 0.0f}};
}

void add_quad(std::vector<int> &indices, int top_left, int top_right, int bottom_left,
              int bottom_right) {
    indices.insert(indices.end(),
                   {top_left, top_right, bottom_right, top_left, bottom_right, bottom_left});
}

void draw_lighting(const df::renderer_2d *renderer, const df::graphic_viewportst *vp,
                   SDL_Renderer *target) {
    const int first_x = std::max<int>(0, vp->clipx[0]);
    const int last_x = std::min<int>(vp->dim_x - 1, vp->clipx[1]);
    const int first_y = std::max<int>(0, vp->clipy[0]);
    const int last_y = std::min<int>(vp->dim_y - 1, vp->clipy[1]);
    if (first_x > last_x || first_y > last_y)
        return;
    const int nx = last_x - first_x + 1, ny = last_y - first_y + 1;

    const int tile_px = std::max<int>(1, renderer->viewport_zoom_factor * 32 / 128);
    const int origin_x = renderer->origin_x, origin_y = renderer->origin_y;
    const auto screen_x = [&](int tile) { return static_cast<float>(origin_x + tile * tile_px); };
    const auto screen_y = [&](int tile) { return static_cast<float>(origin_y + tile * tile_px); };
    const int world_x = *window_x, world_y = *window_y, world_z = *window_z;

    // Reused between frames; only the render thread touches them.
    static std::vector<SDL_Vertex> vertices;
    static std::vector<int> indices;
    vertices.clear();
    indices.clear();

    if (test_pattern) {
        // Flat quads keyed on world coordinates: must stick to the terrain.
        for (int y = first_y; y <= last_y; ++y) {
            for (int x = first_x; x <= last_x; ++x) {
                const int wx = world_x + x, wy = world_y + y;
                light::Rgb c{1.0f, 1.0f, 1.0f};
                if (wx % 10 == 0 && wy % 10 == 0)
                    c = {1.0f, 0.0f, 1.0f};
                else if ((wx + wy) & 1)
                    c = {0.4f, 0.4f, 0.4f};
                const int base = static_cast<int>(vertices.size());
                vertices.push_back(vertex(screen_x(x), screen_y(y), c));
                vertices.push_back(vertex(screen_x(x + 1), screen_y(y), c));
                vertices.push_back(vertex(screen_x(x), screen_y(y + 1), c));
                vertices.push_back(vertex(screen_x(x + 1), screen_y(y + 1), c));
                add_quad(indices, base, base + 1, base + 2, base + 3);
            }
        }
    } else {
        const auto s = current_snapshot();
        const light::Rgb ambient = light::ambient_color(ambient_percent.load() / 100.0f);
        const bool usable = s && s->z == world_z;
        const auto tile_light = [&](int x, int y) -> light::Rgb {
            if (!usable)
                return ambient;
            const int sx = world_x + x - s->x0, sy = world_y + y - s->y0;
            if (sx < 0 || sy < 0 || sx >= s->w || sy >= s->h)
                return ambient;
            return s->light[sy * s->w + sx];
        };
        const auto rock = [&](int x, int y) {
            if (!usable)
                return false;
            const int sx = world_x + x - s->x0, sy = world_y + y - s->y0;
            return sx >= 0 && sy >= 0 && sx < s->w && sy < s->h && s->rock[sy * s->w + sx] != 0;
        };
        const auto point = [&](int hx, int hy) {
            return light::tile_point(hx, hy, tile_light, rock, ambient);
        };
        const auto contact = [&](int x, int y) -> int {
            if (!usable)
                return 0;
            const int sx = world_x + x - s->x0, sy = world_y + y - s->y0;
            return sx >= 0 && sy >= 0 && sx < s->w && sy < s->h ? s->contact[sy * s->w + sx] : 0;
        };
        const auto wall = [&](int x, int y) { return contact(x, y) == 1; };
        // One vertex per tile corner.
        for (int y = first_y; y <= last_y + 1; ++y)
            for (int x = first_x; x <= last_x + 1; ++x)
                vertices.push_back(vertex(screen_x(x), screen_y(y), point(2 * x, 2 * y)));
        const int row = nx + 1;
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x) {
                const int i = y * row + x;
                const int tx = first_x + x, ty = first_y + y;
                const auto lit = [&](int v) {
                    const SDL_Color &c = vertices[v].color;
                    const SDL_Color a = vertex(0, 0, ambient).color;
                    return c.r != a.r || c.g != a.g || c.b != a.b;
                };
                // A lit wall is split in four, to fade out by its middle; a floor
                // beside a wall, to darken where they meet.
                const bool shaded = contact(tx, ty) == 2 && light::touches_wall(tx, ty, wall);
                if (!shaded &&
                    (!rock(tx, ty) || !(lit(i) || lit(i + 1) || lit(i + row) || lit(i + row + 1)))) {
                    add_quad(indices, i, i + 1, i + row, i + row + 1);
                    continue;
                }
                const int base = static_cast<int>(vertices.size());
                const float half = tile_px * 0.5f;
                for (int v = 0; v <= 2; ++v)
                    for (int u = 0; u <= 2; ++u) {
                        const int hx = 2 * tx + u, hy = 2 * ty + v;
                        const float shade = shaded ? light::contact_shade(hx, hy, wall) : 1.0f;
                        vertices.push_back(vertex(screen_x(tx) + u * half, screen_y(ty) + v * half,
                                                  light::scaled(point(hx, hy), shade)));
                    }
                for (int v = 0; v < 2; ++v)
                    for (int u = 0; u < 2; ++u) {
                        const int q = base + v * 3 + u;
                        add_quad(indices, q, q + 1, q + 3, q + 4);
                    }
            }
    }

    SDL_BlendMode mode;
    get_blend_mode(target, &mode);
    set_blend_mode(target, SDL_BLENDMODE_MOD); // dst = src * dst
    render_geometry(target, nullptr, vertices.data(), static_cast<int>(vertices.size()),
                    indices.data(), static_cast<int>(indices.size()));
    set_blend_mode(target, mode);
}

void draw_shadows(const df::renderer_2d *renderer, const df::graphic_viewportst *vp,
                  SDL_Renderer *target) {
    if (test_pattern)
        return;
    const auto s = current_snapshot();
    if (!s || s->z != *window_z || !s->shadows) {
        sun_shadow_sdl::release(target);
        return;
    }
    const int x = std::max<int>(0, vp->clipx[0]), y = std::max<int>(0, vp->clipy[0]);
    const int right = std::min<int>(vp->dim_x, vp->clipx[1] + 1);
    const int bottom = std::min<int>(vp->dim_y, vp->clipy[1] + 1);
    if (x >= right || y >= bottom)
        return;
    const int tile_px = std::max<int>(1, renderer->viewport_zoom_factor * 32 / 128);
    sun_shadow_sdl::draw(target, s->shadows, {*window_x + x, *window_y + y, right - x, bottom - y},
                        renderer->origin_x + x * tile_px, renderer->origin_y + y * tile_px, tile_px);
}

precip_sdl::Viewport effect_view(const df::renderer_2d *renderer,
                                 const df::graphic_viewportst *vp) {
    const int x = std::max<int>(0, vp->clipx[0]), y = std::max<int>(0, vp->clipy[0]);
    const int right = std::min<int>(vp->dim_x, vp->clipx[1] + 1);
    const int bottom = std::min<int>(vp->dim_y, vp->clipy[1] + 1);
    const int tile_px = std::max<int>(1, renderer->viewport_zoom_factor * 32 / 128);
    return {*window_x + x, *window_y + y, *window_z, right - x, bottom - y,
            renderer->origin_x + x * tile_px, renderer->origin_y + y * tile_px, tile_px};
}

void draw_water(SDL_Renderer *target, const std::shared_ptr<const Snapshot> &s,
                const precip_sdl::Viewport &vp,
                double seconds) {
    if (!s->water.has_water) {
        water_sdl::release(target);
        water_failed = false;
        return;
    }
    if (water_failed)
        return;
    std::string error;
    if (!water_sdl::draw(target, {s, &s->water}, {s, &s->light}, {vp.world_x, vp.world_y, vp.w, vp.h},
                         vp.screen_x, vp.screen_y, vp.tile_px,
                         static_cast<float>(std::fmod(seconds, water::PERIOD_SEC)), error)) {
        water_sdl::release(target);
        water_failed = true;
        std::lock_guard<std::mutex> lock(glow_error_mutex);
        water_error = std::move(error);
    }
}

#ifdef _WIN32
bool draw_d3d9(SDL_Renderer *target, IDirect3DDevice9 *device, const Snapshot &s,
               const glow_sdl::Quad &q, float seconds, float strength, std::string &error) {
    // Finish SDL work before submitting native Direct3D drawing.
    if (render_flush(target) != 0) {
        error = "could not flush SDL rendering";
        return false;
    }
    float scale_x = 1, scale_y = 1;
    get_scale(target, &scale_x, &scale_y);
    SDL_Rect view;
    get_viewport(target, &view);
    const auto pixel_x = [&](float x) { return (view.x + x) * scale_x; };
    const auto pixel_y = [&](float y) { return (view.y + y) * scale_y; };
    const glow::Quad quad{pixel_x(q.left), pixel_y(q.top), pixel_x(q.right), pixel_y(q.bottom),
                          q.tile_left, q.tile_top, q.tile_right, q.tile_bottom};
    float left = std::max(quad.left, pixel_x(0)), top = std::max(quad.top, pixel_y(0));
    float right = std::min(quad.right, pixel_x(static_cast<float>(view.w)));
    float bottom = std::min(quad.bottom, pixel_y(static_cast<float>(view.h)));
    if (is_clip_enabled(target)) {
        SDL_Rect c;
        get_clip_rect(target, &c);
        left = std::max(left, pixel_x(static_cast<float>(c.x)));
        top = std::max(top, pixel_y(static_cast<float>(c.y)));
        right = std::min(right, pixel_x(static_cast<float>(c.x + c.w)));
        bottom = std::min(bottom, pixel_y(static_cast<float>(c.y + c.h)));
    }
    const auto round = [](float v) { return static_cast<int>(std::lround(std::max(0.0f, v))); };
    const glow::Clip clip{round(left), round(top), round(right), round(bottom)};
    return glow::draw(device, s.glow, s.x0, s.y0, quad, clip, seconds, error, strength);
}
#endif

// Adds the glow over the tile lighting, on the same map rectangle.
void draw_glow(const df::renderer_2d *renderer, const df::graphic_viewportst *vp,
               SDL_Renderer *target) {
    if (test_pattern)
        return;
    const auto s = current_snapshot();
    if (!s || s->z != *window_z || s->glow.texels.empty())
        return;

    const int first_x = std::max<int>(0, vp->clipx[0]);
    const int last_x = std::min<int>(vp->dim_x - 1, vp->clipx[1]);
    const int first_y = std::max<int>(0, vp->clipy[0]);
    const int last_y = std::min<int>(vp->dim_y - 1, vp->clipy[1]);
    if (first_x > last_x || first_y > last_y)
        return;
    const int tile_px = std::max<int>(1, renderer->viewport_zoom_factor * 32 / 128);

    const glow_sdl::Quad quad{
        static_cast<float>(renderer->origin_x + first_x * tile_px),
        static_cast<float>(renderer->origin_y + first_y * tile_px),
        static_cast<float>(renderer->origin_x + (last_x + 1) * tile_px),
        static_cast<float>(renderer->origin_y + (last_y + 1) * tile_px),
        static_cast<float>(*window_x + first_x - s->x0),
        static_cast<float>(*window_y + first_y - s->y0),
        static_cast<float>(*window_x + last_x + 1 - s->x0),
        static_cast<float>(*window_y + last_y + 1 - s->y0)};
    static const auto start = std::chrono::steady_clock::now();
    const float seconds = std::fmod(
        std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count(), 3600.0f);

    const float strength = bounce_percent.load() / 100.0f;
    const auto backend = glow_backend.load();
    std::string error = "no glow backend is available for this renderer";
#ifdef _WIN32
    if (d3d9_ready && backend != GlowBackend::Sdl &&
        (backend == GlowBackend::D3D9 || target != d3d9_failed_renderer)) {
        if (auto *device = get_d3d9_device(target)) {
            const bool drawn = draw_d3d9(target, device, *s, quad, seconds, strength, error);
            glow::release_device(device);
            if (drawn) {
                if (active_backend == GlowBackend::Sdl)
                    glow_sdl::release(target);
                active_backend = GlowBackend::D3D9;
                return;
            }
        }
        d3d9_failed_renderer = target;
    }
#endif
    if (backend != GlowBackend::D3D9 && sdl_glow_ready) {
        glow::release();
        if (glow_sdl::draw(target, s->glow, s->x0, s->y0, quad, seconds, error, strength)) {
            active_backend = GlowBackend::Sdl;
            return;
        }
    }
    glow::release();
    glow_sdl::release(target);
    active_backend = GlowBackend::Auto;
    glow_failed = true;
    std::lock_guard<std::mutex> lock(glow_error_mutex);
    glow_error = error;
}

// Loads the sprite for this renderer on first use; null if that failed.
SDL_Texture *chandelier_texture(SDL_Renderer *target) {
    if (sprite.owner == target)
        return sprite.texture;
    sprite = {target, nullptr}; // a former renderer took its texture with it
    if (SDL_Surface *surface = DFSDL::DFIMG_Load(chandelier_path.c_str())) {
        sprite.texture = create_texture(target, surface);
        DFSDL::DFSDL_FreeSurface(surface);
    }
    if (sprite.texture) {
        set_texture_blend(sprite.texture, SDL_BLENDMODE_BLEND);
    } else {
        std::lock_guard<std::mutex> lock(glow_error_mutex);
        sprite_error = chandelier_path;
    }
    return sprite.texture;
}

// Chandeliers hang above everything on the map, so they are drawn here, over the
// units and the lighting, rather than as building graphics.
void draw_chandeliers(const df::renderer_2d *renderer, const df::graphic_viewportst *vp,
                      SDL_Renderer *target) {
    if (test_pattern)
        return;
    const auto s = current_snapshot();
    if (!s || s->z != *window_z || s->chandeliers.empty())
        return;
    const int first_x = std::max<int>(0, vp->clipx[0]);
    const int last_x = std::min<int>(vp->dim_x - 1, vp->clipx[1]);
    const int first_y = std::max<int>(0, vp->clipy[0]);
    const int last_y = std::min<int>(vp->dim_y - 1, vp->clipy[1]);
    if (first_x > last_x || first_y > last_y)
        return;
    SDL_Texture *texture = chandelier_texture(target);
    if (!texture)
        return;
    const int tile_px = std::max<int>(1, renderer->viewport_zoom_factor * 32 / 128);

    // Stay on the map, and within any clip rectangle already set.
    SDL_Rect clip{renderer->origin_x + first_x * tile_px, renderer->origin_y + first_y * tile_px,
                  (last_x - first_x + 1) * tile_px, (last_y - first_y + 1) * tile_px};
    const bool clipped = is_clip_enabled(target) == SDL_TRUE;
    SDL_Rect before{};
    if (clipped) {
        get_clip_rect(target, &before);
        const int right = std::min(clip.x + clip.w, before.x + before.w);
        const int bottom = std::min(clip.y + clip.h, before.y + before.h);
        clip.x = std::max(clip.x, before.x);
        clip.y = std::max(clip.y, before.y);
        clip.w = right - clip.x;
        clip.h = bottom - clip.y;
        if (clip.w <= 0 || clip.h <= 0)
            return;
    }
    set_clip_rect(target, &clip);
    for (const auto &[x, y] : s->chandeliers) {
        // Two tiles each way, centred on its tile.
        const SDL_Rect dst{
            renderer->origin_x + (x - *window_x) * tile_px - tile_px / 2,
            renderer->origin_y + (y - *window_y) * tile_px - tile_px / 2,
            2 * tile_px, 2 * tile_px};
        render_copy(target, texture, nullptr, &dst);
    }
    set_clip_rect(target, clipped ? &before : nullptr);
}

#ifdef _MSC_VER
#define DFLIGHT_NOINLINE __declspec(noinline)
#else
#define DFLIGHT_NOINLINE __attribute__((noinline))
#endif

// After this hook, DF draws the cells past the right and bottom edge of its
// interface grid with an SDL_Rect whose w and h it never sets: they are whatever
// the stack holds there. Normally h is 0 and nothing shows. Our locals (a double,
// the elapsed seconds) left there made those cells huge, blacking out the screen
// edge in about half the frames. So draw in a frame below the hook, then clear it.
DFLIGHT_NOINLINE void scrub_stack() {
    volatile unsigned char used[32 * 1024];
    for (size_t i = 0; i < sizeof used; ++i)
        used[i] = 0;
}

DFLIGHT_NOINLINE void draw_overlay(df::renderer_2d *renderer, df::graphic_viewportst *vp) {
    auto *target = reinterpret_cast<SDL_Renderer *>(renderer->sdl_renderer);
    render_used = true;
    if (weather_renderer != target) {
        release_weather(target);
        weather_renderer = target;
    }
    const auto view = effect_view(renderer, vp);
    const auto s = current_snapshot();
    const bool effects = !test_pattern && s && s->z == view.world_z &&
                         view.w > 0 && view.h > 0;
    static const auto start = std::chrono::steady_clock::now();
    const double seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - start).count();
    draw_lighting(renderer, vp, target);
    if (effects)
        draw_water(target, s, view, seconds);
    else
        release_weather(target);
    draw_shadows(renderer, vp, target);
    if (effects) {
        clouds_sdl::draw(target, s->atmosphere, {view.world_x, view.world_y, view.w, view.h},
                         view.screen_x, view.screen_y, view.tile_px, seconds);
    }
    if (glow_on && !glow_failed)
        draw_glow(renderer, vp, target);
    else if (active_backend != GlowBackend::Auto) {
        glow::release();
        glow_sdl::release(target);
        active_backend = GlowBackend::Auto;
#ifdef _WIN32
        d3d9_failed_renderer = nullptr;
#endif
    }
    draw_chandeliers(renderer, vp, target);
    if (effects && s->particles.active())
        precip_sdl::draw(target, s->particles, view, seconds);
    else
        precip_sdl::release(target);
}

struct viewport_hook : df::renderer_2d {
    typedef df::renderer_2d interpose_base;

    DEFINE_VMETHOD_INTERPOSE(void, update_full_viewport, (df::graphic_viewportst *vp)) {
        INTERPOSE_NEXT(update_full_viewport)(vp);
        if (vp == gps->main_viewport && sdl_renderer && map_loaded) {
            draw_overlay(this, vp);
            scrub_stack();
        }
    }
};
IMPLEMENT_VMETHOD_INTERPOSE(viewport_hook, update_full_viewport);

// ---- Control ----------------------------------------------------------------

bool set_hook(color_ostream &out, bool enable) {
    if (enable == is_enabled)
        return true;
    if (!INTERPOSE_HOOK(viewport_hook, update_full_viewport).apply(enable)) {
        out.printerr("dflight: could not {} the render hook\n", enable ? "install" : "remove");
        return false;
    }
    is_enabled = enable;
    if (enable) {
        glow_failed = false;
    } else {
        icons::disable();
        release_render(false);
    }
    unload(); // the next update rebuilds from the current map
    request_redraw();
    return true;
}

command_result print_fixtures(color_ostream &out) {
    if (!Maps::IsValid()) {
        out.printerr("dflight: no map is loaded\n");
        return CR_FAILURE;
    }
    int lit[fixtures::KINDS] = {}, unbuilt[fixtures::KINDS] = {}, hidden[fixtures::KINDS] = {};
    int unsupported[fixtures::KINDS] = {}, burned[fixtures::KINDS] = {};
    int test[fixtures::KINDS] = {};
    for (df::building_workshopst *b : world->buildings.other.WORKSHOP_CUSTOM) {
        if (!b)
            continue;
        const fixtures::Kind kind = fixture_kind(b);
        if (kind == fixtures::KINDS)
            continue;
        switch (gameplay::fixture_status(*b, kind)) {
        case gameplay::FixtureStatus::Unfinished: ++unbuilt[kind]; break;
        case gameplay::FixtureStatus::Hidden: ++hidden[kind]; break;
        case gameplay::FixtureStatus::Unsupported: ++unsupported[kind]; break;
        case gameplay::FixtureStatus::BurnedOut: ++burned[kind]; break;
        case gameplay::FixtureStatus::Lit: ++lit[kind]; break;
        }
    }
    for (const TestLight &t : test_lights)
        ++test[t.kind];
    for (int k = 0; k < fixtures::KINDS; ++k)
        out.print("{}: {} lit, {} unfinished, {} undiscovered, {} unsupported, {} burned out, {} test lights\n",
                  fixtures::INFO[k].code, lit[k], unbuilt[k], hidden[k], unsupported[k], burned[k], test[k]);
    return CR_OK;
}

command_result test_light(color_ostream &out, const std::vector<std::string> &params) {
    if (params.size() == 2 && params[1] == "clear") {
        test_lights.clear();
    } else {
        if (params.size() != 5)
            return CR_WRONG_USAGE;
        const fixtures::Kind kind = fixtures::from_command(params[1]);
        int v[3];
        for (int i = 0; i < 3; ++i) {
            const std::string &text = params[2 + i];
            size_t used = 0;
            try { v[i] = std::stoi(text, &used); } catch (...) {}
            if (used == 0 || used != text.size())
                return CR_WRONG_USAGE;
        }
        if (kind == fixtures::KINDS)
            return CR_WRONG_USAGE;
        if (!Maps::IsValid() || !Maps::isValidTilePos(v[0], v[1], v[2])) {
            out.printerr("dflight: no such tile\n");
            return CR_FAILURE;
        }
        const df::coord pos(v[0], v[1], v[2]);
        // One per tile: a new one replaces the old.
        test_lights.erase(std::remove_if(test_lights.begin(), test_lights.end(),
                                         [&](const TestLight &t) { return t.pos == pos; }),
                          test_lights.end());
        test_lights.push_back({kind, pos});
    }
    dirty = true;
    request_redraw();
    out.print("dflight: {} test lights{}\n", test_lights.size(),
              is_enabled ? "" : " (shows after: enable dflight)");
    return CR_OK;
}

void apply_settings(const settings::Values &values) {
    config = values;
    ambient_percent = config.ambient;
    bounce_percent = config.bounce;
    glow_backend = config.backend;
    glow_on = config.glow;
    gameplay::set_options({config.visitors, config.burnout});
}

bool store_settings(color_ostream &out, const settings::Values &values) {
    if (!settings::save(config_path, values)) {
        out.printerr("dflight: could not write dfhack-config/dflight.conf\n");
        return false;
    }
    apply_settings(values);
    return true;
}

using settings::parse_number;

bool parse_switch(const std::string &text, bool &enabled) {
    if (text != "on" && text != "off")
        return false;
    enabled = text == "on";
    return true;
}

command_result change_setting(color_ostream &out, const std::string &name, const std::string &arg) {
    auto next = config;
    if (name == "glow") {
        next.glow = true;
        if (arg.empty()) next.glow = !config.glow || glow_failed;
        else if (arg == "off") next.glow = false;
        else if (arg == "sdl") next.backend = GlowBackend::Sdl;
        else if (arg == "d3d9") next.backend = GlowBackend::D3D9;
        else if (arg == "auto") next.backend = GlowBackend::Auto;
        else if (arg != "on") return CR_WRONG_USAGE;
        bool ready = next.backend != GlowBackend::D3D9 && sdl_glow_ready;
#ifdef _WIN32
        ready |= next.backend != GlowBackend::Sdl && d3d9_ready;
#endif
        if (next.glow && !ready) {
            out.printerr("dflight: {} glow backend unavailable\n", settings::backend_name(next.backend));
            return CR_FAILURE;
        }
    } else if (name == "ambient" || name == "night" || name == "bounce") {
        int &percent = name == "ambient" ? next.ambient : name == "night" ? next.night : next.bounce;
        if (!parse_number(arg, percent) || percent < 0 || percent > 100)
            return CR_WRONG_USAGE;
    } else if (name == "daynight") {
        if (!parse_switch(arg, next.daynight))
            return CR_WRONG_USAGE;
    } else if (name == "rain" || name == "clouds" || name == "fog" ||
               name == "fireflies" || name == "water") {
        bool &enabled = name == "rain" ? next.rain : name == "clouds" ? next.clouds :
                        name == "fog" ? next.fog : name == "fireflies" ? next.fireflies : next.water;
        if (!parse_switch(arg, enabled))
            return CR_WRONG_USAGE;
    } else if (name == "daylength") {
        if (!parse_number(arg, next.daylength) || !settings::valid_daylength(next.daylength))
            return CR_WRONG_USAGE;
    } else if (name == "fungi") {
        if (!parse_switch(arg, next.fungi))
            return CR_WRONG_USAGE;
    } else if (name == "visitors") {
        if (!parse_switch(arg, next.visitors))
            return CR_WRONG_USAGE;
    } else if (name == "burnout") {
        if (arg == "on") {
            if (next.burnout == 0)
                next.burnout = gameplay::DEFAULT_BURN_DAYS;
        } else if (arg == "off") {
            next.burnout = 0;
        } else if (!parse_number(arg, next.burnout) || next.burnout < 0) {
            return CR_WRONG_USAGE;
        }
    } else {
        return CR_WRONG_USAGE;
    }
    if (!store_settings(out, next))
        return CR_FAILURE;
    if (name == "glow") {
        glow_failed = false;
        out.print("dflight: glow {} ({})\n", next.glow ? "on" : "off",
                  settings::backend_name(next.backend));
    }
    dirty = true;
    request_redraw();
    return CR_OK;
}

command_result dflight(color_ostream &out, std::vector<std::string> &params) {
    if (params.size() == 1 && params[0] == "fixtures")
        return print_fixtures(out);
    if (!params.empty() && params[0] == "testlight")
        return test_light(out, params);
    if (params.size() == 1 && params[0] == "test") {
        test_pattern = !test_pattern;
        request_redraw();
        out.print("dflight: test pattern {}\n", test_pattern ? "on" : "off");
        return CR_OK;
    }
    if (params.size() == 2 && params[0] == "time") {
        double phase;
        if (params[1] == "auto")
            time_override.reset();
        else if (parse_number(params[1], phase) && phase >= 0 && phase <= 1)
            time_override = phase;
        else
            return CR_WRONG_USAGE;
        dirty = true;
        request_redraw();
        return CR_OK;
    }
    if (params.size() == 2 && params[0] == "weather") {
        using Kind = sky::WeatherKind;
        const auto &arg = params[1];
        if (arg == "auto") weather_override.reset();
        else if (arg == "clear") weather_override = sky::Weather{Kind::Clear};
        else if (arg == "cloudy") weather_override = sky::Weather{Kind::Cloudy, 0.5f};
        else if (arg == "rain") weather_override = sky::Weather{Kind::Rain};
        else if (arg == "snow") weather_override = sky::Weather{Kind::Snow};
        else if (arg == "fog") weather_override = sky::Weather{Kind::Fog};
        else return CR_WRONG_USAGE;
        dirty = true;
        request_redraw();
        return CR_OK;
    }
    if (params.size() == 2)
        return change_setting(out, params[0], params[1]);
    if (params.size() == 1 && params[0] == "glow")
        return change_setting(out, "glow", "");
    if (!params.empty())
        return CR_WRONG_USAGE;
    const auto active = active_backend.load();
    out.print("dflight is {}, ambient {}%, test pattern {}, glow {} ({}, active {}), bounce {}%\n",
              is_enabled ? "on" : "off", config.ambient, test_pattern ? "on" : "off",
              !config.glow ? "off" : glow_failed ? "unavailable" : "on",
              settings::backend_name(config.backend),
              active == GlowBackend::Auto ? "none" : settings::backend_name(active), config.bounce);
    out.print("night {}%, cavern glow {}\n", config.night, config.fungi ? "on" : "off");
    out.print("day/night {}, cycle {} game days, visitors {}, burnout {} game days (0 off)\n",
              config.daynight ? "on" : "off", config.daylength, config.visitors ? "on" : "off",
              config.burnout);
    const auto effect_status = [](bool enabled, bool ready) {
        return !enabled ? "off" : ready ? "on" : "unavailable";
    };
    out.print("rain/snow {}, clouds {}, fog {}, fireflies {}, water {}\n",
              effect_status(config.rain, sdl_precip_ready),
              effect_status(config.clouds, sdl_clouds_ready),
              effect_status(config.fog, sdl_clouds_ready),
              effect_status(config.fireflies, sdl_precip_ready),
              effect_status(config.water, sdl_water_ready && !water_failed));
    if (is_enabled) {
        out.print("map update: last {:.1f} ms, worst {:.1f} ms since the last report\n",
                  last_build_ms, worst_build_ms);
        worst_build_ms = 0;
    }
    return CR_OK;
}

} // namespace

DFhackCExport command_result plugin_init(color_ostream &out, std::vector<PluginCommand> &commands) {
    commands.push_back(PluginCommand(
        "dflight",
        "Map lighting. Usage: enable dflight; disable dflight; dflight ambient <0-100>; "
        "dflight night <0-100>; dflight fungi <on|off>; dflight test; dflight glow [auto|d3d9|sdl|on|off]; dflight bounce <0-100>; "
        "dflight daynight <on|off>; dflight daylength <game days>; dflight time <0-1|auto>; "
        "dflight weather <clear|cloudy|rain|snow|fog|auto>; dflight visitors <on|off>; "
        "dflight <rain|clouds|fog|fireflies|water> <on|off>; "
        "dflight burnout <on|off|days>; dflight fixtures; "
        "dflight testlight <stand|wall_n|wall_s|wall_e|wall_w|chandelier> <x> <y> <z>; "
        "dflight testlight clear",
        dflight));
    const auto path =
        (Core::getInstance().getHackPath() / "data" / "dflight" / "chandelier.png").u8string();
    chandelier_path.assign(path.begin(), path.end());
    icons::init();
    if (!load_sdl(out))
        return CR_FAILURE;
    init_glow();
    config_path = Core::getInstance().getConfigPath() / "dflight.conf";
    settings::Values initial;
    if (!settings::load(config_path, initial))
        out.printerr("dflight: could not read dfhack-config/dflight.conf\n");
    apply_settings(initial);
    if (config.enabled)
        set_hook(out, true);
    return CR_OK;
}

DFhackCExport command_result plugin_enable(color_ostream &out, bool enable) {
    const bool was_enabled = is_enabled;
    if (!set_hook(out, enable))
        return CR_FAILURE;
    auto next = config;
    next.enabled = enable;
    if (store_settings(out, next))
        return CR_OK;
    set_hook(out, was_enabled);
    return CR_FAILURE;
}

DFhackCExport command_result plugin_onupdate(color_ostream &out) {
    {
        std::lock_guard<std::mutex> lock(glow_error_mutex);
        if (!glow_error.empty()) {
            out.printerr("dflight: glow unavailable for this renderer: {}\n", glow_error);
            dirty = true;
            request_redraw();
            glow_error.clear();
        }
        if (!sprite_error.empty()) {
            out.printerr("dflight: chandeliers are not drawn, could not load {}\n", sprite_error);
            sprite_error.clear();
        }
        if (!water_error.empty()) {
            out.printerr("dflight: water unavailable for this renderer: {}\n", water_error);
            water_error.clear();
        }
    }
    if (is_enabled) {
        update_lighting();
        icons::update(out);
    }
    // Redraw real-time effects even when the game clock is stopped.
    if (is_enabled && !test_pattern) {
        const auto now = std::chrono::steady_clock::now();
        const auto s = current_snapshot();
        if (s && s->z == *window_z) {
            // Spores and breathing plants move slowly, so they need fewer frames.
            const bool particles = s->particles.weather_active();
            const bool animating = !s->particles.motes.empty() || particles || (s->atmosphere && s->atmosphere->active()) ||
                                   (s->water.has_water && !water_failed) ||
                                   (glow_on && !glow_failed && !s->glow.lights.empty());
            const auto interval = particles ? PARTICLE_INTERVAL : ANIMATION_INTERVAL;
            if (animating && now - last_animation >= interval) {
                last_animation = now;
                request_redraw();
            }
        }
    }
    return CR_OK;
}

DFhackCExport command_result plugin_onstatechange(color_ostream &, state_change_event event) {
    if (event == SC_MAP_UNLOADED) {
        test_lights.clear();
        gameplay::reset_site();
        if (Core::getInstance().isWorldLoaded())
            icons::disable();
        else
            icons::on_unload();
        unload();
        release_render(false);
    }
    if (event == SC_WORLD_UNLOADED)
        icons::on_unload();
    if (event == SC_MAP_LOADED)
        glow_failed = false;
    return CR_OK;
}

DFhackCExport command_result plugin_shutdown(color_ostream &out) {
    if (!set_hook(out, false))
        return CR_FAILURE;
    icons::disable();
    gameplay::reset_site();
    glow_on = false;
    if (!release_render(true))
        return glow::pin_module() ? CR_OK : CR_FAILURE;
    sdl = nullptr;
    return CR_OK;
}
