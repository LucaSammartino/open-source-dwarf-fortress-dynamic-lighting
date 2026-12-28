// df-lighting: CPU + SDL2 streaming-texture glow pass (no Direct3D required).
//
// Matches glow_shader.h + glow_d3d9.cpp on the CPU at 2x2 samples per tile
// (4 samples per tile), uploaded to SDL_TEXTUREACCESS_STREAMING textures and
// stretched over the map with linear filtering. All SDL2 functions are looked
// up at run time via the caller's Lookup callback.

#include "glow_sdl.h"

#include <SDL_render.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <vector>

namespace glow_sdl {
namespace {

constexpr float FLICKER_HZ = 20.0f;
constexpr float FLICKER_STEP_SEC = 1.0f / FLICKER_HZ;
constexpr float PULSE_HZ = 6.0f; // enough when only slowly breathing plants move
constexpr float SOURCE_RADIUS = 0.5f; // light source radius in tiles: penumbra width
constexpr int MAX_MARCH_STEPS = 28;

constexpr std::uint8_t FLAG_HIDDEN = 1u << 0;
constexpr std::uint8_t FLAG_SKY = 1u << 1;
constexpr std::uint8_t FLAG_WALL = 1u << 2;
constexpr std::uint8_t FLAG_FIRE = 1u << 3;
constexpr std::uint8_t FLAG_SOLID = 1u << 4;
constexpr std::uint8_t FLAG_HAS_OPEN_NB = 1u << 5;

struct SdlFunctions {
    decltype(&SDL_CreateTexture) create_texture = nullptr;
    decltype(&SDL_DestroyTexture) destroy_texture = nullptr;
    decltype(&SDL_LockTexture) lock_texture = nullptr;
    decltype(&SDL_UnlockTexture) unlock_texture = nullptr;
    decltype(&SDL_SetTextureBlendMode) set_texture_blend_mode = nullptr;
    decltype(&SDL_RenderCopy) render_copy = nullptr;
    decltype(&SDL_RenderIsClipEnabled) is_clip_enabled = nullptr;
    decltype(&SDL_RenderGetClipRect) get_clip_rect = nullptr;
    decltype(&SDL_RenderSetClipRect) set_clip_rect = nullptr;

    // Optional (present in SDL 2.0.6+ / 2.0.10+ / 2.0.12+).
    decltype(&SDL_SetTextureScaleMode) set_texture_scale_mode = nullptr;
    decltype(&SDL_RenderCopyF) render_copy_f = nullptr;
    decltype(&SDL_ComposeCustomBlendMode) compose_custom_blend = nullptr;
    decltype(&SDL_GetError) get_error = nullptr;

