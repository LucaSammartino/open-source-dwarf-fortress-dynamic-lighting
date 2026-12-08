// Directional sun shadows. No DFHack or SDL dependencies.
#pragma once

#include "sky.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <tuple>
#include <utility>
#include <vector>

namespace sun_shadow {

constexpr int SAMPLES = 8;       // texels per tile, each way
constexpr int MAX_DISTANCE = 32; // horizontal tiles
constexpr int MAX_LEVELS = 8;    // above the viewed level
constexpr int HALO = MAX_DISTANCE + 2; // includes the widest penumbra

struct Rect {
    int x, y, w, h;
    bool operator==(const Rect &o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
};

inline Rect intersect(const Rect &a, const Rect &b) {
    const int x = std::max(a.x, b.x), y = std::max(a.y, b.y);
    return {x, y, std::max(0, std::min(a.x + a.w, b.x + b.w) - x),
                  std::max(0, std::min(a.y + a.h, b.y + b.h) - y)};
}

struct Step {
    int bearing = 0;      // degrees toward the sun, east = 0, south = 90
    int run = 0;          // horizontal travel per level, in sixteenths of a tile
    int opacity = 0;      // maximum loss, in levels out of 255
    int diffuse = 0;      // cloud cover, in sixteenths
    bool operator==(const Step &o) const {
        return bearing == o.bearing && run == o.run && opacity == o.opacity && diffuse == o.diffuse;
    }
};

inline Step quantize(const sky::State &sun) {
    if (sun.shadow_strength <= 0 || sun.elevation <= 0 || sun.elevation >= sky::detail::PI / 2 ||
        (sun.sun_x == 0 && sun.sun_y == 0))
        return {};
    const int opacity = static_cast<int>(std::lround(255 * sun.shadow_strength));
    if (opacity == 0)
        return {};
    const int bearing = static_cast<int>(std::lround(
        std::atan2(sun.sun_y, sun.sun_x) * 180 / sky::detail::PI));
    const float run = 1 / std::tan(sun.elevation);
    const int diffuse = static_cast<int>(std::lround(16 * std::clamp(sun.shadow_diffuse, 0.0f, 1.0f)));
    return {(bearing + 360) % 360,
            static_cast<int>(std::lround(16 * std::min(run, 2.0f * MAX_DISTANCE))), opacity, diffuse};
}

struct Caster {
    Rect footprint;
    // Heights in half levels, from 0 through 2 * (MAX_LEVELS + 1). Equal
    // heights give a canopy plane.
    int bottom, top;
    bool thin = false; // narrow trunk, centred within one tile
    bool operator==(const Caster &o) const {
        return footprint == o.footprint && bottom == o.bottom && top == o.top && thin == o.thin;
    }
};

// A whole tree, cast as one soft rounded crown rather than tile by tile.
struct Tree {
    int x, y;     // trunk tile
    float radius; // crown radius in tiles
    int levels;   // height of the crown above the viewed level
    bool operator==(const Tree &o) const {
        return x == o.x && y == o.y && radius == o.radius && levels == o.levels;
    }
};

struct Geometry {
    Rect view;
    std::vector<Caster> casters;
    std::vector<Rect> receivers; // outdoor ground, in world tiles
    std::vector<Tree> trees{};    bool operator==(const Geometry &o) const {
        return view == o.view && casters == o.casters && receivers == o.receivers &&
               trees == o.trees;
    }
};

struct Image {
    Rect view;
    std::vector<std::uint32_t> pixels; // opaque ARGB8888, white is full light
    std::vector<Rect> receivers;
};

// Cover equal nonzero cells with rectangles so long walls and large open
// outdoor areas need fewer polygons and draw calls. Consumes the grid in place.
template <typename Visit>
void rectangles(const Rect &area, std::vector<std::uint8_t> &grid, const Visit &visit) {
    for (int y = 0; y < area.h; ++y) {
        auto *row = grid.data() + static_cast<std::size_t>(y) * area.w;
        for (int x = 0; x < area.w;) {
            const auto value = row[x];
            if (!value) {
                ++x;
                continue;
            }
            int end = x + 1;
            while (end < area.w && row[end] == value)
                ++end;
            int bottom = y + 1;
            while (bottom < area.h) {
                const auto *next = row + static_cast<std::size_t>(bottom - y) * area.w;
                if (!std::all_of(next + x, next + end, [value](std::uint8_t v) { return v == value; }))
                    break;
                ++bottom;
            }
            for (int i = y + 1; i < bottom; ++i)
                std::fill_n(row + static_cast<std::size_t>(i - y) * area.w + x, end - x, std::uint8_t{0});
            visit(Rect{area.x + x, area.y + y, end - x, bottom - y}, value);
            x = end;
        }
    }
}

namespace detail {

struct Point { float x, y, feather; };
struct Span { int left, right; };
struct Outline {
    int top = 0;
    std::vector<Span> rows;
    int left = 0, right = 0;
};

// Span bounds of the convex hull of two axis-aligned rectangles. The
// interpolated rectangle moves along the ray, growing with height. Find the
// first and last points along the ray that touch a scanline. The left and
// right edges are linear between them, so no per-texel walk is necessary.
inline Outline outline(const Caster &caster, const Point &a, const Point &b, float band) {
    const float inset = caster.thin ? SAMPLES * 0.25f : 0;
    const float fa = a.feather * band, fb = b.feather * band;
    const float left = inset, right = caster.footprint.w * SAMPLES - inset;
    const float top = inset, bottom = caster.footprint.h * SAMPLES - inset;
    const float top_a = top + a.y - fa, top_b = top + b.y - fb;
    const float bottom_a = bottom + a.y + fa, bottom_b = bottom + b.y + fb;
    const float left_a = left + a.x - fa, left_b = left + b.x - fb;
    const float right_a = right + a.x + fa, right_b = right + b.x + fb;
    const float left_dx = left_b - left_a, right_dx = right_b - right_a;
    const auto first_sample = [](float edge) { return static_cast<int>(std::ceil(edge - 0.5f)); };
    const int y0 = first_sample(std::min(top_a, top_b));
    const int y1 = first_sample(std::max(bottom_a, bottom_b));
    Outline result{y0, {}, first_sample(std::min(left_a, left_b)),
                   first_sample(std::max(right_a, right_b))};
    result.rows.reserve(y1 - y0);
    const float top_slope = top_a != top_b ? 1 / (top_b - top_a) : 0;
    const float bottom_slope = bottom_a != bottom_b ? 1 / (bottom_b - bottom_a) : 0;
    for (int y = y0; y < y1; ++y) {
        const float sample = y + 0.5f;
        float start = 0, end = 1;
        const float t = (sample - top_a) * top_slope;
        const float u = (sample - bottom_a) * bottom_slope;
        if (top_slope > 0)
            end = std::min(end, t);
        if (top_slope < 0)
            start = std::max(start, t);
        if (bottom_slope > 0)
            start = std::max(start, u);
        if (bottom_slope < 0)
            end = std::min(end, u);
        result.rows.push_back({first_sample(left_a + left_dx * (left_dx >= 0 ? start : end)),
                               first_sample(right_a + right_dx * (right_dx >= 0 ? end : start))});
    }
    return result;
}

struct FringeRow { int y; Span span; };
struct Stencil {
    Outline solid;
    int left, right;
    std::vector<FringeRow> fringe;
};

inline Stencil stencil(const Caster &caster, const Point &a, const Point &b) {
    const auto outer = outline(caster, a, b, 1);
    auto solid = outline(caster, a, b, 0);
    std::vector<FringeRow> fringe;
    for (std::size_t i = 0; i < outer.rows.size(); ++i) {
        const auto [left, right] = outer.rows[i];
        const int y = outer.top + static_cast<int>(i);
        const int inner = y - solid.top;
        if (inner < 0 || inner >= static_cast<int>(solid.rows.size())) {
            fringe.push_back({y, {left, right}});
        } else {
            const auto core = solid.rows[inner];
            if (left < core.left)
                fringe.push_back({y, {left, core.left}});
            if (right > core.right)
                fringe.push_back({y, {core.right, right}});
        }
    }
    return {std::move(solid), outer.left, outer.right, std::move(fringe)};
}

inline void paint(const Outline &outline, int x, int y, int w, int h,
                  std::uint8_t value, std::uint8_t *pixels) {
    if (x + outline.left >= w || x + outline.right <= 0)
        return;
    const int top = y + outline.top;
    const int start = std::max(0, -top);
    const int end = std::min(static_cast<int>(outline.rows.size()), h - top);
    for (int row = start; row < end; ++row) {
        const auto span = outline.rows[row];
        const int left = std::max(0, x + span.left), right = std::min(w, x + span.right);
        if (left < right)
            std::fill_n(pixels + static_cast<std::size_t>(top + row) * w + left, right - left, value);
    }
}

// Smooth noise in 0..1, for leafy outlines and flecks of light.
inline float noise(float x, float y) {
    const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    const auto at = [](int px, int py) {
        std::uint32_t n = static_cast<std::uint32_t>(px) * 374761393u +
                          static_cast<std::uint32_t>(py) * 668265263u;
        n = (n ^ (n >> 13)) * 1274126177u;
        return static_cast<float>((n ^ (n >> 16)) & 0xffffu) / 65535.0f;
    };
    const float fx = x - ix, fy = y - iy;
    const float u = fx * fx * (3 - 2 * fx), v = fy * fy * (3 - 2 * fy);
    const float top = at(ix, iy) + (at(ix + 1, iy) - at(ix, iy)) * u;
    const float bottom = at(ix, iy + 1) + (at(ix + 1, iy + 1) - at(ix, iy + 1)) * u;
    return top + (bottom - top) * v;
}

// A crown is an oval thrown a short way from the trunk, slightly stretched
// along the sun, with a lumpy edge, flecks of light and a short trunk shadow.
// All noise is anchored to world tiles, so nothing crawls when scrolling.
inline void paint_tree(const Tree &tree, const Rect &view, float dx, float dy, float run,
                       int opacity, int w, int h, std::uint8_t *pixels) {
    const float reach = std::min(0.6f * tree.radius + 0.18f * run * tree.levels, 3.5f) *
                        std::min(run, 1.5f);
    const float stretch = 1 + std::min(0.45f, 0.18f * run);
    const float tx = tree.x + 0.5f, ty = tree.y + 0.5f;
    const float cx = tx + dx * reach, cy = ty + dy * reach;
    const float extent = tree.radius * stretch * 1.3f + reach + 1;
    const int x0 = std::max(0, static_cast<int>((tx - extent - view.x) * SAMPLES));
    const int x1 = std::min(w, static_cast<int>((tx + extent - view.x) * SAMPLES) + 1);
    const int y0 = std::max(0, static_cast<int>((ty - extent - view.y) * SAMPLES));
    const int y1 = std::min(h, static_cast<int>((ty + extent - view.y) * SAMPLES) + 1);
    const auto smooth = [](float t) {
        t = std::max(0.0f, std::min(1.0f, t));
        return t * t * (3 - 2 * t);
    };
    for (int y = y0; y < y1; ++y) {
        const float wy = view.y + (y + 0.5f) / SAMPLES;
        for (int x = x0; x < x1; ++x) {
            const float wx = view.x + (x + 0.5f) / SAMPLES;
            const float along = ((wx - cx) * dx + (wy - cy) * dy) / stretch;
            const float across = (wy - cy) * dx - (wx - cx) * dy;
            const float distance = std::sqrt(along * along + across * across);
            float crown = 0;
            if (distance < tree.radius * 1.3f + 0.3f) {
                const float edge = tree.radius * (0.72f + 0.56f * noise(wx * 1.3f, wy * 1.3f));
                crown = smooth((edge - distance) / 0.5f + 0.5f);
                crown *= 0.58f * (1 - 0.6f * smooth((noise(wx * 2.6f + 31, wy * 2.6f) - 0.58f) * 5));
            }
            const float t = reach > 0 ? std::max(0.0f, std::min(1.0f,
                ((wx - tx) * dx + (wy - ty) * dy) / reach)) : 0;
            const float px = wx - tx - dx * reach * t, py = wy - ty - dy * reach * t;
            const float trunk = 0.62f * smooth((0.28f - 0.1f * t - std::sqrt(px * px + py * py)) /
                                               0.2f + 0.5f);
            const float shade = std::max(crown, trunk);
            if (shade <= 0)
                continue;
            auto &pixel = pixels[static_cast<std::size_t>(y) * w + x];
            pixel = std::min(pixel, static_cast<std::uint8_t>(255 - opacity * shade));
        }
    }
}

} // namespace detail
inline Image rasterize(const Geometry &scene, const Step &sun) {
    Image image{scene.view, {}, {}};
    if (!sun.opacity || (scene.casters.empty() && scene.trees.empty()) || scene.receivers.empty())
        return image;

    const int w = scene.view.w * SAMPLES, h = scene.view.h * SAMPLES;
    // Repeated span writes use one byte per texel. Pack the SDL colours once.
    std::vector<std::uint8_t> levels(static_cast<std::size_t>(w) * h, 255);
    image.receivers = scene.receivers;
    const double angle = sun.bearing * sky::detail::PI / 180;
    const float dx = static_cast<float>(-std::cos(angle)), dy = static_cast<float>(-std::sin(angle));
    const float spread = 0.015f + sun.diffuse * (0.027f / 16);
    std::array<detail::Point, 2 * (MAX_LEVELS + 1) + 1> projection;
    for (std::size_t i = 0; i < projection.size(); ++i) {
        const float distance = std::min(static_cast<float>(MAX_DISTANCE),
                                        static_cast<float>(i) * sun.run / 32);
        projection[i] = {dx * distance * SAMPLES, dy * distance * SAMPLES,
                         distance * spread * SAMPLES};
    }
    // All casters are on integer tiles, so equal footprints and heights share
    // the same sub-tile scanlines, even when the viewport scrolls.
    std::map<std::tuple<int, int, int, int, bool>, detail::Stencil> stencils;
    struct Stamp { int x, y; const detail::Stencil *stencil; };
    std::vector<Stamp> stamps;
    stamps.reserve(scene.casters.size());
    for (const auto &caster : scene.casters) {
        const auto key = std::make_tuple(caster.footprint.w, caster.footprint.h,
                                         caster.bottom, caster.top, caster.thin);
        auto [entry, added] = stencils.try_emplace(key);
        if (added)
            entry->second = detail::stencil(caster, projection[caster.bottom], projection[caster.top]);
        stamps.push_back({(caster.footprint.x - scene.view.x) * SAMPLES,
                          (caster.footprint.y - scene.view.y) * SAMPLES, &entry->second});
    }
    // Paint only the fringe before painting solid coverage. Any shared edges
    // of connected geometry are covered by the solid spans.
    const auto faint = static_cast<std::uint8_t>(255 - std::lround(sun.opacity * 0.42f));
    for (const auto &stamp : stamps) {
        if (stamp.x + stamp.stencil->left >= w || stamp.x + stamp.stencil->right <= 0)
            continue;
        for (const auto &row : stamp.stencil->fringe) {
            const int y = stamp.y + row.y;
            const int left = std::max(0, stamp.x + row.span.left);
            const int right = std::min(w, stamp.x + row.span.right);
            if (y >= 0 && y < h && left < right)
                std::fill_n(levels.data() + static_cast<std::size_t>(y) * w + left, right - left, faint);
        }
    }
    const auto dark = static_cast<std::uint8_t>(255 - sun.opacity);
    for (const auto &stamp : stamps)
        detail::paint(stamp.stencil->solid, stamp.x, stamp.y, w, h, dark, levels.data());
    // Trees only ever darken, so a wall's shadow stays solid under a crown.
    for (const auto &tree : scene.trees)
        detail::paint_tree(tree, scene.view, dx, dy, sun.run / 16.0f, sun.opacity, w, h,
                           levels.data());
    image.pixels.resize(levels.size());
    std::transform(levels.begin(), levels.end(), image.pixels.begin(), [](std::uint8_t level) {
        return 0xff000000u | level * 0x010101u;
    });
    return image;
}

} // namespace sun_shadow
