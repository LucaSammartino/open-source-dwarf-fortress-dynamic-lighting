// df-lighting: SDL2 low-resolution streaming texture passes for drifting cloud
// shadows (SDL_BLENDMODE_MOD) and light-thinned fog/mist (SDL_BLENDMODE_BLEND).
// All SDL2 functions are looked up at run time via Lookup.

#include "clouds_sdl.h"

#include <SDL_render.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace clouds_sdl {
namespace {

struct SdlFunctions {
    decltype(&SDL_CreateTexture) create = nullptr;
    decltype(&SDL_DestroyTexture) destroy = nullptr;
    decltype(&SDL_UpdateTexture) upload = nullptr;
    decltype(&SDL_SetTextureBlendMode) blend = nullptr;
    decltype(&SDL_RenderCopy) copy = nullptr;
    decltype(&SDL_RenderGeometry) geometry = nullptr;

    // Optional: linear filtering and renderer texture-size query.
    decltype(&SDL_SetTextureScaleMode) scale = nullptr;
    decltype(&SDL_GetRendererInfo) info = nullptr;

    bool loaded = false;
} fn;

struct Layer {
    SDL_Texture *tex = nullptr;
    int tex_w = 0, tex_h = 0;
    std::shared_ptr<const clouds::Scene> scene;
    clouds::Rect region{};
    std::int64_t step = 0;
    int samples = 1; // texels per tile (clouds only)
    bool valid = false;
    std::vector<std::uint32_t> pixels;
};

// Render thread only. Textures belong to `owner`; if DF replaces the renderer,
// SDL destroys the former renderer's textures along with it.
struct Resources {
    SDL_Renderer *owner = nullptr;
    int max_tex_w = 2048;
    int max_tex_h = 2048;
    bool software = false;
    Layer clouds;
    Layer fog;
    clouds::FogField fog_field;
    std::shared_ptr<const clouds::Scene> fog_field_scene;
    clouds::Rect fog_field_region{};
    bool fog_field_valid = false;
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;
} res;

int round_up_32(int n) {
    return (n + 31) & ~31;
}

void destroy_layer(SDL_Renderer *renderer, Layer &layer) {
    if (fn.loaded && renderer && renderer == res.owner && layer.tex)
        fn.destroy(layer.tex);
    layer.tex = nullptr;
    layer.tex_w = 0;
    layer.tex_h = 0;
    layer.scene.reset();
    layer.region = {};
    layer.step = 0;
    layer.valid = false;
}

void sync_renderer(SDL_Renderer *renderer) {
    if (res.owner == renderer)
        return;
    // Former renderer has gone and took its textures with it.
    res.owner = renderer;
    res.max_tex_w = 2048;
    res.max_tex_h = 2048;
    res.software = false;
    res.clouds.tex = nullptr;
    res.clouds.tex_w = res.clouds.tex_h = 0;
    res.clouds.scene.reset();
    res.clouds.valid = false;
    res.fog.tex = nullptr;
    res.fog.tex_w = res.fog.tex_h = 0;
    res.fog.scene.reset();
    res.fog.valid = false;
    res.fog_field_scene.reset();
    res.fog_field_valid = false;

    if (fn.info) {
        SDL_RendererInfo info{};
        if (fn.info(renderer, &info) == 0) {
            res.software = (info.flags & SDL_RENDERER_SOFTWARE) != 0;
            if (info.max_texture_width > 0)
                res.max_tex_w = info.max_texture_width;
            else
                res.max_tex_w = 4096;
            if (info.max_texture_height > 0)
                res.max_tex_h = info.max_texture_height;
            else
                res.max_tex_h = 4096;
        }
    }
}

bool ensure_texture(SDL_Renderer *renderer, Layer &layer, int need_w, int need_h,
                    SDL_BlendMode mode, bool &recreated) {
    recreated = false;
    const bool too_small = !layer.tex || need_w > layer.tex_w || need_h > layer.tex_h;
    const bool much_larger =
        layer.tex && ((need_w * 2 < layer.tex_w && layer.tex_w > 128) ||
                      (need_h * 2 < layer.tex_h && layer.tex_h > 128));
    if (!too_small && !much_larger)
        return true;

    destroy_layer(renderer, layer);
    const int alloc_w = std::min(res.max_tex_w, round_up_32(need_w));
    const int alloc_h = std::min(res.max_tex_h, round_up_32(need_h));
    if (alloc_w < need_w || alloc_h < need_h)
        return false;

    SDL_Texture *tex = fn.create(renderer, SDL_PIXELFORMAT_ARGB8888,
                                 SDL_TEXTUREACCESS_STREAMING, alloc_w, alloc_h);
    if (!tex)
        return false;
    if (fn.blend(tex, mode) != 0) {
        fn.destroy(tex);
        return false;
    }
    if (fn.scale)
        fn.scale(tex, SDL_ScaleModeLinear);

    layer.tex = tex;
    layer.tex_w = alloc_w;
    layer.tex_h = alloc_h;
    recreated = true;
    return true;
}

void draw_mask(SDL_Renderer *renderer, const Layer &layer, const std::vector<clouds::Rect> &mask,
               const clouds::Rect &map, const clouds::Rect &sub, int px, int py, int tile_px,
               int samples) {
    res.vertices.clear();
    res.indices.clear();
    const float inv_w = 1.0f / static_cast<float>(layer.tex_w);
    const float inv_h = 1.0f / static_cast<float>(layer.tex_h);
    constexpr SDL_Color white{255, 255, 255, 255};
    // Mask the destination as well as the texture. Linear filtering must not
    // spread fog or cloud shadows from the last outdoor texel into a room.
    for (const auto &rect : mask) {
        const auto r = clouds::intersect(rect, sub);
        if (r.w <= 0 || r.h <= 0)
            continue;
        const SDL_Rect src{(1 + r.x - sub.x) * samples, (1 + r.y - sub.y) * samples,
                           r.w * samples, r.h * samples};
        const SDL_Rect dst{px + (r.x - map.x) * tile_px, py + (r.y - map.y) * tile_px,
                           r.w * tile_px, r.h * tile_px};
        if (res.software) {
            fn.copy(renderer, layer.tex, &src, &dst);
            continue;
        }
        const auto x0 = static_cast<float>(dst.x), x1 = static_cast<float>(dst.x + dst.w);
        const auto y0 = static_cast<float>(dst.y), y1 = static_cast<float>(dst.y + dst.h);
        const float u0 = static_cast<float>(src.x) * inv_w;
        const float u1 = static_cast<float>(src.x + src.w) * inv_w;
        const float v0 = static_cast<float>(src.y) * inv_h;
        const float v1 = static_cast<float>(src.y + src.h) * inv_h;
        const int i = static_cast<int>(res.vertices.size());
        res.vertices.insert(res.vertices.end(), {{{x0, y0}, white, {u0, v0}},
                                                  {{x1, y0}, white, {u1, v0}},
                                                  {{x0, y1}, white, {u0, v1}},
                                                  {{x1, y1}, white, {u1, v1}}});
        res.indices.insert(res.indices.end(), {i, i + 1, i + 3, i, i + 3, i + 2});
    }
    if (!res.indices.empty())
        fn.geometry(renderer, layer.tex, res.vertices.data(), static_cast<int>(res.vertices.size()),
                    res.indices.data(), static_cast<int>(res.indices.size()));
}

void draw_cloud_subrect(SDL_Renderer *renderer, const std::shared_ptr<const clouds::Scene> &scene,
                        const clouds::Rect &map, const clouds::Rect &sub, int px, int py,
                        int tile_px, std::int64_t step, double step_sec, int samples) {
    // 1-tile world-aligned border on each side keeps linear filtering seamless
    // at viewport edges when scrolling.
    const clouds::Rect region{sub.x - 1, sub.y - 1, sub.w + 2, sub.h + 2};
    bool recreated = false;
    if (!ensure_texture(renderer, res.clouds, region.w * samples, region.h * samples,
                        SDL_BLENDMODE_MOD, recreated))
        return;

    // A change of sample rate resizes the texture or changes the region.
    const bool dirty = !res.clouds.valid || recreated || res.clouds.samples != samples ||
                       res.clouds.scene != scene ||
                       !(res.clouds.region == region) || res.clouds.step != step;
    if (dirty) {
        clouds::rasterize_clouds(*scene, region, step_sec, res.clouds.pixels, samples);
        const SDL_Rect upload_rect{0, 0, region.w * samples, region.h * samples};
        const int pitch = static_cast<int>(static_cast<std::size_t>(upload_rect.w) *
                                           sizeof(std::uint32_t));
        if (fn.upload(res.clouds.tex, &upload_rect, res.clouds.pixels.data(), pitch) != 0) {
            destroy_layer(renderer, res.clouds);
            return;
        }
        res.clouds.scene = scene;
        res.clouds.region = region;
        res.clouds.step = step;
        res.clouds.samples = samples;
        res.clouds.valid = true;
    }

    draw_mask(renderer, res.clouds, scene->cloud_rects, map, sub, px, py, tile_px, samples);
}

void draw_fog_subrect(SDL_Renderer *renderer, const std::shared_ptr<const clouds::Scene> &scene,
                      const clouds::Rect &map, const clouds::Rect &sub, int px, int py,
                      int tile_px, std::int64_t step, double step_sec) {
    const clouds::Rect region{sub.x - 1, sub.y - 1, sub.w + 2, sub.h + 2};
    bool recreated = false;
    if (!ensure_texture(renderer, res.fog, region.w, region.h, SDL_BLENDMODE_BLEND, recreated))
        return;

    const bool field_dirty = !res.fog_field_valid || res.fog_field_scene != scene ||
                             !(res.fog_field_region == region);
    if (field_dirty) {
        clouds::prepare_fog(*scene, region, res.fog_field);
        res.fog_field_scene = scene;
        res.fog_field_region = region;
        res.fog_field_valid = true;
    }

    const bool dirty = !res.fog.valid || recreated || field_dirty || res.fog.scene != scene ||
                       !(res.fog.region == region) || res.fog.step != step;
    if (dirty) {
        clouds::rasterize_fog(*scene, res.fog_field, step_sec, res.fog.pixels);
        const SDL_Rect upload_rect{0, 0, region.w, region.h};
        const int pitch = static_cast<int>(static_cast<std::size_t>(region.w) * sizeof(std::uint32_t));
        if (fn.upload(res.fog.tex, &upload_rect, res.fog.pixels.data(), pitch) != 0) {
            destroy_layer(renderer, res.fog);
            return;
        }
        res.fog.scene = scene;
        res.fog.region = region;
        res.fog.step = step;
        res.fog.valid = true;
    }

    draw_mask(renderer, res.fog, scene->fog_rects, map, sub, px, py, tile_px, 1);
}

} // namespace

