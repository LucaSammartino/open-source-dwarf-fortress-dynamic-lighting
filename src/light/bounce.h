// df-lighting: bounce (indirect) light on the tile grid. Plain C++, no DFHack,
// SDL or D3D.
//
// Lit open tiles pass a fading share of their light on to open neighbours: a
// tile gets the most it can receive along any path of open tiles, losing 1/reach
// of full brightness per tile of path. So the light goes round corners and
// through doorways, can never cross a wall, and ends after "reach" tiles. Walls
// and undiscovered tiles are not part of the grid at all.
#pragma once

#include "light.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace bounce {

constexpr float DAYLIGHT = 0.5f;  // white light bounces less than warm light
constexpr float DOMINANCE = 0.7f; // how much direct light suppresses the bounce

// Tiles of path that full brightness travels; strength is 0 to 1.
inline float reach(float strength) { return 20.0f + 24.0f * strength; }

// Tiles to read beyond each edge of the view. Nothing further away can reach it,
// so scrolling does not change the bounce light in view.
inline int pad(float strength) { return static_cast<int>(std::ceil(reach(strength))) + 1; }

namespace detail {

constexpr int NX[8] = {-1, 1, 0, 0, -1, 1, -1, 1};
constexpr int NY[8] = {0, 0, -1, 1, -1, -1, 1, 1};
constexpr int BUCKETS = 1024;

inline bool open(const light::Cell &c) { return !c.opaque && !c.hidden; }

// The light a lit tile sends back: warmer than it arrived.
inline light::Rgb reflected(const light::Rgb &d) {
    const float white = d.r > 0 ? std::min(1.0f, std::max(0.0f, (d.b / d.r - 0.4f) / 0.56f)) : 0.0f;
    const float k = 1.0f - (1.0f - DAYLIGHT) * white;
    return {d.r * k, d.g * k * 0.92f, d.b * k * 0.82f};
}

// How much of a tile's direct light is daylight, 0 to 1. Only near-white light
// counts: lamps and candles are yellower.
inline float daylit(const light::Rgb &d) {
    if (d.r <= 0)
        return 0.0f;
    return std::min(1.0f, d.r) * std::min(1.0f, std::max(0.0f, (d.b / d.r - 0.8f) / 0.16f));
}

// How far indoors each tile is: 0 on outdoor tiles and the first tile in, rising to
// 1 at light::SKY_RADIUS tiles of open path, where daylight ends. The first tile is 0:
// the shader blends towards it, so anything more shows as a line at the entrance.
// Unlike daylit() it works for every sky, which is yellow in summer, orange at dusk
// and blue at night.
inline std::vector<float> indoors(int w, int h, const std::vector<light::Cell> &cells) {
    constexpr float DEEP = static_cast<float>(light::SKY_RADIUS);
    std::vector<float> path(cells.size(), DEEP);
    const auto passable = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < w && y < h && open(cells[y * w + x]);
    };
    std::vector<int> queue;
    for (size_t i = 0; i < cells.size(); ++i)
        if (cells[i].sky && open(cells[i]))
            path[i] = 0;
    for (size_t i = 0; i < cells.size(); ++i) {
        if (path[i] > 0)
            continue;
        const int x = static_cast<int>(i) % w, y = static_cast<int>(i) / w;
        for (int k = 0; k < 8; ++k)
            if (passable(x + NX[k], y + NY[k]) && !cells[(y + NY[k]) * w + x + NX[k]].sky) {
                queue.push_back(static_cast<int>(i)); // only the edge has work to do
                break;
            }
    }
    for (size_t n = 0; n < queue.size(); ++n) {
        const int i = queue[n], x = i % w, y = i / w;
        for (int k = 0; k < 8; ++k) {
            const int nx = x + NX[k], ny = y + NY[k];
            const float next = path[i] + (k < 4 ? 1.0f : 1.41421f);
            if (!passable(nx, ny) || next >= path[ny * w + nx] ||
                (k >= 4 && !(passable(nx, y) && passable(x, ny))))
                continue;
            path[ny * w + nx] = next;
            queue.push_back(ny * w + nx);
        }
    }
    // Ease in and out: a straight ramp is too steep at one end or the other under an
    // orange sky, which bounces the most, and the floor would brighten going in.
    for (float &p : path) {
        const float t = std::max(0.0f, p - 1.0f) / (DEEP - 1.0f);
        p = t * t * (3.0f - 2.0f * t);
    }
    return path;
}

