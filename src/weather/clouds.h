// df-lighting: drifting cloud shadows and light-thinned fog/mist.
// Plain C++17, no DFHack or SDL dependencies.
#pragma once

#include "light.h"
#include "sky.h"
#include "tile_rects.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace clouds {

// Rasterization cadence in Hz (matches dflight's 50 ms flicker interval).
constexpr double ANIM_HZ = 20.0;

// Maximum fraction of fog density cleared at the center of a full-strength light.
// Leaves a faint hint of haze (~18%) so lights glow warmly through mist.
constexpr float MAX_LIGHT_CLEAR = 0.82f;

// Peak alpha for dense drifting fog banks (keeps tiles and units readable).
constexpr float MAX_FOG_ALPHA = 0.44f;

// Cloud shadows are rasterized finer than one sample per tile so their edges
// stay defined after linear filtering. Very large views drop to half that rate.
constexpr int CLOUD_SAMPLES = 4;
constexpr int CLOUD_SAMPLES_LARGE = 2;
constexpr int CLOUD_LARGE_TILES = 40000; // view area above which the lower rate is used

inline int cloud_samples(int view_w, int view_h) {
    return static_cast<long long>(view_w) * view_h > CLOUD_LARGE_TILES ? CLOUD_SAMPLES_LARGE
                                                                      : CLOUD_SAMPLES;
}

// Per-tile bit flags in Scene::flags (row-major, origin (x0, y0)).
constexpr std::uint8_t TILE_OUTDOOR = 1u << 0; // visible outdoor ground/open tile
constexpr std::uint8_t TILE_OPAQUE  = 1u << 1; // solid wall or closed door/gate
constexpr std::uint8_t TILE_HIDDEN  = 1u << 2; // undiscovered tile

// Axis-aligned rectangle in world tiles.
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

// A light source in world tile coordinates that thins nearby fog/mist.
struct Light {
    float x = 0.0f, y = 0.0f; // world tile position (tile center is wx + 0.5, wy + 0.5)
    float radius = 0.0f;      // clearing reach in world tiles
    float strength = 1.0f;    // 0..1 peak thinning strength

    bool operator==(const Light &o) const {
        return x == o.x && y == o.y && radius == o.radius && strength == o.strength;
    }
};

// Weather- and sky-derived parameters for cloud shadows and fog/mist.
struct Params {
    float cloud_depth = 0.0f;    // 0..1 peak cloud shadow darkening (0 = inactive)
    float cloud_coverage = 0.0f; // 0..1 effective cloud coverage
    float cloud_overcast = 0.0f; // 0 = patchy clouds, 1 = broad rolling overcast deck
    float cloud_cool = 0.0f;     // 0..1 cool sky-shadow tint (stronger in daylight)
    float cloud_speed = 1.0f;    // drift speed multiplier
    float fog_strength = 0.0f;   // 0..1 outdoor weather fog intensity (0 = no weather fog)
    light::Rgb fog_color{};      // pale sky-lit haze color for outdoor fog
    light::Rgb mist_color{};     // pale cave/ambient haze color for indoor local mist

    bool has_clouds() const { return cloud_depth > 0.001f; }
    bool has_weather_fog() const { return fog_strength > 0.001f; }

    bool operator==(const Params &o) const {
        return cloud_depth == o.cloud_depth && cloud_coverage == o.cloud_coverage &&
               cloud_overcast == o.cloud_overcast && cloud_cool == o.cloud_cool &&
               cloud_speed == o.cloud_speed && fog_strength == o.fog_strength &&
               fog_color == o.fog_color && mist_color == o.mist_color;
    }
};

// Immutable scene snapshot built on the core thread and read on the render thread.
struct Scene {
    int x0 = 0, y0 = 0, w = 0, h = 0; // world tile bounds
    Params params;
    bool has_outdoor = false;
    bool has_local_mist = false;
    std::vector<std::uint8_t> flags; // w * h: TILE_OUTDOOR | TILE_OPAQUE | TILE_HIDDEN
    std::vector<std::uint8_t> mist;  // empty if !has_local_mist, else w * h (0..255)
    std::vector<Light> lights;       // world-coordinate light sources that thin fog
    std::vector<Rect> cloud_rects, fog_rects; // disjoint draw masks in world coordinates

    bool clouds_active() const { return has_outdoor && params.has_clouds(); }
    bool fog_active() const { return (has_outdoor && params.has_weather_fog()) || has_local_mist; }
    bool active() const { return clouds_active() || fog_active(); }

    bool operator==(const Scene &o) const {
        return x0 == o.x0 && y0 == o.y0 && w == o.w && h == o.h && params == o.params &&
               has_outdoor == o.has_outdoor && has_local_mist == o.has_local_mist &&
               flags == o.flags && mist == o.mist && lights == o.lights;
    }
};

// Cached per-tile fog weights for a world-tile region. Rebuilt only when the
// Scene or region changes, never on pure animation ticks.
struct FogField {
    Rect region;
    std::vector<float> base;           // region.w * region.h: presence * light_thin
    std::vector<std::uint8_t> outdoor; // region.w * region.h: 1 = outdoor tint, 0 = indoor mist
};

