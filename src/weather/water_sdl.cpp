// df-lighting: SDL2 streaming-texture water pass.
// All SDL2 functions are looked up at run time via the caller's Lookup callback.

#include "water_sdl.h"

#include <SDL_render.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace water_sdl {
namespace {

struct SdlFunctions {
    decltype(&SDL_CreateTexture) create_texture = nullptr;
    decltype(&SDL_DestroyTexture) destroy_texture = nullptr;
    decltype(&SDL_LockTexture) lock_texture = nullptr;
    decltype(&SDL_UnlockTexture) unlock_texture = nullptr;
    decltype(&SDL_SetTextureBlendMode) set_texture_blend = nullptr;
    decltype(&SDL_GetRendererInfo) get_renderer_info = nullptr;
    decltype(&SDL_RenderCopy) render_copy = nullptr;
    decltype(&SDL_RenderGeometry) render_geometry = nullptr;

    // Optional SDL2 helpers.
    decltype(&SDL_SetTextureScaleMode) set_texture_scale = nullptr;
    decltype(&SDL_GetError) get_error = nullptr;

    bool loaded = false;
} fn;

struct Resources {
    SDL_Renderer *owner = nullptr;
    bool software = false;
    int max_tex_w = 0;
    int max_tex_h = 0;

    SDL_Texture *mod_tex = nullptr;
    SDL_Texture *add_tex = nullptr;
    int tex_w = 0;
    int tex_h = 0;

    water::Frame frame;
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;

