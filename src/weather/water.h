// df-lighting: procedural water depth tint, ripples, glints and light shimmer.
// Pure C++17 logic; no DFHack or SDL includes.
#pragma once

#include "light.h"
#include "sky.h"
#include "tile_rects.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace water {

constexpr int SAMPLES = 4;            // sub-tile samples per tile each way (16 per tile)
constexpr int MAX_DEPTH_BELOW = 4;    // max open water z-levels counted below the surface
constexpr float ANIM_HZ = 20.0f;      // animation update rate (50 ms step)
constexpr float ANIM_STEP_SEC = 1.0f / ANIM_HZ;
constexpr float PERIOD_SEC = 3600.0f; // seamless wrap period for real-time animation

constexpr std::uint8_t FLAG_OUTSIDE  = 1u << 0; // open to the sky (sun/moon/sky shimmer)
constexpr std::uint8_t FLAG_OCCUPIED = 1u << 1; // creature or item on tile (preserve readability)
constexpr std::uint8_t FLAG_STAGNANT = 1u << 2; // murky / stagnant water
constexpr std::uint8_t FLAG_SALT     = 1u << 3; // ocean / salt water
constexpr std::uint8_t FLAG_BROOK    = 1u << 4; // shallow brook surface (BROOK_TOP)
constexpr std::uint8_t FLAG_OPAQUE   = 1u << 5; // wall or undiscovered tile (blocks local light)

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool operator==(const Rect &o) const {
        return x == o.x && y == o.y && w == o.w && h == o.h;
    }
};

inline Rect intersect(const Rect &a, const Rect &b) {
    const int x = std::max(a.x, b.x);
    const int y = std::max(a.y, b.y);
    return {x, y, std::max(0, std::min(a.x + a.w, b.x + b.w) - x),
            std::max(0, std::min(a.y + a.h, b.y + b.h) - y)};
}

// One tile of water/obstacle metadata on the viewed level.
struct Cell {
    std::uint8_t flow = 0;        // 0 = non-water (dry, wall, magma, hidden), 1..7 = flow_size
    std::uint8_t below_water = 0; // 0..28 = sum of flow_size in contiguous open water below
    std::uint8_t drop = 0;        // 0 = water on viewed z-level, 1 = seen 1 z-level below open space
    std::uint8_t flags = 0;       // FLAG_* bitmask
    std::int8_t flow_dx = 0;      // -1, 0, +1 flow direction hint (0 if still)
    std::int8_t flow_dy = 0;      // -1, 0, +1 flow direction hint (0 if still)

    bool is_water() const { return flow > 0u; }

    bool operator==(const Cell &o) const {
        return flow == o.flow && below_water == o.below_water && drop == o.drop &&
               flags == o.flags && flow_dx == o.flow_dx && flow_dy == o.flow_dy;
    }
};

// Local light source that can shimmer across nearby water tiles.
struct Light {
    float x = 0.0f, y = 0.0f; // snapshot-local tile coordinates (tile center is tx + 0.5)
    float radius = 0.0f;      // reach in tiles
    light::Rgb color{};       // tint (warm torch/fire, pale candle, cool shaft, etc.)
    float intensity = 0.0f;   // base shimmer strength
    float phase = 0.0f;       // world-anchored flicker phase in radians
    bool flickers = false;    // true for torch/fire/magma; false for steady candles/shafts

    bool operator==(const Light &o) const {
        return x == o.x && y == o.y && radius == o.radius && color == o.color &&
               intensity == o.intensity && phase == o.phase && flickers == o.flickers;
    }
};

// Outdoor sun/moon/sky directional state for water glints and sheen.
struct Sky {
    float dir_x = 0.35f, dir_y = 0.9367f; // unit horizontal direction toward sun/moon
    float elevation = 0.95f;              // radians; > 0 sun, <= 0 moon
    light::Rgb color{1.0f, 1.0f, 1.0f};
    float strength = 1.0f;
    float directness = 0.65f;             // 0 = overcast/diffuse, 1 = clear crisp glints
    bool night = false;

    bool operator==(const Sky &o) const {
        return dir_x == o.dir_x && dir_y == o.dir_y && elevation == o.elevation &&
               color == o.color && strength == o.strength && directness == o.directness &&
               night == o.night;
    }
};

inline Sky from_sky(const sky::State &state, bool daynight = true) {
    Sky out;
    if (!daynight) {
        out.directness *= 1.0f - std::clamp(state.shadow_diffuse, 0.0f, 1.0f);
        return out;
    }
    const float len = std::hypot(state.sun_x, state.sun_y);
    if (len > 1e-4f) {
        out.dir_x = state.sun_x / len;
        out.dir_y = state.sun_y / len;
    } else {
        out.dir_x = 0.0f;
        out.dir_y = 1.0f;
    }
    out.elevation = state.elevation;
    out.color = state.color;
    out.strength = std::clamp(state.strength, 0.0f, 1.0f);
    out.night = state.elevation <= 0.0f;
    if (!out.night) {
        out.directness = std::clamp(state.shadow_strength / 0.68f, 0.0f, 1.0f);
    } else {
        const float diffuse = std::clamp(state.shadow_diffuse, 0.0f, 1.0f);
        out.directness = (1.0f - diffuse) * 0.85f;
    }
    return out;
}

// Immutable per-snapshot water scene anchored at world tile (x0, y0).
struct Scene {
    int x0 = 0, y0 = 0;
    int w = 0, h = 0;
    std::vector<Cell> cells;       // w * h (empty when !has_water)
    std::vector<Light> lights;     // lights within reach of at least one water tile
    Sky sky;
    light::Rgb ambient{0.25f, 0.25f, 0.30f};
    std::vector<Rect> water_rects; // merged water rectangles in snapshot-local coords
    bool has_water = false;

    const Cell &at(int x, int y) const {
        return cells[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) +
                     static_cast<std::size_t>(x)];
    }

    bool operator==(const Scene &o) const {
        return x0 == o.x0 && y0 == o.y0 && w == o.w && h == o.h && has_water == o.has_water &&
               sky == o.sky && ambient == o.ambient && cells == o.cells && lights == o.lights &&
               water_rects == o.water_rects;
    }
};

