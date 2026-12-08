// df-lighting: grid light solver. Plain C++, no DFHack or SDL includes.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace light {

struct Rgb {
    float r = 0, g = 0, b = 0;
    bool operator==(const Rgb &o) const { return r == o.r && g == o.g && b == o.b; }
};

struct Emitter {
    Rgb color;
    int radius = 0; // in tiles; 0 means this cell does not emit
    bool operator==(const Emitter &o) const { return color == o.color && radius == o.radius; }
};

struct Cell {
    bool opaque = false; // lit itself, but blocks light beyond
    bool hidden = false; // undiscovered: never emits, transmits or receives
    bool sky = false;    // open to daylight
    Emitter emitter;
    bool operator==(const Cell &o) const {
        return opaque == o.opaque && hidden == o.hidden && sky == o.sky && emitter == o.emitter;
    }
};

constexpr int SKY_RADIUS = 6;
constexpr int MAGMA_RADIUS = 7;
constexpr int FIRE_RADIUS = 8;
constexpr int MAX_RADIUS = 8;

inline Emitter daylight() { return {{1.0f, 1.0f, 0.96f}, SKY_RADIUS}; }
inline Emitter fire() { return {{1.0f, 0.78f, 0.38f}, FIRE_RADIUS}; }

// depth: how many levels below the viewed one the magma lies (0 to 3).
inline Emitter magma(int depth = 0) {
    const float k = 1.0f - 0.22f * depth;
    return {{1.0f * k, 0.52f * k, 0.18f * k}, MAGMA_RADIUS - depth};
}

// Underground light level (0 to 1), slightly bluish; neutral at 1.
inline Rgb ambient_color(float level) {
    const float tint = 1.0f - level;
    return {level * (1.0f - 0.10f * tint),
            level * (1.0f - 0.05f * tint),
            std::min(1.0f, level * (1.0f + 0.20f * tint))};
}

namespace detail {

struct Grid {
    int w, h;
    const std::vector<Cell> &cells;
    const Cell &at(int x, int y) const { return cells[y * w + x]; }
    bool blocks(int x, int y) const { return at(x, y).opaque || at(x, y).hidden; }
};

// Bresenham walk. Only the cells strictly between the ends must be clear, so a
// wall is lit while everything behind it is not.
inline bool line_of_sight(const Grid &g, int x0, int y0, int x1, int y1) {
    const int dx = std::abs(x1 - x0), dy = -std::abs(y1 - y0);
    const int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy, x = x0, y = y0;
    while (x != x1 || y != y1) {
        const int e2 = 2 * err;
        const bool step_x = e2 >= dy, step_y = e2 <= dx;
        const int nx = step_x ? x + sx : x, ny = step_y ? y + sy : y;
        const bool last = nx == x1 && ny == y1;
        // No squeezing between two walls that touch at a corner. The final step
        // onto a wall is allowed so that the inside corners of rooms are lit.
        if (step_x && step_y && g.blocks(nx, y) && g.blocks(x, ny) &&
            !(last && g.at(x1, y1).opaque))
            return false;
        if (!last && g.blocks(nx, ny))
            return false;
        if (step_x) err += dy;
        if (step_y) err += dx;
        x = nx;
        y = ny;
    }
    return true;
}

inline void brighten(Rgb &dst, const Rgb &src, float k) {
    dst.r = std::max(dst.r, src.r * k);
    dst.g = std::max(dst.g, src.g * k);
    dst.b = std::max(dst.b, src.b * k);
}

inline void spread(const Grid &g, std::vector<Rgb> &out, int ex, int ey, const Emitter &e) {
    const int r = e.radius;
    for (int y = std::max(0, ey - r); y <= std::min(g.h - 1, ey + r); ++y) {
        for (int x = std::max(0, ex - r); x <= std::min(g.w - 1, ex + r); ++x) {
            const int d2 = (x - ex) * (x - ex) + (y - ey) * (y - ey);
            if (d2 > r * r || g.at(x, y).hidden)
                continue;
            const float k = 1.0f - std::sqrt(static_cast<float>(d2)) / (r + 1);
            Rgb &dst = out[y * g.w + x];
            // Skip the line walk when this emitter cannot add anything.
            if (e.color.r * k <= dst.r && e.color.g * k <= dst.g && e.color.b * k <= dst.b)
                continue;
            if (line_of_sight(g, ex, ey, x, y))
                brighten(dst, e.color, k);
        }
    }
}

// True when all eight neighbours emit at least as far, as inside a magma lake:
// the surrounding emitters already cover everything this one could reach.
inline bool interior_emitter(const Grid &g, int x, int y) {
    if (x <= 0 || y <= 0 || x >= g.w - 1 || y >= g.h - 1)
        return false;
    const int r = g.at(x, y).emitter.radius;
    for (int ny = y - 1; ny <= y + 1; ++ny)
        for (int nx = x - 1; nx <= x + 1; ++nx)
            if (g.blocks(nx, ny) || g.at(nx, ny).emitter.radius < r)
                return false;
    return true;
}

inline bool borders_indoors(const Grid &g, int x, int y) {
    for (int ny = std::max(0, y - 1); ny <= std::min(g.h - 1, y + 1); ++ny)
        for (int nx = std::max(0, x - 1); nx <= std::min(g.w - 1, x + 1); ++nx)
            if (!g.at(nx, ny).sky && !g.blocks(nx, ny))
                return true;
    return false;
}

} // namespace detail

