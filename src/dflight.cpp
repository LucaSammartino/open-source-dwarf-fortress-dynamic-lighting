// df-lighting: open-source lighting for Dwarf Fortress, as a DFHack plugin.
//
// Threads: the map is read on the core thread and copied into a job. A worker
// thread lights the copy (compose.h), the core thread publishes the result, and
// the render thread only draws from an immutable snapshot, with the camera
// position the map picture was made at.
//
// The glow pass uses Direct3D 9 or SDL2 over the same map snapshot.

#include "ColorText.h"
#include "Core.h"
#include "LuaTools.h"
#include "PluginManager.h"
#include "PluginLua.h"
#include "panel.h"
#include "VTableInterpose.h"
#include "modules/DFSDL.h"
#include "modules/Gui.h"
#include "modules/Maps.h"
#include "modules/World.h"

#include "df/building_workshopst.h"
#include "df/enabler.h"
#include "df/global_objects.h"
#include "df/graphic.h"
#include "df/graphic_viewportst.h"
#include "df/renderer.h"
#include "df/renderer_2d.h"
#include "df/viewscreen_dungeonmodest.h"
#include "df/viewscreen_dwarfmodest.h"
#include "df/world.h"

#include "clouds_sdl.h"
#include "compose.h"
#include "conflicts.h"
#include "fixtures.h"
#include "flames.h"
#include "flame_logic.h"
#include <SDL_surface.h>
#include "gameplay.h"
#include "glow.h"
#include "glow_d3d9.h"
#include "glow_sdl.h"
#include "icons.h"
#include "light.h"
#include "map_reader.h"
#include "mod_lights.h"
#include "permissions.h"
#include "precip_sdl.h"
#include "render_cleanup.h"
#include "render_view.h"
#include "settings.h"
#include "sky.h"
#include "sun_shadow_sdl.h"
#include "water_sdl.h"
#include "weather_mods.h"
#include "worker.h"
#include "workshop.h"

#include <SDL_render.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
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

using compose::Snapshot;

std::mutex snapshot_mutex;
std::shared_ptr<const Snapshot> snapshot; // guarded by snapshot_mutex
overlay::Frame fortress_frame{};          // likewise

// Written by the core thread, read by the render thread.
std::atomic<bool> map_replaced{false}; // another mod is showing something else
std::atomic<bool> map_loaded{false};
std::atomic<int> ambient_percent{25};
std::atomic<bool> test_pattern{false};
std::atomic<bool> glow_on{false};
std::atomic<int> bounce_percent{50}; // shown only while the glow is on
using settings::GlowBackend;
std::atomic<GlowBackend> glow_backend{GlowBackend::Auto};
std::atomic<GlowBackend> active_backend{GlowBackend::Auto}; // Auto means no active pass
std::atomic<bool> glow_failed{false}; // runtime failure leaves the user's preference intact
bool sdl_glow_ready = false, sdl_shadows_ready = false;
bool sdl_clouds_ready = false, sdl_precip_ready = false, sdl_water_ready = false;
std::atomic<bool> water_failed{false};
std::atomic<bool> frame_failed{false};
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
std::optional<int> moonphase_override;
std::optional<sky::Weather> weather_override;

// Render thread only. The texture belongs to the SDL renderer that made it.
struct Sprite {
    SDL_Renderer *owner = nullptr;
    SDL_Texture *textures[10] = {};
    bool attempted[10] = {};
} sprite;

// Core thread only.
std::atomic<bool> render_used{false}; // the render thread may hold device resources
std::chrono::steady_clock::time_point last_animation;
constexpr auto ANIMATION_INTERVAL = std::chrono::milliseconds(50);
constexpr auto PARTICLE_INTERVAL = std::chrono::milliseconds(33);

// Core thread only: what the last snapshot was built for.
using map_reader::View;
View last_view;
bool dirty = true;
std::chrono::steady_clock::time_point last_update;
bool build_failed = false, failure_reported = false;
double last_build_ms = 0, worst_build_ms = 0;
double worst_read_ms = 0, worst_compose_ms = 0, worst_wait_ms = 0;
unsigned wait_timeouts = 0;
constexpr auto UPDATE_INTERVAL = std::chrono::milliseconds(100);
// While the game stands still only an edit can change the map (a script, reveal,
// a building placed). Looking for one costs as much as reading the map, so just
// read it now and then.
constexpr auto PAUSED_INTERVAL = std::chrono::milliseconds(1000);
std::int64_t last_tick = -1;
std::optional<int> last_moon_phase;

// Core thread only; made on first use, destroyed (and joined) on disable. A plain
// pointer, so that process exit runs no destructor for a thread already gone.
compose::Worker *worker = nullptr;
std::uint64_t epoch = 1; // jobs from before the last unload are discarded
std::uint64_t input_revision = 0; // advances on lighting changes, independently of the view

// Core thread only: fixtures made by "dflight testlight", kept in memory.
using map_reader::TestLight;
std::vector<TestLight> test_lights;
// The loaded map they were on at shutdown. The library usually stays in memory
// after an unload, and mods that use the command (Candlelight, Workshop 3863994528)
// cannot tell that the plugin was reloaded, so their lights must outlast a reload.
const void *test_lights_map = nullptr;
// Core thread only: lights other mods added through Lua, also kept in memory.
mod_lights::Registry other_lights;