namespace detail {

constexpr int LUT_SIZE = 128;
constexpr unsigned LUT_MASK = static_cast<unsigned>(LUT_SIZE - 1);
constexpr int NATURAL_CLUSTER = 3; // 3x3 world buckets for natural emitters (magma/fire)

inline float clamp01(float v) {
    return std::clamp(v, 0.0f, 1.0f);
}

inline float lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

inline float smooth(float edge0, float edge1, float x) {
    if (edge0 == edge1)
        return x < edge0 ? 0.0f : 1.0f;
    const float t = clamp01((x - edge0) / (edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}

inline float quintic(float t) {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

inline std::uint32_t to_byte(float v) {
    if (v <= 0.0f)
        return 0u;
    if (v >= 1.0f)
        return 255u;
    return static_cast<std::uint32_t>(v * 255.0f + 0.5f);
}

inline std::uint32_t pack_rgb(const light::Rgb &c) {
    return (to_byte(c.r) << 16) | (to_byte(c.g) << 8) | to_byte(c.b);
}

inline int floor_div(int a, int b) {
    return a >= 0 ? a / b : -((-a + b - 1) / b);
}

inline std::uint32_t hash_grid(int ix, int iy, int period, std::uint32_t seed) {
    const std::uint32_t mask = static_cast<std::uint32_t>(period - 1);
    const std::uint32_t ux = static_cast<std::uint32_t>(ix) & mask;
    const std::uint32_t uy = static_cast<std::uint32_t>(iy) & mask;
    std::uint32_t h = ux * 374761393u + uy * 668265263u + seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

// 16 isotropic unit gradient vectors (every 22.5 degrees).
constexpr std::array<std::array<float, 2>, 16> GRADIENTS{{
    { 1.0000000f,  0.0000000f},
    { 0.9238795f,  0.3826834f},
    { 0.7071068f,  0.7071068f},
    { 0.3826834f,  0.9238795f},
    { 0.0000000f,  1.0000000f},
    {-0.3826834f,  0.9238795f},
    {-0.7071068f,  0.7071068f},
    {-0.9238795f,  0.3826834f},
    {-1.0000000f,  0.0000000f},
    {-0.9238795f, -0.3826834f},
    {-0.7071068f, -0.7071068f},
    {-0.3826834f, -0.9238795f},
    { 0.0000000f, -1.0000000f},
    { 0.3826834f, -0.9238795f},
    { 0.7071068f, -0.7071068f},
    { 0.9238795f, -0.3826834f},
}};

inline float grad_dot(int ix, int iy, float dx, float dy, int period, std::uint32_t seed) {
    const auto &g = GRADIENTS[hash_grid(ix, iy, period, seed) & 15u];
    return g[0] * dx + g[1] * dy;
}

// Seamless 2D periodic gradient noise on [0, period) x [0, period) (period power of 2).
inline float periodic_gradient(float x, float y, int period, std::uint32_t seed) {
    const float fx = std::floor(x);
    const float fy = std::floor(y);
    const int ix = static_cast<int>(fx);
    const int iy = static_cast<int>(fy);
    const float tx = x - fx;
    const float ty = y - fy;
    const float u = quintic(tx);
    const float v = quintic(ty);

    const float n00 = grad_dot(ix,     iy,     tx,        ty,        period, seed);
    const float n10 = grad_dot(ix + 1, iy,     tx - 1.0f, ty,        period, seed);
    const float n01 = grad_dot(ix,     iy + 1, tx,        ty - 1.0f, period, seed);
    const float n11 = grad_dot(ix + 1, iy + 1, tx - 1.0f, ty - 1.0f, period, seed);
    return lerp(lerp(n00, n10, u), lerp(n01, n11, u), v);
}

struct NoiseTables {
    std::array<float, static_cast<std::size_t>(LUT_SIZE) * LUT_SIZE> a{};
    std::array<float, static_cast<std::size_t>(LUT_SIZE) * LUT_SIZE> b{};

    NoiseTables() {
        fill(a, 101u);
        fill(b, 733u);
    }

    static void fill(std::array<float, static_cast<std::size_t>(LUT_SIZE) * LUT_SIZE> &out,
                     std::uint32_t seed) {
        constexpr float inv = 1.0f / static_cast<float>(LUT_SIZE);
        float lo = 1e9f;
        float hi = -1e9f;
        for (int y = 0; y < LUT_SIZE; ++y) {
            const float v = (static_cast<float>(y) + 0.5f) * inv;
            const std::size_t row = static_cast<std::size_t>(y) * LUT_SIZE;
            for (int x = 0; x < LUT_SIZE; ++x) {
                const float u = (static_cast<float>(x) + 0.5f) * inv;
                const float val = 0.55f * periodic_gradient(u * 4.0f,  v * 4.0f,  4,  seed + 1u) +
                                  0.30f * periodic_gradient(u * 8.0f,  v * 8.0f,  8,  seed + 2u) +
                                  0.15f * periodic_gradient(u * 16.0f, v * 16.0f, 16, seed + 3u);
                out[row + static_cast<std::size_t>(x)] = val;
                lo = std::min(lo, val);
                hi = std::max(hi, val);
            }
        }
        const float span = hi - lo;
        const float scale = span > 1e-6f ? 1.0f / span : 0.0f;
        for (float &val : out)
            val = clamp01((val - lo) * scale);
    }
};

inline const NoiseTables &tables() {
    static const NoiseTables instance;
    return instance;
}

// Bilinearly sample a seamless periodic LUT where u, v wrap every 1.0.
inline float sample_lut(const float *table, float u, float v) {
    const float gx = u * static_cast<float>(LUT_SIZE) - 0.5f;
    const float gy = v * static_cast<float>(LUT_SIZE) - 0.5f;
    const float fx = std::floor(gx);
    const float fy = std::floor(gy);
    const int ix = static_cast<int>(fx);
    const int iy = static_cast<int>(fy);
    const float tx = gx - fx;
    const float ty = gy - fy;

    const unsigned x0 = static_cast<unsigned>(ix) & LUT_MASK;
    const unsigned x1 = (x0 + 1u) & LUT_MASK;
    const unsigned y0 = static_cast<unsigned>(iy) & LUT_MASK;
    const unsigned y1 = (y0 + 1u) & LUT_MASK;

    const float *row0 = table + static_cast<std::size_t>(y0) * LUT_SIZE;
    const float *row1 = table + static_cast<std::size_t>(y1) * LUT_SIZE;
    const float top = row0[x0] + tx * (row0[x1] - row0[x0]);
    const float bot = row1[x0] + tx * (row1[x1] - row1[x0]);
    return top + ty * (bot - top);
}

// Precomputed periodic phase offsets for one animation frame so inner loops
// avoid per-pixel std::fmod while staying bit-for-bit world-anchored.
struct DriftPhase {
    double off_ax, off_ay;
    double off_bx, off_by;
};

inline double wrap_offset(double drift, double period) {
    double off = std::fmod(drift, period);
    if (off < 0.0)
        off += period;
    return off;
}

inline float frac_phase(double world_coord, double off, double inv_period) {
    const double q = (world_coord - off) * inv_period;
    return static_cast<float>(q - std::floor(q));
}

inline DriftPhase fog_phase(double seconds) {
    const double t = std::isfinite(seconds) ? seconds : 0.0;
    return {
        wrap_offset( 0.55 * t, 48.0),
        wrap_offset( 0.20 * t, 48.0),
        wrap_offset(-0.35 * t, 23.0),
        wrap_offset( 0.45 * t, 23.0)
    };
}

// ---- Cloud shapes ----------------------------------------------------------
//
// Two seamless maps hold, per sample, the approximate signed distance to the
// nearest cloud outline (positive inside). Thresholding a distance field after
// bilinear sampling gives crisp, anti-aliased edges at any output resolution.
// Layer A carries lumpy banks and small puffs, layer B wind-stretched streaks.
// They drift at different velocities, so the combined sky keeps changing.

constexpr int CLOUD_TEXELS = 2;         // map samples per world tile
constexpr float CLOUD_RANGE = 6.0f;     // stored distance reach in tiles
constexpr int CLOUD_PERIOD_A = 256;     // tiles
constexpr int CLOUD_PERIOD_B = 192;     // tiles
constexpr int CLOUD_BINS = 1024;        // histogram resolution for coverage
constexpr float CLOUD_EDGE = 0.35f;     // half width of the anti-aliased edge, tiles
constexpr float WIND_X = 0.9456f;       // unit drift direction of layer A
constexpr float WIND_Y = 0.3250f;

// Deterministic stream of values in [0, 1) used to lay out the clouds.
struct Random {
    std::uint32_t state;
    float next() {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(state >> 8) * (1.0f / 16777216.0f);
    }
    float range(float lo, float hi) { return lo + (hi - lo) * next(); }
};

struct CloudMap {
    int period = 0; // tiles
    int size = 0;   // samples per side
    std::vector<float> value;           // size * size: 0.5 + distance / (2 * CLOUD_RANGE)
    std::vector<float> above;           // CLOUD_BINS + 1: fraction of samples >= bin
    std::vector<float> warp_x, warp_y;  // build-time only: outline distortion in tiles

    CloudMap(int period_tiles, std::uint32_t seed, float warp, float rough)
        : period(period_tiles), size(period_tiles * CLOUD_TEXELS) {
        const std::size_t n = static_cast<std::size_t>(size) * size;
        value.assign(n, -CLOUD_RANGE);
        warp_x.resize(n);
        warp_y.resize(n);
        std::vector<float> edge(n);
        // Noise lattice of period / 32 tiles (6..8) plus finer octaves.
        const float step = 32.0f / static_cast<float>(size);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const std::size_t i = static_cast<std::size_t>(y) * size + x;
                const float u = (static_cast<float>(x) + 0.5f) * step;
                const float v = (static_cast<float>(y) + 0.5f) * step;
                warp_x[i] = warp * periodic_gradient(u, v, 32, seed + 11u);
                warp_y[i] = warp * periodic_gradient(u, v, 32, seed + 23u);
                edge[i] = rough * (periodic_gradient(u * 2.0f, v * 2.0f, 64, seed + 37u) +
                                   0.5f * periodic_gradient(u * 4.0f, v * 4.0f, 128, seed + 41u));
            }
        }
        layout(seed);

        above.assign(CLOUD_BINS + 1, 0.0f);
        for (std::size_t i = 0; i < n; ++i) {
            const float d = value[i] + edge[i];
            value[i] = clamp01(0.5f + d * (0.5f / CLOUD_RANGE));
            const int bin = static_cast<int>(value[i] * static_cast<float>(CLOUD_BINS - 1));
            above[static_cast<std::size_t>(bin)] += 1.0f;
        }
        const float inv = 1.0f / static_cast<float>(n);
        float sum = 0.0f;
        for (int b = CLOUD_BINS; b >= 0; --b) {
            sum += above[static_cast<std::size_t>(b)];
            above[static_cast<std::size_t>(b)] = sum * inv;
        }
        warp_x = {};
        warp_y = {};
    }

    // Union an elliptical lobe (centre and half axes in tiles) into the map.
    void stamp(float cx, float cy, float a, float b, float ax, float ay) {
        const float reach = std::max(a, b) + CLOUD_RANGE + 3.0f;
        const float texel = 1.0f / static_cast<float>(CLOUD_TEXELS);
        const int x0 = static_cast<int>(std::floor((cx - reach) * CLOUD_TEXELS));
        const int x1 = static_cast<int>(std::ceil((cx + reach) * CLOUD_TEXELS));
        const int y0 = static_cast<int>(std::floor((cy - reach) * CLOUD_TEXELS));
        const int y1 = static_cast<int>(std::ceil((cy + reach) * CLOUD_TEXELS));
        const unsigned mask_size = static_cast<unsigned>(size);
        const float inv_a2 = 1.0f / (a * a);
        const float inv_b2 = 1.0f / (b * b);
        for (int y = y0; y <= y1; ++y) {
            const int wy = static_cast<int>((static_cast<unsigned>(y + size * 4)) % mask_size);
            for (int x = x0; x <= x1; ++x) {
                const int wx = static_cast<int>((static_cast<unsigned>(x + size * 4)) % mask_size);
                const std::size_t i = static_cast<std::size_t>(wy) * size + wx;
                const float px = (static_cast<float>(x) + 0.5f) * texel + warp_x[i] - cx;
                const float py = (static_cast<float>(y) + 0.5f) * texel + warp_y[i] - cy;
                const float u = px * ax + py * ay;
                const float v = py * ax - px * ay;
                const float k = std::sqrt(u * u * inv_a2 + v * v * inv_b2);
                const float g = std::sqrt(u * u * inv_a2 * inv_a2 + v * v * inv_b2 * inv_b2);
                // First-order distance to the ellipse outline.
                const float d = g > 1e-6f ? std::min((1.0f - k) * k / g, std::min(a, b))
                                          : std::min(a, b);
                value[i] = std::max(value[i], d);
            }
        }
    }

    // One cloud group per jittered 32-tile cell, so clear sky and cloud stay
    // evenly spread while sizes and shapes differ from neighbour to neighbour.
    void layout(std::uint32_t seed) {
        Random rng{seed * 2654435761u + 1u};
        const int cells = period / 32;
        const bool streaks = period == CLOUD_PERIOD_B;
        for (int gy = 0; gy < cells; ++gy) {
            for (int gx = 0; gx < cells; ++gx) {
                const float cx = static_cast<float>(gx * 32) + rng.range(4.0f, 28.0f);
                const float cy = static_cast<float>(gy * 32) + rng.range(4.0f, 28.0f);
                if (streaks) {
                    // Some high bands break into parallel, tapering ripples
                    // across the wind. Stamp only at map creation.
                    if (rng.next() < 0.36f) {
                        const float bend = rng.range(-0.8f, 0.8f);
                        for (int i = -2; i <= 2; ++i) {
                            const float along = 4.6f * i;
                            const float side = bend * i * i;
                            stamp(cx + along * WIND_X - side * WIND_Y,
                                  cy + along * WIND_Y + side * WIND_X,
                                  6.5f - 1.1f * std::abs(i), rng.range(0.7f, 1.45f),
                                  -WIND_Y, WIND_X);
                        }
                        continue;
                    }
                    // Long thin bands: a few overlapping slivers along the wind.
                    const int parts = 2 + static_cast<int>(rng.next() * 2.0f);
                    float along = 0.0f;
                    const float len = rng.range(6.0f, 11.0f);
                    for (int i = 0; i < parts; ++i) {
                        const float side = rng.range(-1.5f, 1.5f);
                        stamp(cx + along * WIND_X - side * WIND_Y,
                              cy + along * WIND_Y + side * WIND_X,
                              len * rng.range(0.7f, 1.1f), rng.range(1.1f, 2.2f), WIND_X, WIND_Y);
                        along += len * rng.range(0.8f, 1.2f);
                    }
                    continue;
                }
                // A curved bank shedding progressively smaller tufts.
                if (rng.next() < 0.25f) {
                    const float bend = rng.range(-0.28f, 0.28f);
                    for (int i = 0; i < 7; ++i) {
                        const float along = (i - 2) * 4.0f;
                        const float side = bend * i * i + rng.range(-1.4f, 1.4f);
                        const float r = 6.0f - 0.76f * i;
                        stamp(cx + along * WIND_X - side * WIND_Y,
                              cy + along * WIND_Y + side * WIND_X, r, r * 0.85f, WIND_X, WIND_Y);
                    }
                } else if (((gx + gy) & 1) == 0) {
                    const float scale = rng.range(0.75f, 1.2f);
                    const int lobes = 6 + static_cast<int>(rng.next() * 4.0f);
                    for (int i = 0; i < lobes; ++i) {
                        const float r = scale * rng.range(3.5f, 6.5f);
                        stamp(cx + scale * rng.range(-10.0f, 10.0f),
                              cy + scale * rng.range(-5.0f, 5.0f), r, r * rng.range(0.7f, 1.0f),
                              1.0f, 0.0f);
                    }
                    // A stray puff beside the bank.
                    const float r = rng.range(1.8f, 2.8f);
                    stamp(cx + rng.range(12.0f, 18.0f), cy + rng.range(-12.0f, 12.0f), r, r,
                          1.0f, 0.0f);
                } else {
                    const int puffs = 4 + static_cast<int>(rng.next() * 4.0f);
                    for (int i = 0; i < puffs; ++i) {
                        const float px = cx + rng.range(-14.0f, 14.0f);
                        const float py = cy + rng.range(-14.0f, 14.0f);
                        const float r = rng.range(1.6f, 3.4f);
                        stamp(px, py, r, r * rng.range(0.75f, 1.0f), 1.0f, 0.0f);
                        stamp(px + r * rng.range(0.5f, 0.9f), py + r * rng.range(-0.5f, 0.5f),
                              r * 0.7f, r * 0.65f, 1.0f, 0.0f);
                    }
                }
            }
        }
    }
};

struct CloudMaps {
    CloudMap a{CLOUD_PERIOD_A, 419u, 2.4f, 1.1f};
    CloudMap b{CLOUD_PERIOD_B, 977u, 1.6f, 0.7f};
};

inline const CloudMaps &cloud_maps() {
    static const CloudMaps instance;
    return instance;
}

inline DriftPhase cloud_phase(double seconds, float speed) {
    const double t = std::isfinite(seconds) ? seconds : 0.0;
    const double s = std::isfinite(speed) ? static_cast<double>(speed) : 1.0;
    return {
        wrap_offset(1.60 * s * t, CLOUD_PERIOD_A),
        wrap_offset(0.55 * s * t, CLOUD_PERIOD_A),
        wrap_offset(2.30 * s * t, CLOUD_PERIOD_B),
        wrap_offset(0.95 * s * t, CLOUD_PERIOD_B)
    };
}

// The two map samples and weight for one world coordinate along one axis.
struct Tap {
    std::size_t i0 = 0, i1 = 0;
    float t = 0.0f;
};

inline Tap cloud_tap(double world_coord, double off, const CloudMap &map) {
    const float u = frac_phase(world_coord, off, 1.0 / map.period);
    const float g = u * static_cast<float>(map.size) - 0.5f;
    const float f = std::floor(g);
    const int i = static_cast<int>(f);
    const std::size_t n = static_cast<std::size_t>(map.size);
    const std::size_t i0 = i < 0 ? n - 1 : static_cast<std::size_t>(i) % n;
    return {i0, i0 + 1 == n ? 0 : i0 + 1, g - f};
}

inline float cloud_fetch(const CloudMap &map, const Tap &x, const Tap &y) {
    const float *row0 = map.value.data() + y.i0 * static_cast<std::size_t>(map.size);
    const float *row1 = map.value.data() + y.i1 * static_cast<std::size_t>(map.size);
    const float top = row0[x.i0] + x.t * (row0[x.i1] - row0[x.i0]);
    const float bot = row1[x.i0] + x.t * (row1[x.i1] - row1[x.i0]);
    return top + y.t * (bot - top);
}

inline float eval_cloud_field(double wx, double wy, const DriftPhase &ph, const CloudMaps &maps) {
    return std::max(
        cloud_fetch(maps.a, cloud_tap(wx, ph.off_ax, maps.a), cloud_tap(wy, ph.off_ay, maps.a)),
        cloud_fetch(maps.b, cloud_tap(wx, ph.off_bx, maps.b), cloud_tap(wy, ph.off_by, maps.b)));
}

// Field value of the cloud outline that covers the share of sky wanted for this
// weather coverage (about 40% at coverage 0.5).
inline float cloud_threshold(float coverage, const CloudMaps &maps) {
    const float target = std::clamp(0.8f * coverage, 0.0f, 0.8f);
    int lo = 0, hi = CLOUD_BINS - 1;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        const std::size_t m = static_cast<std::size_t>(mid);
        const float area = 1.0f - (1.0f - maps.a.above[m]) * (1.0f - maps.b.above[m]);
        if (area > target)
            lo = mid + 1;
        else
            hi = mid;
    }
    return static_cast<float>(lo) / static_cast<float>(CLOUD_BINS - 1);
}

// Share of params.cloud_depth applied at a field value, given the outline value.
inline float cloud_mask(float value, float threshold, float overcast) {
    constexpr float PER_TILE = 0.5f / CLOUD_RANGE;
    const float edge = CLOUD_EDGE * PER_TILE;
    const float shape = smooth(threshold - edge, threshold + edge, value);
    // Slightly thicker toward the middle of a cloud.
    const float core = smooth(threshold, threshold + 3.0f * PER_TILE, value);
    const float patch = shape * (0.73f + 0.27f * core);
    // Overcast: a continuous deck with the same shapes showing as heavier lumps.
    const float soft = smooth(threshold - 3.0f * PER_TILE, threshold + 3.0f * PER_TILE, value);
    const float deck = 0.35f + 0.30f * shape + 0.35f * soft;
    return lerp(patch, deck, overcast);
}

inline float eval_fog_noise(double wx, double wy, const DriftPhase &ph, const NoiseTables &lut) {
    constexpr double INV_A = 1.0 / 48.0;
    constexpr double INV_B = 1.0 / 23.0;
    const float ua = frac_phase(wx, ph.off_ax, INV_A);
    const float va = frac_phase(wy, ph.off_ay, INV_A);
    const float ub = frac_phase(wx, ph.off_bx, INV_B);
    const float vb = frac_phase(wy, ph.off_by, INV_B);
    // A second, elongated layer folds around the slower banks. Integer
    // shears keep the LUT periodic as either drift phase wraps.
    const float bank = sample_lut(lut.a.data(), ua, va);
    const float wisp = sample_lut(lut.b.data(), ub, vb - ub + 0.18f * bank);
    return clamp01(0.5f + 1.85f * (0.68f * bank + 0.32f * wisp - 0.5f));
}

inline bool is_interior_natural(int w, int h, const std::vector<light::Cell> &cells, int x, int y) {
    if (x <= 0 || y <= 0 || x >= w - 1 || y >= h - 1)
        return false;
    const light::Cell &center = cells[static_cast<std::size_t>(y) * w + x];
    if (center.emitter.source != light::Source::Natural)
        return false;
    const int r = center.emitter.radius;
    for (int ny = y - 1; ny <= y + 1; ++ny) {
        for (int nx = x - 1; nx <= x + 1; ++nx) {
            const light::Cell &nb = cells[static_cast<std::size_t>(ny) * w + nx];
            if (nb.hidden || nb.opaque || nb.emitter.source != light::Source::Natural ||
                nb.emitter.radius < r)
                return false;
        }
    }
    return true;
}

// Bresenham visibility check between two tiles in Scene-local coordinates.
// Solid walls and hidden tiles strictly between endpoints block fog clearing.
inline bool line_of_sight(const Scene &scene, int ax, int ay, int bx, int by) {
    const auto blocks = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= scene.w || y >= scene.h)
            return true;
        return (scene.flags[static_cast<std::size_t>(y) * scene.w + x] &
                (TILE_OPAQUE | TILE_HIDDEN)) != 0u;
    };
    const int dx = std::abs(bx - ax);
    const int dy = -std::abs(by - ay);
    const int sx = ax < bx ? 1 : -1;
    const int sy = ay < by ? 1 : -1;
    int err = dx + dy;
    int x = ax;
    int y = ay;
    while (x != bx || y != by) {
        const int e2 = 2 * err;
        const bool step_x = e2 >= dy;
        const bool step_y = e2 <= dx;
        const int nx = step_x ? x + sx : x;
        const int ny = step_y ? y + sy : y;
        const bool last = nx == bx && ny == by;
        if (step_x && step_y && blocks(nx, y) && blocks(x, ny))
            return false;
        if (!last && blocks(nx, ny))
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

} // namespace detail

// Drifting cloud shape field in world coordinates, in [0, 1]: higher is deeper
// inside a cloud. Layer periods of 256 and 192 tiles exceed any usual view.
inline float sample_cloud_field(float wx, float wy, double seconds, float speed = 1.0f) {
    return detail::eval_cloud_field(static_cast<double>(wx), static_cast<double>(wy),
                                    detail::cloud_phase(seconds, speed), detail::cloud_maps());
}

// Seamless 2-layer swirling fog/mist noise in world coordinates, in [0, 1].
inline float sample_fog_noise(float wx, float wy, double seconds) {
    return detail::eval_fog_noise(static_cast<double>(wx), static_cast<double>(wy),
                                  detail::fog_phase(seconds), detail::tables());
}

// Derive cloud shadow and fog parameters from sky::Weather and sky::State.
inline Params derive_params(const sky::Weather &weather, const sky::State &sun) {
    Params p;
    const float daylight = detail::smooth(-0.08f, 0.25f, sun.elevation);
    // At night, keep only faint moonlit variation (~14% of daytime cloud depth).
    constexpr float MOON_SCALE = 0.14f;
    const float light_scale = MOON_SCALE + (1.0f - MOON_SCALE) * daylight;
    p.cloud_cool = daylight;

    switch (weather.kind) {
    case sky::WeatherKind::Clear:
        break;
    case sky::WeatherKind::Cloudy: {
        const float cover = std::isnan(weather.coverage) ? 0.0f : detail::clamp01(weather.coverage);
        if (cover > 0.001f) {
            const float overcast = detail::smooth(0.65f, 1.0f, cover);
            const float day_depth =
                detail::lerp(0.32f * detail::smooth(0.0f, 0.45f, cover), 0.22f, overcast);
            p.cloud_coverage = cover;
            p.cloud_overcast = overcast;
            p.cloud_depth = day_depth * light_scale;
            p.cloud_speed = 0.85f + 0.35f * cover;
        }
        break;
    }
    case sky::WeatherKind::Rain:
        p.cloud_coverage = 1.0f;
        p.cloud_overcast = 1.0f;
        p.cloud_depth = 0.18f * light_scale;
        p.cloud_speed = 1.70f;
        break;
    case sky::WeatherKind::Snow:
        p.cloud_coverage = 1.0f;
        p.cloud_overcast = 1.0f;
        p.cloud_depth = 0.20f * light_scale;
        p.cloud_speed = 0.85f;
        break;
    case sky::WeatherKind::Fog:
        p.fog_strength = 1.0f;
        break;
    }

    // Pale sky-lit haze color: milky daylight, warm dawn/dusk, cool slate-blue at night.
    const float luma = 0.299f * sun.color.r + 0.587f * sun.color.g + 0.114f * sun.color.b;
    const float level = std::clamp(0.18f + 0.82f * sun.strength, 0.22f, 0.94f);
    p.fog_color = {
        detail::clamp01((luma + (sun.color.r - luma) * 0.45f) * level),
        detail::clamp01((luma + (sun.color.g - luma) * 0.45f) * level),
        detail::clamp01((luma + (sun.color.b - luma) * 0.45f) * level)
    };
    p.mist_color = {0.48f, 0.54f, 0.60f};
    return p;
}

// Shadow darkening fraction in [0, params.cloud_depth] at world coordinate (wx, wy).
inline float cloud_darkness(float wx, float wy, double seconds, const Params &params) {
    if (!params.has_clouds())
        return 0.0f;
    const float threshold = detail::cloud_threshold(params.cloud_coverage, detail::cloud_maps());
    const float v = sample_cloud_field(wx, wy, seconds, params.cloud_speed);
    return detail::cloud_mask(v, threshold, params.cloud_overcast) * params.cloud_depth;
}

// Multiplicative RGB tint (1,1,1 = unshadowed) for SDL_BLENDMODE_MOD.
inline light::Rgb cloud_multiplier(float darkness, float cool) {
    if (darkness <= 0.0f)
        return {1.0f, 1.0f, 1.0f};
    const float kr = 1.0f + 0.06f * cool;
    const float kb = 1.0f - 0.12f * cool;
    return {
        detail::clamp01(1.0f - darkness * kr),
        detail::clamp01(1.0f - darkness),
        detail::clamp01(1.0f - darkness * kb)
    };
}

// Build an immutable Scene from the snapshot's light::Cell grid (row-major w x h,
// world origin (x0, y0)). local_mist is optional (null, empty, or w * h in 0..255,
// e.g. populated from DF waterfall mist / steam flows).
inline Scene build(int w, int h, const std::vector<light::Cell> &cells,
                   int x0, int y0, const sky::Weather &weather, const sky::State &sun,
                   const std::vector<std::uint8_t> *local_mist = nullptr,
                   const std::vector<std::uint8_t> *outdoor = nullptr) {
    Scene s;
    if (w <= 0 || h <= 0 || cells.size() != static_cast<std::size_t>(w) * static_cast<std::size_t>(h))
        return s;

    const Params params = derive_params(weather, sun);
    const bool use_mist =
        local_mist != nullptr && local_mist->size() == cells.size();
    const auto is_outdoor = [&](std::size_t i) {
        return outdoor ? i < outdoor->size() && (*outdoor)[i] != 0 : cells[i].sky;
    };

    bool has_outdoor = false;
    bool has_local_mist = false;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const light::Cell &c = cells[i];
        if (c.hidden || c.opaque)
            continue;
        if (is_outdoor(i))
            has_outdoor = true;
        if (use_mist && (*local_mist)[i] > 0u)
            has_local_mist = true;
    }

