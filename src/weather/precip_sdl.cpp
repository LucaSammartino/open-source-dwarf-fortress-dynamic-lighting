// df-lighting: SDL2 renderer for procedural rain, snow and fireflies.
// Uses two tiny procedural ARGB8888 atlases (blend + additive) and submits
// at most two SDL_RenderGeometry calls per frame, clipped to the map viewport.

#include "precip_sdl.h"

#include <SDL_render.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace precip_sdl {
namespace {

struct SdlFunctions {
    decltype(&SDL_CreateTexture) create_texture = nullptr;
    decltype(&SDL_DestroyTexture) destroy_texture = nullptr;
    decltype(&SDL_UpdateTexture) update_texture = nullptr;
    decltype(&SDL_SetTextureBlendMode) set_texture_blend = nullptr;
    decltype(&SDL_RenderGeometry) render_geometry = nullptr;
    decltype(&SDL_RenderIsClipEnabled) is_clip_enabled = nullptr;
    decltype(&SDL_RenderGetClipRect) get_clip_rect = nullptr;
    decltype(&SDL_RenderSetClipRect) set_clip_rect = nullptr;
    // Optional (SDL 2.0.12+).
    decltype(&SDL_SetTextureScaleMode) set_texture_scale = nullptr;
    bool loaded = false;
} sdl;

// Render-thread-only resources. Textures belong to the SDL_Renderer that created
// them; when DF replaces the renderer, SDL destroys the old textures with it.
struct Resources {
    SDL_Renderer *owner = nullptr;
    SDL_Texture *blend_tex = nullptr;
    SDL_Texture *add_tex = nullptr;
    bool failed = false;

    std::vector<precip::Particle> particles;
    std::vector<SDL_Vertex> blend_verts;
    std::vector<int> blend_idx;
    std::vector<SDL_Vertex> add_verts;
    std::vector<int> add_idx;
} res;

inline Uint8 to_byte(float v) {
    if (!(v > 0.0f))
        return 0u;
    if (v >= 1.0f)
        return 255u;
    return static_cast<Uint8>(v * 255.0f + 0.5f);
}

SDL_Texture *create_atlas(SDL_Renderer *renderer, int w, int h,
                          const std::vector<std::uint32_t> &pixels, SDL_BlendMode blend) {
    SDL_Texture *tex =
        sdl.create_texture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!tex)
        return nullptr;
    const int pitch = w * static_cast<int>(sizeof(std::uint32_t));
    if (sdl.update_texture(tex, nullptr, pixels.data(), pitch) != 0 ||
        sdl.set_texture_blend(tex, blend) != 0) {
        sdl.destroy_texture(tex);
        return nullptr;
    }
    if (sdl.set_texture_scale)
        sdl.set_texture_scale(tex, SDL_ScaleModeLinear);
    return tex;
}

// Makes the atlases the frame needs: weather uses one, spores also the additive.
bool ensure_textures(SDL_Renderer *renderer, bool blend, bool add) {
    if (res.owner != renderer) {
        // Former renderer went away along with its textures.
        res.owner = renderer;
        res.blend_tex = nullptr;
        res.add_tex = nullptr;
        res.failed = false;
    }
    if (res.failed)
        return false;
    std::vector<std::uint32_t> pixels;
    if (blend && !res.blend_tex) {
        precip::build_blend_atlas(pixels);
        res.blend_tex = create_atlas(renderer, precip::BLEND_ATLAS_W, precip::BLEND_ATLAS_H,
                                     pixels, SDL_BLENDMODE_BLEND);
        res.failed = res.blend_tex == nullptr;
    }
    if (add && !res.add_tex) {
        precip::build_add_atlas(pixels);
        res.add_tex = create_atlas(renderer, precip::ADD_ATLAS_W, precip::ADD_ATLAS_H, pixels,
                                   SDL_BLENDMODE_ADD);
        res.failed |= res.add_tex == nullptr;
    }
    return !res.failed;
}

inline void push_quad(std::vector<SDL_Vertex> &verts, std::vector<int> &idx, float x0, float y0,
                      float x1, float y1, float x2, float y2, float x3, float y3, float u0,
                      float v0, float u1, float v1, const SDL_Color &col) {
    const int base = static_cast<int>(verts.size());
    verts.push_back(SDL_Vertex{{x0, y0}, col, {u0, v0}});
    verts.push_back(SDL_Vertex{{x1, y1}, col, {u1, v0}});
    verts.push_back(SDL_Vertex{{x2, y2}, col, {u0, v1}});
    verts.push_back(SDL_Vertex{{x3, y3}, col, {u1, v1}});
    idx.push_back(base);
    idx.push_back(base + 1);
    idx.push_back(base + 3);
    idx.push_back(base);
    idx.push_back(base + 3);
    idx.push_back(base + 2);
}

} // namespace

