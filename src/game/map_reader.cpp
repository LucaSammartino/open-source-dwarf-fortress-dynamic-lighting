// Read the map on the DFHack core thread. No rendering or worker state.
#include "Core.h"
#include "TileTypes.h"
#include "modules/Maps.h"
#include "modules/Materials.h"
#include "df/building_bars_floorst.h"
#include "df/building_bars_verticalst.h"
#include "df/building_grate_floorst.h"
#include "df/building_grate_wallst.h"
#include "df/building_windowst.h"
#include "df/buildingitemst.h"
#include "df/builtin_mats.h"
#include "df/descriptor_color.h"
#include "df/item.h"
#include "df/material.h"
#include "modules/World.h"

#include "df/building_bridgest.h"
#include "df/building_def.h"
#include "df/building_doorst.h"
#include "df/building_floodgatest.h"
#include "df/building_hatchst.h"
#include "df/building_workshopst.h"
#include "df/flow_info.h"
#include "df/global_objects.h"
#include "df/block_square_event_grassst.h"
#include "df/block_square_event_mineralst.h"
#include "df/builtin_mats.h"
#include "df/construction.h"
#include "df/feature_init.h"
#include "df/map_block.h"
#include "df/map_block_column.h"
#include "df/plant.h"
#include "df/plant_growth.h"
#include "df/plant_raw.h"
#include "df/plant_tree_info.h"
#include "df/plant_tree_tile.h"
#include "df/region_map_entry.h"
#include "df/weather_type.h"
#include "df/world.h"
#include "df/world_data.h"

#include "map_reader.h"
#include "flame_logic.h"
#include "gameplay.h"
#include "steady_sky.h"

#include <array>
#include <climits>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>