// cells is row-major, w * h. Returns one multiplier per cell, combined by max.
inline std::vector<Rgb> solve(int w, int h, const std::vector<Cell> &cells, const Rgb &ambient) {
    const detail::Grid g{w, h, cells};
    std::vector<Rgb> out(cells.size(), ambient);

    // Full daylight first: it lets spread() skip cells that are already bright.
    for (size_t i = 0; i < cells.size(); ++i)
        if (cells[i].sky && !cells[i].hidden)
            out[i] = {1.0f, 1.0f, 1.0f};

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const Cell &c = g.at(x, y);
            if (c.hidden)
                continue;
            if (c.sky && !c.opaque && detail::borders_indoors(g, x, y))
                detail::spread(g, out, x, y, daylight());
            if (c.emitter.radius > 0) {
                detail::brighten(out[y * w + x], c.emitter.color, 1.0f);
                if (!detail::interior_emitter(g, x, y))
                    detail::spread(g, out, x, y, c.emitter);
            }
        }
    }
    return out;
}

// The tile layer's light at a half-tile point (hx, hy), in half tiles. Light is
// kept per tile and blended between tile corners, except that inside rock it
// must not spread: a point that touches no open or daylit tile is ambient, so a
// wall fades from its open faces and is dark again by its middle.
// rock(x, y) is true for walls and undiscovered tiles not open to the sky.
template <class Light, class Rock>
Rgb tile_point(int hx, int hy, const Light &light, const Rock &rock, const Rgb &ambient) {
    // The tiles touching the point.
    const int x0 = (hx - 1) >> 1, x1 = hx >> 1, y0 = (hy - 1) >> 1, y1 = hy >> 1;
    if (rock(x0, y0) && rock(x1, y0) && rock(x0, y1) && rock(x1, y1))
        return ambient;
    // Blend of the tile corners around it, each the mean of its four tiles.
    Rgb sum;
    for (const int cy : {hy >> 1, (hy + 1) >> 1})
        for (const int cx : {hx >> 1, (hx + 1) >> 1})
            for (const Rgb &c : {light(cx - 1, cy - 1), light(cx, cy - 1), light(cx - 1, cy),
                                 light(cx, cy)}) {
                sum.r += c.r * 0.0625f;
                sum.g += c.g * 0.0625f;
                sum.b += c.b * 0.0625f;
            }
    return sum;
}

} // namespace light