bool init(Lookup lookup, void *user) {
    if (!lookup)
        return false;
    SdlFunctions loaded{};
#define BIND(field, name) \
    loaded.field = reinterpret_cast<decltype(loaded.field)>(lookup(#name, user)); \
    if (!loaded.field) return false;
    BIND(create_texture, SDL_CreateTexture);
    BIND(destroy_texture, SDL_DestroyTexture);
    BIND(update_texture, SDL_UpdateTexture);
    BIND(set_texture_blend, SDL_SetTextureBlendMode);
    BIND(render_geometry, SDL_RenderGeometry);
    BIND(is_clip_enabled, SDL_RenderIsClipEnabled);
    BIND(get_clip_rect, SDL_RenderGetClipRect);
    BIND(set_clip_rect, SDL_RenderSetClipRect);
#undef BIND
    loaded.set_texture_scale =
        reinterpret_cast<decltype(loaded.set_texture_scale)>(lookup("SDL_SetTextureScaleMode", user));
    loaded.loaded = true;
    sdl = loaded;
    return true;
}

void draw(SDL_Renderer *renderer, const precip::Field &field, const Viewport &vp, double seconds) {
    if (!sdl.loaded || !renderer || !field.active() || field.z != vp.world_z || vp.w <= 0 ||
        vp.h <= 0 || vp.tile_px <= 0)
        return;

    const bool weather = field.weather_active();
    const bool fireflies = field.conditions.weather == sky::WeatherKind::Clear;
    if (!ensure_textures(renderer, weather && !fireflies,
                         (weather && fireflies) || !field.motes.empty()))
        return;

    precip::generate(field, {vp.world_x, vp.world_y, vp.w, vp.h}, seconds, res.particles);
    if (res.particles.empty())
        return;

    // Clip strictly to the map rectangle, intersected with any active SDL clip rect.
    SDL_Rect clip{vp.screen_x, vp.screen_y, vp.w * vp.tile_px, vp.h * vp.tile_px};
    const bool was_clipped = sdl.is_clip_enabled(renderer) == SDL_TRUE;
    SDL_Rect before{};
    if (was_clipped) {
        sdl.get_clip_rect(renderer, &before);
        const int right = std::min(clip.x + clip.w, before.x + before.w);
        const int bottom = std::min(clip.y + clip.h, before.y + before.h);
        clip.x = std::max(clip.x, before.x);
        clip.y = std::max(clip.y, before.y);
        clip.w = right - clip.x;
        clip.h = bottom - clip.y;
        if (clip.w <= 0 || clip.h <= 0)
            return;
    }

    res.blend_verts.clear();
    res.blend_idx.clear();
    res.add_verts.clear();
    res.add_idx.clear();

    const float tile_f = static_cast<float>(vp.tile_px);
    const float ox = static_cast<float>(vp.screen_x);
    const float oy = static_cast<float>(vp.screen_y);
    const float wx0 = static_cast<float>(vp.world_x);
    const float wy0 = static_cast<float>(vp.world_y);
    const auto add_quad = [&](std::vector<SDL_Vertex> &verts, std::vector<int> &idx,
                              float x0, float y0, float x1, float y1, float x2, float y2,
                              float x3, float y3, float u0, float v0, float u1, float v1,
                              const SDL_Color &col, bool spore = false) {
        const int left = std::max(0, static_cast<int>(std::floor(
            (std::min({x0, x1, x2, x3}) - ox) / tile_f)));
        const int top = std::max(0, static_cast<int>(std::floor(
            (std::min({y0, y1, y2, y3}) - oy) / tile_f)));
        const int right = std::min(vp.w, static_cast<int>(std::ceil(
            (std::max({x0, x1, x2, x3}) - ox) / tile_f)));
        const int bottom = std::min(vp.h, static_cast<int>(std::ceil(
            (std::max({y0, y1, y2, y3}) - oy) / tile_f)));
        // The particle's centre is outdoors. Reject extents that would cross
        // into a roofed tile, including the halo and minimum pixel sizes.
        for (int y = top; y < bottom; ++y)
            for (int x = left; x < right; ++x)
                if (spore ? !(field.at(vp.world_x + x, vp.world_y + y) & precip::TILE_SEEN)
                          : !field.is_outdoor(vp.world_x + x, vp.world_y + y))
                    return;
        push_quad(verts, idx, x0, y0, x1, y1, x2, y2, x3, y3, u0, v0, u1, v1, col);
    };
    const auto add_axis_quad = [&](std::vector<SDL_Vertex> &verts, std::vector<int> &idx,
                                   float cx, float cy, float half_w, float half_h,
                                   float u0, float v0, float u1, float v1, const SDL_Color &col,
                                   bool spore = false) {
        add_quad(verts, idx, cx - half_w, cy - half_h, cx + half_w, cy - half_h,
                 cx - half_w, cy + half_h, cx + half_w, cy + half_h, u0, v0, u1, v1, col, spore);
    };

    constexpr float b_eps_u = 0.5f / static_cast<float>(precip::BLEND_ATLAS_W);
    constexpr float b_eps_v = 0.5f / static_cast<float>(precip::BLEND_ATLAS_H);
    constexpr float b_cell = 1.0f / static_cast<float>(precip::BLEND_CELLS);
    constexpr float a_eps_u = 0.5f / static_cast<float>(precip::ADD_ATLAS_W);
    constexpr float a_eps_v = 0.5f / static_cast<float>(precip::ADD_ATLAS_H);
    constexpr float a_cell = 1.0f / static_cast<float>(precip::ADD_CELLS);

    for (const precip::Particle &p : res.particles) {
        const float cx = ox + (p.wx - wx0) * tile_f;
        const float cy = oy + (p.wy - wy0) * tile_f;
        const SDL_Color col{to_byte(p.r), to_byte(p.g), to_byte(p.b), to_byte(p.a)};

        switch (p.kind) {
        case precip::Kind::RainStreak: {
            const float half_w = std::max(0.85f, p.width * tile_f * 0.5f);
            const float half_h = std::max(2.50f, p.height * tile_f * 0.5f);
            const float fx = p.dir_x * half_h;
            const float fy = p.dir_y * half_h;
            // Right-handed perpendicular in screen coordinates (+x right, +y down).
            const float rx = p.dir_y * half_w;
            const float ry = -p.dir_x * half_w;
            add_quad(res.blend_verts, res.blend_idx, cx - fx - rx, cy - fy - ry, cx - fx + rx,
                      cy - fy + ry, cx + fx - rx, cy + fy - ry, cx + fx + rx, cy + fy + ry,
                      b_eps_u, b_eps_v, b_cell - b_eps_u, 1.0f - b_eps_v, col);
            break;
        }
        case precip::Kind::RainSplash: {
            const float half_w = std::max(1.50f, p.width * tile_f * 0.5f);
            const float half_h = std::max(1.00f, p.height * tile_f * 0.5f);
            add_axis_quad(res.blend_verts, res.blend_idx, cx, cy, half_w, half_h,
                           b_cell + b_eps_u, b_eps_v, 2.0f * b_cell - b_eps_u, 1.0f - b_eps_v,
                           col);
            break;
        }
        case precip::Kind::SnowFlake: {
            const float half_w = std::max(1.10f, p.width * tile_f * 0.5f);
            const float half_h = std::max(1.10f, p.height * tile_f * 0.5f);
            add_axis_quad(res.blend_verts, res.blend_idx, cx, cy, half_w, half_h,
                           2.0f * b_cell + b_eps_u, b_eps_v, 1.0f - b_eps_u, 1.0f - b_eps_v, col);
            break;
        }
        case precip::Kind::MoteGlow:
        case precip::Kind::MoteCore: {
            const bool core = p.kind == precip::Kind::MoteCore;
            const float half = std::max(core ? 1.0f : 2.0f, p.width * tile_f * 0.5f);
            const float left = core ? a_cell : 0.0f;
            add_axis_quad(res.add_verts, res.add_idx, cx, cy, half, half, left + a_eps_u, a_eps_v,
                          left + a_cell - a_eps_u, 1.0f - a_eps_v, col, true);
            break;
        }
        case precip::Kind::FireflyGlow: {
            const float half_w = std::max(3.00f, p.width * tile_f * 0.5f);
            const float half_h = std::max(3.00f, p.height * tile_f * 0.5f);
            add_axis_quad(res.add_verts, res.add_idx, cx, cy, half_w, half_h, a_eps_u, a_eps_v,
                           a_cell - a_eps_u, 1.0f - a_eps_v, col);
            break;
        }
        case precip::Kind::FireflyCore: {
            const float half_w = std::max(1.25f, p.width * tile_f * 0.5f);
            const float half_h = std::max(1.25f, p.height * tile_f * 0.5f);
            add_axis_quad(res.add_verts, res.add_idx, cx, cy, half_w, half_h, a_cell + a_eps_u,
                           a_eps_v, 1.0f - a_eps_u, 1.0f - a_eps_v, col);
            break;
        }
        }
    }

    if (sdl.set_clip_rect(renderer, &clip) != 0)
        return;
    if (!res.blend_idx.empty()) {
        sdl.render_geometry(renderer, res.blend_tex, res.blend_verts.data(),
                            static_cast<int>(res.blend_verts.size()), res.blend_idx.data(),
                            static_cast<int>(res.blend_idx.size()));
    }
    if (!res.add_idx.empty()) {
        sdl.render_geometry(renderer, res.add_tex, res.add_verts.data(),
                            static_cast<int>(res.add_verts.size()), res.add_idx.data(),
                            static_cast<int>(res.add_idx.size()));
    }
    sdl.set_clip_rect(renderer, was_clipped ? &before : nullptr);
}

void release(SDL_Renderer *renderer) {
    if (sdl.loaded && renderer && renderer == res.owner) {
        if (res.blend_tex)
            sdl.destroy_texture(res.blend_tex);
        if (res.add_tex)
            sdl.destroy_texture(res.add_tex);
    }
    res.owner = nullptr;
    res.blend_tex = nullptr;
    res.add_tex = nullptr;
    res.failed = false;
    res.particles.clear();
    res.blend_verts.clear();
    res.blend_idx.clear();
    res.add_verts.clear();
    res.add_idx.clear();
}

} // namespace precip_sdl
