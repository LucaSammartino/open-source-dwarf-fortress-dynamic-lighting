// df-lighting: open-source lighting for Dwarf Fortress, as a DFHack plugin.
// Milestone 2: light and shadow on the map; the interface is left untouched.
//
// Threads: the map is read and lit in plugin_onupdate (core thread). The render
// thread only draws from the last published snapshot.
//
// "dflight glow" adds a shader pass on top (glow*.h, glow_d3d9.cpp).

#include "ColorText.h"
#include "Core.h"
#include "PluginManager.h"
#include "TileTypes.h"
#include "VTableInterpose.h"
#include "modules/DFSDL.h"
#include "modules/Maps.h"

#include "df/flow_info.h"
#include "df/global_objects.h"
#include "df/graphic.h"
#include "df/graphic_viewportst.h"
#include "df/map_block.h"
#include "df/renderer_2d.h"

#include "bounce.h"
#include "glow.h"
#include "glow_d3d9.h"
#include "light.h"

#include <SDL_render.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace DFHack;

DFHACK_PLUGIN("dflight");
DFHACK_PLUGIN_IS_ENABLED(is_enabled);

REQUIRE_GLOBAL(gps);
REQUIRE_GLOBAL(window_x);
REQUIRE_GLOBAL(window_y);
REQUIRE_GLOBAL(window_z);

namespace {

// The few SDL2 calls we need, looked up in the SDL2 library the game ships.
decltype(&SDL_GetRenderDrawBlendMode) get_blend_mode = nullptr;
decltype(&SDL_SetRenderDrawBlendMode) set_blend_mode = nullptr;
decltype(&SDL_RenderGeometry) render_geometry = nullptr;

DFLibrary *sdl = nullptr;

// Needed by the glow pass only, so that their absence cannot break the rest.
using GetD3D9Device = IDirect3DDevice9 *(SDLCALL *)(SDL_Renderer *);
GetD3D9Device get_d3d9_device = nullptr;
decltype(&SDL_RenderFlush) render_flush = nullptr;
decltype(&SDL_RenderGetScale) get_scale = nullptr;
decltype(&SDL_RenderGetViewport) get_viewport = nullptr;
decltype(&SDL_RenderIsClipEnabled) is_clip_enabled = nullptr;
decltype(&SDL_RenderGetClipRect) get_clip_rect = nullptr;

// Light for a rectangle of world tiles on one z-level. Immutable once published.
struct Snapshot {
    int x0, y0, z, w, h;
    std::vector<light::Rgb> light;
    std::vector<char> rock; // walls and undiscovered tiles not open to the sky
    glow::Scene glow; // empty while the glow pass is off