    bool cache_valid = false;
    int cached_step = -1;
    int cached_samples = 0;
    water::Rect cached_bounds{};
    std::shared_ptr<const water::Scene> cached_scene;
    std::shared_ptr<const std::vector<light::Rgb>> cached_light;
} res;

std::string sdl_err(const char *call) {
    if (fn.get_error) {
        const char *msg = fn.get_error();
        if (msg && msg[0] != '\0')
            return std::string(call) + ": " + msg;
    }
    return std::string(call) + " failed";
}

void clear_cache() {
    res.cache_valid = false;
    res.cached_step = -1;
    res.cached_bounds = {};
    res.cached_scene = {};
    res.cached_light.reset();
    res.frame = {};
    res.vertices.clear();
    res.indices.clear();
}

void destroy_textures(SDL_Renderer *renderer) {
    if (fn.loaded && renderer && renderer == res.owner) {
        if (res.mod_tex)
            fn.destroy_texture(res.mod_tex);
        if (res.add_tex)
            fn.destroy_texture(res.add_tex);
    }
    res.mod_tex = nullptr;
    res.add_tex = nullptr;
    res.tex_w = 0;
    res.tex_h = 0;
}

int round_tex_dim(int need, int limit) {
    int dim = ((need + 63) / 64) * 64;
    if (dim < 64)
        dim = 64;
    if (limit > 0 && dim > limit)
        dim = limit;
    return dim;
}

bool ensure_textures(SDL_Renderer *renderer, int need_w, int need_h, bool &recreated,
                     std::string &error) {
    recreated = false;
    const int want_w = round_tex_dim(need_w, res.max_tex_w);
    const int want_h = round_tex_dim(need_h, res.max_tex_h);
    const bool too_small = !res.mod_tex || !res.add_tex || need_w > res.tex_w || need_h > res.tex_h;
    const bool oversized = res.mod_tex && res.add_tex &&
                           ((res.tex_w > 256 && res.tex_w > 4 * want_w) ||
                            (res.tex_h > 256 && res.tex_h > 4 * want_h));
    if (!too_small && !oversized)
        return true;

    destroy_textures(renderer);
    SDL_Texture *mod = fn.create_texture(renderer, SDL_PIXELFORMAT_ARGB8888,
                                         SDL_TEXTUREACCESS_STREAMING, want_w, want_h);
    if (!mod) {
        error = sdl_err("SDL_CreateTexture(mod)");
        return false;
    }
    SDL_Texture *add = fn.create_texture(renderer, SDL_PIXELFORMAT_ARGB8888,
                                         SDL_TEXTUREACCESS_STREAMING, want_w, want_h);
    if (!add) {
        fn.destroy_texture(mod);
        error = sdl_err("SDL_CreateTexture(add)");
        return false;
    }
    if (fn.set_texture_blend(mod, SDL_BLENDMODE_MOD) != 0 ||
        fn.set_texture_blend(add, SDL_BLENDMODE_ADD) != 0) {
        fn.destroy_texture(mod);
        fn.destroy_texture(add);
        error = sdl_err("SDL_SetTextureBlendMode");
        return false;
    }
    if (fn.set_texture_scale) {
        fn.set_texture_scale(mod, SDL_ScaleModeLinear);
        fn.set_texture_scale(add, SDL_ScaleModeLinear);
    }

    res.mod_tex = mod;
    res.add_tex = add;
    res.tex_w = want_w;
    res.tex_h = want_h;
    recreated = true;
    return true;
}

bool upload_texture(SDL_Texture *tex, int width, int height,
                    const std::vector<std::uint32_t> &pixels, std::string &error) {
    const SDL_Rect rect{0, 0, width, height};
    void *raw = nullptr;
    int pitch = 0;
    if (fn.lock_texture(tex, &rect, &raw, &pitch) != 0) {
        error = sdl_err("SDL_LockTexture");
        return false;
    }
    const std::size_t dst_stride = static_cast<std::size_t>(pitch);
    const std::size_t row_bytes = static_cast<std::size_t>(width) * sizeof(std::uint32_t);
    for (int y = 0; y < height; ++y) {
        char *dst = static_cast<char *>(raw) + static_cast<std::size_t>(y) * dst_stride;
        const std::uint32_t *src =
            pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(width);
        std::memcpy(dst, src, row_bytes);
    }
    fn.unlock_texture(tex);
    return true;
}

bool render_page(SDL_Renderer *renderer, const water::Scene &scene, const water::Rect &page,
                 const water::Rect &map, int px, int py, int tile_px, int samples,
                 std::string &error) {
    if (res.software) {
        // SDL's software geometry path uses nearest sampling; SDL_RenderCopy honors linear mode.
        for (const water::Rect &wr : scene.water_rects) {
            const water::Rect vis = water::intersect(wr, page);
            if (vis.w <= 0 || vis.h <= 0)
                continue;
            const SDL_Rect src{1 + (vis.x - page.x) * samples, 1 + (vis.y - page.y) * samples,
                               vis.w * samples, vis.h * samples};
            const SDL_Rect dst{px + (scene.x0 + vis.x - map.x) * tile_px,
                               py + (scene.y0 + vis.y - map.y) * tile_px,
                               vis.w * tile_px,
                               vis.h * tile_px};
            if (fn.render_copy(renderer, res.mod_tex, &src, &dst) != 0) {
                error = sdl_err("SDL_RenderCopy(mod)");
                return false;
            }
            if (fn.render_copy(renderer, res.add_tex, &src, &dst) != 0) {
                error = sdl_err("SDL_RenderCopy(add)");
                return false;
            }
        }
        return true;
    }

    res.vertices.clear();
    res.indices.clear();
    const float inv_w = 1.0f / static_cast<float>(res.tex_w);
    const float inv_h = 1.0f / static_cast<float>(res.tex_h);
    constexpr SDL_Color white{255, 255, 255, 255};

    for (const water::Rect &wr : scene.water_rects) {
        const water::Rect vis = water::intersect(wr, page);
        if (vis.w <= 0 || vis.h <= 0)
            continue;
        const float x0 = static_cast<float>(px + (scene.x0 + vis.x - map.x) * tile_px);
        const float y0 = static_cast<float>(py + (scene.y0 + vis.y - map.y) * tile_px);
        const float x1 = x0 + static_cast<float>(vis.w * tile_px);
        const float y1 = y0 + static_cast<float>(vis.h * tile_px);

        const float u0 = static_cast<float>(1 + (vis.x - page.x) * samples) * inv_w;
        const float v0 = static_cast<float>(1 + (vis.y - page.y) * samples) * inv_h;
        const float u1 = static_cast<float>(1 + (vis.x + vis.w - page.x) * samples) * inv_w;
        const float v1 = static_cast<float>(1 + (vis.y + vis.h - page.y) * samples) * inv_h;

        const int base = static_cast<int>(res.vertices.size());
        res.vertices.push_back(SDL_Vertex{{x0, y0}, white, {u0, v0}});
        res.vertices.push_back(SDL_Vertex{{x1, y0}, white, {u1, v0}});
        res.vertices.push_back(SDL_Vertex{{x0, y1}, white, {u0, v1}});
        res.vertices.push_back(SDL_Vertex{{x1, y1}, white, {u1, v1}});
        res.indices.insert(res.indices.end(), {base, base + 1, base + 3, base, base + 3, base + 2});
    }

    if (res.indices.empty())
        return true;

    const int num_verts = static_cast<int>(res.vertices.size());
    const int num_idx = static_cast<int>(res.indices.size());
    if (fn.render_geometry(renderer, res.mod_tex, res.vertices.data(), num_verts,
                           res.indices.data(), num_idx) != 0) {
        error = sdl_err("SDL_RenderGeometry(mod)");
        return false;
    }
    if (fn.render_geometry(renderer, res.add_tex, res.vertices.data(), num_verts,
                           res.indices.data(), num_idx) != 0) {
        error = sdl_err("SDL_RenderGeometry(add)");
        return false;
    }
    return true;
}

} // namespace