// CPU-rasterized ARGB8888 buffers for a clipped tile sub-rectangle [tx0, tx1) x [ty0, ty1),
// padded by 1 texel on all four sides for seamless linear filtering.
struct Frame {
    int tx0 = 0, ty0 = 0;
    int tx1 = 0, ty1 = 0;
    int width = 0, height = 0;             // (tx1 - tx0) * SAMPLES + 2, (ty1 - ty0) * SAMPLES + 2
    std::vector<std::uint32_t> mod_pixels; // SDL_BLENDMODE_MOD (neutral = 0xffffffff)
    std::vector<std::uint32_t> add_pixels; // SDL_BLENDMODE_ADD (neutral = 0xff000000)
};

using tile_rects::rectangles;

namespace detail {

constexpr float PI_F = 3.14159265358979323846f;
constexpr float TWO_PI_F = 6.28318530717958647692f;

// Temporal angular frequencies quantized to exact integer multiples of 2*pi / PERIOD_SEC
// so wrapping time modulo PERIOD_SEC is bit-exact and seamless with zero discontinuity.
constexpr float FREQ_UNIT = TWO_PI_F / PERIOD_SEC;
constexpr float W_WARP1  = 160.0f  * FREQ_UNIT; // ~0.279 rad/s
constexpr float W_WARP2  = 120.0f  * FREQ_UNIT; // ~0.209 rad/s
constexpr float W_WAVE1  = 660.0f  * FREQ_UNIT; // ~1.152 rad/s
constexpr float W_WAVE2  = 888.0f  * FREQ_UNIT; // ~1.550 rad/s
constexpr float W_WAVE3  = 1232.0f * FREQ_UNIT; // ~2.150 rad/s
constexpr float W_FLOW   = 1490.0f * FREQ_UNIT; // ~2.601 rad/s
constexpr float W_FLICK1 = 1318.0f * FREQ_UNIT; // ~2.300 rad/s
constexpr float W_FLICK2 = 4068.0f * FREQ_UNIT; // ~7.100 rad/s
constexpr float W_FLICK3 = 7620.0f * FREQ_UNIT; // ~13.30 rad/s

inline float clampf(float v, float lo, float hi) {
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

inline float luminance(const light::Rgb &c) {
    return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
}

inline float wrap_time(float seconds) {
    if (!std::isfinite(seconds))
        return 0.0f;
    float t = std::fmod(seconds, PERIOD_SEC);
    if (t < 0.0f)
        t += PERIOD_SEC;
    return t;
}

// 512-entry linearly interpolated sine lookup table (max error < 2e-5).
struct SinLut {
    static constexpr int N = 512;
    static constexpr int MASK = N - 1;
    static constexpr float SCALE = static_cast<float>(N) / TWO_PI_F;
    float table[N + 1];

    SinLut() {
        for (int i = 0; i <= N; ++i)
            table[i] = std::sin(static_cast<float>(i) * (TWO_PI_F / static_cast<float>(N)));
    }

    float eval(float radians) const {
        float sine, cosine;
        eval(radians, sine, cosine);
        return sine;
    }

    void eval(float radians, float &sine, float &cosine) const {
        const float scaled = radians * SCALE;
        const auto truncated = static_cast<std::int64_t>(scaled);
        const auto base = truncated - (scaled < static_cast<float>(truncated));
        const float frac = scaled - static_cast<float>(base);
        const unsigned i = static_cast<unsigned>(base) & MASK;
        const unsigned j = (i + N / 4) & MASK;
        sine = table[i] + frac * (table[i + 1u] - table[i]);
        cosine = table[j] + frac * (table[j + 1u] - table[j]);
    }
};

inline const SinLut &sin_lut() {
    static const SinLut lut;
    return lut;
}

// 512-entry linearly interpolated LUT for 1 - exp(-0.62 * d) on [0, 8] (max error < 1e-5).
struct DepthExpLut {
    static constexpr int N = 512;
    static constexpr float MAX_D = 8.0f;
    static constexpr float SCALE = static_cast<float>(N) / MAX_D;
    float table[N + 1];

    DepthExpLut() {
        for (int i = 0; i <= N; ++i) {
            const float d = static_cast<float>(i) / SCALE;
            table[i] = 1.0f - std::exp(-0.62f * d);
        }
    }

    float eval(float d) const {
        if (d <= 0.0f)
            return 0.0f;
        if (d >= MAX_D)
            return table[N];
        const float f = d * SCALE;
        const int idx = static_cast<int>(f);
        if (idx >= N)
            return table[N];
        return table[idx] + (f - static_cast<float>(idx)) * (table[idx + 1] - table[idx]);
    }
};

inline const DepthExpLut &depth_exp_lut() {
    static const DepthExpLut lut;
    return lut;
}

inline int floor_div(int a, int b) {
    return a >= 0 ? a / b : -((-a + b - 1) / b);
}

inline float world_phase(int wx, int wy) {
    return static_cast<float>(((wx * 73 + wy * 151) % 628 + 628) % 628) / 100.0f;
}

inline bool emits(const light::Cell &c) {
    return !c.hidden && c.emitter.radius > 0;
}

inline bool is_natural(const light::Cell &c) {
    return emits(c) && c.emitter.source == light::Source::Natural;
}

inline bool is_clustered(const light::Cell &c) {
    return is_natural(c) || (emits(c) && c.emitter.source == light::Source::Shaft);
}

inline bool is_fire_tint(const light::Emitter &e) {
    return e.color.g > 0.65f * e.color.r;
}

inline bool is_pale_shaft(const light::Emitter &e) {
    return e.source == light::Source::Shaft && e.color.b > 0.55f * e.color.r;
}

inline bool alike_emitter(const light::Emitter &a, const light::Emitter &b) {
    return a.source == b.source && is_fire_tint(a) == is_fire_tint(b) &&
           is_pale_shaft(a) == is_pale_shaft(b);
}

inline bool interior_natural(int w, int h, const std::vector<light::Cell> &cells, int x, int y) {
    for (int ny = y - 1; ny <= y + 1; ++ny) {
        for (int nx = x - 1; nx <= x + 1; ++nx) {
            if (nx < 0 || ny < 0 || nx >= w || ny >= h ||
                !is_natural(cells[static_cast<std::size_t>(ny) * static_cast<std::size_t>(w) +
                                  static_cast<std::size_t>(nx)])) {
                return false;
            }
        }
    }
    return true;
}

// Tile-level Bresenham visibility against FLAG_OPAQUE (matches light::detail::line_of_sight).
inline bool tile_los(const Scene &scene, int x0, int y0, int x1, int y1) {
    if (x0 < 0 || y0 < 0 || x0 >= scene.w || y0 >= scene.h ||
        x1 < 0 || y1 < 0 || x1 >= scene.w || y1 >= scene.h)
        return false;
    const auto blocked = [&](int x, int y) {
        return (scene.at(x, y).flags & FLAG_OPAQUE) != 0u;
    };
    const int dx = std::abs(x1 - x0);
    const int dy = -std::abs(y1 - y0);
    const int sx = x0 < x1 ? 1 : -1;
    const int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int x = x0;
    int y = y0;
    while (x != x1 || y != y1) {
        const int e2 = 2 * err;
        const bool step_x = e2 >= dy;
        const bool step_y = e2 <= dx;
        const int nx = step_x ? x + sx : x;
        const int ny = step_y ? y + sy : y;
        const bool last = (nx == x1 && ny == y1);
        if (step_x && step_y && blocked(nx, y) && blocked(x, ny))
            return false;
        if (!last && blocked(nx, ny))
            return false;
        if (step_x)
            err += dy;
        if (step_y)
            err += dx;
        x = nx;
        y = ny;
    }
    return true;
}

inline bool light_reaches_rect(const Light &l, const Rect &r) {
    const float left = static_cast<float>(r.x);
    const float top = static_cast<float>(r.y);
    const float right = static_cast<float>(r.x + r.w);
    const float bottom = static_cast<float>(r.y + r.h);
    const float dx = std::max({left - l.x, 0.0f, l.x - right});
    const float dy = std::max({top - l.y, 0.0f, l.y - bottom});
    const float reach = l.radius + 1.0f;
    return dx * dx + dy * dy < reach * reach;
}

inline float depth_levels(const Cell &c) {
    return static_cast<float>(static_cast<int>(c.flow) + static_cast<int>(c.below_water)) *
           (1.0f / 7.0f);
}

} // namespace detail

// Extract local shimmer lights from the snapshot's solved light::Cell grid.
// Works identically whether glow is enabled or disabled.
inline std::vector<Light> extract_lights(int w, int h, const std::vector<light::Cell> &cells,
                                         int world_x0, int world_y0) {
    std::vector<Light> lights;
    if (w <= 0 || h <= 0 || cells.size() != static_cast<std::size_t>(w) * static_cast<std::size_t>(h))
        return lights;

    constexpr int CLUSTER = 3;
    std::vector<std::uint8_t> used(cells.size(), 0u);
    std::vector<int> group;
    const auto bucket_x = [&](int x) { return detail::floor_div(world_x0 + x, CLUSTER); };
    const auto bucket_y = [&](int y) { return detail::floor_div(world_y0 + y, CLUSTER); };
    const int total = w * h;

    for (int i = 0; i < total; ++i) {
        const int x = i % w;
        const int y = i / w;
        const light::Cell &cell = cells[static_cast<std::size_t>(i)];
        if (used[static_cast<std::size_t>(i)] || !detail::emits(cell))
            continue;
        const light::Emitter &own = cell.emitter;
        if (own.source == light::Source::Torch || light::is_candle(own.source)) {
            Light l;
            l.x = static_cast<float>(x) + 0.5f + own.dx;
            l.y = static_cast<float>(y) + 0.5f + own.dy;
            l.radius = static_cast<float>(own.radius) + 0.5f;
            l.color = own.color;
            const bool candle = light::is_candle(own.source);
            const float peak = std::max({own.color.r, own.color.g, own.color.b});
            l.intensity = candle ? std::max(0.35f, peak * 0.72f) : std::max(0.55f, peak * 0.95f);
            l.phase = detail::world_phase(world_x0 + x, world_y0 + y);
            l.flickers = !candle;
            lights.push_back(l);
            continue;
        }
        const bool shaft = own.source == light::Source::Shaft;
        if (!shaft && detail::interior_natural(w, h, cells, x, y))
            continue;

        group.assign(1, i);
        used[static_cast<std::size_t>(i)] = 1u;
        for (std::size_t n = 0; n < group.size(); ++n) {
            const int cx = group[n] % w;
            const int cy = group[n] / w;
            for (int ny = std::max(0, cy - 1); ny <= std::min(h - 1, cy + 1); ++ny) {
                for (int nx = std::max(0, cx - 1); nx <= std::min(w - 1, cx + 1); ++nx) {
                    const int j = ny * w + nx;
                    const light::Cell &nb = cells[static_cast<std::size_t>(j)];
                    if (used[static_cast<std::size_t>(j)] || bucket_x(nx) != bucket_x(x) ||
                        bucket_y(ny) != bucket_y(y) || !detail::is_clustered(nb) ||
                        !detail::alike_emitter(nb.emitter, own) ||
                        (!shaft && detail::interior_natural(w, h, cells, nx, ny)))
                        continue;
                    used[static_cast<std::size_t>(j)] = 1u;
                    group.push_back(j);
                }
            }
        }

        float mx = 0.0f, my = 0.0f;
        light::Rgb max_col{};
        float max_rad = 0.0f;
        for (int j : group) {
            mx += static_cast<float>(j % w);
            my += static_cast<float>(j / w);
            const light::Emitter &em = cells[static_cast<std::size_t>(j)].emitter;
            max_col.r = std::max(max_col.r, em.color.r);
            max_col.g = std::max(max_col.g, em.color.g);
            max_col.b = std::max(max_col.b, em.color.b);
            max_rad = std::max(max_rad, static_cast<float>(em.radius));
        }
        const float inv_n = 1.0f / static_cast<float>(group.size());
        mx *= inv_n;
        my *= inv_n;

        int best = group[0];
        float best_d2 = 1e9f;
        for (int j : group) {
            const float dx = static_cast<float>(j % w) - mx;
            const float dy = static_cast<float>(j / w) - my;
            const float d2 = dx * dx + dy * dy;
            if (d2 < best_d2) {
                best_d2 = d2;
                best = j;
            }
        }

        Light l;
        l.x = static_cast<float>(best % w) + 0.5f;
        l.y = static_cast<float>(best / w) + 0.5f;
        l.radius = max_rad + 0.5f;
        l.color = max_col;
        const float peak = std::max({max_col.r, max_col.g, max_col.b});
        l.intensity = shaft ? (0.55f * peak)
                            : (peak * (0.65f + 0.12f * static_cast<float>(
                                                   std::min<std::size_t>(3u, group.size()))));
        l.phase = detail::world_phase(world_x0 + (best % w), world_y0 + (best / w));
        l.flickers = !shaft;
        lights.push_back(l);
    }
    return lights;
}

// Build an immutable water::Scene on the core thread from per-tile water cells
// and the snapshot's light::Cell grid. On dry z-levels returns an empty scene
// with has_water == false and zero allocated buffers.
inline Scene build(int x0, int y0, int w, int h, std::vector<Cell> cells,
                   const std::vector<light::Cell> &light_cells, const Sky &sky,
                   const light::Rgb &ambient) {
    Scene s;
    if (w <= 0 || h <= 0 ||
        cells.size() != static_cast<std::size_t>(w) * static_cast<std::size_t>(h))
        return s;

    std::vector<std::uint8_t> mask(cells.size(), 0u);
    bool any_water = false;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (cells[i].is_water()) {
            mask[i] = 1u;
            any_water = true;
        }
    }
    if (!any_water)
        return s;