bool init(Lookup lookup, void *user) {
    if (!lookup)
        return false;
    SdlFunctions loaded{};
#define BIND_REQ(field, name)                                                     \
    loaded.field = reinterpret_cast<decltype(loaded.field)>(lookup(#name, user)); \
    if (!loaded.field) return false;
#define BIND_OPT(field, name) \
    loaded.field = reinterpret_cast<decltype(loaded.field)>(lookup(#name, user));

    BIND_REQ(create, SDL_CreateTexture);
    BIND_REQ(destroy, SDL_DestroyTexture);
    BIND_REQ(upload, SDL_UpdateTexture);
    BIND_REQ(blend, SDL_SetTextureBlendMode);
    BIND_REQ(copy, SDL_RenderCopy);
    BIND_REQ(geometry, SDL_RenderGeometry);

    BIND_OPT(scale, SDL_SetTextureScaleMode);
    BIND_OPT(info, SDL_GetRendererInfo);

#undef BIND_REQ
#undef BIND_OPT
    loaded.loaded = true;
    fn = loaded;
    return true;
}

void draw_clouds(SDL_Renderer *renderer, const std::shared_ptr<const clouds::Scene> &scene,
                 const clouds::Rect &map, int px, int py, int tile_px, double seconds) {
    if (!fn.loaded || !renderer || map.w <= 0 || map.h <= 0 || tile_px <= 0)
        return;
    sync_renderer(renderer);
    if (!scene || !scene->clouds_active()) {
        destroy_layer(renderer, res.clouds);
        return;
    }

    const double safe_sec = std::isfinite(seconds) ? seconds : 0.0;
    const std::int64_t step = static_cast<std::int64_t>(std::floor(safe_sec * clouds::ANIM_HZ));
    const double step_sec = static_cast<double>(step) / clouds::ANIM_HZ;

    const int samples = clouds::cloud_samples(map.w, map.h);
    const int page_w = std::max(1, res.max_tex_w / samples - 2);
    const int page_h = std::max(1, res.max_tex_h / samples - 2);
    for (int y = 0; y < map.h; y += page_h) {
        const int h = std::min(page_h, map.h - y);
        for (int x = 0; x < map.w; x += page_w) {
            const int w = std::min(page_w, map.w - x);
            draw_cloud_subrect(renderer, scene, map, {map.x + x, map.y + y, w, h}, px, py,
                               tile_px, step, step_sec, samples);
        }
    }
}

void draw_fog(SDL_Renderer *renderer, const std::shared_ptr<const clouds::Scene> &scene,
              const clouds::Rect &map, int px, int py, int tile_px, double seconds) {
    if (!fn.loaded || !renderer || map.w <= 0 || map.h <= 0 || tile_px <= 0)
        return;
    sync_renderer(renderer);
    if (!scene || !scene->fog_active()) {
        destroy_layer(renderer, res.fog);
        res.fog_field_scene.reset();
        res.fog_field_valid = false;
        return;
    }

    const double safe_sec = std::isfinite(seconds) ? seconds : 0.0;
    const std::int64_t step = static_cast<std::int64_t>(std::floor(safe_sec * clouds::ANIM_HZ));
    const double step_sec = static_cast<double>(step) / clouds::ANIM_HZ;

    const int page_w = std::max(1, res.max_tex_w - 2);
    const int page_h = std::max(1, res.max_tex_h - 2);
    for (int y = 0; y < map.h; y += page_h) {
        const int h = std::min(page_h, map.h - y);
        for (int x = 0; x < map.w; x += page_w) {
            const int w = std::min(page_w, map.w - x);
            draw_fog_subrect(renderer, scene, map, {map.x + x, map.y + y, w, h}, px, py,
                             tile_px, step, step_sec);
        }
    }
}

void draw(SDL_Renderer *renderer, const std::shared_ptr<const clouds::Scene> &scene,
          const clouds::Rect &map, int px, int py, int tile_px, double seconds) {
    draw_clouds(renderer, scene, map, px, py, tile_px, seconds);
    draw_fog(renderer, scene, map, px, py, tile_px, seconds);
}

void release(SDL_Renderer *renderer) {
    destroy_layer(renderer, res.clouds);
    destroy_layer(renderer, res.fog);
    res.clouds.pixels.clear();
    res.fog.pixels.clear();
    res.fog_field = {};
    res.fog_field_scene.reset();
    res.fog_field_region = {};
    res.fog_field_valid = false;
    res.owner = nullptr;
}

} // namespace clouds_sdl