    const bool clouds_on = has_outdoor && params.has_clouds();
    const bool fog_on = (has_outdoor && params.has_weather_fog()) || has_local_mist;
    if (!clouds_on && !fog_on)
        return s;

    s.x0 = x0;
    s.y0 = y0;
    s.w = w;
    s.h = h;
    s.params = params;
    s.has_outdoor = has_outdoor;
    s.has_local_mist = has_local_mist;
    s.flags.resize(cells.size(), 0u);
    if (has_local_mist)
        s.mist.assign(cells.size(), 0u);

    for (std::size_t i = 0; i < cells.size(); ++i) {
        const light::Cell &c = cells[i];
        std::uint8_t f = 0u;
        if (c.hidden)
            f |= TILE_HIDDEN;
        if (c.opaque)
            f |= TILE_OPAQUE;
        if (is_outdoor(i) && !c.hidden && !c.opaque)
            f |= TILE_OUTDOOR;
        s.flags[i] = f;
        if (has_local_mist && !c.hidden && !c.opaque)
            s.mist[i] = (*local_mist)[i];
    }

    const auto build_mask = [&](std::vector<Rect> &rects, bool regional, bool mist) {
        std::vector<std::uint8_t> mask(cells.size());
        for (std::size_t i = 0; i < cells.size(); ++i)
            mask[i] = (regional && (s.flags[i] & TILE_OUTDOOR) != 0u) || (mist && s.mist[i] > 0u);
        tile_rects::rectangles(Rect{x0, y0, w, h}, mask,
                               [&](const Rect &r, std::uint8_t) { rects.push_back(r); });
    };
    if (clouds_on)
        build_mask(s.cloud_rects, true, false);
    if (!fog_on)
        return s;
    build_mask(s.fog_rects, params.has_weather_fog(), has_local_mist);

