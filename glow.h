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
constexpr int MAX_LIGHTS = 32;    // must match the shader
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

    bool operator==(const Light &o) const {
        return x == o.x && y == o.y && radius == o.radius && intensity == o.intensity &&
               phase == o.phase && fire == o.fire;
    }
};

// One texel is 0xAARRGGBB:
//   R  signed distance to the nearest occluder edge, 0.5 + 0.5 * tiles
//   G  0 indoors, 128 open to the sky, 255 undiscovered
//   B  255 wall, 128 fire, 0 anything else
//   A  how strongly the tile itself shines
struct Scene {
    int w = 0, h = 0; // in tiles
    std::vector<std::uint32_t> texels; // (w * SUB) x (h * SUB)
    std::vector<Light> lights;
    std::vector<std::uint32_t> bounce; // w x h from bounce::pack, or empty

    bool operator==(const Scene &o) const {
        return w == o.w && h == o.h && texels == o.texels && lights == o.lights &&
               bounce == o.bounce;
    }
};

namespace detail {

inline bool emits(const light::Cell &c) { return !c.hidden && c.emitter.radius > 0; }

inline bool is_fire(const light::Emitter &e) { return e.color.g > 0.65f * e.color.r; }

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

            const std::uint32_t g = c.hidden ? 255u : c.sky ? 128u : 0u;
            std::uint32_t b = 0, a = 0;
            if (!c.hidden && c.opaque)
                b = 255u;
            if (emits(c)) {
                b = is_fire(c.emitter) ? 128u : b;
                a = byte(c.emitter.color.r);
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
            if (nx < 0 || ny < 0 || nx >= m.w || ny >= m.h || !emits(m.at(nx, ny)))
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
        if (used[i] || !emits(m.at(x, y)) || interior(m, x, y))
            continue;
        const bool fire = is_fire(m.at(x, y).emitter);
        group.assign(1, i);
        used[i] = 1;
        for (size_t n = 0; n < group.size(); ++n) {
            const int cx = group[n] % m.w, cy = group[n] / m.w;
            for (int ny = std::max(0, cy - 1); ny <= std::min(m.h - 1, cy + 1); ++ny) {
                for (int nx = std::max(0, cx - 1); nx <= std::min(m.w - 1, cx + 1); ++nx) {
                    const int j = ny * m.w + nx;
                    if (used[j] || bucket_x(nx) != bucket_x(x) || bucket_y(ny) != bucket_y(y) ||
                        !emits(m.at(nx, ny)) || is_fire(m.at(nx, ny).emitter) != fire ||
                        interior(m, nx, ny))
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
        const int wx = world_x0 + best % m.w, wy = world_y0 + best / m.w;
        l.phase = static_cast<float>(((wx * 73 + wy * 151) % 628 + 628) % 628) / 100.0f;
        lights.push_back(l);
    }
    return lights;
}

} // namespace detail

// cells is row-major, w * h, with its corner at world tile (world_x0, world_y0).
// (center_x, center_y) is the middle of the view, relative to that corner; the
// lights nearest to it are kept.
inline Scene build(int w, int h, const std::vector<light::Cell> &cells, int world_x0,
                   int world_y0, float center_x, float center_y) {
    Scene s;
    if (w <= 0 || h <= 0 || w * SUB > MAX_TEXTURE || h * SUB > MAX_TEXTURE)
        return s;
    s.w = w;
    s.h = h;
    const detail::Map m{w, h, cells};
    detail::fill_texels(m, s);
    s.lights = detail::find_lights(m, world_x0, world_y0);
    if (s.lights.size() > MAX_LIGHTS) {
        const auto distance = [&](const Light &l) {
            return (l.x - center_x) * (l.x - center_x) + (l.y - center_y) * (l.y - center_y);
        };
        std::stable_sort(s.lights.begin(), s.lights.end(),
                         [&](const Light &a, const Light &b) { return distance(a) < distance(b); });
        s.lights.resize(MAX_LIGHTS);
    }
    return s;
}

} // namespace glow