    bool operator==(const Snapshot &o) const {
        return x0 == o.x0 && y0 == o.y0 && z == o.z && w == o.w && h == o.h && light == o.light &&
               rock == o.rock && glow == o.glow;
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

std::mutex glow_error_mutex;
std::string glow_error; // from the render thread; guarded by glow_error_mutex

// Core thread only.
bool glow_used = false; // the render thread may hold device resources
std::chrono::steady_clock::time_point last_flicker;
constexpr auto FLICKER_INTERVAL = std::chrono::milliseconds(50);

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

bool load_sdl(color_ostream &out) {
#ifdef _WIN32
    sdl = OpenPlugin("SDL2.dll");
#else
    sdl = OpenPlugin("libSDL2-2.0.so.0");
#endif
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
#undef BIND
    return true;
}

bool load_glow_sdl() {
#define BIND(var, name) \
    var = reinterpret_cast<decltype(var)>(LookupPlugin(sdl, #name)); \
    if (!var) return false;
    BIND(get_d3d9_device, SDL_RenderGetD3D9Device);
    BIND(render_flush, SDL_RenderFlush);
    BIND(get_scale, SDL_RenderGetScale);
    BIND(get_viewport, SDL_RenderGetViewport);
    BIND(is_clip_enabled, SDL_RenderIsClipEnabled);
    BIND(get_clip_rect, SDL_RenderGetClipRect);
#undef BIND
    return true;
}

// Device resources belong to the render thread. With wait, this returns only
// when it is safe to unload the plugin.
void release_glow(bool wait) {
    if (!glow_used)
        return;
    if (Core::getInstance().isRenderThread()) {
        glow::release();
        return;
    }
    auto done = std::make_shared<std::promise<void>>();
    std::future<void> finished = done->get_future();
    runOnRenderThread([done] {
        glow::release();
        done->set_value();
    });
    if (!wait)
        return;
    if (finished.wait_for(std::chrono::milliseconds(500)) != std::future_status::ready)
        glow::pin_module(); // the callback is still queued: its code must stay
    else
        std::this_thread::sleep_for(std::chrono::milliseconds(20)); // queue drops it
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

light::Cell read_cell(int x, int y, int z) {
    light::Cell cell;
    df::map_block *block = Maps::getTileBlock(x, y, z);
    if (!block) {
        cell.hidden = true;
        return cell;
    }
    const df::tiletype tt = block->tiletype[x & 15][y & 15];
    const df::tile_designation des = block->designation[x & 15][y & 15];
    const auto shape = tileShapeBasic(tileShape(tt));
    cell.hidden = des.bits.hidden;
    cell.opaque = shape == df::tiletype_shape_basic::Wall;
    cell.sky = des.bits.outside;
    if (cell.hidden)
        return cell;

    const auto material = tileMaterial(tt);
    if (material == df::tiletype_material::FIRE || material == df::tiletype_material::CAMPFIRE) {
        cell.emitter = light::fire();
    } else if (is_magma(des)) {
        cell.emitter = light::magma();
    } else if (shape == df::tiletype_shape_basic::Open) {
        // Magma seen from above, through open space.
        for (int depth = 1; depth <= MAGMA_LOOK_DOWN; ++depth) {
            df::map_block *below = Maps::getTileBlock(x, y, z - depth);
            if (!below)
                break;
            const df::tile_designation below_des = below->designation[x & 15][y & 15];
            if (below_des.bits.hidden)
                break;
            if (is_magma(below_des)) {
                cell.emitter = light::magma(depth);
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

// Fires that exist as flows rather than tiles.
void add_flow_fires(std::vector<light::Cell> &cells, const Area &s) {
    for (int by = std::max(0, s.y0) >> 4; by <= (s.y0 + s.h - 1) >> 4; ++by) {
        for (int bx = std::max(0, s.x0) >> 4; bx <= (s.x0 + s.w - 1) >> 4; ++bx) {
            df::map_block *block = Maps::getTileBlock(bx << 4, by << 4, s.z);
            if (!block)
                continue;
            for (const df::flow_info *flow : block->flows) {
                if (!flow || flow->flags.bits.DEAD || flow->density <= 0 ||
                    (flow->type != df::flow_type::Fire && flow->type != df::flow_type::Dragonfire))
                    continue;
                const int x = flow->pos.x - s.x0, y = flow->pos.y - s.y0;
                if (flow->pos.z == s.z && x >= 0 && y >= 0 && x < s.w && y < s.h)
                    cells[y * s.w + x].emitter = light::fire();
            }
        }
    }
}

void fill_rock(Snapshot &s, const std::vector<light::Cell> &cells) {
    s.rock.resize(cells.size());
    for (size_t i = 0; i < cells.size(); ++i)
        s.rock[i] = (cells[i].opaque || cells[i].hidden) && !cells[i].sky;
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
    const float strength = bounce_percent.load() / 100.0f;
    const bool bouncing = glow_on && strength > 0;
    const int pad = bouncing ? std::max(0, bounce::pad(strength) - MARGIN) : 0;
    const float reach = bounce::reach(strength);
    const Area area{s->x0 - pad, s->y0 - pad, s->z, s->w + 2 * pad, s->h + 2 * pad};

    std::vector<light::Cell> cells(static_cast<size_t>(area.w) * area.h);
    for (int y = 0; y < area.h; ++y)
        for (int x = 0; x < area.w; ++x)
            cells[y * area.w + x] = read_cell(area.x0 + x, area.y0 + y, area.z);
    add_flow_fires(cells, area);

    const light::Rgb ambient = light::ambient_color(ambient_percent.load() / 100.0f);
    if (!bouncing) {
        bounce_cache = {};
        s->light = light::solve(s->w, s->h, cells, ambient);
        fill_rock(*s, cells);
        if (glow_on)
            s->glow = glow::build(s->w, s->h, cells, s->x0, s->y0, MARGIN + view.w * 0.5f,
                                  MARGIN + view.h * 0.5f);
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
    std::vector<light::Cell> inner(static_cast<size_t>(s->w) * s->h);
    s->light.resize(inner.size());
    for (int y = 0; y < s->h; ++y)
        for (int x = 0; x < s->w; ++x) {
            const int from = (y + pad) * area.w + x + pad;
            const light::Rgb &d = bounce_cache.direct[from];
            inner[y * s->w + x] = cells[from];
            s->light[y * s->w + x] = {std::max(d.r, ambient.r), std::max(d.g, ambient.g),
                                      std::max(d.b, ambient.b)};
        }
    fill_rock(*s, inner);
    s->glow = glow::build(s->w, s->h, inner, s->x0, s->y0, MARGIN + view.w * 0.5f,
                          MARGIN + view.h * 0.5f);
    if (!s->glow.texels.empty())
        s->glow.bounce =
            bounce::pack(area.w, cells, bounce_cache.field, pad, pad, s->w, s->h);
    return s;
}

void unload() {
    map_loaded = false;
    publish(nullptr);
    dirty = true;
}

void update_lighting() {
    if (!Maps::IsValid()) {
        if (map_loaded)
            unload();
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
                // A lit wall is split in four, to fade out by its middle.
                if (!rock(tx, ty) || !(lit(i) || lit(i + 1) || lit(i + row) || lit(i + row + 1))) {
                    add_quad(indices, i, i + 1, i + row, i + row + 1);
                    continue;
                }
                const int base = static_cast<int>(vertices.size());
                const float half = tile_px * 0.5f;
                for (int v = 0; v <= 2; ++v)
                    for (int u = 0; u <= 2; ++u)
                        vertices.push_back(vertex(screen_x(tx) + u * half, screen_y(ty) + v * half,
                                                  point(2 * tx + u, 2 * ty + v)));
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

// Adds the shader glow over the tile lighting, on the same map rectangle.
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

    // Run the queued SDL drawing first, so the glow lands on top of it.
    render_flush(target);

    // SDL coordinates to render-target pixels.
    float scale_x = 1, scale_y = 1;
    get_scale(target, &scale_x, &scale_y);
    SDL_Rect view;
    get_viewport(target, &view);
    const auto pixel_x = [&](int x) { return (view.x + x) * scale_x; };
    const auto pixel_y = [&](int y) { return (view.y + y) * scale_y; };

    glow::Quad quad;
    quad.left = pixel_x(renderer->origin_x + first_x * tile_px);
    quad.top = pixel_y(renderer->origin_y + first_y * tile_px);
    quad.right = pixel_x(renderer->origin_x + (last_x + 1) * tile_px);
    quad.bottom = pixel_y(renderer->origin_y + (last_y + 1) * tile_px);
    quad.tile_left = static_cast<float>(*window_x + first_x - s->x0);
    quad.tile_top = static_cast<float>(*window_y + first_y - s->y0);
    quad.tile_right = static_cast<float>(*window_x + last_x + 1 - s->x0);
    quad.tile_bottom = static_cast<float>(*window_y + last_y + 1 - s->y0);

    // Stay inside the SDL viewport and clip rectangle.
    float left = std::max(quad.left, pixel_x(0)), top = std::max(quad.top, pixel_y(0));
    float right = std::min(quad.right, pixel_x(view.w));
    float bottom = std::min(quad.bottom, pixel_y(view.h));
    if (is_clip_enabled(target)) {
        SDL_Rect c;
        get_clip_rect(target, &c);
        left = std::max(left, pixel_x(c.x));
        top = std::max(top, pixel_y(c.y));
        right = std::min(right, pixel_x(c.x + c.w));
        bottom = std::min(bottom, pixel_y(c.y + c.h));
    }
    const auto round = [](float v) { return static_cast<int>(std::lround(std::max(0.0f, v))); };
    const glow::Clip clip{round(left), round(top), round(right), round(bottom)};

    static const auto start = std::chrono::steady_clock::now();
    const float seconds = std::fmod(
        std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count(), 3600.0f);

    std::string error;
    bool ok = false;
    // Returns an extra reference, which must be released.
    if (IDirect3DDevice9 *device = get_d3d9_device(target)) {
        ok = glow::draw(device, s->glow, s->x0, s->y0, quad, clip, seconds, error,
                        bounce_percent.load() / 100.0f);
        glow::release_device(device);
    } else {
        error = "the game is not rendering with Direct3D 9";
    }
    if (!ok) {
        glow_on = false;
        glow::release();
        std::lock_guard<std::mutex> lock(glow_error_mutex);
        glow_error = error;
    }
}

struct viewport_hook : df::renderer_2d {
    typedef df::renderer_2d interpose_base;

    DEFINE_VMETHOD_INTERPOSE(void, update_full_viewport, (df::graphic_viewportst *vp)) {
        INTERPOSE_NEXT(update_full_viewport)(vp);
        if (vp == gps->main_viewport && sdl_renderer && map_loaded) {
            draw_lighting(this, vp, reinterpret_cast<SDL_Renderer *>(sdl_renderer));
            if (glow_on)
                draw_glow(this, vp, reinterpret_cast<SDL_Renderer *>(sdl_renderer));
            else
                glow::release();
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
    if (!enable)
        release_glow(false);
    unload(); // the next update rebuilds from the current map
    request_redraw();
    return true;
}

command_result dflight(color_ostream &out, std::vector<std::string> &params) {
    if (params.size() == 2 && params[0] == "ambient") {
        int percent = -1;
        try { percent = std::stoi(params[1]); } catch (...) {}
        if (percent < 0 || percent > 100)
            return CR_WRONG_USAGE;
        ambient_percent = percent;
        dirty = true;
        request_redraw();
        return CR_OK;
    }
    if (params.size() == 2 && params[0] == "bounce") {
        int percent = -1;
        try { percent = std::stoi(params[1]); } catch (...) {}
        if (percent < 0 || percent > 100)
            return CR_WRONG_USAGE;
        bounce_percent = percent;
        dirty = true;
        request_redraw();
        out.print("dflight: bounce {}%{}\n", percent,
                  glow_on ? "" : " (shows while the glow is on: dflight glow)");
        return CR_OK;
    }
    if (params.size() == 1 && params[0] == "test") {
        test_pattern = !test_pattern;
        request_redraw();
        out.print("dflight: test pattern {}\n", test_pattern ? "on" : "off");
        return CR_OK;
    }
    if (params.size() == 1 && params[0] == "glow") {
        if (!glow_on) {
            std::string error;
            bool ok = glow::compile(error);
            if (ok && !load_glow_sdl()) {
                ok = false;
                error = "SDL2 lacks a needed function";
            }
            if (!ok) {
                out.printerr("dflight: glow unavailable: {}\n", error);
                return CR_FAILURE;
            }
            glow_used = true;
        }
        glow_on = !glow_on;
        dirty = true;
        request_redraw();
        out.print("dflight: glow {}{}\n", glow_on ? "on" : "off",
                  glow_on && !is_enabled ? " (shows after: enable dflight)" : "");
        return CR_OK;
    }
    if (!params.empty())
        return CR_WRONG_USAGE;
    out.print("dflight is {}, ambient {}%, test pattern {}, glow {}, bounce {}%\n",
              is_enabled ? "on" : "off", ambient_percent.load(), test_pattern ? "on" : "off",
              glow_on ? "on" : "off", bounce_percent.load());
    return CR_OK;
}

} // namespace

DFhackCExport command_result plugin_init(color_ostream &out, std::vector<PluginCommand> &commands) {
    commands.push_back(PluginCommand(
        "dflight",
        "Map lighting. Usage: enable dflight; dflight ambient <0-100>; dflight test; dflight glow; dflight bounce <0-100>",
        dflight));
    return load_sdl(out) ? CR_OK : CR_FAILURE;
}

DFhackCExport command_result plugin_enable(color_ostream &out, bool enable) {
    return set_hook(out, enable) ? CR_OK : CR_FAILURE;
}

DFhackCExport command_result plugin_onupdate(color_ostream &out) {
    {
        std::lock_guard<std::mutex> lock(glow_error_mutex);
        if (!glow_error.empty()) {
            out.printerr("dflight: glow turned off: {}\n", glow_error);
            glow_error.clear();
        }
    }
    if (is_enabled)
        update_lighting();
    // The flicker needs the map redrawn even when nothing else changes.
    if (is_enabled && glow_on) {
        const auto now = std::chrono::steady_clock::now();
        const auto s = current_snapshot();
        if (s && !s->glow.lights.empty() && now - last_flicker >= FLICKER_INTERVAL) {
            last_flicker = now;
            request_redraw();
        }
    }
    return CR_OK;
}

DFhackCExport command_result plugin_onstatechange(color_ostream &, state_change_event event) {
    if (event == SC_MAP_UNLOADED)
        unload();
    return CR_OK;
}

DFhackCExport command_result plugin_shutdown(color_ostream &out) {
    set_hook(out, false);
    glow_on = false;
    release_glow(true);
    if (sdl)
        ClosePlugin(sdl);
    sdl = nullptr;
    return CR_OK;
}