bool load_sdl(color_ostream &out) {
    // Reuse DFHack's handle (libSDL2-2.0.so.0 on Linux) for every pass.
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
    sdl_shadows_ready = sun_shadow_sdl::init(lookup, sdl);
    if (!sdl_shadows_ready)
        out.printerr("dflight: SDL2 is missing sun shadow texture support\n");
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

void init_glow(color_ostream &out) {
    std::string error;
    sdl_glow_ready = glow_sdl::init(
        [](const char *name, void *lib) {
            return LookupPlugin(static_cast<DFLibrary *>(lib), name);
        }, sdl, error);
    if (!sdl_glow_ready)
        out.printerr("dflight: SDL glow unavailable: {}\n", error);
#ifdef _WIN32
    error.clear();
#define BIND(var, name) \
    var = reinterpret_cast<decltype(var)>(LookupPlugin(sdl, #name));
    BIND(get_d3d9_device, SDL_RenderGetD3D9Device);
    BIND(render_flush, SDL_RenderFlush);
    BIND(get_scale, SDL_RenderGetScale);
    BIND(get_viewport, SDL_RenderGetViewport);
#undef BIND
    d3d9_ready = get_d3d9_device && render_flush && get_scale && get_viewport && glow::compile(error);
    if (!d3d9_ready)
        out.printerr("dflight: D3D9 glow unavailable: {}\n",
                     error.empty() ? "SDL device access unavailable" : error);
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
    if (target == sprite.owner)
        for (auto *texture : sprite.textures) if (texture) destroy_texture(texture);
    sprite = {};
}

overlay::Cleanup cleanup;
uint64_t resource_generation = 0; // render thread only

void remove_renderer_hooks();

// Even before the first draw, a renderer hook can be inside INTERPOSE_NEXT.
// Never wait on the render thread's own queue.
bool release_render(bool shutdown) {
    if (!shutdown && !render_used)
        return true;
    auto release = [shutdown, id = cleanup.current()] {
        if (shutdown)
            cleanup.remove_if_current(id, remove_renderer_hooks);
        // A pinned reload can leave old resources even if it never draws.
        // Never discard caches already created by a newer instance.
        if (render_used && resource_generation <= id)
            release_resources();
    };
    if (Core::getInstance().isRenderThread()) {
        release();
        return !shutdown || cleanup.drained();
    }
    cleanup.enqueue(runOnRenderThread, release);
    if (!shutdown)
        return true;
    if (!cleanup.wait(std::chrono::milliseconds(500)))
        return false;
    // Allow the last function destructor to return out of plugin code.
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    return true;
}

void request_redraw() {
    ++gps->force_full_display_count;
}

void publish(std::shared_ptr<const Snapshot> next) {
    std::lock_guard<std::mutex> lock(snapshot_mutex);
    if (!next)
        fortress_frame = {};
    snapshot.swap(next); // release the previous buffers after dropping the lock
}

std::shared_ptr<const Snapshot> current_snapshot() {
    std::lock_guard<std::mutex> lock(snapshot_mutex);
    return snapshot;
}

// What the map picture now being drawn was made with.
overlay::Frame current_frame() {
    std::lock_guard<std::mutex> lock(snapshot_mutex);
    if (fortress_frame.lighting)
        return fortress_frame;
    // Adventure mode, and draws before the first fortress frame.
    return {*window_x, *window_y, *window_z, snapshot};
}

// The First Person Adventure mod draws a 3D world over the map and says so in a
// Lua global. The global can outlive an unloaded plugin, hence the other checks.
bool first_person_shown() {
    auto *mod = Core::getInstance().getPluginManager()->getPluginByName("fpview");
    if (!mod || !mod->is_enabled() || !Gui::getViewscreenByType<df::viewscreen_dungeonmodest>(0))
        return false;
    auto *L = Core::getInstance().getLuaState(true);
    if (!L)
        return false;
    lua_getglobal(L, "fpview_view_shown");
    const bool shown = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return shown;
}

void unload() {
    map_loaded = false;
    publish(nullptr);
    ++epoch; // whatever the worker still holds or computes is stale
    dirty = true;
}

void stop_worker() {
    delete worker; // joins; the worker never waits for another thread
    worker = nullptr;
}

// Whether a snapshot can light this view while a newer one is made.
bool covers_view(const Snapshot &s, const View &view) {
    const sun_shadow::Rect needed{view.x - 1, view.y - 1, view.w + 2, view.h + 2};
    return s.z == view.z && sun_shadow::intersect({s.x0, s.y0, s.w, s.h}, needed) == needed &&
           (!s.shadows || sun_shadow::intersect(s.shadows->view, needed) == needed);
}

// A finished job can still fit after a pan, even with a newer job queued.
void publish_finished(const View &view) {
    if (!worker)
        return;
    auto result = worker->take();
    if (!result || result->epoch != epoch || result->input_revision != input_revision)
        return;
    worst_compose_ms = std::max(worst_compose_ms, result->compose_ms);
    if (!result->snapshot) {
        build_failed = true;
        return;
    }
    if (!covers_view(*result->snapshot, view))
        return;
    failure_reported = false;
    const auto previous = current_snapshot();
    if (previous && *previous == *result->snapshot)
        return;
    publish(std::move(result->snapshot));
    request_redraw();
}

void invalidate_lighting() {
    ++input_revision;
    dirty = true;
}

bool draw_rain() {
    return weather_mods::draw(config.rain, config.rain_always, !weather_mods::names().rain.empty(),
                              weather_override.has_value());
}

bool draw_fog() {
    return weather_mods::draw(config.fog, config.fog_always, !weather_mods::names().fog.empty(),
                              weather_override.has_value());
}

bool rain_paused() {
    return is_enabled && sdl_precip_ready && config.rain && !draw_rain();
}

bool fog_paused() {
    return is_enabled && sdl_clouds_ready && config.fog && !draw_fog();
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
    if (weather_mods::update())
        invalidate_lighting();

    const df::graphic_viewportst *vp = gps->main_viewport;
    if (!vp || vp->dim_x <= 0 || vp->dim_y <= 0)
        return;
    const View view{*window_x, *window_y, *window_z, vp->dim_x, vp->dim_y};
    publish_finished(view);
    const auto now = std::chrono::steady_clock::now();
    const auto tick = map_reader::game_tick();
    const auto phase = moonphase_override ? moonphase_override : map_reader::moon_phase();
    const bool still = DF_GLOBAL_VALUE(pause_state, false) && tick == last_tick &&
                       phase == last_moon_phase;
    if (!dirty && view == last_view &&
        now - last_update < (still ? PAUSED_INTERVAL : UPDATE_INTERVAL))
        return;
    last_view = view;
    last_update = now;
    last_tick = tick;
    last_moon_phase = phase;
    dirty = false;

    if (!worker)
        worker = new compose::Worker;
    auto effective = config;
    effective.rain = draw_rain();
    effective.shadows &= sdl_shadows_ready;
    const map_reader::Inputs inputs{effective, test_lights, other_lights, time_override, phase,
        weather_override, epoch, input_revision, tick, glow_on && !glow_failed, sdl_water_ready,
        sdl_precip_ready, sdl_clouds_ready, draw_fog()};
    const auto milliseconds_since = [](std::chrono::steady_clock::time_point start) {
        return std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
    };
    const auto read_start = std::chrono::steady_clock::now();
    auto job = map_reader::read_job(view, inputs);
    worst_read_ms = std::max(worst_read_ms, milliseconds_since(read_start));
    const auto number = worker->submit(std::move(job));
    // After a change of level, a zoom or a jump there is nothing right to show in
    // the meantime, so wait for this one.
    const auto s = current_snapshot();
    if (!s || !covers_view(*s, view)) {
        const auto wait_start = std::chrono::steady_clock::now();
        if (!worker->wait(number, std::chrono::milliseconds(250)))
            ++wait_timeouts;
        worst_wait_ms = std::max(worst_wait_ms, milliseconds_since(wait_start));
        publish_finished(view);
    }
    last_build_ms = milliseconds_since(now);
    worst_build_ms = std::max(worst_build_ms, last_build_ms);
}

void try_update_lighting() {
    try {
        update_lighting();
    } catch (const std::exception &) {
        build_failed = true;
    }
}

LightCover light_cover;

// Input moves window_x/y/z and the next snapshot can be published before the
// renderer draws the map picture just made, so keep the two it belongs with.
struct fortress_hook : df::viewscreen_dwarfmodest {
    typedef df::viewscreen_dwarfmodest interpose_base;

    DEFINE_VMETHOD_INTERPOSE(void, render, (uint32_t tick)) {
        if (!is_enabled)
            return INTERPOSE_NEXT(render)(tick);
        // The priority-100 overlay draws after this render and registers
        // fresh bounds. Closing, disabling or falling back leaves none.
        light_cover = {};
        // While a zoom waits for the viewport to be resized, DF returns without
        // drawing the map, so the previous frame still describes the picture.
        const bool reshaping = gps->main_thread_requesting_reshape;
        flames::restore();
        INTERPOSE_NEXT(render)(tick);
        flames::update();
        const auto *vp = gps->main_viewport;
        if (reshaping || gps->main_thread_requesting_reshape || !map_loaded || !vp ||
            Core::getInstance().isRenderThread())
            return;
        // The camera can also move after plugin_onupdate, just before this.
        const View view{*window_x, *window_y, *window_z, vp->dim_x, vp->dim_y};
        if (!(view == last_view))
            try_update_lighting();
        overlay::Frame frame{view.x, view.y, view.z, nullptr};
        std::lock_guard<std::mutex> lock(snapshot_mutex);
        frame.lighting = snapshot;
        std::swap(fortress_frame, frame); // the old snapshot is released outside the lock
    }

    // DFHack skips widget input during native text entry (the quill),
    // and can suppress repeated mouse events. Catch any remaining click
    // inside the painted area after overlay input but before DF sees it.
    DEFINE_VMETHOD_INTERPOSE(void, feed, (std::set<df::interface_key> *input)) {
        if (is_enabled && enabler->mouse_lbut && light_cover.contains(gps->mouse_x, gps->mouse_y)) {
            auto *b = Gui::getAnyBuilding(this);
            if (b && b->id == light_cover.id) {
                enabler->mouse_lbut = 0;
                return;
            }
        }
        INTERPOSE_NEXT(feed)(input);
    }
};
IMPLEMENT_VMETHOD_INTERPOSE_PRIO(fortress_hook, feed, -100);
IMPLEMENT_VMETHOD_INTERPOSE_PRIO(fortress_hook, render, -100);

// Installed for as long as the plugin is loaded, enabled or not: the lights stay
// buildable while the lighting is off, so they keep their own build menu. DFHack
// does not call plugin_onupdate for a disabled plugin.
struct menu_hook : df::viewscreen_dwarfmodest {
    typedef df::viewscreen_dwarfmodest interpose_base;

    DEFINE_VMETHOD_INTERPOSE(void, logic, ()) {
        INTERPOSE_NEXT(logic)();
        permissions::update(Core::getInstance().getConsole());
        icons::update(Core::getInstance().getConsole());
        // Here and not in plugin_onupdate, which also runs while DF loads the map
        // once more to save it, and would warn a second time.
        if (is_enabled) {
            auto &console = Core::getInstance().getConsole();
            conflicts::update(console);
            weather_mods::notify_once(console, rain_paused(), fog_paused());
        }
    }
};
IMPLEMENT_VMETHOD_INTERPOSE(menu_hook, logic);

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

void draw_lighting(SDL_Renderer *target, const overlay::Viewport &view,
                   const Snapshot *s, bool pattern) {
    const int nx = view.w, ny = view.h;
    const int first_x = 0, first_y = 0, last_x = nx - 1, last_y = ny - 1;
    const int tile_px = view.tile_px;
    const int origin_x = view.screen_x, origin_y = view.screen_y;
    const auto screen_x = [&](int tile) { return static_cast<float>(origin_x + tile * tile_px); };
    const auto screen_y = [&](int tile) { return static_cast<float>(origin_y + tile * tile_px); };
    const int world_x = view.world_x, world_y = view.world_y;

    // Reused between frames; only the render thread touches them.
    static std::vector<SDL_Vertex> vertices;
    static std::vector<int> indices;
    vertices.clear();
    indices.clear();

    if (pattern) {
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
        const light::Rgb ambient = light::ambient_color(ambient_percent.load() / 100.0f);
        const auto tile_light = [&](int x, int y) -> light::Rgb {
            if (!s)
                return ambient;
            const int sx = world_x + x - s->x0, sy = world_y + y - s->y0;
            if (sx < 0 || sy < 0 || sx >= s->w || sy >= s->h)
                return s->outside; // grey here would flash on every long pan
            return s->light[sy * s->w + sx];
        };
        const auto rock = [&](int x, int y) {
            if (!s)
                return false;
            const int sx = world_x + x - s->x0, sy = world_y + y - s->y0;
            return sx >= 0 && sy >= 0 && sx < s->w && sy < s->h && s->rock[sy * s->w + sx] != 0;
        };
        const auto point = [&](int hx, int hy) {
            return light::tile_point(hx, hy, tile_light, rock, ambient);
        };
        const auto contact = [&](int x, int y) -> int {
            if (!s)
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

    // A second multiplicative mesh only on floors reached through a frame.
    if (s && !pattern) {
        constexpr int n = 8;
        for (const auto &[i, patch] : s->patches) {
            const int x = s->x0 + i % s->w - world_x, y = s->y0 + i / s->w - world_y;
            if (x < 0 || y < 0 || x >= nx || y >= ny)
                continue;
            const int base = static_cast<int>(vertices.size());
            for (int v = 0; v <= n; ++v)
                for (int u = 0; u <= n; ++u) {
                    const float a = float(u) / n, b = float(v) / n;
                    const float k = light::shade(patch, a - 0.5f, b - 0.5f);
                    vertices.push_back(vertex(screen_x(x) + a * tile_px, screen_y(y) + b * tile_px,
                                              {k, k, k}));
                    if (u && v) {
                        const int q = base + (v - 1) * (n + 1) + u - 1;
                        add_quad(indices, q, q + 1, q + n + 1, q + n + 2);
                    }
                }
        }
    }

    SDL_BlendMode mode;
    if (get_blend_mode(target, &mode) != 0 || set_blend_mode(target, SDL_BLENDMODE_MOD) != 0)
        return;
    render_geometry(target, nullptr, vertices.data(), static_cast<int>(vertices.size()),
                    indices.data(), static_cast<int>(indices.size()));
    set_blend_mode(target, mode);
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
void draw_glow(SDL_Renderer *target, const overlay::Viewport &view, const Snapshot *s) {
    if (!s || s->glow.texels.empty())
        return;
    const float x = static_cast<float>(view.world_x - s->x0);
    const float y = static_cast<float>(view.world_y - s->y0);
    const glow_sdl::Quad quad{
        static_cast<float>(view.screen_x), static_cast<float>(view.screen_y),
        static_cast<float>(view.screen_x + view.w * view.tile_px),
        static_cast<float>(view.screen_y + view.h * view.tile_px),
        x, y, x + view.w, y + view.h};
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
            const std::unique_ptr<IDirect3DDevice9, decltype(&glow::release_device)>
                owned(device, glow::release_device);
            const bool drawn = draw_d3d9(target, owned.get(), *s, quad, seconds, strength, error);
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
SDL_Texture *chandelier_texture(SDL_Renderer *target, int colour) {
    if (sprite.owner != target) sprite = {target};
    if (sprite.attempted[colour]) return sprite.textures[colour];
    sprite.attempted[colour] = true;
    if (SDL_Surface *surface = DFSDL::DFIMG_Load(chandelier_path.c_str())) {
        // The authored atlas gives flame pixels alpha 240 exclusively. Keep
        // wax, rim, chain and pans byte-for-byte identical, including alpha.
        auto *format_surface = DFSDL::DFSDL_CreateRGBSurfaceWithFormat(0,1,1,32,SDL_PIXELFORMAT_RGBA32);
        auto *copy = format_surface ? DFSDL::DFSDL_ConvertSurface(surface,format_surface->format,0) : nullptr;
        if (format_surface) DFSDL::DFSDL_FreeSurface(format_surface);
        if (copy) {
            for (int y=0;y<copy->h;++y) for (int x=0;x<copy->w;++x) {
                auto *p = reinterpret_cast<std::uint32_t*>(static_cast<unsigned char*>(copy->pixels)+y*copy->pitch)+x;
                if ((*p>>24)==240) *p=flames::paint(*p,colour);
            }
            sprite.textures[colour] = create_texture(target, copy);
            DFSDL::DFSDL_FreeSurface(copy);
        }
        DFSDL::DFSDL_FreeSurface(surface);
    }
    if (sprite.textures[colour]) set_texture_blend(sprite.textures[colour], SDL_BLENDMODE_BLEND);
    else { std::lock_guard<std::mutex> lock(glow_error_mutex); sprite_error=chandelier_path; }
    return sprite.textures[colour];
}

// Chandeliers hang above everything on the map, so they are drawn here, over the
// units and the lighting, rather than as building graphics.
void draw_chandeliers(SDL_Renderer *target, const overlay::Viewport &view, const Snapshot &s) {
    if (s.chandeliers.empty())
        return;
    const int tile_px = view.tile_px;
    SDL_Rect clip{view.screen_x, view.screen_y, view.w * tile_px, view.h * tile_px};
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
    if (set_clip_rect(target, &clip) != 0)
        return;
    for (const auto &[x, y, iron, colour] : s.chandeliers) {
        SDL_Texture *texture = chandelier_texture(target, colour);
        if (!texture) continue;
        // Two tiles each way, centred on its tile.
        const SDL_Rect dst{
            view.pixel_x(x) - tile_px / 2,
            view.pixel_y(y) - tile_px / 2,
            2 * tile_px, 2 * tile_px};
        const SDL_Rect src{iron ? 64 : 0, 0, 64, 64};
        render_copy(target, texture, &src, &dst);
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

// Whether the renderer cannot draw for now. Direct3D 9 loses its device while the
// game is minimised, and SDL brings it back later. Every texture made meanwhile
// fails, which must not count as the renderer not supporting an effect.
bool renderer_lost(SDL_Renderer *target) {
#ifdef _WIN32
    if (get_d3d9_device && render_flush) {
        if (auto *device = get_d3d9_device(target)) {
            const std::unique_ptr<IDirect3DDevice9, decltype(&glow::release_device)>
                owned(device, glow::release_device);
            // SDL resets the device when it next draws, and that is what fails while
            // minimised. So make it draw first, then ask.
            render_flush(target);
            return glow::device_lost(owned.get());
        }
    }
#endif
    return false;
}

void draw_frame(df::renderer_2d *renderer, df::graphic_viewportst *vp) {
    auto *target = reinterpret_cast<SDL_Renderer *>(renderer->sdl_renderer);
    const auto id = cleanup.current();
    if (render_used && resource_generation != id)
        release_resources(); // first draw beat the old queued cleanup
    resource_generation = id;
    render_used = true;
    if (renderer_lost(target)) {
        release_resources(); // SDL cannot reset the device while we hold some of these
        return;
    }
    if (weather_renderer != target) {
        release_weather(target);
        weather_renderer = target;
    }
    if (vp->dim_x <= 0 || vp->dim_y <= 0)
        return;
    if (map_replaced) {
        release_weather(target);
        sun_shadow_sdl::release(target);
        precip_sdl::release(target);
        return;
    }
    auto frame = current_frame();
    const auto view = frame.clip(vp->dim_x, vp->dim_y,
        vp->clipx[0], vp->clipy[0], vp->clipx[1], vp->clipy[1], renderer->origin_x,
        renderer->origin_y, renderer->viewport_zoom_factor);
    if (!view.w || !view.h)
        return;
    const bool pattern = test_pattern.load();
    auto &s = frame.lighting;
    if (pattern || (s && s->z != view.world_z))
        s.reset();
    static const auto start = std::chrono::steady_clock::now();
    const double seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - start).count();
    draw_lighting(target, view, s.get(), pattern);
    if (s)
        draw_water(target, s, view, seconds);
    else
        release_weather(target);
    if (s && s->shadows)
        sun_shadow_sdl::draw(target, s->shadows, {view.world_x, view.world_y, view.w, view.h},
                             view.screen_x, view.screen_y, view.tile_px);
    else if (!pattern)
        sun_shadow_sdl::release(target);
    if (s) {
        clouds_sdl::draw(target, s->atmosphere, {view.world_x, view.world_y, view.w, view.h},
                         view.screen_x, view.screen_y, view.tile_px, seconds);
    }
    if (glow_on && !glow_failed)
        draw_glow(target, view, s.get());
    else if (active_backend != GlowBackend::Auto) {
        glow::release();
        glow_sdl::release(target);
        active_backend = GlowBackend::Auto;
#ifdef _WIN32
        d3d9_failed_renderer = nullptr;
#endif
    }
    if (s)
        draw_chandeliers(target, view, *s);
    if (s && s->particles.active())
        precip_sdl::draw(target, s->particles, view, seconds);
    else
        precip_sdl::release(target);
}

// Keep exception handling below the hook's own stack frame too.
DFLIGHT_NOINLINE void draw_overlay(df::renderer_2d *renderer, df::graphic_viewportst *vp) {
    frame_failed = !overlay::try_draw([&] { draw_frame(renderer, vp); }, release_resources);
}

// DFHack's smooth-movement (also used by walking-animation mods) repaints the
// tiles around moving units in its update_all hook, after the map viewport is
// done. Drawing there would be painted over at full brightness, so only note the
// viewport here and draw in our own update_all hook, after that repaint.
std::atomic<df::renderer_2d *> pending_renderer{nullptr};

struct viewport_hook : df::renderer_2d {
    typedef df::renderer_2d interpose_base;

    DEFINE_VMETHOD_INTERPOSE(void, update_full_viewport, (df::graphic_viewportst *vp)) {
        INTERPOSE_NEXT(update_full_viewport)(vp);
        if (map_loaded && vp == gps->main_viewport && sdl_renderer)
            pending_renderer = this;
    }
};
IMPLEMENT_VMETHOD_INTERPOSE(viewport_hook, update_full_viewport);

struct overlay_hook : df::renderer_2d_base {
    typedef df::renderer_2d_base interpose_base;

    // update_all is the interface stage: the map under it is complete.
    DEFINE_VMETHOD_INTERPOSE(void, update_all, ()) {
        auto *renderer = pending_renderer.load();
        if (renderer && static_cast<df::renderer_2d_base *>(renderer) == this &&
            pending_renderer.compare_exchange_strong(renderer, nullptr)) {
            if (map_loaded && renderer->sdl_renderer && gps->main_viewport) {
                draw_overlay(renderer, gps->main_viewport);
                scrub_stack();
            }
        }
        INTERPOSE_NEXT(update_all)();
    }
};
// Low priority: runs after other plugins' hooks have done their map drawing.
IMPLEMENT_VMETHOD_INTERPOSE_PRIO(overlay_hook, update_all, -100);

// ---- Control ----------------------------------------------------------------

// remove() clears the next-method pointer. Only unlink between renderer calls,
// including any partial installation left behind by a failed enable.
void remove_renderer_hooks() {
    INTERPOSE_HOOK(viewport_hook, update_full_viewport).remove();
    INTERPOSE_HOOK(overlay_hook, update_all).remove();
}

// Even unused renderer hooks require a render-thread shutdown barrier.
// Leave them uninstalled until the core sees a map. Reapplying is safe.
bool apply_renderer_hooks() {
    return INTERPOSE_HOOK(viewport_hook, update_full_viewport).apply() &&
           INTERPOSE_HOOK(overlay_hook, update_all).apply();
}

bool set_hook(color_ostream &out, bool enable) {
    if (enable == is_enabled)
        return true;
    if (enable && ((Maps::IsValid() && !apply_renderer_hooks()) ||
                   !INTERPOSE_HOOK(fortress_hook, render).apply() ||
                   !INTERPOSE_HOOK(fortress_hook, feed).apply())) {
        out.printerr("dflight: could not install the lighting hooks\n");
        return false;
    }
    pending_renderer = nullptr;
    light_cover = {};
    is_enabled = enable;
    if (enable) {
        glow_failed = false;
    } else {
        release_render(false);
        stop_worker();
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
    int test[fixtures::KINDS] = {}, off[fixtures::KINDS] = {};
    for (df::building_workshopst *b : world->buildings.other.WORKSHOP_CUSTOM) {
        if (!b)
            continue;
        const fixtures::Kind kind = map_reader::fixture_kind(b);
        if (kind == fixtures::KINDS)
            continue;
        switch (gameplay::fixture_status(*b, kind)) {
        case gameplay::FixtureStatus::Unfinished: ++unbuilt[kind]; break;
        case gameplay::FixtureStatus::Hidden: ++hidden[kind]; break;
        case gameplay::FixtureStatus::Unsupported: ++unsupported[kind]; break;
        case gameplay::FixtureStatus::BurnedOut: ++burned[kind]; break;
        case gameplay::FixtureStatus::Lit:
            if (gameplay::controls(b->id, kind).on) ++lit[kind];
            else ++off[kind];
            break;
        }
    }
    for (const TestLight &t : test_lights)
        ++test[t.kind];
    for (int k = 0; k < fixtures::KINDS; ++k)
        out.print("{}: {} lit, {} unfinished, {} undiscovered, {} unsupported, {} burned out, {} test lights, {} off\n",
                  fixtures::INFO[k].code, lit[k], unbuilt[k], hidden[k], unsupported[k], burned[k], test[k], off[k]);
    other_lights.each_mod([&](const std::string &mod, std::size_t count) {
        out.print("{}: {} lights added by this mod\n", mod, count);
    });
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
    invalidate_lighting();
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
    gameplay::set_options({config.visitors, config.dwarves, config.burnout});
    invalidate_lighting();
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
        else if (arg == "d3d9") {
#ifdef _WIN32
            next.backend = GlowBackend::D3D9;
#else
            out.printerr("dflight: d3d9 glow is Windows only\n");
            return CR_FAILURE;
#endif
        } else if (arg == "auto") next.backend = GlowBackend::Auto;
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
    } else if (name == "rain") {
        if (!weather_mods::parse_mode(arg, next.rain, next.rain_always))
            return CR_WRONG_USAGE;
    } else if (name == "fog") {
        if (!weather_mods::parse_mode(arg, next.fog, next.fog_always))
            return CR_WRONG_USAGE;
    } else if (auto *setting = settings::find_switch(next, name)) {
        if (!parse_switch(arg, *setting))
            return CR_WRONG_USAGE;
    } else if (name == "daylength") {
        if (!parse_number(arg, next.daylength) || !settings::valid_daylength(next.daylength))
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
    } else if (name == "shadows") {
        out.print("dflight: sun shadows {}\n", next.shadows ? "on" : "off");
    }
    request_redraw();
    return CR_OK;
}

std::string lua_quote(const std::string &text) {
    std::string out = "\"";
    for (unsigned char c : text) {
        if (c == '\\' || c == '"') {
            out.push_back('\\');
            out.push_back(static_cast<char>(c));
        } else if (c < 0x20 || c == 0x7f) {
            out.push_back('\\');
            out.push_back(static_cast<char>('0' + c / 100));
            out.push_back(static_cast<char>('0' + (c / 10) % 10));
            out.push_back(static_cast<char>('0' + c % 10));
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    out.push_back('"');
    return out;
}

command_result uninstall(color_ostream &out, const std::vector<std::string> &params) {
    if (params.size() > 2 || (params.size() == 2 && params[1] != "lights"))
        return CR_WRONG_USAGE;
    const bool remove_lights = params.size() == 2;
    if (remove_lights && (!Maps::IsValid() || !World::isFortressMode() ||
                          !World::IsSiteLoaded() || World::GetCurrentSiteId() < 0)) {
        out.printerr("dflight: no fortress is loaded; nothing was changed.\n");
        return CR_FAILURE;
    }
    std::error_code ec;
    const auto hack_path = Core::getInstance().getHackPath();
    const auto installed = hack_path / "scripts" / "dflight-uninstall.lua";
    const bool use_installed = std::filesystem::is_regular_file(installed, ec) && !ec;
    std::string fallback_path;
    if (!use_installed) {
        if (const auto source = workshop::read_source(hack_path / "data" / "dflight" / "source.txt")) {
            const auto candidate = *source / "plugin" / "dflight-uninstall.lua";
            ec.clear();
            if (std::filesystem::is_regular_file(candidate, ec) && !ec) {
                const auto u8 = candidate.u8string();
                fallback_path.assign(u8.begin(), u8.end());
            }
        }
    }
    if (!use_installed && fallback_path.empty()) {
        out.printerr("dflight: missing dflight-uninstall.lua; cannot uninstall.\n");
        return CR_FAILURE;
    }
    if (remove_lights) {
        const auto removed = gameplay::clear_site_data();
        if (!removed) {
            out.printerr("dflight: no fortress is loaded; nothing was changed.\n");
            return CR_FAILURE;
        }
        invalidate_lighting();
        request_redraw();
        out.print("dflight: removed {} saved light record(s) from this fort. "
                  "Save the game for that to stick.\n", *removed);
    }
    std::string schedule;
    if (use_installed) {
        schedule = remove_lights
            ? "dfhack.timeout(1, 'frames', function() dfhack.run_command('dflight-uninstall', 'lights-removed') end)"
            : "dfhack.timeout(1, 'frames', function() dfhack.run_command('dflight-uninstall') end)";
    } else {
        schedule = "dfhack.timeout(1, 'frames', function() local f, err = loadfile(" +
                   lua_quote(fallback_path) +
                   ") if not f then dfhack.printerr('dflight: ' .. tostring(err)) else f(" +
                   (remove_lights ? "'lights-removed'" : "") + ") end end)";
    }
    if (!Lua::SafeCallString(out, Core::getInstance().getLuaState(), schedule.c_str(),
                             0, 0, true, "@dflight-uninstall")) {
        out.printerr("dflight: could not schedule dflight-uninstall\n");
        return CR_FAILURE;
    }
    out.print("dflight: uninstalling...\n");
    return CR_OK;
}

command_result dflight(color_ostream &out, std::vector<std::string> &params) {
    if (params.size() == 1 && params[0] == "fixtures")
        return print_fixtures(out);
    if (!params.empty() && params[0] == "testlight")
        return test_light(out, params);
    if (!params.empty() && params[0] == "uninstall")
        return uninstall(out, params);
    if (params.size() == 1 && params[0] == "test") {
        test_pattern = !test_pattern;
        invalidate_lighting();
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
        invalidate_lighting();
        request_redraw();
        return CR_OK;
    }
    if (params.size() == 2 && params[0] == "moonphase") {
        int phase;
        if (params[1] == "auto")
            moonphase_override.reset();
        else if (parse_number(params[1], phase) && phase >= 0 && phase < sky::MOON_PHASES)
            moonphase_override = phase;
        else
            return CR_WRONG_USAGE;
        invalidate_lighting();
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
        invalidate_lighting();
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
    out.print("night {}%, cavern glow {}, sun shadows {}{}\n", config.night,
              config.fungi ? "on" : "off",
              !config.shadows ? "off" : sdl_shadows_ready ? "on" : "unavailable",
              config.shadows && !config.daynight ? " (day/night off)" : "");
    const auto phase = moonphase_override ? moonphase_override : map_reader::moon_phase();
    const int effective_night = static_cast<int>(
        std::lround(sky::moonlight(config.night / 100.0f, phase, config.moon) * 100.0f));
    out.print("moon phases {}, night now {}%, moon phase {}{}\n",
              config.moon ? "on" : "off", effective_night,
              phase ? fmt::format("{}/{}", *phase, sky::MOON_PHASES - 1) : "unknown",
              moonphase_override ? " (override)" : "");
    out.print("glows {}\n", config.glows ? "on" : "off");
    out.print("time {}, weather {}\n",
              time_override ? fmt::format("{}", *time_override) : "auto",
              weather_override ? sky::weather_name(weather_override->kind) : "auto");
    out.print("glass {}\n", config.glass ? "on" : "off");
    out.print("day/night {}, cycle {} game days, visitors {}, dwarves {}, burnout {} game days (0 off)\n",
              config.daynight ? "on" : "off",
              sky::cycle_length(World::isAdventureMode(), config.daylength),
              config.visitors ? "on" : "off",
              config.dwarves ? "on" : "off",
              config.burnout);
    const auto effect_status = [](bool enabled, bool ready, bool always = true) {
        return !enabled ? "off" : !ready ? "unavailable" : always ? "on" : "auto";
    };
    out.print("rain/snow {}, clouds {}, fog {}, fireflies {}, water {}\n",
              effect_status(config.rain, sdl_precip_ready, config.rain_always),
              effect_status(config.clouds, sdl_clouds_ready),
              effect_status(config.fog, sdl_clouds_ready, config.fog_always),
              effect_status(config.fireflies, sdl_precip_ready),
              effect_status(config.water, sdl_water_ready && !water_failed));
    if (rain_paused())
        out.print("our rain and snow are paused: {} draws them\n", weather_mods::names().rain);
    if (fog_paused())
        out.print("our outdoor fog is paused: {} draws it\n", weather_mods::names().fog);
    if (is_enabled) {
        out.print("map update: last {:.1f} ms, worst {:.1f} ms since the last report\n",
                  last_build_ms, worst_build_ms);
        out.print("peak map read {:.1f} ms, worker {:.1f} ms, core wait {:.1f} ms ({} timeouts)\n",
                  worst_read_ms, worst_compose_ms, worst_wait_ms, wait_timeouts);
        worst_build_ms = worst_read_ms = worst_compose_ms = worst_wait_ms = 0;
        wait_timeouts = 0;
    }
    return CR_OK;
}

int lightPanel(lua_State *L) {
    if (!is_enabled || !Maps::IsValid() || !World::isFortressMode() || !World::IsSiteLoaded())
        return 0;
    auto *b = strict_virtual_cast<df::building_workshopst>(Gui::getAnyBuilding(Core::getTopViewscreen()));
    if (!b || b->id != luaL_checkinteger(L, 1) || b->type != df::workshop_type::Custom ||
        b->getBuildStage() < b->getMaxBuildStage())
        return 0;
    const auto kind = map_reader::fixture_kind(b);
    if (kind == fixtures::KINDS)
        return 0;

    const std::string op = luaL_checkstring(L, 2);
    if (op == "cover") {
        auto rect = [L](int i) -> LightCover::Rect {
            return {int(luaL_checkinteger(L, i)), int(luaL_checkinteger(L, i+1)),
                    int(luaL_checkinteger(L, i+2)), int(luaL_checkinteger(L, i+3))};
        };
        light_cover = {b->id, rect(3), rect(7)};
        return 0;
    }
    const auto base = fixtures::defaults(kind);
    auto current = gameplay::controls(b->id, kind);
    const char *error = nullptr;
    if (op != "read" && op != "stock") {
        auto next = current;
        if (op == "toggle")
            next.on = !next.on;
        else if (op == "reset")
            next = base;
        else {
            const auto value = luaL_checkinteger(L, 3);
            if (op == "intensity" && value >= 10 && value <= 150)
                next.intensity = static_cast<int>(value);
            else if (op == "size" && value >= 40 && value <= 200)
                next.size = static_cast<int>(value);
            else if (op == "colour" && value >= 1 && value <= 9 && value != 5)
                next.colour = static_cast<fixtures::Colour>(value - 1);
            else
                return 0;
        }
        if (gameplay::set_controls(b->id, kind, next)) {
            current = next;
            invalidate_lighting();
            request_redraw();
        } else {
            static const char *missing[] = {"", "No spare copper", "No spare iron", "No spare tin", "",
                "No spare gold", "No spare zinc", "No spare nickel", "No spare silver"};
            error = fixtures::needs_bar(current.colour, next.colour)
                ? missing[static_cast<int>(next.colour)] : "Could not save light settings.";
        }
    }
    lua_newtable(L);
    Lua::SetField(L, current.on, -1, "on");
    Lua::SetField(L, current.intensity, -1, "intensity");
    Lua::SetField(L, current.size, -1, "size");
    Lua::SetField(L, static_cast<int>(current.colour)+1, -1, "colour");
    Lua::SetField(L, static_cast<int>(base.colour)+1, -1, "base");
    if (error) {
        lua_pushstring(L, error);
        lua_setfield(L, -2, "error");
    }
    if (op == "stock") {
        lua_newtable(L);
        for (int i = 1; i <= static_cast<int>(fixtures::Colour::White); ++i) {
            lua_pushboolean(L, gameplay::has_bar(static_cast<fixtures::Colour>(i)));
            lua_rawseti(L, -2, i+1);
        }
        lua_setfield(L, -2, "stock");
    }
    return 1;
}

// ---- Lights from other mods (docs/MOD-LIGHTS.md) ------------------------------
// Published: other authors' scripts call these, so names, arguments and results
// must stay as they are. Add new options as optional fields and raise the version.

constexpr int MOD_LIGHTS_VERSION = 1;

std::string check_name(lua_State *L, int arg) {
    const std::string name = luaL_checkstring(L, arg);
    luaL_argcheck(L, !name.empty() && name.size() <= 100, arg, "expected 1 to 100 characters");
    return name;
}

double number_field(lua_State *L, int table, const char *name, std::optional<double> fallback) {
    lua_getfield(L, table, name);
    if (lua_isnil(L, -1) && fallback) {
        lua_pop(L, 1);
        return *fallback;
    }
    int is_number = 0;
    const double value = lua_tonumberx(L, -1, &is_number);
    if (!is_number)
        luaL_error(L, "dflight: '%s' must be a number", name);
    lua_pop(L, 1);
    return value;
}

int modLightsVersion(lua_State *L) {
    lua_pushinteger(L, MOD_LIGHTS_VERSION);
    return 1;
}

// setModLight(mod, id, {x, y, z, color={r, g, b}, strength, radius, flicker})
int setModLight(lua_State *L) {
    luaL_checktype(L, 3, LUA_TTABLE);
    lua_settop(L, 3);
    const double x = number_field(L, 3, "x", {}), y = number_field(L, 3, "y", {}),
                 z = number_field(L, 3, "z", {});
    light::Rgb color = light::AMBER;
    if (lua_getfield(L, 3, "color") != LUA_TNIL) {
        luaL_checktype(L, -1, LUA_TTABLE);
        float *channels[] = {&color.r, &color.g, &color.b};
        for (int i = 0; i < 3; ++i) {
            lua_rawgeti(L, 4, i + 1);
            int is_number = 0;
            *channels[i] = static_cast<float>(lua_tonumberx(L, -1, &is_number));
            if (!is_number)
                luaL_error(L, "dflight: 'color' must hold three numbers");
            lua_pop(L, 1);
        }
    }
    const double strength = number_field(L, 3, "strength", 60.0);
    const double radius = number_field(L, 3, "radius", 4.0);
    lua_getfield(L, 3, "flicker");
    const bool flicker = lua_isnil(L, -1) || lua_toboolean(L, -1);
    const auto emitter = mod_lights::emitter(color, strength, radius, flicker);
    if (emitter.radius == 0)
        luaL_error(L, "dflight: color needs values from 0 to 1 (not all 0), strength 1 to %d, "
                      "radius 1 to %d", mod_lights::MAX_STRENGTH, mod_lights::MAX_RADIUS);

    const auto whole = [](double v) { return v >= 0 && v < 100000 && v == std::floor(v); };
    if (!Maps::IsValid() || !whole(x) || !whole(y) || !whole(z) ||
        !Maps::isValidTilePos(static_cast<int>(x), static_cast<int>(y), static_cast<int>(z))) {
        lua_pushboolean(L, false);
        lua_pushstring(L, "no such tile");
        return 2;
    }
    const auto result = other_lights.set(check_name(L, 1), check_name(L, 2),
        {static_cast<int>(x), static_cast<int>(y), static_cast<int>(z), emitter});
    if (result == mod_lights::Registry::Result::Full) {
        lua_pushboolean(L, false);
        lua_pushstring(L, "too many lights");
        return 2;
    }
    if (result == mod_lights::Registry::Result::Changed) {
        invalidate_lighting();
        request_redraw();
    }
    lua_pushboolean(L, true);
    return 1;
}

// removeModLight(mod, id): whether there was one.
int removeModLight(lua_State *L) {
    const bool removed = other_lights.remove(check_name(L, 1), check_name(L, 2));
    if (removed) {
        invalidate_lighting();
        request_redraw();
    }
    lua_pushboolean(L, removed);
    return 1;
}

// clearModLights(mod): how many went out.
int clearModLights(lua_State *L) {
    const auto count = other_lights.clear(check_name(L, 1));
    if (count) {
        invalidate_lighting();
        request_redraw();
    }
    lua_pushinteger(L, static_cast<lua_Integer>(count));
    return 1;
}

} // namespace

namespace {
// Tells one loaded map from the next; null without a map.
const void *current_map() {
    return Maps::IsValid() ? static_cast<const void *>(world->map.map_blocks.data()) : nullptr;
}
} // namespace

DFHACK_PLUGIN_LUA_COMMANDS {
    DFHACK_LUA_COMMAND(lightPanel),
    DFHACK_LUA_COMMAND(modLightsVersion),
    DFHACK_LUA_COMMAND(setModLight),
    DFHACK_LUA_COMMAND(removeModLight),
    DFHACK_LUA_COMMAND(clearModLights),
    DFHACK_LUA_END
};

DFhackCExport command_result plugin_save_site_data(color_ostream &) {
    gameplay::prune_controls();
    return CR_OK;
}

DFhackCExport command_result plugin_init(color_ostream &out, std::vector<PluginCommand> &commands) {
    cleanup.restart();
    commands.push_back(PluginCommand(
        "dflight",
        "Map lighting. Usage: enable dflight; disable dflight; dflight ambient <0-100>; "
        "dflight night <0-100>; dflight moon <on|off>; dflight fungi <on|off>; dflight glows <on|off>; dflight test; dflight glow [auto|d3d9|sdl|on|off]; dflight bounce <0-100>; "
        "dflight daynight <on|off>; dflight shadows <on|off>; dflight daylength <game days>; dflight time <0-1|auto>; dflight moonphase <0-27|auto>; "
        "dflight weather <clear|cloudy|rain|snow|fog|auto>; dflight glass <on|off>; dflight visitors <on|off>; "
        "dflight dwarves <on|off>; "
        "dflight <rain|fog> <on|off|auto>; dflight <clouds|fireflies|water> <on|off>; "
        "dflight burnout <on|off|days>; dflight fixtures; "
        "dflight testlight <stand|copper|iron|tin|[copper_|iron_|tin_]wall_{n,s,e,w}|chandelier|iron_chandelier|campfire|lantern> <x> <y> <z>; "
        "dflight testlight clear; dflight uninstall [lights]",
        dflight));
    const auto path =
        (Core::getInstance().getHackPath() / "data" / "dflight" / "chandelier.png").u8string();
    if (!sdl)
        chandelier_path.assign(path.begin(), path.end());
    if (!test_lights_map || test_lights_map != current_map())
        test_lights.clear();
    icons::init();
    if (!Lua::SafeCallString(out, Core::getInstance().getLuaState(), PANEL_MODULE,
                             0, 0, true, "@dflight-panel"))
        out.printerr("dflight: could not register the light panel\n");
    // A pinned module still has DFHack's SDL bindings. An in-flight draw
    // or queued resource release may still be reading them.
    if (!sdl) {
        if (!load_sdl(out)) {
            sdl = nullptr;
            return CR_FAILURE;
        }
        init_glow(out);
    }
    config_path = Core::getInstance().getConfigPath() / "dflight.conf";
    settings::Values initial;
    if (!settings::load(config_path, initial))
        out.printerr("dflight: could not read dfhack-config/dflight.conf\n");
#ifndef _WIN32
    // A shared config may have forced Direct3D on Windows.
    if (initial.backend == GlowBackend::D3D9)
        initial.backend = GlowBackend::Auto;
#endif
    apply_settings(initial);
    const auto marker = Core::getInstance().getHackPath() / "data" / "dflight" / "source.txt";
    if (config.enabled && !workshop::can_autostart(marker))
        out.print("dflight: Workshop source missing or invalid. Lighting is off. Check your subscription or use enable dflight.\n");
    else if (config.enabled)
        set_hook(out, true);
    // Last, so a failed load leaves no hook behind.
    if (!INTERPOSE_HOOK(menu_hook, logic).apply(true))
        out.printerr("dflight: could not install the build menu hook\n");
    return CR_OK;
}

DFhackCExport command_result plugin_enable(color_ostream &out, bool enable) {
    flames::restore();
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
    static bool reported_frame_failure = false;
    const bool failed = frame_failed.load();
    if (failed && !reported_frame_failure)
        out.printerr("dflight: could not draw the overlay. Cleared render caches. Try zooming in.\n");
    reported_frame_failure = failed;
    {
        std::lock_guard<std::mutex> lock(glow_error_mutex);
        if (!glow_error.empty()) {
            out.printerr("dflight: glow unavailable for this renderer: {}\n", glow_error);
            invalidate_lighting();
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
        static size_t last_count = 0;
        const bool valid = Maps::IsValid();
        if (valid && !map_loaded && !apply_renderer_hooks()) {
            out.printerr("dflight: could not install the lighting hooks\n");
            set_hook(out, false); // retry only on explicit enable
            return CR_OK;
        }
        if (valid && last_count != world->buildings.other.WORKSHOP_CUSTOM.size()) {
            last_count = world->buildings.other.WORKSHOP_CUSTOM.size();
            gameplay::prune_controls();
        }
        map_replaced = first_person_shown();
        if (!map_replaced)
            try_update_lighting();
        if (build_failed && !failure_reported) {
            out.printerr("dflight: could not build lighting. Try zooming in or disabling glow.\n");
            failure_reported = true;
        }
        build_failed = false;
    }
    // Redraw real-time effects even when the game clock is stopped.
    if (is_enabled && !test_pattern && !map_replaced) {
        const auto now = std::chrono::steady_clock::now();
        const auto s = current_snapshot();
        if (s && s->z == *window_z) {
            // Spores and breathing plants move slowly, so they need fewer frames.
            const bool particles = s->particles.weather_active();
            const bool animating = !s->particles.motes.empty() || particles || (s->atmosphere && s->atmosphere->active()) ||
                                   (s->water.has_water && !water_failed) ||
                                   (glow_on && !glow_failed && s->glow.animated());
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
        other_lights.reset();
        gameplay::reset_site();
        permissions::reset();
        conflicts::reset();
        weather_mods::reset();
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
    flames::restore();
    set_hook(out, false);
    // DFHack holds the core for viewscreen input, logic and frame preparation.
    INTERPOSE_HOOK(menu_hook, logic).remove();
    INTERPOSE_HOOK(fortress_hook, feed).remove();
    INTERPOSE_HOOK(fortress_hook, render).remove();
    icons::disable();
    gameplay::reset_site();
    // The library can stay in memory after this, and these would come back with it.
    // Test lights stay for plugin_init, which drops them if the map changed.
    test_lights_map = current_map();
    other_lights.reset();
    time_override.reset();
    moonphase_override.reset();
    weather_override.reset();
    test_pattern = false;
    glow_on = false;
    if ((render_used || INTERPOSE_HOOK(viewport_hook, update_full_viewport).is_applied() ||
         !cleanup.drained()) &&
        !release_render(true))
        return glow::pin_module() ? CR_OK : CR_FAILURE;
    sdl = nullptr;
    return CR_OK;
}