    if (light_cells.size() == cells.size()) {
        for (std::size_t i = 0; i < cells.size(); ++i) {
            if (light_cells[i].opaque || light_cells[i].hidden)
                cells[i].flags |= FLAG_OPAQUE;
        }
    }

    s.x0 = x0;
    s.y0 = y0;
    s.w = w;
    s.h = h;
    s.sky = sky;
    s.ambient = ambient;
    s.has_water = true;
    rectangles(Rect{0, 0, w, h}, mask, [&](const Rect &r, std::uint8_t) {
        s.water_rects.push_back(r);
    });

    const std::vector<Light> all_lights = extract_lights(w, h, light_cells, x0, y0);
    s.lights.reserve(all_lights.size());
    for (const Light &l : all_lights) {
        bool hits_water = false;
        for (const Rect &wr : s.water_rects) {
            if (detail::light_reaches_rect(l, wr)) {
                hits_water = true;
                break;
            }
        }
        if (hits_water)
            s.lights.push_back(l);
    }

    s.cells = std::move(cells);
    return s;
}

// Compute the depth-based RGB multiplier (for tests and inspection) at a given
// depth in z-levels (flow_size/7 + open water levels below).
inline light::Rgb depth_tint(float depth_levels, bool stagnant = false, bool salt = false) {
    const float abs_t = detail::depth_exp_lut().eval(depth_levels);
    float r = 1.0f - 0.68f * abs_t;
    float g = 1.0f - 0.49f * abs_t;
    float b = 1.0f - 0.21f * abs_t;
    if (stagnant) {
        g = std::min(1.0f, g + 0.03f * abs_t);
        b = std::max(g, b - 0.03f * abs_t);
    }
    if (salt) {
        r = std::max(0.25f, r - 0.02f * abs_t);
        b = std::min(1.0f, b + 0.02f * abs_t);
    }
    return {r, g, b};
}

