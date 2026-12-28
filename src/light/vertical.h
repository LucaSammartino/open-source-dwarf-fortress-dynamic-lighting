// df-lighting: light between z-levels. Plain C++, no DFHack includes.
//
// The levels around the viewed one are solved by themselves, and what reaches an
// opening is passed on, dimmer, as a secondary emitter on the other side. Light
// from above is carried down level by level, light from below up, so it never
// bounces back and forth.
#pragma once

#include "light.h"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

namespace vertical {

constexpr int LEVELS = 3;      // levels looked at above and below the viewed one
constexpr float KEEP = 0.75f;  // share of the light that gets through one level
constexpr int MIN_RADIUS = 2;  // fainter secondary lights are dropped
// Tiles to read beyond the snapshot margin: light may travel sideways on every
// level, and scrolling should not change what comes through.
constexpr int PAD = 12;

// What matters of a tile's shape.
enum class Shape { Other, Wall, Fortification, Open, DownStair };

// The reach of full light carried to another level.
constexpr int SPILL_RADIUS = 8;

// Fortifications are walls that arrows, and light, pass through.
inline bool opaque(Shape s) { return s == Shape::Wall; }

// No floor: light passes between this tile and the one below it.
inline bool open_floor(Shape s) { return s == Shape::Open || s == Shape::DownStair; }

// The light that gets through an opening where "arriving" falls on it.
inline light::Emitter pass(const light::Rgb &arriving, float receiver_transmission = 1) {
    const light::Rgb c{arriving.r * KEEP, arriving.g * KEEP, arriving.b * KEEP};
    const float peak = std::max({c.r, c.g, c.b}) * receiver_transmission;
    const int radius = std::min(SPILL_RADIUS,
                                static_cast<int>(peak * SPILL_RADIUS + 0.01f));
    if (radius < MIN_RADIUS)
        return {};
    return {c, radius, light::Source::Shaft};
}

namespace detail {

inline bool receives(const light::Cell &c) {
    return !c.hidden && !c.opaque && !c.sky && c.emitter.radius == 0;
}

inline bool any_light(const std::vector<light::Cell> &cells) {
    for (const light::Cell &c : cells)
        if (!c.hidden && (c.sky || c.emitter.radius > 0))
            return true;
    return false;
}

// Adds to "into" the light of level "from" that passes the openings. hole is the
// floor of whichever of the two levels is the upper one.
inline void transfer(int w, int h, const std::vector<light::Cell> &from,
                     const std::vector<char> &hole, std::vector<light::Cell> &to,
                     std::vector<light::Emitter> &into, bool down) {
    if (!any_light(from))
        return;
    std::vector<char> tinted;
    const auto lit = light::solve(w, h, from, {}, nullptr, &tinted);
    for (size_t i = 0; i < to.size(); ++i) {
        if (!hole[i] || from[i].hidden || from[i].opaque || !receives(to[i]))
            continue;
        light::Emitter e = pass(lit[i], to[i].transmission);
        const auto &p = from[i].pane;
        if ((!tinted.empty() && tinted[i]) || p.r || p.g || p.b ||
            light::filtered(from[i].emitter.source))
            e.source = light::Source::FilteredShaft;
        const light::Rgb &old = into[i].color;
        if (e.radius > 0 && std::max({e.color.r, e.color.g, e.color.b}) >
                                std::max({old.r, old.g, old.b})) {
            into[i] = e;
            // A horizontal grate projects straight down onto the next floor.
            // Do not turn that floor into a filter for unrelated lateral rays.
            if (to[i].floor != light::Floor::Open) {
                to[i].floor = light::Floor::Solid;
                if (down && p.frame == light::Frame::Grate)
                    to[i].floor = light::Floor::UnderGrate;
                if (down && p.frame == light::Frame::Bars)
                    to[i].floor = light::Floor::UnderBars;
            }
        }
    }
}

inline void inject(std::vector<light::Cell> &cells, const std::vector<light::Emitter> &add) {
    for (size_t i = 0; i < cells.size(); ++i)
        if (add[i].radius > 0)
            cells[i].emitter = add[i];
}

inline bool any(const std::vector<char> &v) {
    return std::find(v.begin(), v.end(), char(1)) != v.end();
}

inline bool connects(const std::vector<char> &hole, const std::vector<light::Cell> &view) {
    for (size_t i = 0; i < view.size(); ++i)
        if (hole[i] && receives(view[i]))
            return true;
    return false;
}

} // namespace detail

// The floors that light can pass when the viewed level is seen, nearest first.
struct Openings {
    std::vector<std::vector<char>> above; // of levels 1, 2, ...
    std::vector<std::vector<char>> below; // of levels 0, -1, ...
};

// Levels are numbered relative to the viewed one, positive upwards. view is the
// viewed level's cells. holes(dz) is w * h flags, 1 where level dz has no floor
// (never on a hidden tile, or under a closed hatch or lowered bridge). Only the
// levels that can matter are asked for.
template <class Holes>
Openings openings(const std::vector<light::Cell> &view, const Holes &holes) {
    Openings o;
    for (int k = 1; k <= LEVELS; ++k) {
        std::vector<char> f = holes(k);
        if (k == 1 ? !detail::connects(f, view) : !detail::any(f))
            break;
        o.above.push_back(std::move(f));
    }
    std::vector<char> own = holes(0);
    if (detail::connects(own, view)) {
        o.below.push_back(std::move(own));
        for (int k = 1; k < LEVELS; ++k) {
            std::vector<char> f = holes(-k);
            if (!detail::any(f))
                break;
            o.below.push_back(std::move(f));
        }
    }
    return o;
}

// Adds to the viewed level's cells (row-major, w * h) the light that reaches it
// through the openings. cells(dz) gives the cells of level dz, and is asked for
// levels 1 to above.size() and -1 to -below.size().
template <class Cells>
void apply_through(int w, int h, std::vector<light::Cell> &view, const Openings &o,
                   const Cells &cells) {
    if (o.above.empty() && o.below.empty())
        return;
    std::vector<light::Emitter> found(view.size());
    // direction is 1 for light from above, -1 for light from below.
    const auto carry = [&](const std::vector<std::vector<char>> &floor, int direction) {
        std::vector<light::Cell> far;
        for (int k = static_cast<int>(floor.size()); k >= 1; --k) {
            if (far.empty())
                far = cells(direction * k);
            if (k == 1) {
                detail::transfer(w, h, far, floor[0], view, found, direction > 0);
            } else {
                std::vector<light::Cell> next = cells(direction * (k - 1));
                std::vector<light::Emitter> add(view.size());
                detail::transfer(w, h, far, floor[k - 1], next, add, direction > 0);
                detail::inject(next, add);
                far = std::move(next);
            }
        }
    };
    carry(o.above, 1);
    carry(o.below, -1);
    detail::inject(view, found);
}

// Both steps at once.
template <class Holes, class Cells>
void apply(int w, int h, std::vector<light::Cell> &view, const Holes &holes, const Cells &cells) {
    apply_through(w, h, view, openings(view, holes), cells);
}

} // namespace vertical
