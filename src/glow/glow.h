// df-lighting: data for the shader glow pass. Plain C++, no DFHack, SDL or D3D.
#pragma once

#include "light.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace glow {

constexpr int SUB = 4;            // occluder texels per tile, each way
constexpr int MAX_LIGHTS = 64;    // per region; must match the shader
constexpr int REGION = 8;         // the glow is drawn in squares of this many world tiles
constexpr int CLUSTER = 3;        // emitters are merged within 3x3 world tiles
constexpr int MAX_TEXTURE = 2048; // snapshots wider than this get no glow

constexpr float MAGMA_REACH = 6.5f; // tiles; must stay within the snapshot margin
constexpr float FIRE_REACH = 7.5f;

struct Light {
    float x = 0, y = 0; // tiles, relative to the snapshot origin
    float radius = 0;
    float intensity = 0;
    std::uint32_t seed = 0; // flicker seed, fixed to the world position
    bool steady = false;    // light from another level, perhaps daylight: no flicker
    bool fire = false;
    bool candle = false; // pale and steady
    bool fixture = false;
    bool fungus = false; // a cavern plant: weak, coloured, slowly breathing
    light::Rgb tint;     // fungus or fixture colour, zero for ordinary candles

    bool operator==(const Light &o) const {
        return x == o.x && y == o.y && radius == o.radius && intensity == o.intensity &&
               seed == o.seed && steady == o.steady && fire == o.fire && candle == o.candle &&
               fixture == o.fixture && fungus == o.fungus && tint == o.tint;
    }
};

// One texel is 0xAARRGGBB:
//   R  signed distance to the nearest occluder edge, 0.5 + 0.5 * tiles
//   G  flags (64 = outdoors, 128 = undiscovered) and 6 bits of transmission
//   B  255 wall, 128 fire, low six bits on open tiles store pane absorption by column
//   A  how strongly the tile itself shines
struct Scene {
    int w = 0, h = 0; // in tiles
    std::vector<std::uint32_t> texels; // (w * SUB) x (h * SUB)
    std::vector<Light> lights;
    std::vector<std::uint32_t> bounce; // w x h from bounce::pack, or empty
    bool has_medium = false;
    std::vector<std::pair<int, int>> glass; // tinted tiles only
    float sky_dimming = 0.3f; // glow multiplier outdoors

    bool animated() const {
        return std::any_of(lights.begin(), lights.end(), [](const Light &l) {
            return !l.steady;
        });
    }

    bool operator==(const Scene &o) const {
        return w == o.w && h == o.h && texels == o.texels && lights == o.lights &&
               bounce == o.bounce && glass == o.glass && has_medium == o.has_medium &&
               sky_dimming == o.sky_dimming;
    }
};