    // Extract light sources that thin fog/mist. Fixtures stay individual;
    // natural/shaft emitters are merged into 3x3 world-aligned buckets so large
    // magma lakes stay cheap and scroll-invariant.
    struct Bucket {
        float sum_x = 0.0f, sum_y = 0.0f;
        int count = 0;
        float radius = 0.0f;
        float strength = 0.0f;
    };
    std::unordered_map<std::uint64_t, Bucket> buckets;

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const light::Cell &c = cells[static_cast<std::size_t>(y) * w + x];
            if (c.hidden || c.emitter.radius <= 0)
                continue;
            const float peak = std::max({c.emitter.color.r, c.emitter.color.g, c.emitter.color.b});
            const float strength = detail::clamp01(peak * c.transmission);
            if (strength <= 0.05f)
                continue;
            const float radius = static_cast<float>(c.emitter.radius) * 0.95f;
            const int wx = x0 + x;
            const int wy = y0 + y;

            if (c.emitter.source == light::Source::Torch ||
                c.emitter.source == light::Source::Candle) {
                s.lights.push_back({static_cast<float>(wx) + 0.5f + c.emitter.dx,
                                    static_cast<float>(wy) + 0.5f + c.emitter.dy,
                                    radius, strength});
                continue;
            }
            if (detail::is_interior_natural(w, h, cells, x, y))
                continue;
            const int bx = detail::floor_div(wx, detail::NATURAL_CLUSTER);
            const int by = detail::floor_div(wy, detail::NATURAL_CLUSTER);
            const std::uint64_t key =
                (static_cast<std::uint64_t>(static_cast<std::uint32_t>(bx)) << 32) |
                static_cast<std::uint64_t>(static_cast<std::uint32_t>(by));
            Bucket &b = buckets[key];
            b.sum_x += static_cast<float>(wx) + 0.5f;
            b.sum_y += static_cast<float>(wy) + 0.5f;
            ++b.count;
            b.radius = std::max(b.radius, radius);
            b.strength = std::max(b.strength, strength);
        }
    }
    // Sort bucket keys for deterministic light ordering and Scene::operator== stability.
    std::vector<std::uint64_t> keys;
    keys.reserve(buckets.size());
    for (const auto &kv : buckets)
        keys.push_back(kv.first);
    std::sort(keys.begin(), keys.end());
    for (std::uint64_t key : keys) {
        const Bucket &b = buckets[key];
        const float inv = 1.0f / static_cast<float>(b.count);
        s.lights.push_back({b.sum_x * inv, b.sum_y * inv, b.radius, b.strength});
    }
    return s;
}

