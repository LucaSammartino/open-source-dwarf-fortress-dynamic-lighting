// df-lighting: data for the shader glow pass. Plain C++, no DFHack, SDL or D3D.
#pragma once

#include "light.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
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
    float phase = 0; // flicker phase, fixed to the world position
    bool fire = false;
    bool candle = false; // pale and steady
    bool fixture = false;

    bool operator==(const Light &o) const {
        return x == o.x && y == o.y && radius == o.radius && intensity == o.intensity &&
               phase == o.phase && fire == o.fire && candle == o.candle &&
               fixture == o.fixture;
    }
};

// One texel is 0xAARRGGBB:
//   R  signed distance to the nearest occluder edge, 0.5 + 0.5 * tiles
//   G  flags (64 = outdoors, 128 = undiscovered) and 6 bits of transmission
//   B  255 wall, 128 fire, 0 anything else
//   A  how strongly the tile itself shines
struct Scene {
    int w = 0, h = 0; // in tiles
    std::vector<std::uint32_t> texels; // (w * SUB) x (h * SUB)
    std::vector<Light> lights;
    std::vector<std::uint32_t> bounce; // w x h from bounce::pack, or empty
    bool has_medium = false;
    float sky_dimming = 0.3f; // glow multiplier outdoors

    bool operator==(const Scene &o) const {
        return w == o.w && h == o.h && texels == o.texels && lights == o.lights &&
               bounce == o.bounce && has_medium == o.has_medium && sky_dimming == o.sky_dimming;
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

inline float phase(int wx, int wy) {
    return static_cast<float>(((wx * 73 + wy * 151) % 628 + 628) % 628) / 100.0f;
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

inline void fill_texels(const Map &m, Scene &s) {
    const int tw = m.w * SUB;
    s.texels.assign(static_cast<size_t>(tw) * m.h * SUB, 0);
    for (int y = 0; y < m.h; ++y) {
        for (int x = 0; x < m.w; ++x) {
            const light::Cell &c = m.at(x, y);
            const bool solid = m.solid(x, y);
            bool edge = false;
            for (int ny = y - 1; ny <= y + 1; ++ny)
                for (int nx = x - 1; nx <= x + 1; ++nx)
                    edge = edge || m.solid(nx, ny) != solid;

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
            const std::uint32_t flags = (a << 24) | (g << 8) | b;

            for (int sy = 0; sy < SUB; ++sy) {
                for (int sx = 0; sx < SUB; ++sx) {
                    float d = 1.0f;
                    if (edge) {
                        const float px = x + (sx + 0.5f) / SUB, py = y + (sy + 0.5f) / SUB;
                        for (int ny = y - 1; ny <= y + 1; ++ny) {
                            for (int nx = x - 1; nx <= x + 1; ++nx) {
                                if (m.solid(nx, ny) == solid)
                                    continue;
                                const float dx = std::max({nx - px, 0.0f, px - (nx + 1)});
                                const float dy = std::max({ny - py, 0.0f, py - (ny + 1)});
                                d = std::min(d, std::sqrt(dx * dx + dy * dy));
                            }
                        }
                    }
                    const float signed_d = solid ? -d : d;
                    s.texels[static_cast<size_t>(y * SUB + sy) * tw + x * SUB + sx] =
                        flags | (byte(0.5f + 0.5f * signed_d) << 16);
                }
            }
        }
    }
}

// An emitter surrounded by emitters, as inside a magma lake.
inline bool interior(const Map &m, int x, int y) {
    for (int ny = y - 1; ny <= y + 1; ++ny)
        for (int nx = x - 1; nx <= x + 1; ++nx)
            if (nx < 0 || ny < 0 || nx >= m.w || ny >= m.h || !natural(m.at(nx, ny)))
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
            own.source == light::Source::Candle) { // each fixture is its own light
            Light l;
            l.x = x + 0.5f + own.dx;
            l.y = y + 0.5f + own.dy;
            l.candle = own.source == light::Source::Candle;
            l.fire = !l.candle;
            l.fixture = true;
            l.radius = static_cast<float>(own.radius);
            l.intensity = l.candle ?
                0.6f * std::max({own.color.r, own.color.g, own.color.b}) / 0.90f : 0.75f;
            l.phase = phase(world_x0 + x, world_y0 + y);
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
            l.candle = pale;
            float radius = 0;
            for (int j : group)
                radius = std::max(radius, static_cast<float>(m.cells[j].emitter.radius));
            l.radius = radius;
            l.intensity = strength * 0.55f;
        }
        const int wx = world_x0 + best % m.w, wy = world_y0 + best / m.w;
        l.phase = phase(wx, wy);
        lights.push_back(l);
    }
    return lights;
}

} // namespace detail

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

// The lights that can reach a rectangle of snapshot tiles, as indices into
// lights. The choice does not depend on the view, so scrolling changes nothing.
// Should there ever be more than MAX_LIGHTS, fixtures come first, so that magma
// cannot crowd them out, then the nearest.
inline std::vector<int> lights_for(const std::vector<Light> &lights, float left, float top,
                                   float right, float bottom) {
    std::vector<int> found;
    for (size_t i = 0; i < lights.size(); ++i) {
        const Light &l = lights[i];
        const float dx = std::max({left - l.x, 0.0f, l.x - right});
        const float dy = std::max({top - l.y, 0.0f, l.y - bottom});
        const float reach = l.radius + 0.1f; // the flicker moves it a little
        if (dx * dx + dy * dy < reach * reach)
            found.push_back(static_cast<int>(i));
    }
    if (found.size() > MAX_LIGHTS) {
        const float cx = (left + right) * 0.5f, cy = (top + bottom) * 0.5f;
        const auto distance = [&](int i) {
            return (lights[i].x - cx) * (lights[i].x - cx) + (lights[i].y - cy) * (lights[i].y - cy);
        };
        std::stable_sort(found.begin(), found.end(), [&](int a, int b) {
            if (lights[a].fixture != lights[b].fixture)
                return lights[a].fixture;
            return distance(a) < distance(b);
        });
        found.resize(MAX_LIGHTS);
    }
    return found;
}

} // namespace glow
