// df-lighting: grid light solver. Plain C++, no DFHack or SDL includes.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <vector>

namespace light {

struct Rgb {
    float r = 0, g = 0, b = 0;
    bool operator==(const Rgb &o) const { return r == o.r && g == o.g && b == o.b; }
};

// Natural: magma and fire, which fill their tile. Torch and Candle are fixtures,
// point lights standing on a tile. Shaft is light arriving through an opening
// from another level (vertical.h). Dwarf is a dim warm light on a citizen.
enum class Source { Natural, Torch, Candle, Shaft, TintedCandle, FilteredShaft, FilteredMagma, Dwarf };

inline bool filtered(Source source) {
    return source == Source::FilteredShaft || source == Source::FilteredMagma;
}

inline bool is_candle(Source source) {
    return source == Source::Candle || source == Source::TintedCandle;
}

struct Emitter {
    Rgb color;
    int radius = 0; // in tiles; 0 means this cell does not emit
    Source source = Source::Natural;
    float dx = 0, dy = 0; // glow source offset from the tile centre, in tiles
    bool operator==(const Emitter &o) const {
        return color == o.color && radius == o.radius && source == o.source && dx == o.dx &&
               dy == o.dy;
    }
};

constexpr int SKY_RADIUS = 6;
constexpr int MAGMA_RADIUS = 7;
constexpr int FIRE_RADIUS = 8;
constexpr int MAX_RADIUS = 9;

inline Emitter daylight() { return {{1.0f, 1.0f, 0.96f}, SKY_RADIUS}; }

enum class Floor : std::uint8_t { Solid, Open, UnderGrate, UnderBars };
enum class Frame : std::uint8_t { None, Window, Grate, Bars };

// Six bits of absorption per channel, shared with both glow backends.
struct Pane {
    Frame frame = Frame::None;
    std::uint8_t r = 0, g = 0, b = 0;
    bool operator==(const Pane &o) const {
        return frame == o.frame && r == o.r && g == o.g && b == o.b;
    }
    Rgb filter(Rgb c) const {
        return {c.r * (1 - r / 63.0f), c.g * (1 - g / 63.0f), c.b * (1 - b / 63.0f)};
    }
};

inline Pane pane(Frame frame, Rgb colour, bool pale) {
    const float peak = std::max({colour.r, colour.g, colour.b});
    if (peak <= 0)
        return {frame};
    const auto loss = [&](float v) {
        return static_cast<std::uint8_t>((pale ? 4 : 43) * (1 - v / peak) + 0.5f);
    };
    return {frame, loss(colour.r), loss(colour.g), loss(colour.b)};
}

// Windows also accept gems. A non-glass part of a grate contributes
// neutral transmission to the average.
struct PaneMix {
    unsigned r = 0, g = 0, b = 0, count = 0;

    void add(Pane part) {
        r += part.r;
        g += part.g;
        b += part.b;
        ++count;
    }

    Pane finish(Frame frame) const {
        if (!count)
            return {frame};
        return {frame, static_cast<std::uint8_t>(r / count),
                static_cast<std::uint8_t>(g / count), static_cast<std::uint8_t>(b / count)};
    }
};

struct Projection {
    Frame frame = Frame::None;
    int dx = 0, dy = 0; // floor relative to the last frame on this ray
    float strength = 0;
    int ax = 0, ay = 0; // source to frame
    bool operator==(const Projection &o) const {
        return frame == o.frame && dx == o.dx && dy == o.dy &&
               strength == o.strength && ax == o.ax && ay == o.ay;
    }
};

// Project a sash, lattice or set of bars. Coordinates are tile
// fractions about the receiver centre, independent of camera and zoom.
inline float shade(const Projection &p, float x, float y) {
    const int ax = p.ax || p.ay ? p.ax : p.dx, ay = p.ax || p.ay ? p.ay : p.dy;
    const float d = std::sqrt(static_cast<float>(ax * ax + ay * ay));
    if (p.frame == Frame::None)
        return 1;
    x += p.dx;
    y += p.dy;
    const float along = d ? (x * ax + y * ay) / d : y;
    const float across = d ? (x * ay - y * ax) / d : x;
    const float width = d ? 0.36f : 0.5f;
    const auto line = [](float offset) {
        return std::max(0.0f, 1 - std::abs(offset) * 6);
    };
    const auto repeat = [&](float offset, float pitch) {
        return line(offset - pitch * std::round(offset / pitch));
    };
    // Nothing outside the beam that the opening lets through.
    if (d && (along < 0 || std::abs(across) > 0.5f))
        return 1;
    float shadow = p.frame == Frame::Window ? 0 : repeat(across, width * 0.65f);
    if (p.frame == Frame::Grate)
        shadow = std::max(shadow, repeat(along, d ? 0.56f : 0.325f));
    if (p.frame == Frame::Window)
        shadow = std::max({line(across), line(std::abs(across) - width),
                           line(along - 1.35f), line(along - 2.75f)});
    return 1 - 0.7f * std::min(2 * p.strength, 1.0f) * shadow;
}

struct Cell {
    bool opaque = false; // lit itself, but blocks light beyond
    bool hidden = false; // undiscovered: never emits, transmits or receives
    bool sky = false;    // open to the sky
    Floor floor = Floor::Solid;
    Emitter emitter;
    float transmission = 1.0f;
    Rgb sky_color{1, 1, 1};
    Emitter sky_spill = daylight();
    Pane pane;