// Compute per-tile fog weights for `region` (world tiles), including radial
// wall-occluded thinning around light sources.
inline void prepare_fog(const Scene &scene, const Rect &region, FogField &out) {
    out.region = region;
    if (region.w <= 0 || region.h <= 0 || !scene.fog_active()) {
        out.base.clear();
        out.outdoor.clear();
        return;
    }
    const std::size_t count =
        static_cast<std::size_t>(region.w) * static_cast<std::size_t>(region.h);
    out.base.assign(count, 0.0f);
    out.outdoor.assign(count, 0u);

    const bool weather_fog = scene.params.has_weather_fog();
    const bool has_mist = scene.has_local_mist && scene.mist.size() == scene.flags.size();
    bool any_fog = false;

    for (int ry = 0; ry < region.h; ++ry) {
        const int wy = region.y + ry;
        const int sy = wy - scene.y0;
        if (sy < 0 || sy >= scene.h)
            continue;
        const std::size_t srow = static_cast<std::size_t>(sy) * scene.w;
        const std::size_t rrow = static_cast<std::size_t>(ry) * region.w;
        for (int rx = 0; rx < region.w; ++rx) {
            const int wx = region.x + rx;
            const int sx = wx - scene.x0;
            if (sx < 0 || sx >= scene.w)
                continue;
            const std::uint8_t f = scene.flags[srow + static_cast<std::size_t>(sx)];
            if ((f & (TILE_HIDDEN | TILE_OPAQUE)) != 0u)
                continue;
            const bool is_out = (f & TILE_OUTDOOR) != 0u;
            const float wf = (is_out && weather_fog) ? scene.params.fog_strength : 0.0f;
            const float lm = has_mist
                ? static_cast<float>(scene.mist[srow + static_cast<std::size_t>(sx)]) * (1.0f / 255.0f)
                : 0.0f;
            const float presence = std::max(wf, lm);
            if (presence > 0.001f) {
                out.base[rrow + static_cast<std::size_t>(rx)] = presence;
                out.outdoor[rrow + static_cast<std::size_t>(rx)] = is_out ? 1u : 0u;
                any_fog = true;
            }
        }
    }

    if (!any_fog || scene.lights.empty())
        return;

    // Accumulate smooth light clearing with Bresenham wall occlusion so indoor
    // torches never punch holes through solid walls into outdoor fog.
    std::vector<float> clear(count, 0.0f);
    for (const Light &l : scene.lights) {
        if (l.radius <= 0.01f || l.strength <= 0.01f)
            continue;
        const int tx0 = std::max(region.x, static_cast<int>(std::floor(l.x - l.radius)));
        const int ty0 = std::max(region.y, static_cast<int>(std::floor(l.y - l.radius)));
        const int tx1 = std::min(region.x + region.w - 1, static_cast<int>(std::floor(l.x + l.radius)));
        const int ty1 = std::min(region.y + region.h - 1, static_cast<int>(std::floor(l.y + l.radius)));
        if (tx0 > tx1 || ty0 > ty1)
            continue;

        const int l_sx = static_cast<int>(std::floor(l.x)) - scene.x0;
        const int l_sy = static_cast<int>(std::floor(l.y)) - scene.y0;
        const float r2 = l.radius * l.radius;
        const float inv_r = 1.0f / l.radius;

        for (int wy = ty0; wy <= ty1; ++wy) {
            const float dy = (static_cast<float>(wy) + 0.5f) - l.y;
            const float dy2 = dy * dy;
            if (dy2 >= r2)
                continue;
            const int ry = wy - region.y;
            const std::size_t rrow = static_cast<std::size_t>(ry) * region.w;
            for (int wx = tx0; wx <= tx1; ++wx) {
                const std::size_t idx = rrow + static_cast<std::size_t>(wx - region.x);
                if (out.base[idx] <= 0.001f)
                    continue;
                const float dx = (static_cast<float>(wx) + 0.5f) - l.x;
                const float d2 = dx * dx + dy2;
                if (d2 >= r2)
                    continue;
                const float u = std::sqrt(d2) * inv_r;
                const float fall = 1.0f - detail::smooth(0.0f, 1.0f, u);
                const float k = detail::clamp01(l.strength * fall);
                if (k <= 0.001f)
                    continue;
                // Skip ray check if this light can barely increase clearing.
                const float next = 1.0f - (1.0f - clear[idx]) * (1.0f - k);
                if (next <= clear[idx] + 0.002f)
                    continue;
                if (!detail::line_of_sight(scene, l_sx, l_sy, wx - scene.x0, wy - scene.y0))
                    continue;
                clear[idx] = next;
            }
        }
    }

    for (std::size_t i = 0; i < count; ++i) {
        if (clear[i] > 0.0f)
            out.base[i] *= (1.0f - MAX_LIGHT_CLEAR * clear[i]);
    }
}