namespace map_reader {

using namespace DFHack;
using df::global::world;

namespace {

constexpr int MAGMA_LOOK_DOWN = 3;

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

using sky::RegionSky;

RegionSky steady_sky(const df::region_map_entry *region, std::int64_t tick, std::uint64_t epoch) {
    static sky::WeatherHistory history;
    if (!region)
        return {};
    const auto raw = region->clouds.bits;
    return history.update({static_cast<int>(raw.cumulus), static_cast<int>(raw.stratus),
                           static_cast<int>(raw.front), raw.fog != df::fog_type::fog_none,
                           raw.cirrus != 0}, tick, epoch);
}

sky::Weather read_weather(const df::region_map_entry *region, const df::coord2d &pos,
                          const RegionSky &clouds) {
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
    if (clouds.fog)
        return {sky::WeatherKind::Fog};
    constexpr float cumulus[] = {0, 0.35f, 0.65f, 1};
    constexpr float stratus[] = {0, 0.55f, 1, 1};
    const float coverage = std::max({cumulus[clouds.cumulus],
                                     stratus[clouds.stratus],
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
// above is the block one level up, or null.
bool open_sky(df::tile_designation des, df::tiletype tt, int x, int y, const df::map_block *above) {
    if (des.bits.outside)
        return true;
    if (des.bits.subterranean)
        return false;
    if (tileMaterial(tt) == df::tiletype_material::TREE)
        return true;
    return above && tileMaterial(above->tiletype[x & 15][y & 15]) == df::tiletype_material::TREE;
}

// Resolve only the material actually exposed at this discovered square.
struct BlockGlows {
    std::optional<bool> local, global;
    std::vector<df::block_square_event_mineralst *> veins;
    bool scanned = false;

    bool metal(const df::map_block &block, df::tiletype tt, df::tiletype_material material,
               df::tile_designation des, int x, int y, int z) {
        if (material == df::tiletype_material::CONSTRUCTION) {
            const auto *c = df::construction::find(df::coord(x, y, z));
            return c && gameplay::glowing_material(c->mat_type, c->mat_index);
        }
        const auto shape = tileShapeBasic(tileShape(tt));
        if (shape != df::tiletype_shape_basic::Floor && shape != df::tiletype_shape_basic::Wall)
            return false;
        if (material == df::tiletype_material::FEATURE) {
            if (!des.bits.feature_local && !des.bits.feature_global)
                return false;
            auto &cached = des.bits.feature_local ? local : global;
            if (!cached) {
                auto *feature = des.bits.feature_local ?
                    Maps::getLocalInitFeature(block.region_pos, block.local_feature) :
                    Maps::getGlobalInitFeature(block.global_feature);
                int16_t type = -1;
                int32_t index = -1;
                if (feature)
                    feature->getMaterial(&type, &index);
                cached = gameplay::glowing_material(type, index);
            }
            return *cached;
        }
        if (!scanned) {
            for (auto *event : block.block_events)
                if (auto *vein = virtual_cast<df::block_square_event_mineralst>(event))
                    veins.push_back(vein);
            scanned = true;
        }
        // DFHack's MapCache uses the last matching assignment.
        for (auto it = veins.rbegin(); it != veins.rend(); ++it)
            if ((*it)->getassignment(x & 15, y & 15))
                return gameplay::glowing_material(df::builtin_mats::INORGANIC, (*it)->inorganic_mat);
        return false;
    }
};

// A block and those under it, looked up once each, even across a full ocean.
class BlockStack {
    const df::coord origin;
    std::array<std::optional<const df::map_block *>,
               std::max(MAGMA_LOOK_DOWN + 1, water::MAX_DEPTH_BELOW + 2)> blocks;

public:
    explicit BlockStack(const df::map_block *top) : origin(top->map_pos) { blocks[0] = top; }

    const df::map_block *at(int depth) {
        auto &block = blocks[depth];
        if (!block)
            block = Maps::getTileBlock(origin.x, origin.y, origin.z - depth);
        return *block;
    }
};

light::Cell read_cell(BlockStack &blocks, const df::map_block *above, int x, int y, int z,
                      const std::set<df::coord> &covers, FlowFactors *below_factors,
                      compose::Job *glowing, BlockGlows &materials) {
    light::Cell cell;
    const df::map_block *block = blocks.at(0);
    const df::tile_designation des = block->designation[x & 15][y & 15];
    cell.hidden = des.bits.hidden;
    if (cell.hidden)
        return cell;

    const df::tiletype tt = block->tiletype[x & 15][y & 15];
    const auto shape = shape_of(tt);
    cell.opaque = vertical::opaque(shape);
    if (shape == vertical::Shape::Open)
        cell.floor = light::Floor::Open;
    cell.sky = open_sky(des, tt, x, y, above);
    cell.transmission = gameplay::water_transmission(des);
    const auto material = tileMaterial(tt);
    if (glowing && (material == df::tiletype_material::FEATURE ||
                    material == df::tiletype_material::MINERAL ||
                    material == df::tiletype_material::CONSTRUCTION ||
                    tt == df::tiletype::GlowingBarrier || tt == df::tiletype::GlowingFloor)) {
        const int dx = x - glowing->x0, dy = y - glowing->y0;
        if (dx >= 0 && dx < glowing->w && dy >= 0 && dy < glowing->h) {
            if (tt == df::tiletype::GlowingBarrier || tt == df::tiletype::GlowingFloor)
                glowing->faint.push_back({dx, dy, glows::BARRIER});
            else if (materials.metal(*block, tt, material, des, x, y, z))
                glowing->faint.push_back({dx, dy, glows::METAL});
        }
    }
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
            const df::map_block *below = blocks.at(depth);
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

// Calls visit for each block that overlaps the area, with the part [x0, x1) x
// [y0, y1) of it that lies inside. The block is null where the map has none.
template <typename Visit>
void for_blocks(const Area &a, const Visit &visit) {
    for (int by = a.y0 & ~15; by < a.y0 + a.h; by += 16)
        for (int bx = a.x0 & ~15; bx < a.x0 + a.w; bx += 16)
            visit(Maps::getTileBlock(bx, by, a.z), std::max(bx, a.x0), std::max(by, a.y0),
                  std::min(bx + 16, a.x0 + a.w), std::min(by + 16, a.y0 + a.h));
}

// One pass for fires and light-absorbing flows.
void add_flows(std::vector<light::Cell> &cells, const Area &s, compose::Job *viewed) {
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
                if (viewed && (flow->type == df::flow_type::Mist || flow->type == df::flow_type::Steam)) {
                    // Padded light grid -> unpadded, viewed-level weather mask.
                    const int mx = x - viewed->pad, my = y - viewed->pad;
                    if (mx >= 0 && my >= 0 && mx < viewed->w && my < viewed->h) {
                        if (viewed->mist.empty())
                            viewed->mist.resize(viewed->inner_size());
                        auto &v = viewed->mist[my * viewed->w + mx];
                        const int density = std::clamp<int>(flow->density, 0, 100);
                        v = std::max(v, static_cast<std::uint8_t>(density * 255 / 100));
                    }
                }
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
    static constexpr int SPAN = sun_shadow::MAX_DEPTH + sun_shadow::MAX_LEVELS + 1;
    std::vector<std::array<Entry, SPAN>> columns;

public:
    ShadowBlocks(const sun_shadow::Rect &r, int z)
        : x0(r.x / 16), y0(r.y / 16), width((r.x + r.w - 1) / 16 - x0 + 1), z0(z),
          columns(static_cast<size_t>(width) * ((r.y + r.h - 1) / 16 - y0 + 1)) {}

    // dz from -MAX_DEPTH to MAX_LEVELS.
    const df::map_block *get(int x, int y, int dz) {
        const int bx = x / 16, by = y / 16;
        auto &entry = columns[(by - y0) * width + bx - x0][dz + sun_shadow::MAX_DEPTH];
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

// Each tree above ground becomes one soft crown, sized from the plant's own
// branch and leaf layout. One rooted below z counts if its crown rises above it.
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
                if (sun_shadow::intersect(here, bounds).w <= 0 ||
                    base + tree->body_height <= 0 || base >= sun_shadow::MAX_LEVELS)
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
                if (base < 0 && base + top <= 0)
                    continue;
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

bool visible_water(df::tile_designation des) {
    return !des.bits.hidden && des.bits.flow_size > 0 && des.bits.liquid_type == df::tile_liquid::Water;
}

// The walls and trees that shade the ground at z, within reach of "lit", the
// tiles of the view whose ground is at that level.
void read_shadow_casters(sun_shadow::Geometry &scene, const sun_shadow::Rect &lit,
                         std::vector<std::uint8_t> &receivers, ShadowBlocks &blocks,
                         int z, int depth) {
    using sun_shadow::Rect;
    const Rect map{0, 0, world->map.x_count, world->map.y_count};
    constexpr int pad = sun_shadow::HALO;
    const Rect bounds = sun_shadow::intersect(map,
        {lit.x - pad, lit.y - pad, lit.w + 2 * pad, lit.h + 2 * pad});
    const auto receiver_at = [&](int x, int y) -> std::uint8_t & {
        return receivers[(y - lit.y) * lit.w + x - lit.x];
    };
    std::vector<std::uint8_t> walls(static_cast<size_t>(bounds.w) * bounds.h);
    visit_blockers(z, [&](int x, int y) {
        if (x >= bounds.x && y >= bounds.y && x < bounds.x + bounds.w && y < bounds.y + bounds.h &&
            Maps::isTileVisible(x, y, z)) {
            walls[(y - bounds.y) * bounds.w + x - bounds.x] = 1;
            if (x >= lit.x && y >= lit.y && x < lit.x + lit.w && y < lit.y + lit.h)
                receiver_at(x, y) = 0;
        }
    });
    sun_shadow::rectangles(lit, receivers, [&](const Rect &r, std::uint8_t kind) {
        if (kind == 2)
            scene.water.push_back(r);
        scene.receivers.push_back(r);
    });
    if (scene.receivers.empty())
        return;

    for (int by = bounds.y & ~15; by < bounds.y + bounds.h; by += 16) {
        for (int bx = bounds.x & ~15; bx < bounds.x + bounds.w; bx += 16) {
            const Rect scan = sun_shadow::intersect(bounds, {bx, by, 16, 16});
            const auto *block = blocks.get(scan.x, scan.y, -depth);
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
                        const auto *upper = blocks.get(x, y, height - depth);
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
    read_shadow_trees(scene, bounds, z);
}

sun_shadow::Geometry read_shadow_geometry(const sun_shadow::Rect &area, int z) {
    using sun_shadow::Rect;
    const Rect map{0, 0, world->map.x_count, world->map.y_count};
    // An extra tile of texture keeps filtering world-aligned at clipping edges.
    sun_shadow::Geometry scene{{area.x - 1, area.y - 1, area.w + 2, area.h + 2}, {}, {}};
    const Rect visible = sun_shadow::intersect(map, area);
    if (visible.w <= 0 || visible.h <= 0)
        return scene;

    constexpr int pad = sun_shadow::HALO;
    const Rect reach = sun_shadow::intersect(map, {scene.view.x - pad, scene.view.y - pad,
        scene.view.w + 2 * pad, scene.view.h + 2 * pad});
    ShadowBlocks blocks(reach, z);

    // The ground seen at each tile: on the viewed level, or below open space.
    struct Level {
        std::vector<std::uint8_t> receivers;
        std::vector<sun_shadow::Rect> slopes;
        int x0 = INT_MAX, y0 = INT_MAX, x1 = INT_MIN, y1 = INT_MIN;
    };
    std::array<Level, sun_shadow::MAX_DEPTH + 1> levels;
    for (int by = visible.y & ~15; by < visible.y + visible.h; by += 16) {
        for (int bx = visible.x & ~15; bx < visible.x + visible.w; bx += 16) {
            const Rect part = sun_shadow::intersect(visible, {bx, by, 16, 16});
            for (int x = part.x; x < part.x + part.w; ++x) {
                for (int y = part.y; y < part.y + part.h; ++y) {
                    for (int depth = 0; depth <= sun_shadow::MAX_DEPTH && depth <= z; ++depth) {
                        const auto *block = blocks.get(x, y, -depth);
                        if (!block)
                            break;
                        const auto des = block->designation[x & 15][y & 15];
                        const auto tt = block->tiletype[x & 15][y & 15];
                        if (des.bits.hidden)
                            break;
                        const auto shape = tileShape(tt);
                        // Receive on the surface even where there is no riverbed at this z.
                        const bool wet = visible_water(des);
                        if (!wet && tileShapeBasic(shape) == df::tiletype_shape_basic::Open)
                            continue;
                        // Trunks take shadows too, or they show as bright squares inside them.
                        const bool tree = tileMaterial(tt) == df::tiletype_material::TREE;
                        if (!des.bits.subterranean &&
                            open_sky(des, tt, x, y, blocks.get(x, y, 1 - depth)) &&
                            (tree || tileShapeBasic(shape) != df::tiletype_shape_basic::Wall ||
                             shape == df::tiletype_shape::FORTIFICATION)) {
                            auto &level = levels[depth];
                            if (level.receivers.empty())
                                level.receivers.assign(static_cast<size_t>(visible.w) * visible.h, 0);
                            level.receivers[(y - visible.y) * visible.w + x - visible.x] = wet ? 2 : 1;
                            if (!wet && shape == df::tiletype_shape::RAMP)
                                level.slopes.push_back({x, y, 1, 1});
                            level.x0 = std::min(level.x0, x);
                            level.y0 = std::min(level.y0, y);
                            level.x1 = std::max(level.x1, x + 1);
                            level.y1 = std::max(level.y1, y + 1);
                        }
                        break;
                    }
                }
            }
        }
    }

    for (int depth = 0; depth <= sun_shadow::MAX_DEPTH; ++depth) {
        auto &level = levels[depth];
        if (level.receivers.empty())
            continue;
        const Rect lit{level.x0, level.y0, level.x1 - level.x0, level.y1 - level.y0};
        std::vector<std::uint8_t> receivers(static_cast<size_t>(lit.w) * lit.h);
        for (int y = 0; y < lit.h; ++y)
            std::copy_n(level.receivers.begin() + (lit.y - visible.y + y) * visible.w + lit.x - visible.x,
                        lit.w, receivers.begin() + y * lit.w);
        sun_shadow::Geometry part{scene.view, {}, {}};
        read_shadow_casters(part, lit, receivers, blocks, z - depth, depth);
        if (depth == 0) {
            scene.casters = std::move(part.casters);
            scene.receivers = std::move(part.receivers);
            scene.trees = std::move(part.trees);
            scene.slopes = std::move(level.slopes);
            scene.water = std::move(part.water);
        } else if (!part.receivers.empty()) {
            scene.lower.push_back({std::move(part.casters), std::move(part.receivers),
                                   std::move(part.trees), std::move(level.slopes), std::move(part.water)});
        }
    }
    return scene;
}

// Magma or fire on the same tile takes precedence. Also lists the chandeliers to
// draw.
void add_fixtures(std::vector<light::Cell> &cells, const Area &s,
                  const std::vector<TestLight> &test_lights,
                  std::vector<compose::Chandelier> *chandeliers) {
    const auto add = [&](int x, int y, fixtures::Kind kind, int id) {
        light::Cell *c = cell_at(cells, s, x, y);
        if (!c || c->hidden)
            return;
        if (chandeliers && (kind == fixtures::CHANDELIER || kind == fixtures::IRON_CHANDELIER))
            chandeliers->push_back({x, y, kind == fixtures::IRON_CHANDELIER,
                gameplay::controls(id, kind).on ? static_cast<int>(gameplay::controls(id, kind).colour) : flames::OFF});
        if (c->emitter.radius == 0)
            c->emitter = gameplay::fixture_emitter(id, kind);
    };
    for (df::building_workshopst *b : world->buildings.other.WORKSHOP_CUSTOM) {
        if (!b || b->z != s.z || !cell_at(cells, s, b->centerx, b->centery))
            continue;
        const fixtures::Kind kind = fixture_kind(b);
        if (kind != fixtures::KINDS &&
            gameplay::fixture_status(*b, kind) == gameplay::FixtureStatus::Lit)
            add(b->centerx, b->centery, kind, b->id);
    }
    for (const TestLight &t : test_lights)
        if (t.pos.z == s.z)
            add(t.pos.x, t.pos.y, t.kind, -1);
}

// After everything else on the level, so a mod never replaces one of our lights.
void add_mod_lights(std::vector<light::Cell> &cells, const Area &s,
                    const mod_lights::Registry &lights) {
    std::map<light::Cell *, light::Emitter> placed;
    lights.each([&](const mod_lights::Light &l) {
        light::Cell *c = l.z == s.z ? cell_at(cells, s, l.x, l.y) : nullptr;
        if (!c || c->hidden || c->emitter.radius != 0)
            return;
        auto &best = placed[c];
        if (mod_lights::outshines(l.emitter, best))
            best = l.emitter;
    });
    for (const auto &[cell, emitter] : placed)
        cell->emitter = emitter;
}

// Index just the relevant building lists once per snapshot, including grates
// between the camera and a visible pool of magma. No pointers leave the core.
using Panes = std::map<int, std::vector<std::pair<int, light::Pane>>>;

Panes read_panes(const Area &a, int span) {
    Panes panes;
    using light::Frame;
    struct Material {
        light::Rgb rgb;
        bool glass = false, pale = false, valid = false;
    };
    std::map<std::pair<int16_t, int32_t>, Material> materials;
    const auto lookup = [&](int16_t type, int32_t index) {
        auto [it, fresh] = materials.try_emplace({type, index});
        if (fresh) {
            MaterialInfo info(type, index);
            if (info.material) {
                const auto &m = *info.material;
                const auto &colors = world->raws.descriptors.colors;
                const int id = m.state_color[df::matter_state::Solid];
                light::Rgb rgb{m.mat_rgb[0], m.mat_rgb[1], m.mat_rgb[2]};
                if (id >= 0 && static_cast<size_t>(id) < colors.size() && colors[id])
                    rgb = {colors[id]->red, colors[id]->green, colors[id]->blue};
                const bool pale = type == df::builtin_mats::GLASS_CLEAR ||
                                  type == df::builtin_mats::GLASS_CRYSTAL;
                const bool glass = pale || type == df::builtin_mats::GLASS_GREEN ||
                                   m.flags.is_set(df::material_flags::IS_GLASS);
                it->second = {rgb, glass, pale, true};
            }
        }
        return it->second;
    };
    const auto add = [&](df::building_actual *b, Frame frame) {
        const int x = b->x1 - a.x0, y = b->y1 - a.y0;
        if (std::abs(b->z - a.z) > span || x < 0 || y < 0 || x >= a.w || y >= a.h)
            return;
        const auto *des = Maps::getTileDesignation(df::coord(b->x1, b->y1, b->z));
        if (!des || des->bits.hidden || !is_built(b))
            return;
        light::Pane p{frame};
        if (frame != Frame::Bars) {
            // A gem window can contain several different cut gems.
            light::PaneMix mix;
            const auto include = [&](Material m) {
                if (m.valid)
                    mix.add(frame == Frame::Window || m.glass ?
                            light::pane(frame, m.rgb, m.pale) : light::Pane{frame});
            };
            for (auto *part : b->contained_items)
                if (part && part->item && part->use_mode == df::building_item_role_type::PERM)
                    include(lookup(part->item->getActualMaterial(), part->item->getActualMaterialIndex()));
            if (!mix.count)
                include(lookup(b->mat_type, b->mat_index));
            p = mix.finish(frame);
        }
        panes[b->z].emplace_back(y * a.w + x, p);
    };
    const auto &other = world->buildings.other;
    for (auto *b : other.WINDOW_ANY)
        if (b) add(b, Frame::Window);
    const auto gates = [&](const auto &list, Frame frame) {
        for (auto *b : list)
            if (b && b->gate_flags.bits.closed)
                add(b, frame);
    };
    gates(other.GRATE_WALL, Frame::Grate);
    gates(other.GRATE_FLOOR, Frame::Grate);
    gates(other.BARS_VERTICAL, Frame::Bars);
    gates(other.BARS_FLOOR, Frame::Bars);
    return panes;
}

// Only the viewed level collects overhead sprites and local mist.
std::vector<light::Cell> read_level(const Area &a, const Inputs &inputs,
                                    const std::set<df::coord> &covers,
                                    compose::Job *viewed,
                                    const gameplay::Sources &sources, const sky::State &sun,
                                    const Panes &panes) {
    std::vector<light::Cell> cells(static_cast<size_t>(a.w) * a.h);
    FlowFactors below_factors;
    const auto outside = sky::outdoor_color(sun);
    const auto spill = sky::spill_daylight(outside);
    for_blocks(a, [&](const df::map_block *block, int x0, int y0, int x1, int y1) {
        if (!block) {
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x)
                    cells[(y - a.y0) * a.w + x - a.x0].hidden = true;
            return;
        }
        BlockStack blocks(block);
        BlockGlows materials;
        const df::map_block *above = Maps::getTileBlock(x0, y0, a.z + 1);
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                auto &cell = cells[(y - a.y0) * a.w + x - a.x0];
                cell = read_cell(blocks, above, x, y, a.z, covers,
                                 viewed ? &below_factors : nullptr,
                                 inputs.config.glows ? viewed : nullptr, materials);
                if (inputs.config.daynight && cell.sky) {
                    cell.sky_color = outside;
                    if (!cell.opaque)
                        cell.sky_spill = spill;
                }
            }
    });
    for (const auto &[z, level] : panes) {
        const int depth = a.z - z;
        if (depth < 0 || depth > (viewed ? MAGMA_LOOK_DOWN : 0))
            continue;
        for (const auto &[i, pane] : level) {
            auto &c = cells[i];
            if (c.hidden)
                continue;
            if (!depth)
                c.pane = pane;
            else if ((pane.r || pane.g || pane.b) && c.emitter.radius &&
                     c.emitter.radius <= light::MAGMA_RADIUS - depth) {
                c.emitter.color = pane.filter(c.emitter.color);
                c.emitter.source = light::Source::FilteredMagma;
            }
        }
    }
    add_flows(cells, a, inputs.clouds_ready && inputs.config.fog ? viewed : nullptr);
    visit_blockers(a.z, [&](int x, int y) {
        if (auto *cell = cell_at(cells, a, x, y))
            cell->opaque = true;
    });
    sources.add_emitters(a.z, cells);
    add_fixtures(cells, a, inputs.test_lights, viewed ? &viewed->chandeliers : nullptr);
    add_mod_lights(cells, a, inputs.mod_lights);
    return cells;
}

// Where a level has no floor, for vertical::apply.
std::vector<char> read_holes(const Area &a, const std::set<df::coord> &covers) {
    std::vector<char> holes(static_cast<size_t>(a.w) * a.h, 0);
    for_blocks(a, [&](const df::map_block *block, int x0, int y0, int x1, int y1) {
        if (!block)
            return;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
                if (!block->designation[x & 15][y & 15].bits.hidden &&
                    vertical::open_floor(shape_of(block->tiletype[x & 15][y & 15])) &&
                    !covers.count(df::coord(x, y, a.z)))
                    holes[(y - a.y0) * a.w + x - a.x0] = 1;
    });
    return holes;
}

// Air temperature in DF units (10000 = 0 C) at the first outdoor tile in view.
// region_map_entry::temperature is on another scale and must not be used here.
int outdoor_temperature(const compose::Job &job) {
    const int end = job.x0 + job.w;
    for (int y = std::max(0, job.y0); y < job.y0 + job.h; ++y)
        for (int x = std::max(0, job.x0); x < end;) {
            const int next = std::min(end, (x & ~15) + 16); // row by row, a block at a time
            if (const auto *block = Maps::getTileBlock(x, y, job.z))
                for (int i = x; i < next; ++i)
                    if (block->designation[i & 15][y & 15].bits.outside)
                        return block->temperature_1[i & 15][y & 15];
            x = next;
        }
    return 10030;
}

precip::Conditions particle_conditions(const Inputs &inputs, const sky::State &sun,
                                        const sky::Weather &weather,
                                        const df::region_map_entry *region,
                                        const RegionSky &clouds, int temperature) {
    const auto &config = inputs.config;
    auto conditions = precip::make_conditions(
        inputs.tick, sun, weather, config.daynight,
        clouds.cumulus, clouds.stratus, clouds.front,
        region ? region->rainfall : 50,
        region ? precip::wind_from_bits(region->wind.bits.east_1, region->wind.bits.west_1,
                                       region->wind.bits.east_2, region->wind.bits.west_2) : 0.28f,
        temperature, inputs.weather_override.has_value());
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

bool occupied(df::tile_occupancy occ) {
    return occ.bits.unit || occ.bits.unit_grounded || occ.bits.item;
}

water::Cell read_water(BlockStack &blocks, df::tiletype tt, df::tile_designation des,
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

// What weather and water need from the map.
void scan_effects(compose::Job &job,
                  const std::set<df::coord> &covers, bool water_enabled) {
    const auto &conditions = job.conditions;
    const bool open_air = conditions.precip_intensity > 0 || conditions.firefly_intensity > 0 ||
                          job.atmosphere;
    if (!open_air && !water_enabled)
        return;
    auto &outdoor = job.outdoor;
    const int x0 = std::max(0, job.x0), y0 = std::max(0, job.y0);
    const int x1 = std::min<int>(world->map.x_count, job.x0 + job.w);
    const int y1 = std::min<int>(world->map.y_count, job.y0 + job.h);
    for (int by = y0 & ~15; by < y1; by += 16) {
        for (int bx = x0 & ~15; bx < x1; bx += 16) {
            const auto *block = Maps::getTileBlock(bx, by, job.z);
            if (!block)
                continue;
            BlockStack water_blocks(block);
            const auto *above = open_air ? Maps::getTileBlock(bx, by, job.z + 1) : nullptr;
            for (int y = std::max(by, y0); y < std::min(by + 16, y1); ++y) {
                for (int x = std::max(bx, x0); x < std::min(bx + 16, x1); ++x) {
                    const size_t i = static_cast<size_t>(y - job.y0) * job.w + (x - job.x0);
                    const auto &tile = job.inner_cell(x - job.x0, y - job.y0);
                    if (tile.hidden)
                        continue;
                    const auto des = block->designation[x & 15][y & 15];
                    const auto tt = block->tiletype[x & 15][y & 15];
                    if (tile.opaque) {
                        if (!des.bits.subterranean &&
                            tileMaterial(tt) == df::tiletype_material::TREE) {
                            job.trunks.push_back(i);
                            if (open_air) {
                                if (outdoor.empty())
                                    outdoor.resize(job.inner_size());
                                outdoor[i] = precip::TILE_OUTDOOR;
                            }
                        }
                        continue;
                    }
                    if (open_air && !des.bits.subterranean && open_sky(des, tt, x, y, above)) {
                        if (outdoor.empty())
                            outdoor.resize(job.inner_size());
                        std::uint8_t flags = precip::TILE_OUTDOOR;
                        if (conditions.precip_intensity > 0 &&
                            (tileShapeBasic(tileShape(tt)) != df::tiletype_shape_basic::Open ||
                             des.bits.flow_size > 0))
                            flags |= precip::TILE_GROUND;
                        if (conditions.firefly_intensity > 0 && firefly_habitat(tt, des)) {
                            flags |= precip::TILE_HABITAT;
                            job.any_habitat = true;
                        }
                        outdoor[i] = flags;
                    }
                    if (water_enabled) {
                        const auto cell = read_water(water_blocks, tt, des, x, y, job.z, covers);
                        if (cell.is_water()) {
                            if (job.water_cells.empty())
                                job.water_cells.resize(job.inner_size());
                            job.water_cells[i] = cell;
                        }
                    }
                }
            }
        }
    }
}

// The glow of discovered cavern plants: trees, saplings, shrubs and floor
// growth. Empty when there is none.
std::vector<fungi::Tile> read_fungi(const compose::Job &s) {
    std::vector<fungi::Tile> glowing;
    if (!world->map.column_index)
        return glowing;
    const auto mark = [&](int x, int y, const fungi::Tile &tile) {
        if (glowing.empty())
            glowing.resize(s.inner_size());
        glowing[(y - s.y0) * s.w + (x - s.x0)] = tile;
    };
    // The tile's type, if it is in the snapshot, discovered and alive.
    const auto living = [&](int x, int y) -> const df::tiletype * {
        const int dx = x - s.x0, dy = y - s.y0;
        if (dx < 0 || dy < 0 || dx >= s.w || dy >= s.h || s.inner_cell(dx, dy).hidden)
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

} // namespace

// KINDS for other workshops, and when the world has no such building definition.
fixtures::Kind fixture_kind(const df::building_workshopst *b) {
    const df::building_def *def = df::building_def::find(b->custom_type);
    return def ? fixtures::from_code(def->code) : fixtures::KINDS;
}

std::int64_t game_tick() {
    return static_cast<std::int64_t>(DF_GLOBAL_VALUE(cur_year, 0)) * sky::TICKS_PER_YEAR +
           DF_GLOBAL_VALUE(cur_year_tick, 0);
}

std::optional<int> moon_phase() {
    if (!world || !world->world_data)
        return std::nullopt;
    const int phase = world->world_data->moon_phase % sky::MOON_PHASES;
    return phase < 0 ? phase + sky::MOON_PHASES : phase;
}

// Copies out of the game everything the snapshot of a view is made from.
compose::Job read_job(const View &view, const Inputs &inputs) {
    const auto &config = inputs.config;
    compose::Job job;
    job.epoch = inputs.epoch;
    job.input_revision = inputs.input_revision;
    const int margin = std::max(gameplay::fixture_margin(),
                                inputs.mod_lights.largest_radius() + 1);
    job.x0 = view.x - margin;
    job.y0 = view.y - margin;
    job.z = view.z;
    job.w = view.w + 2 * margin;
    job.h = view.h + 2 * margin;

    const auto tick = inputs.tick;
    df::coord2d region_pos;
    const auto *region = embark_region(region_pos);
    const auto clouds = steady_sky(region, tick, job.epoch);
    job.weather = inputs.weather_override ? *inputs.weather_override
                                          : read_weather(region, region_pos, clouds);
    const float moonlight = sky::moonlight(config.night / 100.0f, inputs.moon_phase,
                                           config.moon && config.daynight);
    job.sun = sky::sample(tick, job.weather,
                          sky::cycle_length(World::isAdventureMode(), config.daylength),
                          config.daynight ? inputs.time_override : std::optional<double>{0.5},
                          moonlight);
    const auto &sun = job.sun;
    if (!config.daynight || !config.shadows)
        job.sun.shadow_strength = 0;
    job.daynight = config.daynight;
    job.sun_step = sun_shadow::quantize(sun);
    if (job.sun_step.opacity)
        job.geometry = read_shadow_geometry({job.x0, job.y0, job.w, job.h}, job.z);

    // Bounce light needs to see further than the snapshot, which is cut out of
    // this larger area afterwards.
    job.bounce_strength = config.bounce / 100.0f;
    job.glowing = inputs.glowing;
    const bool bouncing = job.glowing && job.bounce_strength > 0;
    const int pad = job.pad = std::max(vertical::PAD,
        bouncing ? bounce::pad(job.bounce_strength) - margin : 0);
    const Area area{job.x0 - pad, job.y0 - pad, job.z, job.w + 2 * pad, job.h + 2 * pad};

    const int span = vertical::LEVELS * (config.visitors ? 2 : 1);
    const gameplay::Sources sources(area.x0, area.y0, area.w, area.h,
                                    area.z - span, area.z + span,
                                    config.daynight && sun.elevation <= 0, area.z, pad,
                                    config.glows ? &job.faint : nullptr);
    job.dwarves = sources.dwarves();
    const bool water_enabled = config.water && inputs.water_ready;
    const auto covers = find_covers(area.z, sources.has_visitors() ? span : vertical::LEVELS,
                                    water_enabled);
    const auto level = [&](int z) {
        Area a = area;
        a.z = z;
        return a;
    };
    const auto panes = config.glass ? read_panes(area, span) : Panes{};
    const auto read = [&](int z) {
        return read_level(level(z), inputs, covers, z == area.z ? &job : nullptr,
                          sources, sun, panes);
    };
    using Cells = std::vector<light::Cell>;
    Cells &cells = job.cells;
    if (!sources.has_visitors()) {
        cells = read(area.z);
        job.openings = vertical::openings(cells,
            [&](int dz) { return read_holes(level(area.z + dz), covers); });
        for (int k = 1; k <= static_cast<int>(job.openings.above.size()); ++k)
            job.levels.emplace(k, read(area.z + k));
        for (int k = 1; k <= static_cast<int>(job.openings.below.size()); ++k)
            job.levels.emplace(-k, read(area.z - k));
    } else {
        // Whether a visitor needs a torch depends on the light solved without it,
        // so this uncommon case solves the light between levels here.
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

    job.ambient = light::ambient_color(config.ambient / 100.0f);
    if (inputs.precip_ready && (config.rain || config.fireflies))
        job.conditions = particle_conditions(inputs, sun, job.weather, region, clouds,
                                             outdoor_temperature(job));
    job.atmosphere = inputs.clouds_ready &&
        (job.weather.kind == sky::WeatherKind::Fog ? inputs.outdoor_fog :
         job.weather.kind != sky::WeatherKind::Clear && config.clouds);
    job.motes = inputs.precip_ready;
    scan_effects(job, covers, water_enabled);
    if (config.fungi)
        job.fungus = read_fungi(job);
    return job;
}

} // namespace map_reader