namespace detail {

inline bool emits(const light::Cell &c) { return !c.hidden && c.emitter.radius > 0; }

inline bool is_fire(const light::Emitter &e) { return e.color.g > 0.65f * e.color.r; }

// Magma and fire, as opposed to fixtures: they shine and are clustered.
inline bool natural(const light::Cell &c) {
    return emits(c) && c.emitter.source == light::Source::Natural;
}

// Light from another level is clustered like magma and fire but does not shine.
inline bool clustered(const light::Cell &c) {
    return natural(c) || (emits(c) && c.emitter.source == light::Source::Shaft);
}

// Pale light: daylight and candles.
inline bool is_pale(const light::Emitter &e) {
    return e.source == light::Source::Shaft && e.color.b > 0.55f * e.color.r;
}

// Emitters that may share a light.
inline bool alike(const light::Emitter &a, const light::Emitter &b) {
    return a.source == b.source && is_fire(a) == is_fire(b) && is_pale(a) == is_pale(b);
}

inline std::uint32_t mix(std::uint32_t h) {
    h = (h ^ (h >> 16)) * 0x7feb352du;
    h = (h ^ (h >> 15)) * 0x846ca68bu;
    return h ^ (h >> 16);
}

inline std::uint32_t seed(int wx, int wy) {
    return mix(mix(static_cast<std::uint32_t>(wx)) + static_cast<std::uint32_t>(wy));
}

// Smooth value noise over time, -1 to 1.
inline float noise(std::uint32_t s, float t) {
    const float cell = std::floor(t);
    const auto i = static_cast<std::uint32_t>(static_cast<std::int32_t>(cell));
    const auto value = [s](std::uint32_t k) {
        return static_cast<float>(mix(s + k * 0x9e3779b9u) >> 8) * (2.0f / 16777215.0f) - 1.0f;
    };
    float f = t - cell;
    f = f * f * (3.0f - 2.0f * f);
    const float a = value(i);
    return a + (value(i + 1u) - a) * f;
}

// Three octaves, each half as strong as the one below (roughly 1/f), with some
// gain since the sum rarely comes near its extremes. -1 to 1.
inline float flame(std::uint32_t s, float t) {
    const float n = (noise(s, t) + 0.5f * noise(s ^ 0x5bd1e995u, t * 2.13f) +
                     0.25f * noise(s ^ 0x27d4eb2fu, t * 4.41f)) / 1.75f;
    return std::min(1.0f, std::max(-1.0f, 1.4f * n));
}

inline std::uint32_t byte(float v) {
    return static_cast<std::uint32_t>(std::min(1.0f, std::max(0.0f, v)) * 255.0f + 0.5f);
}

struct Map {
    int w, h;
    const std::vector<light::Cell> &cells;