// Rasterize drifting cloud shadows for `region` into ARGB8888 (row-major,
// (region.w * samples) x (region.h * samples)) for SDL_BLENDMODE_MOD
// (0xffffffff = unshadowed).
inline void rasterize_clouds(const Scene &scene, const Rect &region, double seconds,
                             std::vector<std::uint32_t> &pixels, int samples = 1) {
    if (region.w <= 0 || region.h <= 0 || samples <= 0) {
        pixels.clear();
        return;
    }
    const std::size_t step = static_cast<std::size_t>(samples);
    const std::size_t width = static_cast<std::size_t>(region.w) * step;
    const std::size_t count = width * static_cast<std::size_t>(region.h) * step;
    pixels.assign(count, 0xffffffffu);
    if (!scene.clouds_active())
        return;

    const Params &p = scene.params;
    const detail::DriftPhase ph = detail::cloud_phase(seconds, p.cloud_speed);
    const detail::CloudMaps &maps = detail::cloud_maps();
    const float threshold = detail::cloud_threshold(p.cloud_coverage, maps);

    // Field value -> pixel, so the per-sample work is two map lookups.
    constexpr int SHADES = 2048;
    std::array<std::uint32_t, SHADES> shade{};
    for (int i = 0; i < SHADES; ++i) {
        const float v = static_cast<float>(i) / static_cast<float>(SHADES - 1);
        const float dark = detail::cloud_mask(v, threshold, p.cloud_overcast) * p.cloud_depth;
        shade[static_cast<std::size_t>(i)] =
            dark <= 0.001f ? 0xffffffffu
                           : 0xff000000u | detail::pack_rgb(cloud_multiplier(dark, p.cloud_cool));
    }

    const double inv = 1.0 / samples;
    std::vector<detail::Tap> xa(width), xb(width);
    for (std::size_t i = 0; i < width; ++i) {
        const double wx = region.x + (static_cast<double>(i) + 0.5) * inv;
        xa[i] = detail::cloud_tap(wx, ph.off_ax, maps.a);
        xb[i] = detail::cloud_tap(wx, ph.off_bx, maps.b);
    }

    for (int ry = 0; ry < region.h; ++ry) {
        const int wy = region.y + ry;
        const int sy = wy - scene.y0;
        if (sy < 0 || sy >= scene.h)
            continue;
        const std::size_t srow = static_cast<std::size_t>(sy) * scene.w;
        for (int j = 0; j < samples; ++j) {
            const double dwy = wy + (static_cast<double>(j) + 0.5) * inv;
            const detail::Tap ya = detail::cloud_tap(dwy, ph.off_ay, maps.a);
            const detail::Tap yb = detail::cloud_tap(dwy, ph.off_by, maps.b);
            const std::size_t row =
                (static_cast<std::size_t>(ry) * step + static_cast<std::size_t>(j)) * width;
            for (int rx = 0; rx < region.w; ++rx) {
                const int sx = region.x + rx - scene.x0;
                if (sx < 0 || sx >= scene.w)
                    continue;
                if ((scene.flags[srow + static_cast<std::size_t>(sx)] & TILE_OUTDOOR) == 0u)
                    continue;
                const std::size_t first = static_cast<std::size_t>(rx) * step;
                for (std::size_t i = first; i < first + step; ++i) {
                    const float v = std::max(detail::cloud_fetch(maps.a, xa[i], ya),
                                             detail::cloud_fetch(maps.b, xb[i], yb));
                    pixels[row + i] = shade[static_cast<std::size_t>(
                        v * static_cast<float>(SHADES - 1) + 0.5f)];
                }
            }
        }
    }
}

