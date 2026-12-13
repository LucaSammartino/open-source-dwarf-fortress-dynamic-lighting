#include "sun_shadow_sdl.h"

#include <SDL_render.h>

#include <vector>

namespace sun_shadow_sdl {
namespace {

using sun_shadow::Rect;
using sun_shadow::SAMPLES;

struct {
    decltype(&SDL_CreateTexture) create = nullptr;
    decltype(&SDL_DestroyTexture) destroy = nullptr;
    decltype(&SDL_UpdateTexture) upload = nullptr;
    decltype(&SDL_SetTextureBlendMode) blend = nullptr;
    decltype(&SDL_SetTextureScaleMode) scale = nullptr;
    decltype(&SDL_GetRendererInfo) info = nullptr;
    decltype(&SDL_RenderCopy) copy = nullptr;
    decltype(&SDL_RenderGeometry) geometry = nullptr;
} sdl;

struct Page {
    Rect body; // world tiles drawn from this texture
    Rect data; // body with up to a tile of filtering margin on each side
    SDL_Texture *texture;
};

// Only the active renderer owns these textures. SDL destroys the textures
// along with the renderer when DF replaces it.
struct {
    SDL_Renderer *owner = nullptr;
    bool software = false;
    std::shared_ptr<const sun_shadow::Image> uploaded;
    std::vector<Page> pages;
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;
} resources;

bool update(SDL_Renderer *renderer, const std::shared_ptr<const sun_shadow::Image> &image) {
    if (resources.uploaded == image)
        return true;
    const Rect &view = image->view;
    if (!resources.uploaded || resources.uploaded->view.w != view.w ||
        resources.uploaded->view.h != view.h) {
        release(renderer);
        resources.owner = renderer;
        SDL_RendererInfo info{};
        if (sdl.info(renderer, &info) != 0)
            return false;
        resources.software = (info.flags & SDL_RENDERER_SOFTWARE) != 0;
        const int max_w = info.max_texture_width ? info.max_texture_width / SAMPLES : view.w;
        const int max_h = info.max_texture_height ? info.max_texture_height / SAMPLES : view.h;
        const int page_w = view.w <= max_w ? view.w : max_w - 2;
        const int page_h = view.h <= max_h ? view.h : max_h - 2;
        if (page_w <= 0 || page_h <= 0)
            return false;
        // Reserve before creating textures so recording a new page cannot throw.
        resources.pages.reserve(static_cast<std::size_t>((view.w + page_w - 1) / page_w) *
                                ((view.h + page_h - 1) / page_h));
        const Rect bounds{0, 0, view.w, view.h};
        for (int y = 0; y < view.h; y += page_h) {
            for (int x = 0; x < view.w; x += page_w) {
                const Rect body = sun_shadow::intersect(bounds, {x, y, page_w, page_h});
                const Rect data = sun_shadow::intersect(bounds, {x - 1, y - 1, body.w + 2, body.h + 2});
                auto *texture = sdl.create(renderer, SDL_PIXELFORMAT_ARGB8888,
                                           SDL_TEXTUREACCESS_STREAMING, data.w * SAMPLES,
                                           data.h * SAMPLES);
                if (texture)
                    resources.pages.push_back({body, data, texture});
                if (!texture || sdl.blend(texture, SDL_BLENDMODE_MOD) != 0 ||
                    sdl.scale(texture, SDL_ScaleModeLinear) != 0) {
                    release(renderer);
                    return false;
                }
            }
        }
    }
    resources.uploaded.reset();
    const int stride = view.w * SAMPLES;
    for (const auto &page : resources.pages) {
        const auto *pixels = image->pixels.data() +
            static_cast<std::size_t>(page.data.y * SAMPLES) * stride + page.data.x * SAMPLES;
        const int pitch = stride * static_cast<int>(sizeof(*pixels));
        if (sdl.upload(page.texture, nullptr, pixels, pitch) != 0) {
            release(renderer);
            return false;
        }
    }
    resources.uploaded = image;
    return true;
}

} // namespace

bool init(Lookup lookup, void *user) {
#define BIND(field, name) \
    sdl.field = reinterpret_cast<decltype(sdl.field)>(lookup(#name, user)); \
    if (!sdl.field) return false;
    BIND(create, SDL_CreateTexture);
    BIND(destroy, SDL_DestroyTexture);
    BIND(upload, SDL_UpdateTexture);
    BIND(blend, SDL_SetTextureBlendMode);
    BIND(scale, SDL_SetTextureScaleMode);
    BIND(info, SDL_GetRendererInfo);
    BIND(copy, SDL_RenderCopy);
    BIND(geometry, SDL_RenderGeometry);
#undef BIND
    return true;
}

void release(SDL_Renderer *renderer) {
    if (resources.owner && resources.owner == renderer)
        for (const auto &page : resources.pages)
            sdl.destroy(page.texture);
    resources.owner = nullptr;
    resources.uploaded.reset();
    resources.pages.clear();
}

void draw(SDL_Renderer *renderer, const std::shared_ptr<const sun_shadow::Image> &image,
          const Rect &map, int px, int py, int tile_px) {
    if (resources.owner != renderer || !image || image->pixels.empty())
        release(renderer);
    if (!image || image->pixels.empty() || !update(renderer, image))
        return;

    const auto world = [&](Rect r) {
        r.x += image->view.x;
        r.y += image->view.y;
        return r;
    };
    auto &vertices = resources.vertices;
    auto &indices = resources.indices;
    for (const auto &page : resources.pages) {
        const Rect shown = sun_shadow::intersect(world(page.body), map);
        if (shown.w <= 0 || shown.h <= 0)
            continue;
        const Rect data = world(page.data);
        vertices.clear();
        indices.clear();
        // Only submit outdoor receivers. The texture can filter across their
        // boundaries without bleeding onto wall tops or underground tiles.
        for (const Rect &receiver : image->receivers) {
            const Rect r = sun_shadow::intersect(receiver, shown);
            if (r.w <= 0 || r.h <= 0)
                continue;
            const SDL_Rect dst{px + (r.x - map.x) * tile_px, py + (r.y - map.y) * tile_px,
                               r.w * tile_px, r.h * tile_px};
            if (resources.software) {
                // SDL's software geometry path samples with nearest filtering.
                const SDL_Rect src{(r.x - data.x) * SAMPLES, (r.y - data.y) * SAMPLES,
                                   r.w * SAMPLES, r.h * SAMPLES};
                sdl.copy(renderer, page.texture, &src, &dst);
                continue;
            }
            const float x0 = static_cast<float>(dst.x), y0 = static_cast<float>(dst.y);
            const float x1 = x0 + dst.w, y1 = y0 + dst.h;
            const float u0 = static_cast<float>(r.x - data.x) / data.w;
            const float v0 = static_cast<float>(r.y - data.y) / data.h;
            const float u1 = static_cast<float>(r.x + r.w - data.x) / data.w;
            const float v1 = static_cast<float>(r.y + r.h - data.y) / data.h;
            constexpr SDL_Color white{255, 255, 255, 255};
            const int i = static_cast<int>(vertices.size());
            vertices.insert(vertices.end(), {{{x0, y0}, white, {u0, v0}}, {{x1, y0}, white, {u1, v0}},
                                             {{x0, y1}, white, {u0, v1}}, {{x1, y1}, white, {u1, v1}}});
            indices.insert(indices.end(), {i, i + 1, i + 3, i, i + 3, i + 2});
        }
        if (!indices.empty())
            sdl.geometry(renderer, page.texture, vertices.data(), static_cast<int>(vertices.size()),
                         indices.data(), static_cast<int>(indices.size()));
    }
}

} // namespace sun_shadow_sdl