    const light::Cell &at(int x, int y) const { return cells[y * w + x]; }
    // Everything outside the snapshot counts as solid.
    bool solid(int x, int y) const {
        return x < 0 || y < 0 || x >= w || y >= h || at(x, y).opaque || at(x, y).hidden;
    }
};

// Only the eight neighbours can be within one tile. Bit i means neighbour
// i differs from the centre, so each mask has one fixed distance field for
// open centres and one for solid centres (including rounding at 0.5).
constexpr int NEIGHBOUR_X[] = {-1, 0, 1, -1, 1, -1, 0, 1};
constexpr int NEIGHBOUR_Y[] = {-1, -1, -1, 0, 0, 1, 1, 1};
using Distances = std::array<std::uint8_t, SUB * SUB>;

inline const Distances &distances(bool solid, int mask) {
    static const auto table = [] {
        std::array<Distances, 512> data{};
        for (int bits = 0; bits < 256; ++bits)
            for (int i = 0; i < SUB * SUB; ++i) {
                const float x = (i % SUB + 0.5f) / SUB, y = (i / SUB + 0.5f) / SUB;
                float d = 1;
                for (int j = 0; j < 8; ++j) {
                    if (!(bits & (1 << j)))
                        continue;
                    const int nx = NEIGHBOUR_X[j], ny = NEIGHBOUR_Y[j];
                    const float dx = std::max({nx - x, 0.0f, x - (nx + 1)});
                    const float dy = std::max({ny - y, 0.0f, y - (ny + 1)});
                    d = std::min(d, std::sqrt(dx * dx + dy * dy));
                }
                data[bits][i] = static_cast<std::uint8_t>(byte(0.5f + 0.5f * d));
                data[bits + 256][i] = static_cast<std::uint8_t>(byte(0.5f - 0.5f * d));
            }
        return data;
    }();
    return table[mask + (solid ? 256 : 0)];
}

inline void fill_texels(const Map &m, Scene &s) {
    const int tw = m.w * SUB;
    s.texels.assign(static_cast<size_t>(tw) * m.h * SUB, 0);
    for (int y = 0; y < m.h; ++y) {
        for (int x = 0; x < m.w; ++x) {
            const light::Cell &c = m.at(x, y);
            const bool solid = m.solid(x, y);
            int mask = 0;
            for (int i = 0; i < 8; ++i)
                if (m.solid(x + NEIGHBOUR_X[i], y + NEIGHBOUR_Y[i]) != solid)
                    mask |= 1 << i;
            const auto &field = distances(solid, mask);

            const auto transmission = static_cast<std::uint32_t>(std::lround(63 * c.transmission));
            s.has_medium |= !c.hidden && transmission < 63u;
            const std::uint32_t g = (c.hidden ? 128u : c.sky ? 64u : 0u) | transmission;
            std::uint32_t b = 0, a = 0;
            if (!c.hidden && c.opaque)
                b = 255u;
            if (natural(c)) { // a fixture's tile keeps its own art
                b = is_fire(c.emitter) ? 128u : b;
                a = byte(c.emitter.color.r * c.transmission);
            }
            const auto &p = c.pane;
            const bool tint = !solid && (p.r || p.g || p.b);
            if (tint)
                s.glass.emplace_back(x, y);
            const std::uint32_t flags = (a << 24) | (g << 8) | b;

            for (int sy = 0; sy < SUB; ++sy) {
                auto *row = s.texels.data() + static_cast<size_t>(y * SUB + sy) * tw + x * SUB;
                for (int sx = 0; sx < SUB; ++sx)
                    row[sx] = flags | (field[sy * SUB + sx] << 16);
                if (tint) {
                    row[0] |= p.r;
                    row[1] |= p.g;
                    row[2] |= p.b;
                    row[3] |= 1; // marker for the shader's transmission lookup
                }
            }
        }
    }
}

// An emitter surrounded by emitters, as inside a magma lake.
inline bool interior(const Map &m, int x, int y) {
    for (int ny = y - 1; ny <= y + 1; ++ny)
        for (int nx = x - 1; nx <= x + 1; ++nx)
            if (nx < 0 || ny < 0 || nx >= m.w || ny >= m.h ||
                !natural(m.at(nx, ny)) || !alike(m.at(x, y).emitter, m.at(nx, ny).emitter))
                return false;
    return true;
}

inline int floor_div(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

// One light per connected group of boundary emitters within a CLUSTER square,
// so that a light never sits between two groups separated by a wall.
inline std::vector<Light> find_lights(const Map &m, int world_x0, int world_y0) {
    std::vector<Light> lights;
    std::vector<char> used(static_cast<size_t>(m.w) * m.h, 0);
    std::vector<int> group;
    const auto bucket_x = [&](int x) { return floor_div(world_x0 + x, CLUSTER); };
    const auto bucket_y = [&](int y) { return floor_div(world_y0 + y, CLUSTER); };

    for (int i = 0; i < m.w * m.h; ++i) {
        const int x = i % m.w, y = i / m.w;
        if (used[i] || !emits(m.at(x, y)))
            continue;
        const light::Emitter &own = m.at(x, y).emitter;
        if (own.source == light::Source::Torch ||
            light::is_candle(own.source)) { // each fixture is its own light
            Light l;
            l.x = x + 0.5f + own.dx;
            l.y = y + 0.5f + own.dy;
            l.candle = light::is_candle(own.source);
            l.fire = !l.candle;
            l.fixture = true;
            // The tile solver uses scaled RGB. Glow needs brightness separate
            // from hue so dimmed amber keeps the original warm tint.
            const float peak = std::max({own.color.r, own.color.g, own.color.b});
            if (l.fire || own.source == light::Source::TintedCandle) {
                l.tint = peak > 0 ? light::scaled(own.color, 1.0f / peak) : light::Rgb{};
                if (l.fire && own.color == light::scaled(light::AMBER, peak))
                    l.tint = {1, 0.66f, 0.26f};
            }
            l.radius = static_cast<float>(own.radius);
            l.intensity = l.candle ? 0.6f * peak / 0.90f : 0.75f * peak;
            l.seed = seed(world_x0 + x, world_y0 + y);
            lights.push_back(l);
            continue;
        }
        // Preset flame colours would lose the hue carried through a shaft.
        if (light::filtered(own.source)) {
            Light l;
            l.x = x + 0.5f;
            l.y = y + 0.5f;
            l.steady = own.source == light::Source::FilteredShaft;
            const float peak = std::max({own.color.r, own.color.g, own.color.b});
            l.tint = peak > 0 ? light::scaled(own.color, 1 / peak) : light::Rgb{};
            l.radius = static_cast<float>(own.radius);
            l.intensity = peak * (l.steady ? 0.55f : 0.7f);
            l.seed = seed(world_x0 + x, world_y0 + y);
            lights.push_back(l);
            continue;
        }
        if (own.source == light::Source::Dwarf) {
            // Merge citizens connected through open floor within a CLUSTER square
            // so a crowded hall stays cheap and dim without bleeding across walls.
            const int bx = bucket_x(x), by = bucket_y(y);
            const int bx0 = bx * CLUSTER - world_x0, by0 = by * CLUSTER - world_y0;
            std::uint16_t seen = 0;
            int queue[CLUSTER * CLUSTER];
            int head = 0, tail = 0;
            const auto local_bit = [&](int nx, int ny) {
                return static_cast<std::uint16_t>(1u << ((ny - by0) * CLUSTER + (nx - bx0)));
            };
            seen |= local_bit(x, y);
            queue[tail++] = i;
            used[i] = 1;
            float mx = 0, my = 0, strength = 0;
            int count = 0;
            while (head < tail) {
                const int j = queue[head++];
                const int cx = j % m.w, cy = j / m.w;
                if (emits(m.at(cx, cy)) && m.at(cx, cy).emitter.source == light::Source::Dwarf) {
                    used[j] = 1;
                    mx += static_cast<float>(cx);
                    my += static_cast<float>(cy);
                    strength = std::max(strength, m.at(cx, cy).emitter.color.r);
                    ++count;
                }
                for (int ny = std::max(0, cy - 1); ny <= std::min(m.h - 1, cy + 1); ++ny) {
                    for (int nx = std::max(0, cx - 1); nx <= std::min(m.w - 1, cx + 1); ++nx) {
                        if (bucket_x(nx) != bx || bucket_y(ny) != by || m.solid(nx, ny) ||
                            (nx != cx && ny != cy && m.solid(nx, cy) && m.solid(cx, ny)))
                            continue;
                        const std::uint16_t bit = local_bit(nx, ny);
                        if (seen & bit)
                            continue;
                        seen |= bit;
                        queue[tail++] = ny * m.w + nx;
                    }
                }
            }
            mx /= count;
            my /= count;
            int best = queue[0];
            float best_d = 1e9f;
            for (int n = 0; n < tail; ++n) {
                const int j = queue[n];
                const float dx = j % m.w - mx, dy = j / m.w - my;
                if (dx * dx + dy * dy < best_d) {
                    best_d = dx * dx + dy * dy;
                    best = j;
                }
            }
            Light l;
            l.x = best % m.w + 0.5f;
            l.y = best / m.w + 0.5f;
            l.fire = true;
            l.steady = true;
            l.radius = static_cast<float>(own.radius);
            l.intensity = strength * 0.35f;
            l.seed = seed(world_x0 + best % m.w, world_y0 + best / m.w);
            lights.push_back(l);
            continue;
        }
        const bool shaft = own.source == light::Source::Shaft;
        if (!shaft && interior(m, x, y))
            continue;
        const bool pale = is_pale(own);
        const bool fire = !pale && is_fire(own);
        group.assign(1, i);
        used[i] = 1;
        for (size_t n = 0; n < group.size(); ++n) {
            const int cx = group[n] % m.w, cy = group[n] / m.w;
            for (int ny = std::max(0, cy - 1); ny <= std::min(m.h - 1, cy + 1); ++ny) {
                for (int nx = std::max(0, cx - 1); nx <= std::min(m.w - 1, cx + 1); ++nx) {
                    const int j = ny * m.w + nx;
                    if (used[j] || bucket_x(nx) != bucket_x(x) || bucket_y(ny) != bucket_y(y) ||
                        (nx != cx && ny != cy && m.solid(nx, cy) && m.solid(cx, ny)) ||
                        !clustered(m.at(nx, ny)) || !alike(m.at(nx, ny).emitter, own) ||
                        (!shaft && interior(m, nx, ny)))
                        continue;
                    used[j] = 1;
                    group.push_back(j);
                }
            }
        }

        float mx = 0, my = 0, strength = 0;
        for (int j : group) {
            mx += static_cast<float>(j % m.w);
            my += static_cast<float>(j / m.w);
            strength = std::max(strength, m.cells[j].emitter.color.r);
        }
        mx /= group.size();
        my /= group.size();
        int best = group[0];
        float best_d = 1e9f;
        for (int j : group) {
            const float dx = j % m.w - mx, dy = j / m.w - my;
            if (dx * dx + dy * dy < best_d) {
                best_d = dx * dx + dy * dy;
                best = j;
            }
        }

        Light l;
        l.x = best % m.w + 0.5f;
        l.y = best / m.w + 0.5f;
        l.fire = fire;
        l.radius = (fire ? FIRE_REACH : MAGMA_REACH) * (0.4f + 0.6f * strength);
        l.intensity = strength * (0.55f + 0.15f * std::min<int>(3, static_cast<int>(group.size())));
        if (shaft) { // quieter than a source on this level
            l.steady = true;
            l.candle = pale;
            float radius = 0;
            for (int j : group)
                radius = std::max(radius, static_cast<float>(m.cells[j].emitter.radius));
            l.radius = radius;
            l.intensity = strength * 0.55f;
        }
        const int wx = world_x0 + best % m.w, wy = world_y0 + best / m.w;
        l.seed = seed(wx, wy);
        lights.push_back(l);
    }
    return lights;
}

} // namespace detail

// Flicker: the largest relative change of a flame, and how fast it moves.
constexpr float FIRE_HZ = 2.5f;
constexpr float MAGMA_HZ = 0.25f;
constexpr float FIRE_FLICKER = 0.10f;   // intensity
constexpr float MAGMA_FLICKER = 0.07f;
constexpr float CANDLE_FLICKER = 0.015f;
constexpr float FIRE_BREATH = 0.03f;    // radius
constexpr float MAGMA_BREATH = 0.015f;
constexpr float WARMTH_GREEN = 0.06f;   // dips are more orange, flares more yellow
constexpr float WARMTH_BLUE = 0.12f;

// Cavern plants breathe: each at its own pace, 6 to 12 seconds, and out of step.
constexpr float FUNGUS_PULSE = 0.30f;  // intensity
constexpr float FUNGUS_BREATH = 0.025f; // radius
constexpr float FUNGUS_WRAP = 3600.0f; // the backends' clock wraps here

// A light as it looks at one moment. Both backends consume the full RGB triple.
struct Frame {
    float x, y, radius, intensity, g, b;
    float r = 1.0f;
};

// Used by both backends; depends only on the light and the time.
inline Frame animate(const Light &l, float seconds) {
    Frame f{l.x, l.y, l.radius, l.intensity,
            l.candle ? 0.88f : l.fire ? 0.66f : 0.46f,
            l.candle ? 0.56f : l.fire ? 0.26f : 0.12f};
    if ((l.fixture && l.fire) || !(l.tint == light::Rgb{})) {
        f.r = l.tint.r;
        f.g = l.tint.g;
        f.b = l.tint.b;
    }
    if (l.fungus) {
        // Whole cycles per wrap of the clock, so the wrap does not show.
        const float cycles = static_cast<float>(300 + (l.seed >> 8) % 301);
        const float phase = static_cast<float>(l.seed & 0xffu) / 256.0f;
        const float n = std::sin(6.2831853f * (cycles * seconds / FUNGUS_WRAP + phase));
        f.r = l.tint.r;
        f.g = l.tint.g;
        f.b = l.tint.b;
        f.intensity *= 1.0f + FUNGUS_PULSE * n;
        f.radius *= 1.0f + FUNGUS_BREATH * n;
        return f;
    }
    if (l.steady || (l.candle && !l.fixture))
        return f;
    const float t = seconds * (l.fire || l.candle ? FIRE_HZ : MAGMA_HZ);
    const float n = detail::flame(l.seed, t);
    if (l.candle) {
        f.intensity *= 1.0f + CANDLE_FLICKER * n;
        return f;
    }
    f.intensity *= 1.0f + (l.fire ? FIRE_FLICKER : MAGMA_FLICKER) * n;
    f.radius *= 1.0f + (l.fire ? FIRE_BREATH : MAGMA_BREATH) * n;
    if (l.fire) {
        f.g *= 1.0f + WARMTH_GREEN * n;
        f.b *= 1.0f + WARMTH_BLUE * n;
    }
    const float sway = l.fire ? 0.07f : 0.02f; // makes shadow edges breathe
    f.x += sway * detail::flame(l.seed ^ 0x68bc21ebu, t);
    f.y += sway * detail::flame(l.seed ^ 0x02e5be93u, t);
    return f;
}

// Brightness of overlapping lights of summed strength "total": the ACES filmic
// fit by Krzysztof Narkowicz (CC0). TONE_SCALE keeps the value at 0.5 equal to
// that of 1 - exp(-1.7 x). The shader has the same constants.
constexpr float TONE_SCALE = 0.8771f;
inline float tone(float total) {
    const float x = std::max(0.0f, total) * TONE_SCALE;
    return std::min(1.0f, (x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f));
}

// Interleaved gradient noise reshaped to a triangular distribution, -1 to 1,
// in units of one colour step. The shader does the same.
inline float dither(float x, float y) {
    const auto frac = [](float v) { return v - std::floor(v); };
    const float v = 2.0f * frac(52.9829189f * frac(x * 0.06711056f + y * 0.00583715f)) - 1.0f;
    const float tri = 1.0f - std::sqrt(std::max(0.0f, 1.0f - std::fabs(v)));
    return v < 0.0f ? -tri : tri;
}

// How much bounce light reaches a floor d tiles from the nearest wall: less in the
// crevice where they meet. It fades out well before the middle of a tile, so a
// one-tile corridor keeps its full brightness there. Lamps and daylight are not
// affected. The shader has the same constants.
constexpr float CREVICE_REACH = 0.35f;
constexpr float CREVICE_LEVEL = 0.6f; // at the wall
inline float crevice(float d) {
    const float t = std::min(1.0f, std::max(0.0f, d / CREVICE_REACH));
    return CREVICE_LEVEL + (1.0f - CREVICE_LEVEL) * t * t * (3.0f - 2.0f * t);
}

// cells is row-major, w * h, with its corner at world tile (world_x0, world_y0).
inline Scene build(int w, int h, const std::vector<light::Cell> &cells, int world_x0,
                   int world_y0) {
    Scene s;
    if (w <= 0 || h <= 0 || w * SUB > MAX_TEXTURE || h * SUB > MAX_TEXTURE)
        return s;
    s.w = w;
    s.h = h;
    const detail::Map m{w, h, cells};
    detail::fill_texels(m, s);
    s.lights = detail::find_lights(m, world_x0, world_y0);
    return s;
}

inline void limit_lights(const std::vector<Light> &lights, std::vector<int> &found,
                         float left, float top, float right, float bottom) {
    if (found.size() > MAX_LIGHTS) {
        const float cx = (left + right) * 0.5f, cy = (top + bottom) * 0.5f;
        const auto distance = [&](int i) {
            return (lights[i].x - cx) * (lights[i].x - cx) + (lights[i].y - cy) * (lights[i].y - cy);
        };
        std::stable_sort(found.begin(), found.end(), [&](int a, int b) {
            if (lights[a].fixture != lights[b].fixture)
                return lights[a].fixture;
            if (lights[a].fungus != lights[b].fungus)
                return lights[b].fungus;
            return distance(a) < distance(b);
        });
        found.resize(MAX_LIGHTS);
    }
}

// The lights that can reach a rectangle of snapshot tiles, as indices into
// lights. The choice does not depend on the view, so scrolling changes nothing.
// Should there ever be more than MAX_LIGHTS, fixtures come first, so that magma
// cannot crowd them out, then the nearest; fungi come last.
inline std::vector<int> lights_for(const std::vector<Light> &lights, float left, float top,
                                   float right, float bottom) {
    std::vector<int> found;
    for (size_t i = 0; i < lights.size(); ++i) {
        const Light &l = lights[i];
        const float dx = std::max({left - l.x, 0.0f, l.x - right});
        const float dy = std::max({top - l.y, 0.0f, l.y - bottom});
        // The flicker moves and widens it a little.
        const float reach = l.radius * (1.0f + FIRE_BREATH) + 0.1f;
        if (dx * dx + dy * dy < reach * reach)
            found.push_back(static_cast<int>(i));
    }
    limit_lights(lights, found, left, top, right, bottom);
    return found;
}

// World-aligned region lists. Visit only the small bounding box around
// each source, in original order so that ties and summation stay stable.
class LightGrid {
    int x0 = 0, y0 = 0, cols = 0, rows = 0;
    std::vector<std::vector<int>> lists;
    std::vector<Light> lights;
    std::vector<std::pair<int, int>> glass;
    std::vector<char> near_glass;

public:
    void update(const Scene &scene, int wx, int wy) {
        const int left = detail::floor_div(wx, REGION) * REGION - wx;
        const int top = detail::floor_div(wy, REGION) * REGION - wy;
        const int w = (scene.w - left + REGION - 1) / REGION;
        const int h = (scene.h - top + REGION - 1) / REGION;
        if (left == x0 && top == y0 && w == cols && h == rows && lights == scene.lights &&
            glass == scene.glass)
            return;
        x0 = left;
        y0 = top;
        cols = w;
        rows = h;
        glass = scene.glass;
        near_glass.assign(glass.empty() ? 0 : cols * rows, 0);
        // Largest fixture or mod light is 16 tiles, plus flicker.
        constexpr int reach_tiles = 17;
        for (const auto &[px, py] : glass)
            for (int y = std::max(0, (py - y0 - reach_tiles) / REGION);
                 y < rows && y <= (py - y0 + reach_tiles) / REGION; ++y)
                for (int x = std::max(0, (px - x0 - reach_tiles) / REGION);
                     x < cols && x <= (px - x0 + reach_tiles) / REGION; ++x)
                    near_glass[y * cols + x] = 1;
        lists.resize(cols * rows);
        for (auto &row : lists)
            row.clear();
        lights = scene.lights;
        for (size_t i = 0; i < lights.size(); ++i) {
            const auto &l = lights[i];
            const float reach = l.radius * (1 + FIRE_BREATH) + 0.1f;
            const int end_x = std::min(cols - 1, int((l.x + reach - x0) / REGION));
            const int end_y = std::min(rows - 1, int((l.y + reach - y0) / REGION));
            for (int y = std::max(0, int((l.y - reach - y0) / REGION)); y <= end_y; ++y)
                for (int x = std::max(0, int((l.x - reach - x0) / REGION)); x <= end_x; ++x) {
                    const int px = x0 + x * REGION, py = y0 + y * REGION;
                    const float dx = std::max({px - l.x, 0.f, l.x - (px + REGION)});
                    const float dy = std::max({py - l.y, 0.f, l.y - (py + REGION)});
                    if (dx * dx + dy * dy < reach * reach)
                        lists[y * cols + x].push_back(static_cast<int>(i));
                }
        }
        for (int y = 0; y < rows; ++y)
            for (int x = 0; x < cols; ++x) {
                const float px = float(x0 + x * REGION), py = float(y0 + y * REGION);
                limit_lights(lights, lists[y * cols + x], px, py, px + REGION, py + REGION);
            }
    }

    bool tinted(int left, int top) const {
        const int x = (left - x0) / REGION, y = (top - y0) / REGION;
        return !near_glass.empty() && x >= 0 && x < cols && y >= 0 && y < rows &&
               near_glass[y * cols + x];
    }

    const std::vector<int> &at(int left, int top) const {
        static const std::vector<int> empty;
        const int x = (left - x0) / REGION, y = (top - y0) / REGION;
        return x < 0 || x >= cols || y < 0 || y >= rows ? empty : lists[y * cols + x];
    }
};

} // namespace glow