    bool loaded = false;
} fn;

inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline int clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline float smoothstep(float edge0, float edge1, float x) {
    const float t = clampf((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline std::uint32_t to_byte(float v) {
    if (v <= 0.0f)
        return 0u;
    if (v >= 1.0f)
        return 255u;
    return static_cast<std::uint32_t>(v * 255.0f + 0.5f);
}

inline std::uint32_t pack_argb(float r, float g, float b) {
    return 0xff000000u | (to_byte(r) << 16) | (to_byte(g) << 8) | to_byte(b);
}

inline float wall_fade(float d) {
    return 1.0f - smoothstep(0.1f, 0.8f, d);
}

// pow(x, 0.7) on [0, 1] for bounce light lift.
struct Pow07Lut {
    static constexpr int N = 256;
    float table[N + 1];

    Pow07Lut() {
        table[0] = 0.0f;
        for (int i = 1; i <= N; ++i)
            table[i] = std::pow(static_cast<float>(i) / static_cast<float>(N), 0.7f);
    }

    float eval(float x) const {
        if (x <= 0.0f)
            return 0.0f;
        if (x >= 1.0f)
            return 1.0f;
        const float f = x * static_cast<float>(N);
        const int i = static_cast<int>(f);
        return table[i] + (f - static_cast<float>(i)) * (table[i + 1] - table[i]);
    }
};

const Pow07Lut &pow07_lut() {
    static const Pow07Lut lut;
    return lut;
}

inline float hash2(int x, int y) {
    std::uint32_t h =
        static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return static_cast<float>(h & 0xffffu) * (1.0f / 65535.0f);
}

inline float value_noise(float x, float y) {
    const float fx = std::floor(x);
    const float fy = std::floor(y);
    const int ix = static_cast<int>(fx);
    const int iy = static_cast<int>(fy);
    float ux = x - fx;
    float uy = y - fy;
    ux = ux * ux * (3.0f - 2.0f * ux);
    uy = uy * uy * (3.0f - 2.0f * uy);
    const float a = hash2(ix, iy);
    const float b = hash2(ix + 1, iy);
    const float c = hash2(ix, iy + 1);
    const float d = hash2(ix + 1, iy + 1);
    const float top = a + ux * (b - a);
    const float bot = c + ux * (d - c);
    return top + uy * (bot - top);
}

// Per-sample light accumulator.
struct Accum {
    float t; // total strength
    float r; // accumulated red
    float g; // accumulated green
    float b; // accumulated blue
};

enum class TileVis { Dark, Lit, Partial };

// Geometry unpacked once per glow::Scene change.
struct SceneData {
    int w = 0, h = 0;
    int tw = 0, th = 0;
    int sdf_stride = 0;
    float max_fx = 0.0f, max_fy = 0.0f;
    bool has_shine = false;

    std::vector<std::uint8_t> sdf;      // (tw + 1) x (th + 1), signed distance byte
    std::vector<std::uint8_t> flags;    // w x h
    std::vector<std::uint8_t> shine;    // w x h
    std::vector<std::uint8_t> transmission; // 0 to 63 per tile
    std::vector<light::Pane> panes;
    std::vector<int> medium_count;      // summed-area grid, with a zero top and left border
    std::vector<std::uint8_t> chamfer;  // scratch for 2-pass distance transform
    std::vector<float> safe_d;          // w x h, conservative lower bound to nearest solid tile

    bool rebuild(const glow::Scene &scene) {
        w = scene.w;
        h = scene.h;
        tw = w * glow::SUB;
        th = h * glow::SUB;
        if (w <= 0 || h <= 0 ||
            scene.texels.size() != static_cast<size_t>(tw) * static_cast<size_t>(th)) {
            w = h = tw = th = 0;
            return false;
        }
        sdf_stride = tw + 1;
        max_fx = static_cast<float>(tw - 1);
        max_fy = static_cast<float>(th - 1);

        // Extract the R channel (signed distance) into a compact L2-friendly byte grid
        // with a duplicated 1-texel border on the right and bottom for branchless bilinear fetch.
        sdf.resize(static_cast<size_t>(sdf_stride) * static_cast<size_t>(th + 1));
        for (int y = 0; y < th; ++y) {
            const std::uint32_t *src = &scene.texels[static_cast<size_t>(y) * tw];
            std::uint8_t *dst = &sdf[static_cast<size_t>(y) * sdf_stride];
            for (int x = 0; x < tw; ++x)
                dst[x] = static_cast<std::uint8_t>((src[x] >> 16) & 255u);
            dst[tw] = dst[tw - 1];
        }
        std::memcpy(&sdf[static_cast<size_t>(th) * sdf_stride],
                    &sdf[static_cast<size_t>(th - 1) * sdf_stride],
                    static_cast<size_t>(sdf_stride));

        // Tile-level flags (G, B, A are identical across all SUB x SUB texels of a tile).
        const size_t tiles = static_cast<size_t>(w) * static_cast<size_t>(h);
        flags.resize(tiles);
        shine.resize(tiles);
        transmission.resize(tiles);
        panes.assign(scene.glass.empty() ? 0 : tiles, {});
        medium_count.assign((scene.has_medium || !panes.empty()) ? static_cast<size_t>(w + 1) * (h + 1) : 0, 0);
        chamfer.resize(tiles);
        has_shine = false;

        for (int y = 0; y < h; ++y) {
            const size_t tex_row = static_cast<size_t>(y * glow::SUB + 1) * tw;
            const size_t row = static_cast<size_t>(y) * w;
            int row_medium = 0;
            for (int x = 0; x < w; ++x) {
                const std::uint32_t tex = scene.texels[tex_row + static_cast<size_t>(x * glow::SUB + 1)];
                const std::uint32_t r = (tex >> 16) & 255u;
                const std::uint32_t g = (tex >> 8) & 255u;
                const std::uint32_t b = tex & 255u;
                const std::uint8_t a = static_cast<std::uint8_t>((tex >> 24) & 255u);

                std::uint8_t f = 0;
                const bool hidden = g >= 128u;
                const bool wall = !hidden && b > 191u;
                const bool solid = hidden || r < 128u;
                if (hidden)
                    f |= FLAG_HIDDEN;
                else if (g >= 64u)
                    f |= FLAG_SKY;
                if (wall)
                    f |= FLAG_WALL;
                else if (!hidden && b > 64u)
                    f |= FLAG_FIRE;
                if (solid)
                    f |= FLAG_SOLID;

                flags[row + x] = f;
                shine[row + x] = hidden ? 0u : a;
                transmission[row + x] = static_cast<std::uint8_t>(g & 63u);
                if (!medium_count.empty()) {
                    bool medium = transmission[row + x] < 63;
                    if (!panes.empty() && !hidden && !wall) {
                        const auto *src = &scene.texels[tex_row + x * glow::SUB];
                        auto &p = panes[row + x];
                        p.r = static_cast<std::uint8_t>(src[0] & 63);
                        p.g = static_cast<std::uint8_t>(src[1] & 63);
                        p.b = static_cast<std::uint8_t>(src[2] & 63);
                        medium |= p.r || p.g || p.b;
                    }
                    row_medium += !hidden && medium;
                    const size_t i = static_cast<size_t>(y + 1) * (w + 1) + x + 1;
                    medium_count[i] = medium_count[i - (w + 1)] + row_medium;
                }
                if (!hidden && a != 0u)
                    has_shine = true;
                chamfer[row + x] = solid ? 0u : 255u;
            }
        }

        // Mark walls that touch at least one open tile; buried rock can be skipped outright.
        for (int y = 0; y < h; ++y) {
            const size_t row = static_cast<size_t>(y) * w;
            for (int x = 0; x < w; ++x) {
                if (!(flags[row + x] & FLAG_WALL))
                    continue;
                bool touches_open = false;
                const int ny0 = std::max(0, y - 1);
                const int ny1 = std::min(h - 1, y + 1);
                const int nx0 = std::max(0, x - 1);
                const int nx1 = std::min(w - 1, x + 1);
                for (int ny = ny0; ny <= ny1 && !touches_open; ++ny) {
                    const size_t nrow = static_cast<size_t>(ny) * w;
                    for (int nx = nx0; nx <= nx1; ++nx) {
                        if (!(flags[nrow + nx] & FLAG_SOLID)) {
                            touches_open = true;
                            break;
                        }
                    }
                }
                if (touches_open)
                    flags[row + x] |= FLAG_HAS_OPEN_NB;
            }
        }

        // 2-pass 10-14 chamfer distance transform to solid tiles (outside snapshot is solid).
        for (int y = 0; y < h; ++y) {
            const size_t row = static_cast<size_t>(y) * w;
            for (int x = 0; x < w; ++x) {
                const size_t i = row + x;
                if (chamfer[i] == 0u)
                    continue;
                int best = chamfer[i];
                const int l = x > 0 ? chamfer[i - 1] : 0;
                const int u = y > 0 ? chamfer[i - w] : 0;
                const int ul = (x > 0 && y > 0) ? chamfer[i - w - 1] : 0;
                const int ur = (x + 1 < w && y > 0) ? chamfer[i - w + 1] : 0;
                best = std::min(best, l + 10);
                best = std::min(best, u + 10);
                best = std::min(best, ul + 14);
                best = std::min(best, ur + 14);
                chamfer[i] = static_cast<std::uint8_t>(std::min(best, 255));
            }
        }
        for (int y = h - 1; y >= 0; --y) {
            const size_t row = static_cast<size_t>(y) * w;
            for (int x = w - 1; x >= 0; --x) {
                const size_t i = row + x;
                if (chamfer[i] == 0u)
                    continue;
                int best = chamfer[i];
                const int r = x + 1 < w ? chamfer[i + 1] : 0;
                const int d = y + 1 < h ? chamfer[i + w] : 0;
                const int dr = (x + 1 < w && y + 1 < h) ? chamfer[i + w + 1] : 0;
                const int dl = (x > 0 && y + 1 < h) ? chamfer[i + w - 1] : 0;
                best = std::min(best, r + 10);
                best = std::min(best, d + 10);
                best = std::min(best, dr + 14);
                best = std::min(best, dl + 14);
                chamfer[i] = static_cast<std::uint8_t>(std::min(best, 255));
            }
        }

        // For any (dx, dy), 10*max + 4*min <= sqrt(116) * hypot(dx, dy) < 10.78 * D,
        // and any point in tile (x, y) is within sqrt(2) of tile-center distance D.
        // Thus chamfer * 0.0927 - 1.415 is a strict Euclidean lower bound from any
        // point inside tile (x, y) to any solid tile.
        safe_d.resize(tiles);
        for (size_t i = 0; i < tiles; ++i) {
            const float d = static_cast<float>(chamfer[i]) * 0.0927f - 1.415f;
            safe_d[i] = d > 0.0f ? d : 0.0f;
        }
        return true;
    }

    inline bool is_open_tile(int x, int y) const {
        return x >= 0 && y >= 0 && x < w && y < h &&
               (flags[static_cast<size_t>(y) * w + x] & FLAG_SOLID) == 0u;
    }

    // Bilinear lookup matching D3D9 Map sampler (D3DTEXF_LINEAR, D3DTADDRESS_CLAMP).
    inline float sample_sdf(float rx, float ry) const {
        float fx = rx * static_cast<float>(glow::SUB) - 0.5f;
        float fy = ry * static_cast<float>(glow::SUB) - 0.5f;
        if (fx < 0.0f)
            fx = 0.0f;
        else if (fx > max_fx)
            fx = max_fx;
        if (fy < 0.0f)
            fy = 0.0f;
        else if (fy > max_fy)
            fy = max_fy;
        const int x0 = static_cast<int>(fx);
        const int y0 = static_cast<int>(fy);
        const float tx = fx - static_cast<float>(x0);
        const float ty = fy - static_cast<float>(y0);
        const std::uint8_t *row0 = &sdf[static_cast<size_t>(y0) * sdf_stride + x0];
        const std::uint8_t *row1 = row0 + sdf_stride;
        const float r0 =
            static_cast<float>(row0[0]) + tx * static_cast<float>(row0[1] - row0[0]);
        const float r1 =
            static_cast<float>(row1[0]) + tx * static_cast<float>(row1[1] - row1[0]);
        const float r = r0 + ty * (r1 - r0);
        return r * (2.0f / 255.0f) - 1.0f;
    }

    // Matches visibility() in glow_shader.h, skipping wall-free regions via safe_d.
    float visibility(float px, float py, float dx, float dy, float len, float start) const {
        float vis = 1.0f;
        float t = start;
        const float slope = SOURCE_RADIUS / len;
        for (int i = 0; i < MAX_MARCH_STEPS && t < len && vis > 0.01f; ++i) {
            const float rx = px + dx * t;
            const float ry = py + dy * t;
            const int tx = clampi(static_cast<int>(rx), 0, w - 1);
            const int ty = clampi(static_cast<int>(ry), 0, h - 1);
            const float sd = safe_d[static_cast<size_t>(ty) * w + tx];
            if (sd > 0.6f) {
                // Strictly greater than max cone (0.54): vis is unchanged across the jump.
                t += sd;
                continue;
            }
            const float d = sample_sdf(rx, ry);
            const float cone = 0.04f + slope * t;
            if (d < cone) {
                const float v = (d + cone) / (2.0f * cone);
                if (v <= 0.0f)
                    return 0.0f;
                if (v < vis)
                    vis = v;
            }
            t += clampf(d, 0.12f, 1.0f);
        }
        return vis * vis * (3.0f - 2.0f * vis);
    }

    // Conservative tile-center ray test: classifies an open tile as fully lit,
    // fully shadowed, or needing per-sample soft-shadow rays.
    TileVis classify_tile_ray(float cx, float cy, float cdx, float cdy, float clen) const {
        if (clen < 0.5f)
            return TileVis::Partial;
        const float inv_len = 1.0f / clen;
        const float dx = cdx * inv_len;
        const float dy = cdy * inv_len;
        bool all_lit = true;
        float t = 0.03f;
        for (int i = 0; i < MAX_MARCH_STEPS && t < clen; ++i) {
            const float rx = cx + dx * t;
            const float ry = cy + dy * t;
            const int tx = clampi(static_cast<int>(rx), 0, w - 1);
            const int ty = clampi(static_cast<int>(ry), 0, h - 1);
            const float sd = safe_d[static_cast<size_t>(ty) * w + tx];
            if (sd > 0.6f) {
                // Midpoint distance during jump is >= sd - 0.5 * jump;
                // max(cone(u) + spread(u)) = 0.40 + 0.14 * u <= 0.54.
                const float jump = std::min(sd, clen - t);
                if (sd - 0.5f * jump <= 0.54f)
                    all_lit = false;
                t += jump;
                continue;
            }
            const float d = sample_sdf(rx, ry);
            const float u = t * inv_len;
            const float cone = 0.04f + SOURCE_RADIUS * u;
            // Distance from tile center to any 2x2 sub-sample center is hypot(0.25, 0.25) < 0.36.
            const float spread = (1.0f - u) * 0.36f;
            if (d < -(cone + spread + 0.12f))
                return TileVis::Dark;
            const float step = clampf(d, 0.12f, 1.0f);
            if (d - 0.5f * step <= cone + spread)
                all_lit = false;
            t += step;
        }
        return (all_lit && t >= clen) ? TileVis::Lit : TileVis::Partial;
    }
};

struct BounceSample {
    float r, g, b, a;
};

inline BounceSample read_bounce(const glow::Scene &scene, int x, int y) {
    if (x < 0 || y < 0 || x >= scene.w || y >= scene.h)
        return {0.0f, 0.0f, 0.0f, 0.0f};
    const std::uint32_t v = scene.bounce[static_cast<size_t>(y) * scene.w + x];
    if ((v & 0xff000000u) == 0u)
        return {0.0f, 0.0f, 0.0f, 0.0f};
    constexpr float inv = 1.0f / 255.0f;
    return {static_cast<float>((v >> 16) & 255u) * inv,
            static_cast<float>((v >> 8) & 255u) * inv,
            static_cast<float>(v & 255u) * inv, 1.0f};
}

// Compute the bounce brightening field for visible tiles [tx0, tx1) x [ty0, ty1).
// Matches bounce_light() in glow_shader.h; does not depend on flicker time.
void compute_bounce(const glow::Scene &scene, const SceneData &sd, int tx0, int ty0, int tx1,
                    int ty1, float bounce_strength, std::vector<std::uint32_t> &out) {
    const int sw = (tx1 - tx0) * SAMPLES;
    const int sh = (ty1 - ty0) * SAMPLES;
    out.assign(static_cast<size_t>(sw) * static_cast<size_t>(sh), 0xff000000u);
    const Pow07Lut &pow07 = pow07_lut();

    for (int ty = ty0; ty < ty1; ++ty) {
        const size_t flag_row = static_cast<size_t>(ty) * sd.w;
        const int out_y0 = (ty - ty0) * SAMPLES;
        for (int tx = tx0; tx < tx1; ++tx) {
            const std::uint8_t f = sd.flags[flag_row + tx];
            if ((f & (FLAG_HIDDEN | FLAG_SKY)) != 0u)
                continue;
            const bool wall = (f & FLAG_WALL) != 0u;
            if (wall && (f & FLAG_HAS_OPEN_NB) == 0u)
                continue;

            const int out_x0 = (tx - tx0) * SAMPLES;
            const BounceSample here = wall ? BounceSample{0, 0, 0, 0} : read_bounce(scene, tx, ty);

            for (int sy = 0; sy < SAMPLES; ++sy) {
                const int side_y = sy == 0 ? -1 : 1;
                const BounceSample ny = read_bounce(scene, tx, ty + side_y);
                std::uint32_t *row_out =
                    &out[static_cast<size_t>(out_y0 + sy) * sw + static_cast<size_t>(out_x0)];
                for (int sx = 0; sx < SAMPLES; ++sx) {
                    const int side_x = sx == 0 ? -1 : 1;
                    const BounceSample nx = read_bounce(scene, tx + side_x, ty);
                    const BounceSample nd = read_bounce(scene, tx + side_x, ty + side_y);

                    float br = 0.0f, bg = 0.0f, bb = 0.0f;
                    if (wall) {
                        // At 2x2 samples, |off| = 0.25 so reach = saturate(|off| * 2) = 0.5.
                        const float kx = nx.a * 0.5f;
                        const float ky = ny.a * 0.5f;
                        const float corner = nd.a * (1.0f - nx.a) * (1.0f - ny.a) * 0.5f;
                        br = std::max({nx.r * kx, ny.r * ky, nd.r * corner}) * 0.8f;
                        bg = std::max({nx.g * kx, ny.g * ky, nd.g * corner}) * 0.8f;
                        bb = std::max({nx.b * kx, ny.b * ky, nd.b * corner}) * 0.8f;
                    } else {
                        // Wall-aware bilinear at f = (0.25, 0.25).
                        const float wh = 0.5625f * here.a;
                        const float wx = 0.1875f * nx.a;
                        const float wy = 0.1875f * ny.a;
                        const float wd = 0.0625f * nd.a * std::max(nx.a, ny.a);
                        const float wsum = wh + wx + wy + wd;
                        if (wsum > 0.0f) {
                            const float inv_w = 1.0f / wsum;
                            br = (here.r * wh + nx.r * wx + ny.r * wy + nd.r * wd) * inv_w;
                            bg = (here.g * wh + nx.g * wx + ny.g * wy + nd.g * wd) * inv_w;
                            bb = (here.b * wh + nx.b * wx + ny.b * wy + nd.b * wd) * inv_w;
                        }
                    }

                    const float peak = std::max({br, bg, bb});
                    if (peak > 0.0f) {
                        float lifted = std::min(1.0f, pow07.eval(peak) * bounce_strength);
                        if (!wall)
                            lifted *= glow::crevice(sd.sample_sdf(tx + 0.25f + sx * 0.5f,
                                                                  ty + 0.25f + sy * 0.5f));
                        const float k = lifted / peak;
                        row_out[sx] = pack_argb(br * k, bg * k, bb * k);
                    }
                }
            }
        }
    }
}

void add_wall_light(const SceneData &sd, int tx, int ty, int tx0, int ty0, int sw, float lx,
                    float ly, float src_x, float src_y, float r_eff2, float inv_radius,
                    float intensity, float cr, float cg, float cb, std::vector<Accum> &acc) {
    const int tw_x = (src_x >= static_cast<float>(tx) + 0.5f) ? 1 : -1;
    const int tw_y = (src_y >= static_cast<float>(ty) + 0.5f) ? 1 : -1;
    const bool open_x = sd.is_open_tile(tx + tw_x, ty);
    const bool open_y = sd.is_open_tile(tx, ty + tw_y);
    const bool open_c = sd.is_open_tile(tx + tw_x, ty + tw_y);
    if (!open_x && !open_y && !open_c)
        return;

    // Precheck which of the 4 sub-samples lie within r_eff2 so we avoid unnecessary rays.
    float base_str[SAMPLES][SAMPLES];
    bool row_hit[SAMPLES] = {false, false};
    bool col_hit[SAMPLES] = {false, false};
    bool any_hit = false;
    for (int sy = 0; sy < SAMPLES; ++sy) {
        const float py = static_cast<float>(ty) + 0.25f + static_cast<float>(sy) * 0.5f;
        const float dy = ly - py;
        const float dy2 = dy * dy;
        for (int sx = 0; sx < SAMPLES; ++sx) {
            const float px = static_cast<float>(tx) + 0.25f + static_cast<float>(sx) * 0.5f;
            const float dx = lx - px;
            const float d2 = dx * dx + dy2;
            if (d2 >= r_eff2) {
                base_str[sy][sx] = 0.0f;
            } else {
                const float len = std::max(std::sqrt(d2), 0.001f);
                const float fall = 1.0f - len * inv_radius;
                base_str[sy][sx] = fall * fall * intensity;
                row_hit[sy] = true;
                col_hit[sx] = true;
                any_hit = true;
            }
        }
    }
    if (!any_hit)
        return;

    // Face 0 (horizontal) visibility depends only on sy; face 1 (vertical) only on sx.
    float vx[SAMPLES] = {0.0f, 0.0f};
    if (open_x) {
        const float qx = static_cast<float>(tx) + 0.5f + 0.6f * static_cast<float>(tw_x);
        for (int sy = 0; sy < SAMPLES; ++sy) {
            if (!row_hit[sy])
                continue;
            const float qy = static_cast<float>(ty) + 0.25f + static_cast<float>(sy) * 0.5f;
            const float to_x = src_x - qx;
            const float to_y = src_y - qy;
            const float far = std::max(std::sqrt(to_x * to_x + to_y * to_y), 0.001f);
            vx[sy] = sd.visibility(qx, qy, to_x / far, to_y / far, far, 0.0f);
        }
    }

    float vy[SAMPLES] = {0.0f, 0.0f};
    if (open_y) {
        const float qy = static_cast<float>(ty) + 0.5f + 0.6f * static_cast<float>(tw_y);
        for (int sx = 0; sx < SAMPLES; ++sx) {
            if (!col_hit[sx])
                continue;
            const float qx = static_cast<float>(tx) + 0.25f + static_cast<float>(sx) * 0.5f;
            const float to_x = src_x - qx;
            const float to_y = src_y - qy;
            const float far = std::max(std::sqrt(to_x * to_x + to_y * to_y), 0.001f);
            vy[sx] = sd.visibility(qx, qy, to_x / far, to_y / far, far, 0.0f);
        }
    }

    bool have_vc = false;
    float vc = 0.0f;
    const int out_x0 = (tx - tx0) * SAMPLES;
    const int out_y0 = (ty - ty0) * SAMPLES;

    for (int sy = 0; sy < SAMPLES; ++sy) {
        const float depth_y =
            tw_y > 0 ? (0.75f - static_cast<float>(sy) * 0.5f)
                     : (0.25f + static_cast<float>(sy) * 0.5f);
        const float fy = wall_fade(depth_y);
        Accum *row = &acc[static_cast<size_t>(out_y0 + sy) * sw + static_cast<size_t>(out_x0)];
        for (int sx = 0; sx < SAMPLES; ++sx) {
            if (base_str[sy][sx] <= 0.0f)
                continue;
            const float depth_x =
                tw_x > 0 ? (0.75f - static_cast<float>(sx) * 0.5f)
                         : (0.25f + static_cast<float>(sx) * 0.5f);
            float best = 0.0f;
            if (open_x)
                best = std::max(best, vx[sy] * wall_fade(depth_x));
            if (open_y)
                best = std::max(best, vy[sx] * fy);
            if (best == 0.0f && open_c) {
                const float d_corner = std::sqrt(depth_x * depth_x + depth_y * depth_y);
                const float fc = wall_fade(d_corner);
                if (fc > 0.0f) {
                    if (!have_vc) {
                        const float qx =
                            static_cast<float>(tx) + 0.5f + 0.6f * static_cast<float>(tw_x);
                        const float qy =
                            static_cast<float>(ty) + 0.5f + 0.6f * static_cast<float>(tw_y);
                        const float to_x = src_x - qx;
                        const float to_y = src_y - qy;
                        const float far = std::max(std::sqrt(to_x * to_x + to_y * to_y), 0.001f);
                        vc = sd.visibility(qx, qy, to_x / far, to_y / far, far, 0.0f);
                        have_vc = true;
                    }
                    best = vc * fc;
                }
            }
            if (best > 0.0f) {
                const float s = base_str[sy][sx] * best;
                row[sx].t += s;
                row[sx].r += s * cr;
                row[sx].g += s * cg;
                row[sx].b += s * cb;
            }
        }
    }
}

// Compute the additive glow texture for visible tiles [tx0, tx1) x [ty0, ty1).
// Matches ps_main() in glow_shader.h.
void compute_glow(const glow::Scene &scene, const SceneData &sd, int world_x0, int world_y0,
                  int tx0, int ty0, int tx1, int ty1, float t_sec,
                  const std::vector<std::uint32_t> *bounce_pixels, float bounce_add_scale,
                  std::vector<Accum> &acc, std::vector<std::uint32_t> &out) {
    const int sw = (tx1 - tx0) * SAMPLES;
    const int sh = (ty1 - ty0) * SAMPLES;
    const size_t total_samples = static_cast<size_t>(sw) * static_cast<size_t>(sh);
    acc.resize(total_samples);
    std::memset(acc.data(), 0, total_samples * sizeof(Accum));
    out.resize(total_samples);

    // Light-centric accumulation: each light visits only tiles within its effective circle.
    for (const glow::Light &l : scene.lights) {
        const glow::Frame frame = glow::animate(l, t_sec);
        const float lx = frame.x;
        const float ly = frame.y;
        const float radius = frame.radius;
        const float intensity = frame.intensity;
        if (radius <= 0.001f || intensity <= 0.002f)
            continue;

        const float min_fall = std::sqrt(0.002f / intensity);
        if (min_fall >= 1.0f)
            continue;
        const float r_eff = radius * (1.0f - min_fall);
        const float r_eff2 = r_eff * r_eff;
        const float inv_radius = 1.0f / radius;

        const int bx0 = std::max(tx0, static_cast<int>(std::floor(lx - r_eff)));
        const int bx1 = std::min(tx1, static_cast<int>(std::ceil(lx + r_eff)));
        const int by0 = std::max(ty0, static_cast<int>(std::floor(ly - r_eff)));
        const int by1 = std::min(ty1, static_cast<int>(std::ceil(ly + r_eff)));
        if (bx0 >= bx1 || by0 >= by1)
            continue;

        const float flx = std::floor(lx);
        const float fly = std::floor(ly);
        const float src_x = flx + clampf(lx - flx, 0.4f, 0.6f);
        const float src_y = fly + clampf(ly - fly, 0.4f, 0.6f);
        const int src_tx = clampi(static_cast<int>(flx), 0, sd.w - 1);
        const int src_ty = clampi(static_cast<int>(fly), 0, sd.h - 1);
        const float src_safe_d = sd.safe_d[static_cast<size_t>(src_ty) * sd.w + src_tx];
        // When the entire circle lies inside wall-free open space, skip all shadow tests.
        const bool all_open = src_safe_d >= r_eff + 0.75f;

        const float cr = frame.r;
        const float cg = frame.g;
        const float cb = frame.b;

        const auto count_medium = [&](int x, int y) {
            return sd.medium_count[static_cast<size_t>(y) * (sd.w + 1) + x];
        };
        const int mx0 = std::min(src_tx, bx0), mx1 = std::max(src_tx + 1, bx1);
        const int my0 = std::min(src_ty, by0), my1 = std::max(src_ty + 1, by1);
        const bool has_medium = !sd.medium_count.empty() &&
            count_medium(mx1, my1) - count_medium(mx0, my1) -
            count_medium(mx1, my0) + count_medium(mx0, my0) > 0;

        if (all_open && !has_medium) {
            const float ftx0 = static_cast<float>(tx0);
            const float fty0 = static_cast<float>(ty0);
            const float fsamp = static_cast<float>(SAMPLES);
            const int sy0 = std::max(0, static_cast<int>(std::floor((ly - r_eff - fty0) * fsamp)));
            const int sy1 = std::min(sh, static_cast<int>(std::ceil((ly + r_eff - fty0) * fsamp)));
            for (int sy = sy0; sy < sy1; ++sy) {
                const float py = fty0 + (static_cast<float>(sy) + 0.5f) * 0.5f;
                const float dy = ly - py;
                const float rem2 = r_eff2 - dy * dy;
                if (rem2 <= 0.0f)
                    continue;
                const float span = std::sqrt(rem2);
                const int sx0 =
                    std::max(0, static_cast<int>(std::floor((lx - span - ftx0) * fsamp)));
                const int sx1 =
                    std::min(sw, static_cast<int>(std::ceil((lx + span - ftx0) * fsamp)));
                Accum *row = &acc[static_cast<size_t>(sy) * sw];
                const float dy2 = dy * dy;
                for (int sx = sx0; sx < sx1; ++sx) {
                    const float px = ftx0 + (static_cast<float>(sx) + 0.5f) * 0.5f;
                    const float dx = lx - px;
                    const float d2 = dx * dx + dy2;
                    if (d2 >= r_eff2)
                        continue;
                    const float len = std::max(std::sqrt(d2), 0.001f);
                    const float fall = 1.0f - len * inv_radius;
                    const float s = fall * fall * intensity;
                    row[sx].t += s;
                    row[sx].r += s * cr;
                    row[sx].g += s * cg;
                    row[sx].b += s * cb;
                }
            }
            continue;
        }

        for (int ty = by0; ty < by1; ++ty) {
            const float fty = static_cast<float>(ty);
            const float dy_near =
                ly < fty ? (fty - ly) : (ly > fty + 1.0f ? ly - (fty + 1.0f) : 0.0f);
            const float rem2 = r_eff2 - dy_near * dy_near;
            if (rem2 <= 0.0f)
                continue;
            const float dx_span = std::sqrt(rem2);
            const int rx0 = std::max(bx0, static_cast<int>(std::floor(lx - dx_span)));
            const int rx1 = std::min(bx1, static_cast<int>(std::ceil(lx + dx_span)));
            const size_t flag_row = static_cast<size_t>(ty) * sd.w;
            const int out_y0 = (ty - ty0) * SAMPLES;

            for (int tx = rx0; tx < rx1; ++tx) {
                const std::uint8_t f = sd.flags[flag_row + tx];
                if ((f & FLAG_HIDDEN) != 0u)
                    continue;
                light::Rgb rgb{cr, cg, cb};
                float filtered = intensity;
                if (has_medium) {
                    int x = src_tx, y = src_ty;
                    const int dx = std::abs(tx - x), dy = -std::abs(ty - y);
                    const int sx = x < tx ? 1 : -1, sy = y < ty ? 1 : -1;
                    int err = dx + dy;
                    while (true) {
                        if (!sd.panes.empty()) {
                            const auto &p = sd.panes[static_cast<size_t>(y) * sd.w + x];
                            if (p.r || p.g || p.b)
                                rgb = p.filter(rgb);
                        }
                        filtered *= sd.transmission[static_cast<size_t>(y) * sd.w + x] / 63.0f;
                        if ((x == tx && y == ty) || filtered <= 0.002f)
                            break;
                        const int twice_err = 2 * err;
                        if (twice_err >= dy) { err += dy; x += sx; }
                        if (twice_err <= dx) { err += dx; y += sy; }
                    }
                    if (filtered <= 0.002f)
                        continue;
                }
                if ((f & FLAG_WALL) != 0u) {
                    if ((f & FLAG_HAS_OPEN_NB) != 0u) {
                        add_wall_light(sd, tx, ty, tx0, ty0, sw, lx, ly, src_x, src_y, r_eff2,
                                       inv_radius, filtered, rgb.r, rgb.g, rgb.b, acc);
                    }
                    continue;
                }

                // Open tile: try O(1) safe-distance shortcut, then single center ray.
                const float cx = static_cast<float>(tx) + 0.5f;
                const float cy = fty + 0.5f;
                const float c_dx = src_x - cx;
                const float c_dy = src_y - cy;
                const float c_len = std::sqrt(c_dx * c_dx + c_dy * c_dy);
                bool tile_lit = (sd.safe_d[flag_row + tx] >= c_len + 0.36f) ||
                                (src_safe_d >= c_len + 0.36f);
                if (!tile_lit) {
                    const TileVis tv = sd.classify_tile_ray(cx, cy, c_dx, c_dy, c_len);
                    if (tv == TileVis::Dark)
                        continue;
                    tile_lit = (tv == TileVis::Lit);
                }

                const int out_x0 = (tx - tx0) * SAMPLES;
                for (int sy = 0; sy < SAMPLES; ++sy) {
                    const float py = fty + 0.25f + static_cast<float>(sy) * 0.5f;
                    const float dy = ly - py;
                    const float dy2 = dy * dy;
                    Accum *row =
                        &acc[static_cast<size_t>(out_y0 + sy) * sw + static_cast<size_t>(out_x0)];
                    for (int sx = 0; sx < SAMPLES; ++sx) {
                        const float px = static_cast<float>(tx) + 0.25f + static_cast<float>(sx) * 0.5f;
                        const float dx = lx - px;
                        const float d2 = dx * dx + dy2;
                        if (d2 >= r_eff2)
                            continue;
                        const float len = std::max(std::sqrt(d2), 0.001f);
                        const float fall = 1.0f - len * inv_radius;
                        float s = fall * fall * filtered;
                        if (!tile_lit) {
                            const float to_x = src_x - px;
                            const float to_y = src_y - py;
                            const float far = std::max(std::sqrt(to_x * to_x + to_y * to_y), 0.001f);
                            s *= sd.visibility(px, py, to_x / far, to_y / far, far, 0.03f);
                            if (s <= 0.0f)
                                continue;
                        }
                        row[sx].t += s;
                        row[sx].r += s * rgb.r;
                        row[sx].g += s * rgb.g;
                        row[sx].b += s * rgb.b;
                    }
                }
            }
        }
    }

    // Tone-map, add bounce tint, self-shine on magma/fire, sky dim, dither and pack.
    const bool use_bounce =
        bounce_pixels != nullptr && bounce_pixels->size() == total_samples && bounce_add_scale > 0.0f;
    const float bounce_k = bounce_add_scale * (1.0f / 255.0f);
    const float w_off_x = static_cast<float>(world_x0);
    const float w_off_y = static_cast<float>(world_y0);

    for (int ty = ty0; ty < ty1; ++ty) {
        const size_t flag_row = static_cast<size_t>(ty) * sd.w;
        const int out_y0 = (ty - ty0) * SAMPLES;
        const int world_sy0 = (world_y0 + ty) * SAMPLES;
        for (int tx = tx0; tx < tx1; ++tx) {
            const std::uint8_t f = sd.flags[flag_row + tx];
            const int out_x0 = (tx - tx0) * SAMPLES;
            if ((f & FLAG_HIDDEN) != 0u) {
                for (int sy = 0; sy < SAMPLES; ++sy) {
                    std::uint32_t *dst =
                        &out[static_cast<size_t>(out_y0 + sy) * sw + static_cast<size_t>(out_x0)];
                    dst[0] = 0xff000000u;
                    dst[1] = 0xff000000u;
                }
                continue;
            }

            const bool wall = (f & FLAG_WALL) != 0u;
            const bool sky = (f & FLAG_SKY) != 0u;
            const std::uint8_t shine_u8 = sd.shine[flag_row + tx];
            const bool fire_tile = (f & FLAG_FIRE) != 0u;
            const float shine = static_cast<float>(shine_u8) * (1.0f / 255.0f);
            const int world_sx0 = (world_x0 + tx) * SAMPLES;

            for (int sy = 0; sy < SAMPLES; ++sy) {
                const size_t base =
                    static_cast<size_t>(out_y0 + sy) * sw + static_cast<size_t>(out_x0);
                for (int sx = 0; sx < SAMPLES; ++sx) {
                    const size_t idx = base + static_cast<size_t>(sx);
                    const Accum &a = acc[idx];
                    const std::uint32_t bf = use_bounce ? (*bounce_pixels)[idx] : 0xff000000u;
                    if (a.t <= 0.0f && (bf & 0x00ffffffu) == 0u && shine_u8 == 0u) {
                        out[idx] = 0xff000000u;
                        continue;
                    }

                    float r = 0.0f, g = 0.0f, b = 0.0f;
                    if (a.t > 0.0f) {
                        const float tone = 0.55f * glow::tone(a.t);
                        const float inv_t = 1.0f / a.t;
                        r = a.r * inv_t * tone;
                        g = a.g * inv_t * tone;
                        b = a.b * inv_t * tone;
                        if (wall) {
                            r *= 0.85f;
                            g *= 0.85f;
                            b *= 0.85f;
                        }
                    }

                    if ((bf & 0x00ffffffu) != 0u) {
                        r += static_cast<float>((bf >> 16) & 255u) * bounce_k;
                        g += static_cast<float>((bf >> 8) & 255u) * bounce_k;
                        b += static_cast<float>(bf & 255u) * bounce_k;
                    }

                    if (shine_u8 != 0u) {
                        const float wx =
                            static_cast<float>(tx) + 0.25f + static_cast<float>(sx) * 0.5f + w_off_x;
                        const float wy =
                            static_cast<float>(ty) + 0.25f + static_cast<float>(sy) * 0.5f + w_off_y;
                        const float st = t_sec * (fire_tile ? 3.0f : 0.7f);
                        const float n =
                            value_noise(wx * 1.7f + 0.6f * st, wy * 1.7f + 0.35f * st) * 0.6f +
                            value_noise(wx * 3.9f - 0.3f * st, wy * 3.9f - 0.8f * st) * 0.4f;
                        const float hot = shine * (0.45f + 1.1f * n * n);
                        auto rgb = fire_tile ? light::Rgb{0.50f, 0.34f, 0.12f}
                                             : light::Rgb{0.46f, 0.22f, 0.05f};
                        if (!sd.panes.empty())
                            rgb = sd.panes[flag_row + tx].filter(rgb);
                        r += rgb.r * hot;
                        g += rgb.g * hot;
                        b += rgb.b * hot;
                    }

                    if (sky) {
                        r *= scene.sky_dimming;
                        g *= scene.sky_dimming;
                        b *= scene.sky_dimming;
                    }

                    if (std::max({r, g, b}) >= 0.002f) {
                        const float noise =
                            glow::dither(static_cast<float>(world_sx0 + sx),
                                         static_cast<float>(world_sy0 + sy)) * (1.0f / 255.0f);
                        r += noise;
                        g += noise;
                        b += noise;
                    }

                    out[idx] = pack_argb(r, g, b);
                }
            }
        }
    }
}

// Render thread only.
struct Resources {
    SDL_Renderer *owner = nullptr;
    SDL_Texture *glow_tex = nullptr;
    int glow_tex_w = 0, glow_tex_h = 0;
    SDL_Texture *bounce_tex = nullptr;
    int bounce_tex_w = 0, bounce_tex_h = 0;
    bool bounce_blend_probed = false;
    bool bounce_blend_supported = false;

    SceneData scene_data;
    int cached_w = 0, cached_h = 0;
    std::vector<std::uint32_t> cached_texels;
    std::vector<glow::Light> cached_lights;
    std::vector<std::uint32_t> cached_bounce;
    int cached_world_x0 = 0, cached_world_y0 = 0;
    int cached_bounce_tx0 = 0, cached_bounce_ty0 = 0, cached_bounce_tx1 = 0, cached_bounce_ty1 = 0;
    int cached_glow_tx0 = 0, cached_glow_ty0 = 0, cached_glow_tx1 = 0, cached_glow_ty1 = 0;
    float cached_bounce_strength = -1.0f;
    bool cached_bouncing = false;
    bool cached_bounce_blend_used = false;
    int cached_flicker_step = 0;
    float cached_sky_dimming = 0;
    bool has_cached_bounce = false;
    bool has_cached_glow = false;

    std::vector<Accum> acc;
    std::vector<std::uint32_t> bounce_pixels;
    std::vector<std::uint32_t> glow_pixels;
} res;

std::string sdl_err(const char *what) {
    if (fn.get_error) {
        const char *msg = fn.get_error();
        if (msg && msg[0] != '\0')
            return std::string(what) + " failed: " + msg;
    }
    return std::string(what) + " failed";
}

int round_up_64(int n) {
    return (n + 63) & ~63;
}

bool setup_bounce_blend(SDL_Texture *tex) {
    if (!fn.compose_custom_blend)
        return false;
    // dstRGB = srcRGB * dstRGB + dstRGB = dstRGB * (1 + fill); dstA = dstA.
    const SDL_BlendMode mode = fn.compose_custom_blend(
        SDL_BLENDFACTOR_DST_COLOR, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD,
        SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
    if (fn.set_texture_blend_mode(tex, mode) == 0)
        return true;
    // Fallback for renderers requiring matching colour and alpha factors.
    const SDL_BlendMode sym = fn.compose_custom_blend(
        SDL_BLENDFACTOR_DST_COLOR, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD,
        SDL_BLENDFACTOR_DST_COLOR, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
    return fn.set_texture_blend_mode(tex, sym) == 0;
}

bool ensure_texture(SDL_Renderer *renderer, SDL_Texture *&tex, int &tex_w, int &tex_h, int need_w,
                    int need_h, bool is_bounce, bool &recreated, std::string &error) {
    recreated = false;
    const bool too_small = !tex || need_w > tex_w || need_h > tex_h;
    const bool much_larger =
        tex && ((need_w * 2 < tex_w && tex_w > 256) || (need_h * 2 < tex_h && tex_h > 256));
    if (!too_small && !much_larger)
        return true;

    if (tex) {
        fn.destroy_texture(tex);
        tex = nullptr;
        tex_w = tex_h = 0;
    }
    const int alloc_w = round_up_64(need_w);
    const int alloc_h = round_up_64(need_h);
    tex = fn.create_texture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                            alloc_w, alloc_h);
    if (!tex) {
        error = sdl_err("SDL_CreateTexture");
        return false;
    }
    if (fn.set_texture_scale_mode)
        fn.set_texture_scale_mode(tex, SDL_ScaleModeLinear);

    if (is_bounce) {
        const bool ok = setup_bounce_blend(tex);
        res.bounce_blend_probed = true;
        res.bounce_blend_supported = ok;
        if (!ok) {
            fn.destroy_texture(tex);
            tex = nullptr;
            tex_w = tex_h = 0;
            return true;
        }
    } else if (fn.set_texture_blend_mode(tex, SDL_BLENDMODE_ADD) != 0) {
        fn.destroy_texture(tex);
        tex = nullptr;
        error = sdl_err("SDL_SetTextureBlendMode");
        return false;
    }

    tex_w = alloc_w;
    tex_h = alloc_h;
    recreated = true;
    return true;
}

bool upload_texture(SDL_Texture *tex, int tex_w, int tex_h, int sw, int sh,
                    const std::vector<std::uint32_t> &pixels, std::string &error) {
    const int lock_w = std::min(tex_w, sw + 1);
    const int lock_h = std::min(tex_h, sh + 1);
    const SDL_Rect lock_rect{0, 0, lock_w, lock_h};
    void *raw = nullptr;
    int pitch = 0;
    if (fn.lock_texture(tex, &lock_rect, &raw, &pitch) != 0) {
        error = sdl_err("SDL_LockTexture");
        return false;
    }
    const size_t stride = static_cast<size_t>(pitch);
    const size_t row_bytes = static_cast<size_t>(sw) * sizeof(std::uint32_t);
    for (int y = 0; y < sh; ++y) {
        auto *dst = reinterpret_cast<std::uint32_t *>(static_cast<char *>(raw) +
                                                      static_cast<size_t>(y) * stride);
        std::memcpy(dst, &pixels[static_cast<size_t>(y) * sw], row_bytes);
        // Duplicate the right border texel so linear filtering never samples stale memory.
        if (lock_w > sw)
            dst[sw] = dst[sw - 1];
    }
    if (lock_h > sh) {
        const char *prev = static_cast<const char *>(raw) + static_cast<size_t>(sh - 1) * stride;
        char *dst = static_cast<char *>(raw) + static_cast<size_t>(sh) * stride;
        std::memcpy(dst, prev, static_cast<size_t>(lock_w) * sizeof(std::uint32_t));
    }
    fn.unlock_texture(tex);
    return true;
}

bool copy_texture(SDL_Renderer *renderer, SDL_Texture *tex, const SDL_Rect &src,
                  const SDL_FRect &dst, std::string &error) {
    int rc = 0;
    if (fn.render_copy_f) {
        rc = fn.render_copy_f(renderer, tex, &src, &dst);
    } else {
        const SDL_Rect idst{static_cast<int>(std::lround(dst.x)),
                            static_cast<int>(std::lround(dst.y)),
                            static_cast<int>(std::lround(dst.w)),
                            static_cast<int>(std::lround(dst.h))};
        rc = fn.render_copy(renderer, tex, &src, &idst);
    }
    if (rc != 0) {
        error = sdl_err("SDL_RenderCopy");
        return false;
    }
    return true;
}

void clear_cached_cpu() {
    res.scene_data = {};
    res.cached_w = res.cached_h = 0;
    res.cached_texels.clear();
    res.cached_lights.clear();
    res.cached_bounce.clear();
    res.cached_bounce_tx0 = res.cached_bounce_ty0 = res.cached_bounce_tx1 = res.cached_bounce_ty1 = 0;
    res.cached_glow_tx0 = res.cached_glow_ty0 = res.cached_glow_tx1 = res.cached_glow_ty1 = 0;
    res.cached_bounce_strength = -1.0f;
    res.cached_bouncing = false;
    res.cached_bounce_blend_used = false;
    res.has_cached_bounce = false;
    res.has_cached_glow = false;
    res.acc.clear();
    res.bounce_pixels.clear();
    res.glow_pixels.clear();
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
    BIND_REQ(set_texture_blend_mode, SDL_SetTextureBlendMode);
    BIND_REQ(render_copy, SDL_RenderCopy);
    BIND_REQ(is_clip_enabled, SDL_RenderIsClipEnabled);
    BIND_REQ(get_clip_rect, SDL_RenderGetClipRect);
    BIND_REQ(set_clip_rect, SDL_RenderSetClipRect);

    BIND_OPT(set_texture_scale_mode, SDL_SetTextureScaleMode);
    BIND_OPT(render_copy_f, SDL_RenderCopyF);
    BIND_OPT(compose_custom_blend, SDL_ComposeCustomBlendMode);
    BIND_OPT(get_error, SDL_GetError);

#undef BIND_REQ
#undef BIND_OPT
    loaded.loaded = true;
    fn = loaded;
    return true;
}

bool draw(SDL_Renderer *renderer, const glow::Scene &scene, int world_x0, int world_y0,
          const Quad &q, float seconds, std::string &error, float bounce) {
    if (!fn.loaded) {
        error = "SDL glow is not initialized";
        return false;
    }
    if (!renderer) {
        error = "no SDL renderer";
        return false;
    }
    if (scene.texels.empty() || scene.w <= 0 || scene.h <= 0 || q.right <= q.left ||
        q.bottom <= q.top || q.tile_right <= q.tile_left || q.tile_bottom <= q.tile_top)
        return true;

    const int tx0 = std::max(0, static_cast<int>(std::floor(q.tile_left)));
    const int ty0 = std::max(0, static_cast<int>(std::floor(q.tile_top)));
    const int tx1 = std::min(scene.w, static_cast<int>(std::ceil(q.tile_right)));
    const int ty1 = std::min(scene.h, static_cast<int>(std::ceil(q.tile_bottom)));
    if (tx0 >= tx1 || ty0 >= ty1)
        return true;

    const int sw = (tx1 - tx0) * SAMPLES;
    const int sh = (ty1 - ty0) * SAMPLES;

    // If the SDL renderer was replaced, its former textures went with it.
    if (res.owner != renderer) {
        res.owner = renderer;
        res.glow_tex = nullptr;
        res.glow_tex_w = res.glow_tex_h = 0;
        res.bounce_tex = nullptr;
        res.bounce_tex_w = res.bounce_tex_h = 0;
        res.bounce_blend_probed = false;
        res.bounce_blend_supported = false;
    }

    // Tier 1: unpack scene geometry only when the occluder map changes.
    const bool scene_changed =
        scene.w != res.cached_w || scene.h != res.cached_h || scene.texels != res.cached_texels;
    if (scene_changed) {
        if (!res.scene_data.rebuild(scene))
            return true;
        res.cached_w = scene.w;
        res.cached_h = scene.h;
        res.cached_texels = scene.texels;
        res.has_cached_bounce = false;
        res.has_cached_glow = false;
    }

    // Tier 2: bounce field (independent of flicker).
    const bool bouncing =
        bounce > 0.0f && scene.bounce.size() == static_cast<size_t>(scene.w) * scene.h;
    if (!bouncing && scene.lights.empty() && !res.scene_data.has_shine)
        return true;

    const float bounce_strength = bouncing ? std::min(1.3f, 2.0f * bounce) : 0.0f;

    bool bounce_tex_recreated = false;
    if (bouncing && (!res.bounce_blend_probed || res.bounce_blend_supported)) {
        if (!ensure_texture(renderer, res.bounce_tex, res.bounce_tex_w, res.bounce_tex_h, sw, sh,
                            true, bounce_tex_recreated, error))
            return false;
    }
    const bool use_bounce_pass = bouncing && res.bounce_blend_supported && res.bounce_tex != nullptr;

    const bool bounce_rect_changed = tx0 != res.cached_bounce_tx0 || ty0 != res.cached_bounce_ty0 ||
                                     tx1 != res.cached_bounce_tx1 || ty1 != res.cached_bounce_ty1;
    const bool bounce_cpu_dirty =
        !res.has_cached_bounce || scene_changed || bounce_rect_changed ||
        bouncing != res.cached_bouncing ||
        (bouncing && (bounce_strength != res.cached_bounce_strength ||
                      scene.bounce != res.cached_bounce));
    if (bounce_cpu_dirty) {
        if (bouncing) {
            compute_bounce(scene, res.scene_data, tx0, ty0, tx1, ty1, bounce_strength,
                           res.bounce_pixels);
            res.cached_bounce = scene.bounce;
        } else {
            res.bounce_pixels.clear();
            res.cached_bounce.clear();
        }
        res.cached_bouncing = bouncing;
        res.cached_bounce_strength = bounce_strength;
        res.cached_bounce_tx0 = tx0;
        res.cached_bounce_ty0 = ty0;
        res.cached_bounce_tx1 = tx1;
        res.cached_bounce_ty1 = ty1;
        res.has_cached_bounce = true;
    }
    if (use_bounce_pass && (bounce_cpu_dirty || bounce_tex_recreated)) {
        if (!upload_texture(res.bounce_tex, res.bounce_tex_w, res.bounce_tex_h, sw, sh,
                            res.bounce_pixels, error)) {
            res.has_cached_bounce = false;
            return false;
        }
    }

    // Tier 3: direct glow + self-shine (recomputed on frame data or flicker step change).
    bool glow_tex_recreated = false;
    if (!ensure_texture(renderer, res.glow_tex, res.glow_tex_w, res.glow_tex_h, sw, sh, false,
                        glow_tex_recreated, error))
        return false;

    const bool glow_rect_changed = tx0 != res.cached_glow_tx0 || ty0 != res.cached_glow_ty0 ||
                                   tx1 != res.cached_glow_tx1 || ty1 != res.cached_glow_ty1;
    const bool animated = scene.animated() || res.scene_data.has_shine;
    const bool flickering = res.scene_data.has_shine ||
        std::any_of(scene.lights.begin(), scene.lights.end(),
                    [](const glow::Light &l) { return !l.fungus; });
    const float rate = flickering ? FLICKER_HZ : PULSE_HZ;
    const int flicker_step = animated ? static_cast<int>(std::floor(seconds * rate)) : 0;
    const bool glow_cpu_dirty =
        !res.has_cached_glow || scene_changed || glow_rect_changed || bounce_cpu_dirty ||
        world_x0 != res.cached_world_x0 || world_y0 != res.cached_world_y0 ||
        scene.sky_dimming != res.cached_sky_dimming ||
        use_bounce_pass != res.cached_bounce_blend_used || scene.lights != res.cached_lights ||
        (animated && flicker_step != res.cached_flicker_step);

    if (glow_cpu_dirty) {
        // When custom brighten blending is unavailable (e.g. software renderer), boost the
        // additive fill slightly so bounce light still illuminates dark corridors.
        const float add_scale = !bouncing ? 0.0f : (use_bounce_pass ? 0.11f : 0.22f);
        const float t_sec = static_cast<float>(flicker_step) / rate;
        compute_glow(scene, res.scene_data, world_x0, world_y0, tx0, ty0, tx1, ty1, t_sec,
                     bouncing ? &res.bounce_pixels : nullptr, add_scale, res.acc, res.glow_pixels);
        res.cached_lights = scene.lights;
        res.cached_world_x0 = world_x0;
        res.cached_world_y0 = world_y0;
        res.cached_glow_tx0 = tx0;
        res.cached_glow_ty0 = ty0;
        res.cached_glow_tx1 = tx1;
        res.cached_glow_ty1 = ty1;
        res.cached_bounce_blend_used = use_bounce_pass;
        res.cached_flicker_step = flicker_step;
        res.cached_sky_dimming = scene.sky_dimming;
        res.has_cached_glow = true;
    }

    if (glow_cpu_dirty || glow_tex_recreated) {
        if (!upload_texture(res.glow_tex, res.glow_tex_w, res.glow_tex_h, sw, sh, res.glow_pixels,
                            error)) {
            res.has_cached_glow = false;
            return false;
        }
    }

    // Map the integer tile range [tx0, tx1) x [ty0, ty1) onto SDL renderer coordinates.
    const float sx = (q.right - q.left) / (q.tile_right - q.tile_left);
    const float sy = (q.bottom - q.top) / (q.tile_bottom - q.tile_top);
    const SDL_FRect dst{q.left + (static_cast<float>(tx0) - q.tile_left) * sx,
                        q.top + (static_cast<float>(ty0) - q.tile_top) * sy,
                        static_cast<float>(tx1 - tx0) * sx,
                        static_cast<float>(ty1 - ty0) * sy};
    const SDL_Rect src{0, 0, sw, sh};

    // Clip to the caller's quad only when fractional tile bounds extend dst beyond q.
    const bool need_clip = static_cast<float>(tx0) < q.tile_left ||
                           static_cast<float>(tx1) > q.tile_right ||
                           static_cast<float>(ty0) < q.tile_top ||
                           static_cast<float>(ty1) > q.tile_bottom;
    bool was_clipped = false;
    SDL_Rect prev_clip{};
    if (need_clip) {
        was_clipped = fn.is_clip_enabled(renderer) == SDL_TRUE;
        const int cl = static_cast<int>(std::floor(q.left));
        const int ct = static_cast<int>(std::floor(q.top));
        const int cr = static_cast<int>(std::ceil(q.right));
        const int cb = static_cast<int>(std::ceil(q.bottom));
        SDL_Rect qclip{cl, ct, cr - cl, cb - ct};
        if (was_clipped) {
            fn.get_clip_rect(renderer, &prev_clip);
            const int ix0 = std::max(qclip.x, prev_clip.x);
            const int iy0 = std::max(qclip.y, prev_clip.y);
            const int ix1 = std::min(qclip.x + qclip.w, prev_clip.x + prev_clip.w);
            const int iy1 = std::min(qclip.y + qclip.h, prev_clip.y + prev_clip.h);
            if (ix1 <= ix0 || iy1 <= iy0)
                return true;
            qclip = {ix0, iy0, ix1 - ix0, iy1 - iy0};
        }
        fn.set_clip_rect(renderer, &qclip);
    }

    bool ok = true;
    if (use_bounce_pass)
        ok = copy_texture(renderer, res.bounce_tex, src, dst, error);
    if (ok)
        ok = copy_texture(renderer, res.glow_tex, src, dst, error);

    if (need_clip)
        fn.set_clip_rect(renderer, was_clipped ? &prev_clip : nullptr);
    return ok;
}

void release(SDL_Renderer *renderer) {
    if (fn.loaded && renderer && renderer == res.owner) {
        if (res.glow_tex)
            fn.destroy_texture(res.glow_tex);
        if (res.bounce_tex)
            fn.destroy_texture(res.bounce_tex);
    }
    res.owner = nullptr;
    res.glow_tex = nullptr;
    res.glow_tex_w = res.glow_tex_h = 0;
    res.bounce_tex = nullptr;
    res.bounce_tex_w = res.bounce_tex_h = 0;
    res.bounce_blend_probed = false;
    res.bounce_blend_supported = false;
    clear_cached_cpu();
}

void rasterize(const glow::Scene &scene, int world_x0, int world_y0, int tx0, int ty0, int tx1,
               int ty1, float seconds, float bounce, std::vector<std::uint32_t> &glow_out,
               std::vector<std::uint32_t> *bounce_out) {
    tx0 = std::max(0, tx0);
    ty0 = std::max(0, ty0);
    tx1 = std::min(scene.w, tx1);
    ty1 = std::min(scene.h, ty1);
    if (tx0 >= tx1 || ty0 >= ty1) {
        glow_out.clear();
        if (bounce_out)
            bounce_out->clear();
        return;
    }

    SceneData sd;
    if (!sd.rebuild(scene)) {
        glow_out.clear();
        if (bounce_out)
            bounce_out->clear();
        return;
    }

    const bool bouncing =
        bounce > 0.0f && scene.bounce.size() == static_cast<size_t>(scene.w) * scene.h;
    std::vector<std::uint32_t> local_bounce;
    std::vector<std::uint32_t> *bp = bounce_out ? bounce_out : &local_bounce;
    if (bouncing) {
        const float bounce_strength = std::min(1.3f, 2.0f * bounce);
        compute_bounce(scene, sd, tx0, ty0, tx1, ty1, bounce_strength, *bp);
    } else if (bounce_out) {
        bounce_out->clear();
    }

    const int flicker_step = static_cast<int>(std::floor(seconds * FLICKER_HZ));
    const float t_sec = static_cast<float>(flicker_step) * FLICKER_STEP_SEC;
    std::vector<Accum> acc;
    compute_glow(scene, sd, world_x0, world_y0, tx0, ty0, tx1, ty1, t_sec, bouncing ? bp : nullptr,
                 bouncing ? 0.11f : 0.0f, acc, glow_out);
}

} // namespace glow_sdl