    bool operator==(const Cell &o) const {
        return opaque == o.opaque && hidden == o.hidden && sky == o.sky &&
               emitter == o.emitter && transmission == o.transmission &&
               sky_color == o.sky_color && sky_spill == o.sky_spill &&
               pane == o.pane && floor == o.floor;
    }
};

inline Rgb scaled(const Rgb &c, float k) { return {c.r * k, c.g * k, c.b * k}; }

inline Emitter fire() { return {{1.0f, 0.78f, 0.38f}, FIRE_RADIUS}; }

// depth: how many levels below the viewed one the magma lies (0 to 3).
inline Emitter magma(int depth = 0) {
    const float k = 1.0f - 0.22f * depth;
    return {{1.0f * k, 0.52f * k, 0.18f * k}, MAGMA_RADIUS - depth};
}

constexpr Rgb AMBER{1.0f, 0.76f, 0.40f};
constexpr Rgb CAMPFIRE_AMBER{1.0f, 0.64f, 0.24f};
constexpr int STAND_TORCH_RADIUS = 7;
constexpr int WALL_TORCH_RADIUS = 6;
constexpr int CHANDELIER_RADIUS = 8;
constexpr int CAMPFIRE_RADIUS = 9;
constexpr int LANTERN_RADIUS = 8;

// (dx, dy) points towards the wall a torch hangs on; zero for a standing torch.
inline Emitter torch(int radius, float dx = 0, float dy = 0) {
    return {AMBER, radius, Source::Torch, dx, dy};
}

inline Emitter chandelier() {
    return {{0.90f, 0.85f, 0.60f}, CHANDELIER_RADIUS, Source::Candle};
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
template <bool Glass = false>
inline float line_of_sight(const Grid &g, int x0, int y0, int x1, int y1,
                           Rgb *colour = nullptr, Projection *patch = nullptr) {
    const auto cross = [&](int x, int y) {
        const Pane &p = g.at(x, y).pane;
        if (p.frame != Frame::None) {
            *colour = p.filter(*colour);
            // The shadow falls straight out of the wall the frame sits in, so
            // that the many sources of daylight all draw the same pattern.
            const int dx = x1 - x, dy = y1 - y;
            bool along_y = std::abs(dy) >= std::abs(dx);
            if (x > 0 && x + 1 < g.w && g.at(x - 1, y).opaque && g.at(x + 1, y).opaque)
                along_y = true;
            else if (y > 0 && y + 1 < g.h && g.at(x, y - 1).opaque && g.at(x, y + 1).opaque)
                along_y = false;
            *patch = {p.frame, dx, dy, 0, along_y ? 0 : (dx > 0) - (dx < 0),
                      along_y ? (dy > 0) - (dy < 0) : 0};
        }
    };
    if constexpr (Glass)
        cross(x0, y0);
    float transmission = g.at(x0, y0).transmission;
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
            return 0;
        if (!last && g.blocks(nx, ny))
            return 0;
        if constexpr (Glass)
            cross(nx, ny);
        transmission *= g.at(nx, ny).transmission;
        if (step_x) err += dy;
        if (step_y) err += dx;
        x = nx;
        y = ny;
    }
    return transmission;
}

inline void brighten(Rgb &dst, const Rgb &src, float k) {
    dst.r = std::max(dst.r, src.r * k);
    dst.g = std::max(dst.g, src.g * k);
    dst.b = std::max(dst.b, src.b * k);
}

template <bool Glass>
inline void spread(const Grid &g, std::vector<Rgb> &out, int ex, int ey, const Emitter &e,
                   bool indoors_only, std::vector<Projection> *patches, std::vector<char> *tinted) {
    const int r = e.radius;
    for (int y = std::max(0, ey - r); y <= std::min(g.h - 1, ey + r); ++y) {
        for (int x = std::max(0, ex - r); x <= std::min(g.w - 1, ex + r); ++x) {
            const int d2 = (x - ex) * (x - ex) + (y - ey) * (y - ey);
            if (d2 > r * r || g.at(x, y).hidden || (indoors_only && g.at(x, y).sky))
                continue;
            const float k = 1.0f - std::sqrt(static_cast<float>(d2)) / (r + 1);
            Rgb &dst = out[y * g.w + x];
            // Skip the line walk when this emitter cannot add anything.
            if (e.color.r * k <= dst.r && e.color.g * k <= dst.g && e.color.b * k <= dst.b)
                continue;
            Rgb colour = e.color;
            Projection patch;
            const float amount = k * line_of_sight<Glass>(g, ex, ey, x, y, &colour, &patch);
            if constexpr (Glass) {
                if (tinted && (filtered(e.source) || !(colour == e.color)) &&
                    (colour.r * amount > dst.r || colour.g * amount > dst.g || colour.b * amount > dst.b)) {
                    if (tinted->empty())
                        tinted->resize(out.size());
                    (*tinted)[y * g.w + x] = 1;
                }
                if (patches && patch.frame != Frame::None && (patch.dx || patch.dy) &&
                    !g.at(x, y).opaque && g.at(x, y).floor != Floor::Open) {
                    patch.strength = amount * std::max({colour.r, colour.g, colour.b});
                    if (patch.strength > std::max({dst.r, dst.g, dst.b})) {
                        if (patches->empty())
                            patches->resize(out.size());
                        (*patches)[y * g.w + x] = patch;
                    }
                }
            }
            brighten(dst, colour, amount);
        }
    }
}

// True when all eight neighbours emit at least as far, as inside a magma lake:
// the surrounding emitters already cover everything this one could reach.
inline bool interior_emitter(const Grid &g, int x, int y) {
    if (x <= 0 || y <= 0 || x >= g.w - 1 || y >= g.h - 1 ||
        g.at(x, y).emitter.source != Source::Natural)
        return false;
    const int r = g.at(x, y).emitter.radius;
    for (int ny = y - 1; ny <= y + 1; ++ny)
        for (int nx = x - 1; nx <= x + 1; ++nx)
            if (g.blocks(nx, ny) || g.at(nx, ny).emitter.radius < r ||
                g.at(nx, ny).emitter.source != Source::Natural)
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
inline std::vector<Rgb> solve(int w, int h, const std::vector<Cell> &cells, const Rgb &ambient,
                              std::vector<Projection> *patches = nullptr,
                              std::vector<char> *tinted = nullptr) {
    if (tinted) tinted->clear();
    if (patches) patches->clear();
    const detail::Grid g{w, h, cells};
    std::vector<Rgb> out(cells.size(), ambient);

    bool attenuated = false, glass = false;
    int left = w, top = h, right = -1, bottom = -1;
    for (size_t i = 0; i < cells.size(); ++i) {
        if (cells[i].sky && !cells[i].hidden)
            out[i] = scaled(cells[i].sky_color, cells[i].transmission);
        if ((cells[i].pane.frame != Frame::None || filtered(cells[i].emitter.source)) &&
            !cells[i].hidden) {
            glass = true;
            const int x = static_cast<int>(i) % w, y = static_cast<int>(i) / w;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
            if (cells[i].sky)
                out[i] = cells[i].pane.filter(out[i]);
        }
        attenuated |= cells[i].transmission < 1;
    }

    // Keep culling interior magma/fire emitters away from local water and smoke.
    // A ray from an emitter stays within its radius square.
    std::vector<int> medium;
    const int stride = w + 1;
    if (attenuated) {
        medium.assign(static_cast<size_t>(stride) * (h + 1), 0);
        for (int y = 0; y < h; ++y) {
            int row_medium = 0;
            for (int x = 0; x < w; ++x) {
                row_medium += g.at(x, y).transmission < 1;
                medium[(y + 1) * stride + x + 1] = medium[y * stride + x + 1] + row_medium;
            }
        }
    }
    const auto media_in_reach = [&](int x, int y, int r) {
        if (medium.empty())
            return false;
        const int x0 = std::max(0, x - r), x1 = std::min(w, x + r + 1);
        const int y0 = std::max(0, y - r), y1 = std::min(h, y + r + 1);
        return medium[y1 * stride + x1] - medium[y1 * stride + x0] -
                   medium[y0 * stride + x1] + medium[y0 * stride + x0] > 0;
    };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const Cell &c = g.at(x, y);
            if (c.hidden)
                continue;
            const auto spread = [&](const Emitter &e, bool sky) {
                if (glass && x + e.radius >= left && x - e.radius <= right &&
                    y + e.radius >= top && y - e.radius <= bottom)
                    detail::spread<true>(g, out, x, y, e, sky, patches, tinted);
                else
                    detail::spread<false>(g, out, x, y, e, sky, nullptr, nullptr);
            };
            if (c.sky && !c.opaque && detail::borders_indoors(g, x, y))
                spread(c.sky_spill, true);
            if (c.emitter.radius > 0) {
                detail::brighten(out[y * w + x], c.pane.frame == Frame::None ?
                                 c.emitter.color : c.pane.filter(c.emitter.color), c.transmission);
                if (patches && (c.floor == Floor::UnderGrate || c.floor == Floor::UnderBars)) {
                    if (patches->empty())
                        patches->resize(out.size());
                    const auto &rgb = c.emitter.color;
                    const auto frame = c.floor == Floor::UnderGrate ? Frame::Grate : Frame::Bars;
                    (*patches)[y * w + x] = {frame, 0, 0,
                        std::max({rgb.r, rgb.g, rgb.b}) * c.transmission};
                }
                if (!detail::interior_emitter(g, x, y) || media_in_reach(x, y, c.emitter.radius))
                    spread(c.emitter, false);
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
    // At an integer corner all four interpolation taps are identical.
    if (((hx | hy) & 1) == 0) {
        Rgb c;
        for (const auto &v : {light(x0, y0), light(x1, y0), light(x0, y1), light(x1, y1)}) {
            c.r += v.r;
            c.g += v.g;
            c.b += v.b;
        }
        return scaled(c, 0.25f);
    }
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

// Contact shading: floors darken where they meet walls, in the tile layer.
// Brightness by the number of walls at a corner; never below the last.
constexpr float CONTACT_SHADE[4] = {1.0f, 0.91f, 0.82f, 0.72f};

// The factor at a half-tile point (hx, hy) of a floor tile: a corner counts the
// walls around it (two walls meeting the floor from both sides close it, whether
// or not the diagonal is one), the middle of an edge is shaded when a wall lies
// across it, and the middle of the tile never. It depends only on the point, so
// neighbouring floor tiles agree. wall(x, y) is true for discovered walls.
template <class Wall>
float contact_shade(int hx, int hy, const Wall &wall) {
    if ((hx & 1) && (hy & 1))
        return 1.0f;
    const int x0 = (hx - 1) >> 1, x1 = hx >> 1, y0 = (hy - 1) >> 1, y1 = hy >> 1;
    const bool a = wall(x0, y0), b = wall(x1, y0), c = wall(x0, y1), d = wall(x1, y1);
    if ((hx & 1) || (hy & 1))
        return a || b || c || d ? CONTACT_SHADE[2] : 1.0f;
    int n = a + b + c + d;
    if (n == 2 && a == d) // diagonally opposite
        n = 3;
    return CONTACT_SHADE[std::min(n, 3)];
}

// Whether any of the eight neighbours of a tile is a wall.
template <class Wall>
bool touches_wall(int x, int y, const Wall &wall) {
    for (int ny = y - 1; ny <= y + 1; ++ny)
        for (int nx = x - 1; nx <= x + 1; ++nx)
            if ((nx != x || ny != y) && wall(nx, ny))
                return true;
    return false;
}

} // namespace light