// Rasterize drifting fog/mist for `field.region` into ARGB8888 (row-major,
// region.w * region.h) for SDL_BLENDMODE_BLEND. Transparent pixels (alpha = 0)
// retain the pale haze RGB so hardware linear filtering never creates dark
// fringes along doorways or wall edges.
inline void rasterize_fog(const Scene &scene, const FogField &field, double seconds,
                          std::vector<std::uint32_t> &pixels) {
    const Rect &region = field.region;
    if (region.w <= 0 || region.h <= 0) {
        pixels.clear();
        return;
    }
    const std::size_t count =
        static_cast<std::size_t>(region.w) * static_cast<std::size_t>(region.h);
    const std::uint32_t fog_rgb = detail::pack_rgb(scene.params.fog_color);
    const std::uint32_t mist_rgb = detail::pack_rgb(scene.params.mist_color);
    const std::uint32_t empty_rgb = scene.params.has_weather_fog() ? fog_rgb : mist_rgb;
    pixels.assign(count, empty_rgb); // alpha = 0, RGB = haze color

    if (!scene.fog_active() || field.base.size() != count || field.outdoor.size() != count)
        return;

    const detail::DriftPhase ph = detail::fog_phase(seconds);
    const detail::NoiseTables &lut = detail::tables();

    for (int ry = 0; ry < region.h; ++ry) {
        const double dwy = static_cast<double>(region.y + ry) + 0.5;
        const std::size_t rrow = static_cast<std::size_t>(ry) * region.w;
        for (int rx = 0; rx < region.w; ++rx) {
            const std::size_t idx = rrow + static_cast<std::size_t>(rx);
            const float base = field.base[idx];
            if (base <= 0.001f)
                continue;
            const float n =
                detail::eval_fog_noise(static_cast<double>(region.x + rx) + 0.5, dwy, ph, lut);
            // Continuous pale haze with drifting wisps and denser rolling banks.
            const float alpha = detail::clamp01(base * (0.27f + 0.73f * n) * MAX_FOG_ALPHA);
            const std::uint32_t a = detail::to_byte(alpha);
            const std::uint32_t rgb = field.outdoor[idx] != 0u ? fog_rgb : mist_rgb;
            pixels[idx] = (a << 24) | rgb;
        }
    }
}

} // namespace clouds