bool init(Lookup lookup, void *user, std::string &error) {
    if (!lookup) {
        error = "missing SDL2 symbol lookup callback";
        return false;
    }
    SdlFunctions loaded{};
#define BIND_REQ(member, name)                                                     \
    loaded.member = reinterpret_cast<decltype(loaded.member)>(lookup(#name, user)); \
    if (!loaded.member) {                                                          \
        error = std::string("SDL2 lacks ") + #name;                                \
        return false;                                                              \
    }
#define BIND_OPT(member, name) \
    loaded.member = reinterpret_cast<decltype(loaded.member)>(lookup(#name, user));

    BIND_REQ(create_texture, SDL_CreateTexture);
    BIND_REQ(destroy_texture, SDL_DestroyTexture);
    BIND_REQ(lock_texture, SDL_LockTexture);
    BIND_REQ(unlock_texture, SDL_UnlockTexture);
    BIND_REQ(set_texture_blend, SDL_SetTextureBlendMode);
    BIND_REQ(get_renderer_info, SDL_GetRendererInfo);
    BIND_REQ(render_copy, SDL_RenderCopy);
    BIND_REQ(render_geometry, SDL_RenderGeometry);

    BIND_OPT(set_texture_scale, SDL_SetTextureScaleMode);
    BIND_OPT(get_error, SDL_GetError);

#undef BIND_REQ
#undef BIND_OPT
    loaded.loaded = true;
    fn = loaded;
    return true;
}

bool draw(SDL_Renderer *renderer, const std::shared_ptr<const water::Scene> &scene_ptr,
          const std::shared_ptr<const std::vector<light::Rgb>> &light_ptr, const water::Rect &map,
          int px, int py, int tile_px, float seconds, std::string &error) {
    if (!fn.loaded) {
        error = "SDL water renderer is not initialized";
        return false;
    }
    if (!renderer) {
        error = "no SDL renderer";
        return false;
    }
    if (!scene_ptr || !light_ptr || !scene_ptr->has_water || map.w <= 0 || map.h <= 0 || tile_px <= 0)
        return true;
    const auto &scene = *scene_ptr;
    const auto &tile_light = *light_ptr;

    const water::Rect local =
        water::intersect({map.x - scene.x0, map.y - scene.y0, map.w, map.h},
                         {0, 0, scene.w, scene.h});
    if (local.w <= 0 || local.h <= 0)
        return true;

    // Tighten to the visible water bounding box so small ponds do not upload full-screen textures.
    int bx0 = local.x + local.w;
    int by0 = local.y + local.h;
    int bx1 = local.x;
    int by1 = local.y;
    for (const water::Rect &wr : scene.water_rects) {
        const water::Rect vis = water::intersect(wr, local);
        if (vis.w <= 0 || vis.h <= 0)
            continue;
        bx0 = std::min(bx0, vis.x);
        by0 = std::min(by0, vis.y);
        bx1 = std::max(bx1, vis.x + vis.w);
        by1 = std::max(by1, vis.y + vis.h);
    }
    if (bx0 >= bx1 || by0 >= by1)
        return true;
    const water::Rect bounds{bx0, by0, bx1 - bx0, by1 - by0};

    // If DF replaced the SDL renderer, its old textures went with it.
    if (res.owner != renderer) {
        res.owner = renderer;
        res.mod_tex = nullptr;
        res.add_tex = nullptr;
        res.tex_w = 0;
        res.tex_h = 0;
        res.software = false;
        res.max_tex_w = 0;
        res.max_tex_h = 0;
        clear_cache();

        SDL_RendererInfo info{};
        if (fn.get_renderer_info(renderer, &info) == 0) {
            res.software = (info.flags & SDL_RENDERER_SOFTWARE) != 0;
            res.max_tex_w = info.max_texture_width > 0 ? info.max_texture_width : 0;
            res.max_tex_h = info.max_texture_height > 0 ? info.max_texture_height : 0;
        }
    }

    // The rate depends on zoom and viewport size, so scrolling along a shore
    // does not change it. A wide ocean has a bounded raster and upload cost.
    const int tiles = map.w * map.h;
    const int samples = tile_px >= 18 && tiles <= 8000 ? water::SAMPLES : tiles <= 16000 ? 2 : 1;
    if ((res.max_tex_w > 0 && res.max_tex_w < samples + 2) ||
        (res.max_tex_h > 0 && res.max_tex_h < samples + 2)) {
        error = "SDL renderer maximum texture size is too small";
        return false;
    }

    const int max_tiles_w =
        res.max_tex_w > 0 ? (res.max_tex_w - 2) / samples : bounds.w;
    const int max_tiles_h =
        res.max_tex_h > 0 ? (res.max_tex_h - 2) / samples : bounds.h;
    const bool single_page = bounds.w <= max_tiles_w && bounds.h <= max_tiles_h;

    const float wrapped_t = water::detail::wrap_time(seconds);
    const int anim_step = static_cast<int>(std::floor(wrapped_t * water::ANIM_HZ));
    const float t_step = static_cast<float>(anim_step) * water::ANIM_STEP_SEC;

    if (single_page) {
        const int need_w = bounds.w * samples + 2;
        const int need_h = bounds.h * samples + 2;
        bool recreated = false;
        if (!ensure_textures(renderer, need_w, need_h, recreated, error))
            return false;

        const bool dirty = !res.cache_valid || recreated || anim_step != res.cached_step ||
                           samples != res.cached_samples || !(bounds == res.cached_bounds) ||
                           (scene_ptr != res.cached_scene && !(scene == *res.cached_scene)) ||
                           (light_ptr != res.cached_light && tile_light != *res.cached_light);
        if (dirty) {
            water::rasterize(scene, tile_light, bounds.x, bounds.y, bounds.x + bounds.w,
                             bounds.y + bounds.h, t_step, res.frame, samples);
            if (!upload_texture(res.mod_tex, res.frame.width, res.frame.height,
                                res.frame.mod_pixels, error) ||
                !upload_texture(res.add_tex, res.frame.width, res.frame.height,
                                res.frame.add_pixels, error)) {
                res.cache_valid = false;
                return false;
            }
            res.cached_step = anim_step;
            res.cached_samples = samples;
            res.cached_bounds = bounds;
            res.cache_valid = true;
        }
        res.cached_scene = scene_ptr;
        res.cached_light = light_ptr;
        return render_page(renderer, scene, bounds, map, px, py, tile_px, samples, error);
    }

    // Multi-page fallback when visible water exceeds the renderer's maximum texture dimension.
    res.cache_valid = false;
    for (int py_tile = bounds.y; py_tile < bounds.y + bounds.h; py_tile += max_tiles_h) {
        const int ph = std::min(max_tiles_h, bounds.y + bounds.h - py_tile);
        for (int px_tile = bounds.x; px_tile < bounds.x + bounds.w; px_tile += max_tiles_w) {
            const int pw = std::min(max_tiles_w, bounds.x + bounds.w - px_tile);
            const water::Rect page{px_tile, py_tile, pw, ph};
            const int need_w = pw * samples + 2;
            const int need_h = ph * samples + 2;
            bool recreated = false;
            if (!ensure_textures(renderer, need_w, need_h, recreated, error))
                return false;
            water::rasterize(scene, tile_light, page.x, page.y, page.x + page.w,
                             page.y + page.h, t_step, res.frame, samples);
            if (!upload_texture(res.mod_tex, res.frame.width, res.frame.height,
                                res.frame.mod_pixels, error) ||
                !upload_texture(res.add_tex, res.frame.width, res.frame.height,
                                res.frame.add_pixels, error))
                return false;
            if (!render_page(renderer, scene, page, map, px, py, tile_px, samples, error))
                return false;
        }
    }
    return true;
}

void release(SDL_Renderer *renderer) {
    destroy_textures(renderer);
    res.owner = nullptr;
    res.software = false;
    res.max_tex_w = 0;
    res.max_tex_h = 0;
    clear_cache();
}

} // namespace water_sdl