inline int bucket(float level) {
    return std::min(BUCKETS - 1, static_cast<int>(level * (BUCKETS - 1)));
}

} // namespace detail

// cells is row-major, w * h. direct is light::solve() with no ambient light.
// Returns the indirect light per cell; zero on walls and undiscovered tiles.
inline std::vector<light::Rgb> solve(int w, int h, const std::vector<light::Cell> &cells,
                                     const std::vector<light::Rgb> &direct, float reach) {
    std::vector<float> level(cells.size(), 0.0f);
    std::vector<light::Rgb> colour(cells.size()); // brightest channel 1
    std::vector<std::vector<int>> queue(detail::BUCKETS);
    for (size_t i = 0; i < cells.size(); ++i) {
        if (!detail::open(cells[i]))
            continue;
        const light::Rgb c = detail::reflected(direct[i]);
        const float peak = std::max({c.r, c.g, c.b});
        if (peak <= 0)
            continue;
        level[i] = std::min(1.0f, peak);
        colour[i] = {c.r / peak, c.g / peak, c.b / peak};
        queue[detail::bucket(level[i])].push_back(static_cast<int>(i));
    }

    const auto open = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < w && y < h && detail::open(cells[y * w + x]);
    };
    // Brightest first. A step always lands in a lower bucket (reach < BUCKETS).
    const float straight = 1.0f / reach, diagonal = 1.41421f / reach;
    for (int b = detail::BUCKETS - 1; b >= 0; --b) {
        for (const int i : queue[b]) {
            if (detail::bucket(level[i]) != b)
                continue; // it has since been given more light
            const int x = i % w, y = i / w;
            for (int k = 0; k < 8; ++k) {
                const int nx = x + detail::NX[k], ny = y + detail::NY[k];
                const int j = ny * w + nx;
                const float unfiltered = level[i] - (k < 4 ? straight : diagonal);
                if (!open(nx, ny) || unfiltered <= level[j] ||
                    (k >= 4 && !(open(nx, y) && open(x, ny))))
                    continue;
                float next = unfiltered * cells[j].transmission;
                auto hue = colour[i];
                if (cells[j].pane.frame != light::Frame::None) {
                    hue = cells[j].pane.filter(hue);
                    const float peak = std::max({hue.r, hue.g, hue.b});
                    next *= peak;
                    hue = light::scaled(hue, 1 / peak);
                }
                if (next <= level[j])
                    continue;
                level[j] = next;
                colour[j] = hue;
                queue[detail::bucket(next)].push_back(j);
            }
        }
    }

    // Direct light stays dominant: the bounce mostly fills what it missed. Daylit
    // tiles get none, and it fades in with distance from them, so that an entrance
    // has no edge and is never brighter inside than out.
    std::vector<light::Rgb> out(cells.size());
    const std::vector<float> inside = detail::indoors(w, h, cells);
    for (size_t i = 0; i < cells.size(); ++i) {
        const light::Rgb &d = direct[i];
        const float k = level[i] *
                        (1.0f - DOMINANCE * std::min(1.0f, std::max({d.r, d.g, d.b}))) *
                        std::min(inside[i], 1.0f - detail::daylit(d));
        out[i] = {colour[i].r * k, colour[i].g * k, colour[i].b * k};
    }
    return out;
}

// Texels for the shader, one per tile, for the cw x ch window at (left, top):
// 0xAARRGGBB with A = 255 on tiles that carry bounce light and 0 elsewhere.
inline std::vector<std::uint32_t> pack(int w, const std::vector<light::Cell> &cells,
                                       const std::vector<light::Rgb> &field, int left, int top,
                                       int cw, int ch) {
    std::vector<std::uint32_t> out(static_cast<size_t>(cw) * ch, 0);
    const auto byte = [](float v) {
        return static_cast<std::uint32_t>(std::min(1.0f, std::max(0.0f, v)) * 255.0f + 0.5f);
    };
    for (int y = 0; y < ch; ++y)
        for (int x = 0; x < cw; ++x) {
            const int i = (top + y) * w + left + x;
            if (detail::open(cells[i]))
                out[static_cast<size_t>(y) * cw + x] = 0xff000000u | (byte(field[i].r) << 16) |
                                                       (byte(field[i].g) << 8) | byte(field[i].b);
        }
    return out;
}

} // namespace bounce