// Rasterize the water MOD and ADD buffers for snapshot-local tiles [tx0, tx1) x [ty0, ty1).
// Output dimensions are ((tx1 - tx0) * samples + 2) x ((ty1 - ty0) * samples + 2)
// with a 1-texel border on all four sides for seamless linear filtering.
// tile_light is row-major (scene.w * scene.h), matching Snapshot::light; if empty,
// falls back to scene.ambient indoors and scene.sky outdoors.
template <bool CenterOnly>
inline void rasterize_samples(const Scene &scene, const std::vector<light::Rgb> &tile_light,
                              int tx0, int ty0, int tx1, int ty1, float seconds, Frame &out,
                              int sample_rate) {
    const int samples = CenterOnly ? 1 : sample_rate;
    tx0 = std::max(0, tx0);
    ty0 = std::max(0, ty0);
    tx1 = std::min(scene.w, tx1);
    ty1 = std::min(scene.h, ty1);
    if (!scene.has_water || tx0 >= tx1 || ty0 >= ty1 || samples <= 0) {
        out.tx0 = out.ty0 = out.tx1 = out.ty1 = 0;
        out.width = out.height = 0;
        out.mod_pixels.clear();
        out.add_pixels.clear();
        return;
    }

    const int sw = (tx1 - tx0) * samples;
    const int sh = (ty1 - ty0) * samples;
    const int bw = sw + 2;
    const int bh = sh + 2;
    const std::size_t total = static_cast<std::size_t>(bw) * static_cast<std::size_t>(bh);

    out.tx0 = tx0;
    out.ty0 = ty0;
    out.tx1 = tx1;
    out.ty1 = ty1;
    out.width = bw;
    out.height = bh;
    out.mod_pixels.assign(total, 0xffffffffu);
    out.add_pixels.assign(total, 0xff000000u);

    const bool has_light_grid =
        tile_light.size() == static_cast<std::size_t>(scene.w) * static_cast<std::size_t>(scene.h);
    const light::Rgb default_sky{scene.sky.color.r * scene.sky.strength,
                                 scene.sky.color.g * scene.sky.strength,
                                 scene.sky.color.b * scene.sky.strength};
    const auto light_at = [&](int x, int y) -> light::Rgb {
        const int cx = std::clamp(x, 0, scene.w - 1);
        const int cy = std::clamp(y, 0, scene.h - 1);
        if (has_light_grid) {
            return tile_light[static_cast<std::size_t>(cy) * static_cast<std::size_t>(scene.w) +
                              static_cast<std::size_t>(cx)];
        }
        return (scene.at(cx, cy).flags & FLAG_OUTSIDE) != 0u ? default_sky : scene.ambient;
    };

    const float t = detail::wrap_time(seconds);
    const detail::SinLut &sin_t = detail::sin_lut();
    const auto fast_sin = [&](float rad) { return sin_t.eval(rad); };
    const float sample_step = 1.0f / static_cast<float>(samples);

    // Precompute sun/moon half-vector (constant across the whole frame).
    const float sky_elev = scene.sky.night ? 0.52f : detail::clampf(scene.sky.elevation, 0.14f, 1.35f);
    const float cos_e = std::cos(sky_elev);
    const float sin_e = std::sin(sky_elev);
    const float sky_lx = scene.sky.dir_x * cos_e;
    const float sky_ly = scene.sky.dir_y * cos_e;
    const float sky_lz = sin_e + 1.0f;
    const float sky_inv_h = 1.0f / std::sqrt(sky_lx * sky_lx + sky_ly * sky_ly + sky_lz * sky_lz);
    const float sky_hx = sky_lx * sky_inv_h;
    const float sky_hy = sky_ly * sky_inv_h;
    const float sky_hz = sky_lz * sky_inv_h;

    // Evaluate tiles in [rx0, rx1) x [ry0, ry1) so the 1-texel border matches adjacent water.
    const int rx0 = std::max(0, tx0 - 1);
    const int ry0 = std::max(0, ty0 - 1);
    const int rx1 = std::min(scene.w, tx1 + 1);
    const int ry1 = std::min(scene.h, ty1 + 1);
    const Rect eval_rect{rx0, ry0, rx1 - rx0, ry1 - ry0};

    // Pre-filter lights to those whose circle touches eval_rect, and compute their flicker once.
    struct ActiveLight {
        float x, y;
        float radius, inv_radius, radius2;
        light::Rgb color;
        float eff_intensity;
        int tile_x, tile_y;
    };
    std::vector<ActiveLight> frame_lights;
    frame_lights.reserve(scene.lights.size());
    for (const Light &l : scene.lights) {
        if (l.radius <= 0.05f || l.intensity <= 0.002f || !detail::light_reaches_rect(l, eval_rect))
            continue;
        float flick = 1.0f;
        if (l.flickers) {
            const float s_slow = fast_sin(t * detail::W_FLICK1 + l.phase);
            const float s_mid = fast_sin(t * detail::W_FLICK2 + l.phase * 2.7f);
            const float s_fast = fast_sin(t * detail::W_FLICK3 + l.phase * 4.1f);
            flick = 1.0f + 0.075f * s_slow + 0.055f * s_mid + 0.030f * s_fast;
        } else {
            flick = 1.0f + 0.015f * fast_sin(t * detail::W_FLICK1 + l.phase);
        }
        const float eff = l.intensity * std::max(0.0f, flick);
        if (eff <= 0.002f)
            continue;
        frame_lights.push_back({l.x, l.y, l.radius, 1.0f / l.radius, l.radius * l.radius,
                                l.color, eff, static_cast<int>(std::floor(l.x)),
                                static_cast<int>(std::floor(l.y))});
    }

    constexpr int MAX_TILE_LIGHTS = 8;
    std::array<const ActiveLight *, MAX_TILE_LIGHTS> tile_lights{};
    std::array<float, MAX_TILE_LIGHTS> tile_light_scores{};

    const auto water_depth_opt = [&](int x, int y, float &out_d) -> bool {
        if (x < 0 || y < 0 || x >= scene.w || y >= scene.h)
            return false;
        const Cell &c = scene.at(x, y);
        if (!c.is_water())
            return false;
        out_d = detail::depth_levels(c);
        return true;
    };

    for (int ty = ry0; ty < ry1; ++ty) {
        const int base_by = 1 + (ty - ty0) * samples;
        const int sy_begin = std::max(0, -base_by);
        const int sy_end = std::min(samples, bh - base_by);
        if (sy_begin >= sy_end)
            continue;

        for (int tx = rx0; tx < rx1; ++tx) {
            const Cell &cell = scene.at(tx, ty);
            if (!cell.is_water())
                continue;

            const int base_bx = 1 + (tx - tx0) * samples;
            const int sx_begin = std::max(0, -base_bx);
            const int sx_end = std::min(samples, bw - base_bx);
            if (sx_begin >= sx_end)
                continue;

            const float d_here = detail::depth_levels(cell);
            const float drop_atten = (cell.drop == 0u) ? 1.0f : 0.60f;
            const bool occupied = (cell.flags & FLAG_OCCUPIED) != 0u;
            const bool outside = (cell.flags & FLAG_OUTSIDE) != 0u;
            const bool stagnant = (cell.flags & FLAG_STAGNANT) != 0u;
            const bool salt = (cell.flags & FLAG_SALT) != 0u;
            const bool brook = (cell.flags & FLAG_BROOK) != 0u;

            // Spatially smoothed flow direction over 4-connected water neighbors.
            float fx = static_cast<float>(cell.flow_dx) * 4.0f;
            float fy = static_cast<float>(cell.flow_dy) * 4.0f;
            float fw = 4.0f;
            const int nb_dx[4] = {-1, 1, 0, 0};
            const int nb_dy[4] = {0, 0, -1, 1};
            for (int k = 0; k < 4; ++k) {
                const int nx = tx + nb_dx[k];
                const int ny = ty + nb_dy[k];
                if (nx >= 0 && ny >= 0 && nx < scene.w && ny < scene.h) {
                    const Cell &nc = scene.at(nx, ny);
                    if (nc.is_water()) {
                        fx += static_cast<float>(nc.flow_dx);
                        fy += static_cast<float>(nc.flow_dy);
                        fw += 1.0f;
                    }
                }
            }
            fx = detail::clampf(fx / fw, -1.0f, 1.0f);
            fy = detail::clampf(fy / fw, -1.0f, 1.0f);
            const float flow_speed =
                std::max(brook ? 0.45f : 0.0f, std::min(1.0f, std::sqrt(fx * fx + fy * fy)));

            // Neighbor water presence & depths for smooth bed gradients and shoreline softness.
            float d_l = 0.0f, d_r = 0.0f, d_u = 0.0f, d_d = 0.0f;
            float d_ul = 0.0f, d_ur = 0.0f, d_dl = 0.0f, d_dr = 0.0f;
            const bool w_l = !CenterOnly && water_depth_opt(tx - 1, ty, d_l);
            const bool w_r = !CenterOnly && water_depth_opt(tx + 1, ty, d_r);
            const bool w_u = !CenterOnly && water_depth_opt(tx, ty - 1, d_u);
            const bool w_d = !CenterOnly && water_depth_opt(tx, ty + 1, d_d);
            const bool w_ul = !CenterOnly && water_depth_opt(tx - 1, ty - 1, d_ul);
            const bool w_ur = !CenterOnly && water_depth_opt(tx + 1, ty - 1, d_ur);
            const bool w_dl = !CenterOnly && water_depth_opt(tx - 1, ty + 1, d_dl);
            const bool w_dr = !CenterOnly && water_depth_opt(tx + 1, ty + 1, d_dr);
            const bool flat_depth = CenterOnly ||
                (d_here == d_l && d_here == d_r && d_here == d_u && d_here == d_d &&
                 d_here == d_ul && d_here == d_ur && d_here == d_dl && d_here == d_dr);
            const auto base_tint = flat_depth ? depth_tint(d_here, stagnant, salt) : light::Rgb{};

            // Wall-aware neighbor light sampling so light on the lit face of an opaque wall
            // never leaks onto water on the dark side of that wall.
            const light::Rgb lc = light_at(tx, ty);
            const auto open_light_at = [&](int x, int y, light::Rgb &out_l) -> bool {
                if (x < 0 || y < 0 || x >= scene.w || y >= scene.h)
                    return false;
                if ((scene.at(x, y).flags & FLAG_OPAQUE) != 0u)
                    return false;
                out_l = light_at(x, y);
                return true;
            };
            light::Rgb ll = lc, lr = lc, lu = lc, ld = lc;
            light::Rgb lul = lc, lur = lc, ldl = lc, ldr = lc;
            const bool gradient = !CenterOnly || !outside;
            const bool o_l = gradient && open_light_at(tx - 1, ty, ll);
            const bool o_r = gradient && open_light_at(tx + 1, ty, lr);
            const bool o_u = gradient && open_light_at(tx, ty - 1, lu);
            const bool o_d = gradient && open_light_at(tx, ty + 1, ld);
            const bool o_ul = !CenterOnly && open_light_at(tx - 1, ty - 1, lul);
            const bool o_ur = !CenterOnly && open_light_at(tx + 1, ty - 1, lur);
            const bool o_dl = !CenterOnly && open_light_at(tx - 1, ty + 1, ldl);
            const bool o_dr = !CenterOnly && open_light_at(tx + 1, ty + 1, ldr);

            const float grad_x = detail::luminance(lr) - detail::luminance(ll);
            const float grad_y = detail::luminance(ld) - detail::luminance(lu);
            const float grad_len = outside ? 0.0f : std::sqrt(grad_x * grad_x + grad_y * grad_y);
            const float gdir_x = grad_len > 1e-3f ? grad_x / grad_len : 0.0f;
            const float gdir_y = grad_len > 1e-3f ? grad_y / grad_len : 0.0f;

            // Gather up to MAX_TILE_LIGHTS unobstructed local lights reaching this tile.
            int n_lights = 0;
            const float tile_cx = static_cast<float>(tx) + 0.5f;
            const float tile_cy = static_cast<float>(ty) + 0.5f;
            for (const ActiveLight &al : frame_lights) {
                const float dx = al.x - tile_cx;
                const float dy = al.y - tile_cy;
                const float d2 = dx * dx + dy * dy;
                const float reach = al.radius + 0.75f;
                if (d2 >= reach * reach)
                    continue;
                if (!detail::tile_los(scene, al.tile_x, al.tile_y, tx, ty))
                    continue;
                const float approx_d = std::sqrt(d2);
                const float fall = std::max(0.0f, 1.0f - approx_d * al.inv_radius);
                const float score = fall * fall * al.eff_intensity;
                if (n_lights < MAX_TILE_LIGHTS) {
                    tile_lights[static_cast<std::size_t>(n_lights)] = &al;
                    tile_light_scores[static_cast<std::size_t>(n_lights)] = score;
                    ++n_lights;
                } else {
                    int weakest = 0;
                    for (int k = 1; k < MAX_TILE_LIGHTS; ++k) {
                        if (tile_light_scores[static_cast<std::size_t>(k)] <
                            tile_light_scores[static_cast<std::size_t>(weakest)])
                            weakest = k;
                    }
                    if (score > tile_light_scores[static_cast<std::size_t>(weakest)]) {
                        tile_lights[static_cast<std::size_t>(weakest)] = &al;
                        tile_light_scores[static_cast<std::size_t>(weakest)] = score;
                    }
                }
            }

            const float ftx = static_cast<float>(tx);
            const float fty = static_cast<float>(ty);
            const float wx_tile = static_cast<float>(scene.x0 + tx);
            const float wy_tile = static_cast<float>(scene.y0 + ty);

            for (int sy = sy_begin; sy < sy_end; ++sy) {
                const float v = (static_cast<float>(sy) + 0.5f) * sample_step;
                const float wy = wy_tile + v;
                const bool top_half = v < 0.5f;
                const float ay = top_half ? (0.5f - v) : (v - 0.5f);
                const bool w_ny = top_half ? w_u : w_d;
                const float d_ny = top_half ? d_u : d_d;
                const bool o_ny = top_half ? o_u : o_d;
                const light::Rgb &l_ny = top_half ? lu : ld;

                const std::size_t row_off =
                    static_cast<std::size_t>(base_by + sy) * static_cast<std::size_t>(bw);

                for (int sx = sx_begin; sx < sx_end; ++sx) {
                    const float u = (static_cast<float>(sx) + 0.5f) * sample_step;
                    const float wx = wx_tile + u;
                    const bool left_half = u < 0.5f;
                    const float ax = left_half ? (0.5f - u) : (u - 0.5f);
                    const bool w_nx = left_half ? w_l : w_r;
                    const float d_nx = left_half ? d_l : d_r;
                    const bool w_nd = top_half ? (left_half ? w_ul : w_ur)
                                               : (left_half ? w_dl : w_dr);
                    const float d_nd = top_half ? (left_half ? d_ul : d_ur)
                                                : (left_half ? d_dl : d_dr);

                    // Water-only bilinear depth smoothing (never blends with 0 from dry land).
                    const float wh = (1.0f - ax) * (1.0f - ay);
                    const float wxw = w_nx ? ax * (1.0f - ay) : 0.0f;
                    const float wyw = w_ny ? (1.0f - ax) * ay : 0.0f;
                    const float wdw = (w_nd && (w_nx || w_ny)) ? ax * ay : 0.0f;
                    const float d = flat_depth ? d_here :
                        (d_here * wh + d_nx * wxw + d_ny * wyw + d_nd * wdw) / (wh + wxw + wyw + wdw);

                    // Shoreline softness near dry cardinal neighbors.
                    float min_dry = 1.0f;
                    if (!w_l) min_dry = std::min(min_dry, u);
                    if (!w_r) min_dry = std::min(min_dry, 1.0f - u);
                    if (!w_u) min_dry = std::min(min_dry, v);
                    if (!w_d) min_dry = std::min(min_dry, 1.0f - v);
                    const float shore = CenterOnly ? 1.0f :
                        0.68f + 0.32f * detail::smoothstep(0.0f, 0.35f, min_dry);

                    // Creature/item readability window centered in occupied tiles.
                    float occ_mod = 1.0f;
                    float occ_add = 1.0f;
                    if (occupied) {
                        const float du = u - 0.5f;
                        const float dv = v - 0.5f;
                        const float cd = std::sqrt(du * du + dv * dv);
                        const float ring = detail::smoothstep(0.18f, 0.50f, cd);
                        occ_mod = 0.38f + 0.42f * ring;
                        occ_add = 0.22f + 0.58f * ring;
                    }

                    // World-anchored slow organic wave height and analytic slope.
                    const float pw1 = 0.57f * wx + 0.41f * wy + detail::W_WARP1 * t;
                    const float pw2 = -0.33f * wx + 0.69f * wy - detail::W_WARP2 * t;
                    const float warp = 0.72f * fast_sin(pw1) + 0.42f * fast_sin(pw2);

                    const float p1 = 2.10f * wx + 1.35f * wy - detail::W_WAVE1 * t + warp;
                    const float p2 = -1.65f * wx + 3.65f * wy - detail::W_WAVE2 * t - 0.65f * warp;
                    const float p3 = 4.85f * wx - 5.20f * wy + detail::W_WAVE3 * t + 0.35f * warp;

                    float s1, c1, s2, c2, s3, c3;
                    sin_t.eval(p1, s1, c1);
                    sin_t.eval(p2, s2, c2);
                    sin_t.eval(p3, s3, c3);

                    float wave_height = 0.48f * s1 + 0.34f * s2 + 0.18f * s3;
                    float gx = 0.48f * 2.10f * c1 - 0.34f * 1.65f * c2 + 0.18f * 4.85f * c3;
                    float gy = 0.48f * 1.35f * c1 + 0.34f * 3.65f * c2 - 0.18f * 5.20f * c3;

                    // Seamless directional basis waves for flowing rivers and brooks.
                    if (fx > 0.01f) {
                        const float pf = 4.40f * wx - detail::W_FLOW * t + 1.30f * wy;
                        const float w_f = 0.38f * fx;
                        float s, c;
                        sin_t.eval(pf, s, c);
                        wave_height += w_f * s;
                        const float cf = w_f * c;
                        gx += 4.40f * cf;
                        gy += 1.30f * cf;
                    } else if (fx < -0.01f) {
                        const float pf = -4.40f * wx - detail::W_FLOW * t + 1.30f * wy;
                        const float w_f = -0.38f * fx;
                        float s, c;
                        sin_t.eval(pf, s, c);
                        wave_height += w_f * s;
                        const float cf = w_f * c;
                        gx -= 4.40f * cf;
                        gy += 1.30f * cf;
                    }
                    if (fy > 0.01f) {
                        const float pf = 4.40f * wy - detail::W_FLOW * t - 1.30f * wx;
                        const float w_f = 0.38f * fy;
                        float s, c;
                        sin_t.eval(pf, s, c);
                        wave_height += w_f * s;
                        const float cf = w_f * c;
                        gx -= 1.30f * cf;
                        gy += 4.40f * cf;
                    } else if (fy < -0.01f) {
                        const float pf = -4.40f * wy - detail::W_FLOW * t - 1.30f * wx;
                        const float w_f = -0.38f * fy;
                        float s, c;
                        sin_t.eval(pf, s, c);
                        wave_height += w_f * s;
                        const float cf = w_f * c;
                        gx -= 1.30f * cf;
                        gy -= 4.40f * cf;
                    }
                    const float h_norm =
                        detail::clampf(wave_height / (1.0f + 0.38f * flow_speed), -1.0f, 1.0f);

                    const float tilt =
                        0.22f * (0.55f + 0.45f * std::min(1.0f, d)) * (1.0f + 0.20f * flow_speed);
                    float nx = -gx * tilt;
                    float ny = -gy * tilt;
                    const float inv_n = 1.0f / std::sqrt(nx * nx + ny * ny + 1.0f);
                    nx *= inv_n;
                    ny *= inv_n;
                    const float nz = inv_n;

                    // --- Pass 1 (MOD): depth darkening + blue shift + ripple trough shading ---
                    light::Rgb tint = flat_depth ? base_tint : depth_tint(d, stagnant, salt);
                    const float ripple_amp =
                        (0.045f + 0.055f * std::min(1.0f, d) + 0.025f * flow_speed) * shore;
                    const float wave_shade = 1.0f - ripple_amp * (0.5f - 0.5f * h_norm);
                    tint.r *= wave_shade;
                    tint.g *= wave_shade;
                    tint.b *= wave_shade;

                    const float mod_weight = drop_atten * occ_mod * (0.78f + 0.22f * shore);
                    const float mr = 1.0f + (tint.r - 1.0f) * mod_weight;
                    const float mg = 1.0f + (tint.g - 1.0f) * mod_weight;
                    const float mb = 1.0f + (tint.b - 1.0f) * mod_weight;

                    const std::size_t out_i = row_off + static_cast<std::size_t>(base_bx + sx);
                    out.mod_pixels[out_i] = detail::pack_argb(mr, mg, mb);

                    // --- Pass 2 (ADD): glints + sky/moon/sun/torch/fire shimmer ---
                    const bool o_nx = left_half ? o_l : o_r;
                    const bool o_nd = top_half ? (left_half ? o_ul : o_ur)
                                               : (left_half ? o_dl : o_dr);
                    const light::Rgb &l_nx = left_half ? ll : lr;
                    const light::Rgb &l_nd = top_half ? (left_half ? lul : lur)
                                                      : (left_half ? ldl : ldr);
                    const float w00 = (1.0f - ax) * (1.0f - ay);
                    const float w10 = o_nx ? ax * (1.0f - ay) : 0.0f;
                    const float w01 = o_ny ? (1.0f - ax) * ay : 0.0f;
                    const float w11 = (o_nd && (o_nx || o_ny)) ? ax * ay : 0.0f;
                    const float inv_lw = 1.0f / (w00 + w10 + w01 + w11);
                    const light::Rgb ls = CenterOnly ? lc : light::Rgb{
                        (lc.r * w00 + l_nx.r * w10 + l_ny.r * w01 + l_nd.r * w11) * inv_lw,
                        (lc.g * w00 + l_nx.g * w10 + l_ny.g * w01 + l_nd.g * w11) * inv_lw,
                        (lc.b * w00 + l_nx.b * w10 + l_ny.b * w01 + l_nd.b * w11) * inv_lw};
                    const float lum_s = detail::luminance(ls);

                    float ar = 0.0f, ag = 0.0f, ab = 0.0f;
                    const float crest = detail::smoothstep(0.05f, 0.95f, h_norm * 0.5f + 0.5f);

                    // A. Outdoor sun / moon / sky shimmer & glints.
                    if (outside) {
                        const float ndh =
                            std::max(0.0f, nx * sky_hx + ny * sky_hy + nz * sky_hz);
                        const float g_raw = detail::smoothstep(0.84f, 0.992f, ndh);
                        const float glint =
                            g_raw * g_raw * (0.40f + 0.60f * std::max(0.0f, h_norm));
                        const float glint_k =
                            (scene.sky.night ? 0.30f : 0.24f) * scene.sky.directness;
                        const float gr = ls.r * 0.75f + 0.25f * lum_s;
                        const float gg = ls.g * 0.78f + 0.22f * lum_s;
                        const float gb =
                            (ls.b * 0.85f + 0.15f * lum_s) * (scene.sky.night ? 1.15f : 1.0f);
                        const float gk = glint * glint_k;
                        ar += gr * gk;
                        ag += gg * gk;
                        ab += gb * gk;

                        const float sheen_k = (scene.sky.night ? 0.095f : 0.075f) *
                                              (0.45f + 0.55f * (1.0f - scene.sky.directness));
                        const float sk = crest * sheen_k;
                        ar += ls.r * sk;
                        ag += ls.g * sk;
                        ab += ls.b * sk;
                    }

                    // B. Local point lights (torches, fires, candles, magma, shafts).
                    if (n_lights > 0) {
                        const float tile_peak = std::max({ls.r, ls.g, ls.b});
                        const float recv = detail::smoothstep(0.02f, 0.25f, tile_peak);
                        if (recv > 0.0f) {
                            const float px_sub = ftx + u;
                            const float py_sub = fty + v;
                            const float crest_boost = 0.55f + 0.45f * std::max(0.0f, h_norm);
                            for (int li = 0; li < n_lights; ++li) {
                                const ActiveLight &al =
                                    *tile_lights[static_cast<std::size_t>(li)];
                                const float dx = al.x - px_sub;
                                const float dy = al.y - py_sub;
                                const float d2 = dx * dx + dy * dy;
                                if (d2 >= al.radius2)
                                    continue;
                                const float dist = std::sqrt(d2);
                                const float fall = 1.0f - dist * al.inv_radius;
                                const float atten = fall * fall * al.eff_intensity * recv;

                                const float inv_l = 1.0f / std::sqrt(d2 + 2.56f);
                                const float hx = dx * inv_l;
                                const float hy = dy * inv_l;
                                const float hz = 1.6f * inv_l + 1.0f;
                                const float inv_h = 1.0f / std::sqrt(hx * hx + hy * hy + hz * hz);
                                const float ndh = std::max(
                                    0.0f, (nx * hx + ny * hy + nz * hz) * inv_h);
                                const float sh_lobe = detail::smoothstep(0.76f, 0.975f, ndh);
                                const float sp_lobe = detail::smoothstep(0.90f, 0.995f, ndh);
                                const float wk = atten *
                                                 (0.14f * sh_lobe + 0.22f * sp_lobe * sp_lobe) *
                                                 crest_boost;
                                ar += al.color.r * wk;
                                ag += al.color.g * wk;
                                ab += al.color.b * wk;
                            }
                        }
                    }

                    // C. General plugin-light ripple sheen (indoor daylight spill, ambient, etc.).
                    if (!outside) {
                        const float dir_catch =
                            0.5f + 0.5f * detail::clampf(nx * gdir_x + ny * gdir_y, -1.0f, 1.0f);
                        const float ex_r = std::max(0.0f, ls.r - scene.ambient.r);
                        const float ex_g = std::max(0.0f, ls.g - scene.ambient.g);
                        const float ex_b = std::max(0.0f, ls.b - scene.ambient.b);
                        const float ek = (0.055f + 0.065f * dir_catch) * crest;
                        ar += ex_r * ek;
                        ag += ex_g * ek;
                        ab += ex_b * ek;

                        const float amb_k = 0.024f * detail::smoothstep(0.50f, 1.0f, h_norm);
                        ar += ls.r * amb_k;
                        ag += ls.g * amb_k;
                        ab += ls.b * amb_k;
                    }

                    const float surface_vis =
                        (0.35f + 0.65f * detail::smoothstep(0.05f, 0.85f, d)) *
                        shore * drop_atten * occ_add;
                    ar *= surface_vis;
                    ag *= surface_vis;
                    ab *= surface_vis;

                    // Soft highlight compression so creatures and items stay readable.
                    ar = std::min(0.48f, ar / (1.0f + 0.85f * ar));
                    ag = std::min(0.48f, ag / (1.0f + 0.85f * ag));
                    ab = std::min(0.48f, ab / (1.0f + 0.85f * ab));

                    out.add_pixels[out_i] = detail::pack_argb(ar, ag, ab);
                }
            }
        }
    }

    // Clamp the outer 1-texel border when the requested range sits flush against the snapshot edge.
    const std::size_t stride = static_cast<std::size_t>(bw);
    if (tx0 == 0) {
        for (int by = 0; by < bh; ++by) {
            const std::size_t row = static_cast<std::size_t>(by) * stride;
            out.mod_pixels[row] = out.mod_pixels[row + 1];
            out.add_pixels[row] = out.add_pixels[row + 1];
        }
    }
    if (tx1 == scene.w) {
        for (int by = 0; by < bh; ++by) {
            const std::size_t row = static_cast<std::size_t>(by) * stride;
            out.mod_pixels[row + static_cast<std::size_t>(bw - 1)] =
                out.mod_pixels[row + static_cast<std::size_t>(bw - 2)];
            out.add_pixels[row + static_cast<std::size_t>(bw - 1)] =
                out.add_pixels[row + static_cast<std::size_t>(bw - 2)];
        }
    }
    if (ty0 == 0) {
        for (int bx = 0; bx < bw; ++bx) {
            out.mod_pixels[static_cast<std::size_t>(bx)] =
                out.mod_pixels[stride + static_cast<std::size_t>(bx)];
            out.add_pixels[static_cast<std::size_t>(bx)] =
                out.add_pixels[stride + static_cast<std::size_t>(bx)];
        }
    }
    if (ty1 == scene.h) {
        const std::size_t last = static_cast<std::size_t>(bh - 1) * stride;
        const std::size_t prev = static_cast<std::size_t>(bh - 2) * stride;
        for (int bx = 0; bx < bw; ++bx) {
            out.mod_pixels[last + static_cast<std::size_t>(bx)] =
                out.mod_pixels[prev + static_cast<std::size_t>(bx)];
            out.add_pixels[last + static_cast<std::size_t>(bx)] =
                out.add_pixels[prev + static_cast<std::size_t>(bx)];
        }
    }
}

inline void rasterize(const Scene &scene, const std::vector<light::Rgb> &tile_light,
                      int tx0, int ty0, int tx1, int ty1, float seconds, Frame &out,
                      int samples = SAMPLES) {
    if (samples == 1)
        rasterize_samples<true>(scene, tile_light, tx0, ty0, tx1, ty1, seconds, out, samples);
    else
        rasterize_samples<false>(scene, tile_light, tx0, ty0, tx1, ty1, seconds, out, samples);
}

} // namespace water
