// df-lighting: procedural weather precipitation (rain, snow) and fireflies.
// Plain C++17, no DFHack or SDL includes.
#pragma once

#include "sky.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace precip {

// Per-tile bitflags populated on the core thread for the active z-level.
constexpr std::uint8_t TILE_OUTDOOR = 1u << 0; // open to sky, discovered, above ground, non-wall
constexpr std::uint8_t TILE_GROUND  = 1u << 1; // outdoor tile with floor/ramp/liquid for splashes
constexpr std::uint8_t TILE_HABITAT = 1u << 2; // outdoor grass, plant, tree, or water for fireflies

constexpr std::uint8_t TILE_SEEN    = 1u << 3; // discovered open tile, where spores may drift

// Hard particle caps to keep CPU and SDL geometry cost bounded at any zoom.
constexpr int MAX_RAIN_STREAKS  = 900;
constexpr int MAX_RAIN_SPLASHES = 260;
constexpr int MAX_SNOW_FLAKES   = 700;
constexpr int MAX_FIREFLIES     = 160;
constexpr int MAX_PARTICLES     = 1200;
constexpr int MAX_MOTES         = 90; // spores of glowing cavern plants

// Procedural sprite atlas dimensions (each sprite occupies one 64x64 cell).
constexpr int SPRITE_SIZE   = 64;
constexpr int BLEND_CELLS   = 3; // 0: rain streak, 1: rain splash, 2: snowflake
constexpr int ADD_CELLS     = 2; // 0: firefly halo, 1: firefly core
constexpr int BLEND_ATLAS_W = SPRITE_SIZE * BLEND_CELLS;
constexpr int BLEND_ATLAS_H = SPRITE_SIZE;
constexpr int ADD_ATLAS_W   = SPRITE_SIZE * ADD_CELLS;
constexpr int ADD_ATLAS_H   = SPRITE_SIZE;

struct ViewRect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

struct Conditions {
    sky::WeatherKind weather = sky::WeatherKind::Clear;
    float precip_intensity = 0.0f;  // [0, 1] for Rain or Snow
    float firefly_intensity = 0.0f; // [0, 1] for warm-season clear nights
    float wind_x = 0.28f;           // [-1, 1] horizontal wind (+east, -west)
    float sky_brightness = 1.0f;    // [0, 1] outdoor daylight/moonlight level

    bool operator==(const Conditions &o) const {
        return weather == o.weather && precip_intensity == o.precip_intensity &&
               firefly_intensity == o.firefly_intensity && wind_x == o.wind_x &&
               sky_brightness == o.sky_brightness;
    }
};

// A place that gives off glowing spores, in the colour of its plant.
struct Mote {
    float x = 0, y = 0; // world tiles
    float r = 1, g = 1, b = 1;
    std::uint32_t seed = 0;

    bool operator==(const Mote &o) const {
        return x == o.x && y == o.y && r == o.r && g == o.g && b == o.b && seed == o.seed;
    }
};

struct Field {
    int x0 = 0;
    int y0 = 0;
    int z = 0;
    int w = 0;
    int h = 0;
    std::vector<std::uint8_t> tiles; // row-major w * h mask of TILE_* bits
    Conditions conditions{};
    bool any_outdoor = false;
    bool any_habitat = false;
    std::vector<Mote> motes;

    bool operator==(const Field &o) const {
        return x0 == o.x0 && y0 == o.y0 && z == o.z && w == o.w && h == o.h &&
               any_outdoor == o.any_outdoor && any_habitat == o.any_habitat &&
               conditions == o.conditions && tiles == o.tiles && motes == o.motes;
    }

    bool valid() const {
        return w > 0 && h > 0 &&
               tiles.size() == static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    }

    bool active() const { return valid() && (!motes.empty() || weather_active()); }

    bool weather_active() const {
        if (!valid() || !any_outdoor)
            return false;
        if ((conditions.weather == sky::WeatherKind::Rain ||
             conditions.weather == sky::WeatherKind::Snow) &&
            std::isfinite(conditions.precip_intensity) && conditions.precip_intensity > 0.0f) {
            return true;
        }
        if (conditions.weather == sky::WeatherKind::Clear && any_habitat &&
            std::isfinite(conditions.firefly_intensity) && conditions.firefly_intensity > 0.0f) {
            return true;
        }
        return false;
    }

    std::uint8_t at(int wx, int wy) const {
        const int lx = wx - x0;
        const int ly = wy - y0;
        if (lx < 0 || ly < 0 || lx >= w || ly >= h)
            return 0u;
        return tiles[static_cast<std::size_t>(ly) * static_cast<std::size_t>(w) +
                     static_cast<std::size_t>(lx)];
    }

    bool is_outdoor(int wx, int wy) const {
        return (at(wx, wy) & TILE_OUTDOOR) != 0u;
    }

    bool is_ground(int wx, int wy) const {
        constexpr std::uint8_t mask = TILE_OUTDOOR | TILE_GROUND;
        return (at(wx, wy) & mask) == mask;
    }

    bool near_habitat(int wx, int wy) const {
        if (!is_outdoor(wx, wy))
            return false;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                if ((at(wx + dx, wy + dy) & TILE_HABITAT) != 0u)
                    return true;
            }
        }
        return false;
    }
};

enum class Kind : std::uint8_t {
    RainStreak,
    RainSplash,
    SnowFlake,
    FireflyGlow,
    FireflyCore,
    MoteGlow, // drawn like the fireflies, but under a roof
    MoteCore
};

struct Particle {
    Kind kind = Kind::RainStreak;
    float wx = 0.0f;     // world-space x center in tile coordinates
    float wy = 0.0f;     // world-space y center in tile coordinates
    float width = 0.0f;  // width in world tiles (perpendicular to dir for streaks)
    float height = 0.0f; // height/length in world tiles (along dir for streaks)
    float dir_x = 0.0f;  // unit orientation vector x
    float dir_y = 1.0f;  // unit orientation vector y
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;
};

namespace detail {

constexpr double PI = 3.14159265358979323846;
constexpr float PI_F = 3.14159265f;

inline float clampf(float v, float lo, float hi) {
    if (!std::isfinite(v))
        return lo;
    return v < lo ? lo : (v > hi ? hi : v);
}

inline float smoothstep(float edge0, float edge1, float x) {
    if (edge0 == edge1)
        return x < edge0 ? 0.0f : 1.0f;
    const float t = clampf((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline int floor_div(int a, int b) {
    return a >= 0 ? (a / b) : (-1 - ((-1 - a) / b));
}

inline int tile_floor(float v) {
    return static_cast<int>(std::floor(v));
}

inline std::uint32_t hash_u32(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

inline std::uint32_t hash4(int a, int b, int c, int d) {
    std::uint32_t h = hash_u32(static_cast<std::uint32_t>(a) * 374761393u + 0x9e3779b9u);
    h = hash_u32(h ^ (static_cast<std::uint32_t>(b) * 668265263u));
    h = hash_u32(h ^ (static_cast<std::uint32_t>(c) * 2246822519u));
    h = hash_u32(h ^ (static_cast<std::uint32_t>(d) * 3266489917u));
    return h;
}

// Uniform float in [0, 1).
inline float hash_unit(std::uint32_t h) {
    return static_cast<float>(h >> 8) * (1.0f / 16777216.0f);
}

inline int choose_cell_size(int view_w, int view_h, int min_cell) {
    int cell = min_cell;
    while (cell < 16 && (view_w / cell) * (view_h / cell) > 900)
        cell *= 2;
    return cell;
}

inline bool in_view_padded(float wx, float wy, const ViewRect &view, float pad) {
    return wx >= static_cast<float>(view.x) - pad &&
           wx <= static_cast<float>(view.x + view.w) + pad &&
           wy >= static_cast<float>(view.y) - pad &&
           wy <= static_cast<float>(view.y + view.h) + pad;
}

inline std::uint32_t pack_white_alpha(float alpha) {
    const float clamped = clampf(alpha, 0.0f, 1.0f);
    const std::uint32_t a = static_cast<std::uint32_t>(clamped * 255.0f + 0.5f);
    return (a << 24) | 0x00ffffffu;
}

inline void generate_rain(const Field &field, const ViewRect &view, double seconds,
                          std::vector<Particle> &out) {
    const float intensity = clampf(field.conditions.precip_intensity, 0.0f, 1.0f);
    if (intensity <= 0.0f)
        return;

    const float raw_wind = std::isfinite(field.conditions.wind_x)
                               ? clampf(field.conditions.wind_x, -1.0f, 1.0f)
                               : 0.28f;
    // Keep at least a gentle natural slant so falling rain reads clearly.
    const float slant = std::abs(raw_wind) < 0.10f ? (raw_wind < 0.0f ? -0.22f : 0.22f) : raw_wind;
    const float sky_b = clampf(field.conditions.sky_brightness, 0.0f, 1.0f);

    const float vy_base = 13.5f + 5.5f * intensity;
    const float vx_base = slant * vy_base * 0.34f;
    const float speed_base = std::sqrt(vx_base * vx_base + vy_base * vy_base);
    const float dir_x = vx_base / speed_base;
    const float dir_y = vy_base / speed_base;

    const int cell_size = choose_cell_size(view.w, view.h, 2);
    const float view_area = static_cast<float>(std::max(1, view.w * view.h));
    const float cells_in_view =
        std::max(1.0f, view_area / static_cast<float>(cell_size * cell_size));
    const float effective_cap =
        static_cast<float>(MAX_RAIN_STREAKS) * 0.85f * (0.30f + 0.70f * intensity);
    const float target_streaks =
        std::min(effective_cap, (0.055f + 0.145f * intensity) * view_area);
    const float expected_per_cell = target_streaks / cells_in_view;
    const int slots = std::clamp(static_cast<int>(std::ceil(expected_per_cell)), 1, 4);
    const float slot_prob = std::min(1.0f, expected_per_cell / static_cast<float>(slots));

    // Drops land inside their cell (mx, my), arriving from upwind (-vx, -vy).
    // Pad the landing-cell search downwind so streaks still crossing the view are included.
    const int pad_left = vx_base < 0.0f ? 6 : 2;
    const int pad_right = vx_base > 0.0f ? 6 : 2;
    const int pad_top = 2;
    const int pad_bottom = 16;

    const int mx0 = floor_div(view.x - pad_left, cell_size);
    const int mx1 = floor_div(view.x + view.w - 1 + pad_right, cell_size);
    const int my0 = floor_div(view.y - pad_top, cell_size);
    const int my1 = floor_div(view.y + view.h - 1 + pad_bottom, cell_size);

    const float lum = 0.50f + 0.50f * sky_b;
    const float streak_r = 0.72f * lum;
    const float streak_g = 0.85f * lum;
    const float streak_b = 0.99f * lum;
    const float splash_r = 0.78f * lum;
    const float splash_g = 0.89f * lum;
    const float splash_b = 1.00f * lum;

    const float splash_chance = 0.30f + 0.35f * intensity;
    constexpr float splash_dur = 0.24f;

    int streak_count = 0;
    int splash_count = 0;

    for (int my = my0; my <= my1; ++my) {
        const float cell_y0 = static_cast<float>(my * cell_size);
        for (int mx = mx0; mx <= mx1; ++mx) {
            const float cell_x0 = static_cast<float>(mx * cell_size);
            for (int slot = 0; slot < slots; ++slot) {
                const std::uint32_t base_h = hash4(mx, my, slot, field.z * 131 + 0x5241494e);
                if (hash_unit(base_h) >= slot_prob)
                    continue;

                const std::uint32_t h1 = hash_u32(base_h ^ 0x1b873593u);
                const std::uint32_t h2 = hash_u32(base_h ^ 0x85ebca6bu);
                const double life = 0.42 + 0.24 * static_cast<double>(hash_unit(h1));
                const double phase0 = static_cast<double>(hash_unit(h2));
                const double cycle_time = seconds / life + phase0;
                const double cycle_floor = std::floor(cycle_time);
                const float age = static_cast<float>(cycle_time - cycle_floor);
                const std::int64_t cycle_i64 = static_cast<std::int64_t>(cycle_floor);
                const int cycle_id =
                    static_cast<int>(static_cast<std::uint64_t>(cycle_i64) & 0x7fffffffULL);

                // 1. Falling slanted rain streak.
                if (streak_count < MAX_RAIN_STREAKS &&
                    static_cast<int>(out.size()) < MAX_PARTICLES) {
                    const std::uint32_t cyc_h =
                        hash4(mx, my, slot * 31 + field.z * 97, cycle_id);
                    const float ux = hash_unit(cyc_h);
                    const float uy = hash_unit(hash_u32(cyc_h ^ 0x27d4eb2du));
                    const float uvar = hash_unit(hash_u32(cyc_h ^ 0xc2b2ae35u));

                    const float land_x = cell_x0 + ux * static_cast<float>(cell_size);
                    const float land_y = cell_y0 + uy * static_cast<float>(cell_size);
                    const float speed_scale = 0.84f + 0.34f * uvar;
                    const float rem = (1.0f - age) * static_cast<float>(life) * speed_scale;
                    const float wx = land_x - vx_base * rem;
                    const float wy = land_y - vy_base * rem;

                    if (in_view_padded(wx, wy, view, 1.0f) &&
                        field.is_outdoor(tile_floor(wx), tile_floor(wy))) {
                        float len = (0.52f + 0.38f * intensity) * (0.78f + 0.44f * uvar);
                        float half = len * 0.5f;
                        const auto tips_outdoor = [&](float h_len) {
                            return field.is_outdoor(tile_floor(wx + dir_x * h_len),
                                                    tile_floor(wy + dir_y * h_len)) &&
                                   field.is_outdoor(tile_floor(wx - dir_x * h_len),
                                                    tile_floor(wy - dir_y * h_len));
                        };
                        bool fits = tips_outdoor(half);
                        if (!fits) {
                            len *= 0.5f;
                            half *= 0.5f;
                            fits = tips_outdoor(half);
                        }
                        if (fits) {
                            const float env = smoothstep(0.0f, 0.12f, age) *
                                              (1.0f - smoothstep(0.84f, 1.0f, age));
                            const float alpha =
                                (0.26f + 0.30f * intensity) * (0.65f + 0.35f * uvar) * env;
                            if (alpha > 0.01f) {
                                const float width = 0.075f + 0.035f * uvar;
                                out.push_back({Kind::RainStreak, wx, wy, width, len, dir_x, dir_y,
                                               streak_r, streak_g, streak_b, alpha});
                                ++streak_count;
                            }
                        }
                    }
                }

                // 2. Small splash ripple right where the previous drop landed on ground.
                const float elapsed = age * static_cast<float>(life);
                if (elapsed < splash_dur && splash_count < MAX_RAIN_SPLASHES &&
                    static_cast<int>(out.size()) < MAX_PARTICLES) {
                    const int prev_cycle =
                        static_cast<int>(static_cast<std::uint64_t>(cycle_i64 - 1) & 0x7fffffffULL);
                    const std::uint32_t prev_h =
                        hash4(mx, my, slot * 31 + field.z * 97, prev_cycle);
                    if (hash_unit(hash_u32(prev_h ^ 0x517cc1b7u)) < splash_chance) {
                        const float ux = hash_unit(prev_h);
                        const float uy = hash_unit(hash_u32(prev_h ^ 0x27d4eb2du));
                        const float land_x = cell_x0 + ux * static_cast<float>(cell_size);
                        const float land_y = cell_y0 + uy * static_cast<float>(cell_size);
                        if (in_view_padded(land_x, land_y, view, 0.5f) &&
                            field.is_ground(tile_floor(land_x), tile_floor(land_y))) {
                            const float s = elapsed / splash_dur;
                            const float radius = 0.08f + 0.22f * std::sqrt(s);
                            const float alpha = (0.30f + 0.26f * intensity) *
                                                std::sin(PI_F * s) * (1.0f - 0.30f * s);
                            if (alpha > 0.01f) {
                                out.push_back({Kind::RainSplash, land_x, land_y, 2.0f * radius,
                                               1.25f * radius, 0.0f, 1.0f, splash_r, splash_g,
                                               splash_b, alpha});
                                ++splash_count;
                            }
                        }
                    }
                }
            }
        }
    }
}

inline void generate_snow(const Field &field, const ViewRect &view, double seconds,
                          std::vector<Particle> &out) {
    const float intensity = clampf(field.conditions.precip_intensity, 0.0f, 1.0f);
    if (intensity <= 0.0f)
        return;

    const float wind = std::isfinite(field.conditions.wind_x)
                           ? clampf(field.conditions.wind_x, -1.0f, 1.0f)
                           : 0.28f;
    const float sky_b = clampf(field.conditions.sky_brightness, 0.0f, 1.0f);

    const int cell_size = choose_cell_size(view.w, view.h, 2);
    const float view_area = static_cast<float>(std::max(1, view.w * view.h));
    const float cells_in_view =
        std::max(1.0f, view_area / static_cast<float>(cell_size * cell_size));
    const float effective_cap =
        static_cast<float>(MAX_SNOW_FLAKES) * 0.85f * (0.30f + 0.70f * intensity);
    const float target_flakes =
        std::min(effective_cap, (0.045f + 0.115f * intensity) * view_area);
    const float expected_per_cell = target_flakes / cells_in_view;
    const int slots = std::clamp(static_cast<int>(std::ceil(expected_per_cell)), 1, 4);
    const float slot_prob = std::min(1.0f, expected_per_cell / static_cast<float>(slots));

    const int pad_x = 7;
    const int pad_y = 8;
    const int mx0 = floor_div(view.x - pad_x, cell_size);
    const int mx1 = floor_div(view.x + view.w - 1 + pad_x, cell_size);
    const int my0 = floor_div(view.y - pad_y, cell_size);
    const int my1 = floor_div(view.y + view.h - 1 + pad_y, cell_size);

    const float lum = 0.62f + 0.38f * sky_b;
    const float snow_r = 0.92f * lum;
    const float snow_g = 0.96f * lum;
    const float snow_b = 1.00f * lum;

    int flake_count = 0;

    for (int my = my0; my <= my1; ++my) {
        const float cell_y0 = static_cast<float>(my * cell_size);
        for (int mx = mx0; mx <= mx1; ++mx) {
            const float cell_x0 = static_cast<float>(mx * cell_size);
            for (int slot = 0; slot < slots; ++slot) {
                if (flake_count >= MAX_SNOW_FLAKES ||
                    static_cast<int>(out.size()) >= MAX_PARTICLES)
                    return;

                const std::uint32_t base_h = hash4(mx, my, slot, field.z * 149 + 0x534e4f57);
                if (hash_unit(base_h) >= slot_prob)
                    continue;

                const std::uint32_t h1 = hash_u32(base_h ^ 0x1b873593u);
                const std::uint32_t h2 = hash_u32(base_h ^ 0x85ebca6bu);
                const double life = 2.8 + 1.8 * static_cast<double>(hash_unit(h1));
                const double phase0 = static_cast<double>(hash_unit(h2));
                const double cycle_time = seconds / life + phase0;
                const double cycle_floor = std::floor(cycle_time);
                const float age = static_cast<float>(cycle_time - cycle_floor);
                const int cycle_id = static_cast<int>(
                    static_cast<std::uint64_t>(static_cast<std::int64_t>(cycle_floor)) &
                    0x7fffffffULL);

                const std::uint32_t cyc_h = hash4(mx, my, slot * 37 + field.z * 89, cycle_id);
                const float ux = hash_unit(cyc_h);
                const float uy = hash_unit(hash_u32(cyc_h ^ 0x27d4eb2du));
                const float depth = hash_unit(hash_u32(cyc_h ^ 0xc2b2ae35u));
                const float u_freq = hash_unit(hash_u32(cyc_h ^ 0x9e3779b1u));
                const float u_amp = hash_unit(hash_u32(cyc_h ^ 0x517cc1b7u));
                const double sway_phase =
                    2.0 * PI * static_cast<double>(hash_unit(hash_u32(cyc_h ^ 0x165667b1u)));

                const float ax = cell_x0 + ux * static_cast<float>(cell_size);
                const float ay = cell_y0 + uy * static_cast<float>(cell_size);
                const float drift_t = (age - 0.5f) * static_cast<float>(life);

                const float vy = (1.35f + 1.05f * intensity) * (0.75f + 0.50f * depth);
                const float vx = wind * (0.85f + 0.75f * intensity) * (0.80f + 0.40f * depth);
                const double sway_freq = 0.42 + 0.40 * static_cast<double>(u_freq);
                const float sway_amp = (0.32f + 0.45f * u_amp) * (0.80f + 0.40f * depth);
                const double angle = 2.0 * PI * sway_freq * seconds + sway_phase;

                const float wx = ax + vx * drift_t + sway_amp * static_cast<float>(std::sin(angle));
                const float wy = ay + vy * drift_t +
                                 0.08f * static_cast<float>(std::cos(angle * 1.37));

                if (!in_view_padded(wx, wy, view, 1.0f))
                    continue;
                if (!field.is_outdoor(tile_floor(wx), tile_floor(wy)))
                    continue;

                const float env = smoothstep(0.0f, 0.16f, age) *
                                  (1.0f - smoothstep(0.80f, 1.0f, age));
                const float alpha = (0.46f + 0.36f * depth) * env;
                if (alpha <= 0.01f)
                    continue;

                const float diam = 0.16f + 0.20f * depth;
                out.push_back({Kind::SnowFlake, wx, wy, diam, diam, 0.0f, 1.0f, snow_r, snow_g,
                               snow_b, alpha});
                ++flake_count;
            }
        }
    }
}

inline void generate_fireflies(const Field &field, const ViewRect &view, double seconds,
                               std::vector<Particle> &out) {
    const float intensity = clampf(field.conditions.firefly_intensity, 0.0f, 1.0f);
    if (intensity <= 0.0f || !field.any_habitat)
        return;

    const int cell_size = choose_cell_size(view.w, view.h, 4);
    const float view_area = static_cast<float>(std::max(1, view.w * view.h));
    const float cells_in_view =
        std::max(1.0f, view_area / static_cast<float>(cell_size * cell_size));
    const float effective_cap = static_cast<float>(MAX_FIREFLIES) * 0.85f * intensity;
    const float cell_prob = std::min(0.55f * intensity, effective_cap / cells_in_view);

    const int pad = 2;
    const int mx0 = floor_div(view.x - pad, cell_size);
    const int mx1 = floor_div(view.x + view.w - 1 + pad, cell_size);
    const int my0 = floor_div(view.y - pad, cell_size);
    const int my1 = floor_div(view.y + view.h - 1 + pad, cell_size);

    const int cell_tiles = cell_size * cell_size;
    const int max_probes = std::min(cell_tiles, 32);
    const int mask = cell_tiles - 1; // cell_size is a power of two (4, 8, or 16)

    int firefly_count = 0;

    for (int my = my0; my <= my1; ++my) {
        const int cy0 = my * cell_size;
        for (int mx = mx0; mx <= mx1; ++mx) {
            if (firefly_count >= MAX_FIREFLIES ||
                static_cast<int>(out.size()) + 2 > MAX_PARTICLES)
                return;

            const std::uint32_t seed = hash4(mx, my, field.z, 0x46495245);
            if (hash_unit(seed) >= cell_prob)
                continue;

            // Deterministically probe tiles in this world macro-cell for habitat.
            const std::uint32_t probe_h = hash_u32(seed ^ 0x27d4eb2du);
            const int start = static_cast<int>(probe_h & static_cast<std::uint32_t>(mask));
            constexpr int stride = 5; // coprime to power-of-two cell_tiles
            int anchor_tx = 0;
            int anchor_ty = 0;
            bool found = false;
            for (int i = 0; i < max_probes; ++i) {
                const int idx = (start + i * stride) & mask;
                const int tx = mx * cell_size + (idx % cell_size);
                const int ty = cy0 + (idx / cell_size);
                if (field.near_habitat(tx, ty)) {
                    anchor_tx = tx;
                    anchor_ty = ty;
                    found = true;
                    break;
                }
            }
            if (!found)
                continue;

            const std::uint32_t h1 = hash_u32(seed ^ 0x1b873593u);
            const std::uint32_t h2 = hash_u32(seed ^ 0x85ebca6bu);
            const std::uint32_t h3 = hash_u32(seed ^ 0xc2b2ae35u);
            const std::uint32_t h4 = hash_u32(seed ^ 0x9e3779b1u);
            const std::uint32_t h5 = hash_u32(seed ^ 0x517cc1b7u);
            const std::uint32_t h6 = hash_u32(seed ^ 0x165667b1u);

            const float ax = static_cast<float>(anchor_tx) + 0.25f + 0.50f * hash_unit(h1);
            const float ay = static_cast<float>(anchor_ty) + 0.25f + 0.50f * hash_unit(h2);

            const float r1 = 0.42f + 0.42f * hash_unit(h3);
            const float r2 = 0.18f + 0.20f * hash_unit(h4);
            const double w1 = 0.48 + 0.44 * static_cast<double>(hash_unit(h5));
            const double w2 = 0.85 + 0.55 * static_cast<double>(hash_unit(h6));
            const double p1 = 2.0 * PI * static_cast<double>(hash_unit(hash_u32(h1 ^ h3)));
            const double p2 = 2.0 * PI * static_cast<double>(hash_unit(hash_u32(h2 ^ h4)));
            const double p3 = 2.0 * PI * static_cast<double>(hash_unit(hash_u32(h3 ^ h5)));
            const double p4 = 2.0 * PI * static_cast<double>(hash_unit(hash_u32(h4 ^ h6)));

            const float wx = ax + r1 * static_cast<float>(std::sin(w1 * seconds + p1)) +
                             r2 * static_cast<float>(std::cos(w2 * seconds + p2));
            const float wy = ay + r1 * static_cast<float>(std::cos(w1 * 0.87 * seconds + p3)) +
                             r2 * static_cast<float>(std::sin(w2 * 1.13 * seconds + p4));

            if (!in_view_padded(wx, wy, view, 1.0f))
                continue;
            // Never drift indoors or under roofs.
            if (!field.is_outdoor(tile_floor(wx), tile_floor(wy)))
                continue;

            // Natural bioluminescent pulse: dark rest punctuated by a warm flash.
            const double period = 2.6 + 2.8 * static_cast<double>(hash_unit(hash_u32(h5 ^ 0x3c6ef372u)));
            const double blink_phase = static_cast<double>(hash_unit(hash_u32(h6 ^ 0xbb67ae85u)));
            const float duty = 0.24f + 0.14f * hash_unit(hash_u32(h1 ^ 0xa54ff53au));
            const double cyc = seconds / period + blink_phase;
            const float u = static_cast<float>(cyc - std::floor(cyc));
            if (u >= duty)
                continue;

            const float s = u / duty;
            float pulse = smoothstep(0.0f, 0.32f, s) * (1.0f - smoothstep(0.38f, 1.0f, s));
            pulse *= 0.90f + 0.10f * static_cast<float>(std::sin(seconds * 11.0 + p1));
            if (pulse < 0.015f)
                continue;

            const float hue = hash_unit(hash_u32(h2 ^ 0x510e527fu));
            const float sz = hash_unit(hash_u32(h3 ^ 0x9b05688cu));

            const float glow_r = 1.00f - 0.12f * hue;
            const float glow_g = 0.78f + 0.16f * hue;
            const float glow_b = 0.20f + 0.12f * hue;
            const float glow_diam = (1.10f + 0.45f * sz) * (0.85f + 0.25f * pulse);
            const float glow_alpha = (0.20f + 0.10f * sz) * pulse * intensity;

            const float core_r = 1.00f;
            const float core_g = 0.96f;
            const float core_b = 0.62f + 0.14f * hue;
            const float core_diam = (0.18f + 0.08f * sz) * (0.80f + 0.30f * pulse);
            const float core_alpha = (0.85f + 0.15f * sz) * pulse * intensity;

            out.push_back({Kind::FireflyGlow, wx, wy, glow_diam, glow_diam, 0.0f, 1.0f, glow_r,
                           glow_g, glow_b, glow_alpha});
            out.push_back({Kind::FireflyCore, wx, wy, core_diam, core_diam, 0.0f, 1.0f, core_r,
                           core_g, core_b, core_alpha});
            ++firefly_count;
        }
    }
}

// Slow spores: each rises and sways for a few seconds, fading in and out.
inline void generate_motes(const Field &field, const ViewRect &view, double seconds,
                           std::vector<Particle> &out) {
    int near = 0;
    for (const Mote &m : field.motes)
        near += in_view_padded(m.x, m.y, view, 1.0f);
    if (near == 0)
        return;
    // Over the cap, thin evenly across the view.
    const float keep = std::min(1.0f, static_cast<float>(MAX_MOTES) / static_cast<float>(near));
    int count = 0;
    for (const Mote &m : field.motes) {
        if (count >= MAX_MOTES || static_cast<int>(out.size()) + 2 > MAX_PARTICLES)
            return;
        if (!in_view_padded(m.x, m.y, view, 1.0f) ||
            hash_unit(hash_u32(m.seed ^ 0x2545f491u)) >= keep)
            continue;
        const float u1 = hash_unit(hash_u32(m.seed ^ 0x1b873593u));
        const float u2 = hash_unit(hash_u32(m.seed ^ 0x85ebca6bu));
        const double period = 7.0 + 6.0 * u1;
        const double cycle = seconds / period + u2;
        const float age = static_cast<float>(cycle - std::floor(cycle));
        // A new path each time.
        const std::uint32_t path = hash_u32(
            m.seed + static_cast<std::uint32_t>(static_cast<std::int64_t>(std::floor(cycle))) *
                         0x9e3779b9u);
        const float start = hash_unit(path), side = hash_unit(hash_u32(path ^ 0x27d4eb2du));
        const float wx = m.x + (start - 0.5f) * 1.2f + (side - 0.5f) * age +
                         0.18f * std::sin(6.2831853f * (1.5f * age + start));
        const float wy = m.y + 0.4f - (0.9f + 0.7f * side) * age;
        if ((field.at(tile_floor(wx), tile_floor(wy)) & TILE_SEEN) == 0u)
            continue;
        const float fade = std::sin(PI_F * age);
        const float alpha = fade * fade;
        if (alpha < 0.02f)
            continue;
        out.push_back({Kind::MoteGlow, wx, wy, 0.55f, 0.55f, 0.0f, 1.0f, m.r, m.g, m.b,
                       0.28f * alpha});
        out.push_back({Kind::MoteCore, wx, wy, 0.14f, 0.14f, 0.0f, 1.0f, 0.4f + 0.6f * m.r,
                       0.4f + 0.6f * m.g, 0.4f + 0.6f * m.b, 0.75f * alpha});
        ++count;
    }
}

} // namespace detail

// Convert DF weather/cloud/rainfall fields into precipitation intensity in [0, 1].
// cumulus and stratus are 0..3 (from region_weather_bits); front is 0..3;
// biome_rainfall is 0..100 (from region_map_entry::rainfall).
inline float weather_intensity(sky::WeatherKind kind, int cumulus = 0, int stratus = 0,
                               int front = 0, int biome_rainfall = 50,
                               bool is_override = false) {
    if (kind != sky::WeatherKind::Rain && kind != sky::WeatherKind::Snow)
        return 0.0f;
    if (is_override)
        return 0.75f;

    constexpr float cumulus_w[4] = {0.0f, 0.10f, 0.22f, 0.35f};
    constexpr float stratus_w[4] = {0.0f, 0.08f, 0.18f, 0.30f};
    const int c = std::clamp(cumulus, 0, 3);
    const int s = std::clamp(stratus, 0, 3);
    const float f = front != 0 ? 0.10f : 0.0f;
    const float rain_bias = 0.15f * detail::clampf(static_cast<float>(biome_rainfall) / 100.0f,
                                                   0.0f, 1.0f);
    return detail::clampf(0.28f + std::max(cumulus_w[c], stratus_w[s]) + f + rain_bias,
                          0.25f, 1.0f);
}

// Horizontal wind in [-1, 1] (+east, -west) from region_daily_winds bits.
// Falls back to a gentle breeze when calm so rain keeps a natural slant.
inline float wind_from_bits(bool east1, bool west1, bool east2, bool west2) {
    float w = 0.0f;
    if (east1) w += 0.45f;
    if (east2) w += 0.45f;
    if (west1) w -= 0.45f;
    if (west2) w -= 0.45f;
    if (std::abs(w) < 0.05f)
        return 0.28f;
    return detail::clampf(w, -1.0f, 1.0f);
}

// Activity in [0, 1] for warm-season clear-night fireflies.
// region_temp_urists uses DF Urists (10000 = 0 C, 10030 ~ 17 C).
inline float firefly_activity(std::int64_t tick, float sun_elevation, sky::WeatherKind weather,
                              bool daynight_on = true, int region_temp_urists = 10030) {
    if (!daynight_on || weather != sky::WeatherKind::Clear || !std::isfinite(sun_elevation))
        return 0.0f;

    const float night = detail::smoothstep(0.02f, -0.12f, sun_elevation);
    if (night <= 0.0f)
        return 0.0f;

    std::int64_t year_tick = tick % sky::TICKS_PER_YEAR;
    if (year_tick < 0)
        year_tick += sky::TICKS_PER_YEAR;
    const double year_phase = static_cast<double>(year_tick) / static_cast<double>(sky::TICKS_PER_YEAR);
    // Matches sky.h: peaks at +1 in midsummer, -1 in midwinter.
    const float summer = static_cast<float>(std::sin(2.0 * detail::PI * (year_phase - 0.125)));
    const float season = detail::smoothstep(-0.15f, 0.45f, summer);
    if (season <= 0.0f)
        return 0.0f;

    const float temp = detail::smoothstep(10005.0f, 10022.0f, static_cast<float>(region_temp_urists));
    return night * season * temp;
}

inline Conditions make_conditions(std::int64_t tick, const sky::State &sun,
                                  const sky::Weather &weather, bool daynight_on,
                                  int cumulus = 0, int stratus = 0, int front = 0,
                                  int biome_rainfall = 50, float wind_x = 0.28f,
                                  int region_temp_urists = 10030,
                                  bool weather_is_override = false) {
    Conditions c;
    c.weather = weather.kind;
    c.precip_intensity = weather_intensity(weather.kind, cumulus, stratus, front, biome_rainfall,
                                           weather_is_override);
    c.firefly_intensity = firefly_activity(tick, sun.elevation, weather.kind, daynight_on,
                                           region_temp_urists);
    c.wind_x = std::isfinite(wind_x) ? detail::clampf(wind_x, -1.0f, 1.0f) : 0.28f;
    c.sky_brightness = daynight_on ? detail::clampf(sun.strength, 0.0f, 1.0f) : 1.0f;
    return c;
}

// Generate all active world-anchored particles visible in view at real-time seconds.
inline void generate(const Field &field, const ViewRect &view, double seconds,
                     std::vector<Particle> &out) {
    out.clear();
    if (!field.active() || view.w <= 0 || view.h <= 0)
        return;

    const double t = std::isfinite(seconds) ? seconds : 0.0;
    detail::generate_motes(field, view, t, out);
    if (!field.weather_active())
        return;
    switch (field.conditions.weather) {
    case sky::WeatherKind::Rain:
        detail::generate_rain(field, view, t, out);
        break;
    case sky::WeatherKind::Snow:
        detail::generate_snow(field, view, t, out);
        break;
    case sky::WeatherKind::Clear:
        detail::generate_fireflies(field, view, t, out);
        break;
    case sky::WeatherKind::Cloudy:
    case sky::WeatherKind::Fog:
        break;
    }
}

// Build procedural ARGB8888 sprite atlas for alpha-blended particles (192x64):
//   cell 0: slanted rain streak (tapered teardrop, leading head at +v)
//   cell 1: rain splash (expanding ripple ring + crown droplets)
//   cell 2: snowflake (soft 6-fold crystalline flake)
// RGB is pure white everywhere so linear filtering never produces dark fringes.
inline void build_blend_atlas(std::vector<std::uint32_t> &pixels) {
    pixels.assign(static_cast<std::size_t>(BLEND_ATLAS_W) * static_cast<std::size_t>(BLEND_ATLAS_H),
                  0x00ffffffu);
    const float inv_half = 2.0f / static_cast<float>(SPRITE_SIZE);

    for (int y = 0; y < SPRITE_SIZE; ++y) {
        const float ny = (static_cast<float>(y) + 0.5f) * inv_half - 1.0f;
        const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(BLEND_ATLAS_W);
        for (int x = 0; x < SPRITE_SIZE; ++x) {
            const float nx = (static_cast<float>(x) + 0.5f) * inv_half - 1.0f;
            const float r = std::sqrt(nx * nx + ny * ny);
            const float border_x = 1.0f - detail::smoothstep(0.78f, 0.88f, std::abs(nx));
            const float border_y = 1.0f - detail::smoothstep(0.78f, 0.88f, std::abs(ny));

            // Cell 0: rain streak (bright leading drop near ny = +0.55, soft tail toward ny = -0.85).
            float a_streak = 0.0f;
            if (std::abs(nx) < 0.88f && std::abs(ny) < 0.88f) {
                const float width_taper = 0.14f + 0.11f * detail::smoothstep(-0.85f, 0.60f, ny);
                const float across = std::exp(-(nx * nx) / (2.0f * width_taper * width_taper));
                const float along = detail::smoothstep(-0.86f, 0.45f, ny) *
                                    (1.0f - detail::smoothstep(0.55f, 0.86f, ny));
                a_streak = across * along * border_x * border_y;
            }
            pixels[row + static_cast<std::size_t>(x)] = detail::pack_white_alpha(a_streak);

            // Cell 1: rain splash (delicate ripple ring + 3 subtle crown droplets).
            float a_splash = 0.0f;
            if (r < 0.88f) {
                const float d_ring = r - 0.58f;
                const float ring = std::exp(-(d_ring * d_ring) / (2.0f * 0.085f * 0.085f));
                const float inner = 0.25f * std::exp(-(r * r) / (2.0f * 0.18f * 0.18f));
                // Three small droplets along the upper arc of the splash.
                float drops = 0.0f;
                constexpr float dx_pts[3] = {-0.48f, 0.0f, 0.48f};
                constexpr float dy_pts[3] = {-0.38f, -0.58f, -0.38f};
                for (int k = 0; k < 3; ++k) {
                    const float ddx = nx - dx_pts[k];
                    const float ddy = ny - dy_pts[k];
                    drops = std::max(drops,
                                     0.65f * std::exp(-(ddx * ddx + ddy * ddy) / (2.0f * 0.07f * 0.07f)));
                }
                const float edge = 1.0f - detail::smoothstep(0.76f, 0.88f, r);
                a_splash = std::min(1.0f, std::max(ring + inner, drops)) * edge;
            }
            pixels[row + static_cast<std::size_t>(SPRITE_SIZE + x)] =
                detail::pack_white_alpha(a_splash);

            // Cell 2: snowflake (soft fluffy disc with subtle 6-fold crystalline lobes).
            float a_snow = 0.0f;
            if (r < 0.88f) {
                const float angle = std::atan2(ny, nx);
                const float lobe = 1.0f + 0.16f * std::cos(6.0f * angle);
                const float reff = r / lobe;
                const float body = 1.0f - detail::smoothstep(0.08f, 0.72f, reff);
                const float core = 0.35f * std::exp(-(r * r) / (2.0f * 0.22f * 0.22f));
                const float edge = 1.0f - detail::smoothstep(0.75f, 0.88f, r);
                a_snow = std::min(1.0f, body * body * 0.85f + core) * edge;
            }
            pixels[row + static_cast<std::size_t>(2 * SPRITE_SIZE + x)] =
                detail::pack_white_alpha(a_snow);
        }
    }
}

// Build procedural ARGB8888 sprite atlas for additive firefly glow & core (128x64):
//   cell 0: soft radial glow halo
//   cell 1: tight bright firefly point core
inline void build_add_atlas(std::vector<std::uint32_t> &pixels) {
    pixels.assign(static_cast<std::size_t>(ADD_ATLAS_W) * static_cast<std::size_t>(ADD_ATLAS_H),
                  0x00ffffffu);
    const float inv_half = 2.0f / static_cast<float>(SPRITE_SIZE);

    for (int y = 0; y < SPRITE_SIZE; ++y) {
        const float ny = (static_cast<float>(y) + 0.5f) * inv_half - 1.0f;
        const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(ADD_ATLAS_W);
        for (int x = 0; x < SPRITE_SIZE; ++x) {
            const float nx = (static_cast<float>(x) + 0.5f) * inv_half - 1.0f;
            const float r2 = nx * nx + ny * ny;
            const float r = std::sqrt(r2);

            // Cell 0: smooth wide Gaussian halo fading cleanly to 0 before the border.
            float a_halo = 0.0f;
            if (r < 0.88f) {
                const float edge = 1.0f - detail::smoothstep(0.68f, 0.88f, r);
                a_halo = std::exp(-4.2f * r2) * edge;
            }
            pixels[row + static_cast<std::size_t>(x)] = detail::pack_white_alpha(a_halo);

            // Cell 1: crisp pinpoint core.
            float a_core = 0.0f;
            if (r < 0.88f) {
                const float edge = 1.0f - detail::smoothstep(0.60f, 0.85f, r);
                a_core = std::exp(-14.0f * r2) * edge;
            }
            pixels[row + static_cast<std::size_t>(SPRITE_SIZE + x)] =
                detail::pack_white_alpha(a_core);
        }
    }
}

} // namespace precip
