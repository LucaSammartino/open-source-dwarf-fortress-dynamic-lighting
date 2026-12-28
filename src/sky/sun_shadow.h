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
constexpr int MAX_LEVELS = 8;    // above the ground that takes the shadow
constexpr int MAX_DEPTH = 8;     // levels seen below the viewed one
constexpr float SLOPE_SHADE = 0.45f; // most that a ramp is darkened
constexpr float WATER_WALL_SHADE = 0.4f; // fraction of wall darkness retained on water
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

// The silhouette a tree throws, chosen from its species and condition.
enum class Habit : std::uint8_t { Broad, Columnar, Conifer, Spreading, Palm, Bare, Mushroom };

// A whole tree, cast as one soft crown rather than tile by tile.
struct Tree {
    int x, y;     // trunk tile
    float radius; // crown radius in tiles
    int levels;   // height of the crown above the viewed level
    Habit habit = Habit::Broad;
    bool operator==(const Tree &o) const {
        return x == o.x && y == o.y && radius == o.radius && levels == o.levels && habit == o.habit;
    }
};

// Ground seen below the viewed level, with what shades it. Heights are counted
// from that ground, not from the viewed level.
struct Layer {
    std::vector<Caster> casters;
    std::vector<Rect> receivers;
    std::vector<Tree> trees{};
    std::vector<Rect> slopes{};
    std::vector<Rect> water{};
    bool operator==(const Layer &o) const {
        return casters == o.casters && receivers == o.receivers && trees == o.trees &&
               slopes == o.slopes && water == o.water;
    }
};

struct Geometry {
    Rect view;
    std::vector<Caster> casters;
    std::vector<Rect> receivers; // outdoor ground, in world tiles
    std::vector<Tree> trees{};
    std::vector<Layer> lower{}; // no receiver tile is shared with another layer
    std::vector<Rect> slopes{}; // receivers that rise toward what shades them
    std::vector<Rect> water{};
    bool operator==(const Geometry &o) const {
        return view == o.view && casters == o.casters && receivers == o.receivers &&
               trees == o.trees && lower == o.lower && slopes == o.slopes && water == o.water;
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

struct FringeRow { int y; Span span; int band; };
struct Stencil {
    Outline solid;
    int left, right;
    std::vector<FringeRow> fringe;
};

// Concentric hulls give a graded penumbra. The fringe widens with the
// projected distance and vanishes at ground contact. Cache only disjoint
// spans, so a wider feather does not require multiple full shadow passes.
inline Stencil stencil(const Caster &caster, const Point &a, const Point &b) {
    Stencil result;
    result.solid = outline(caster, a, b, 0);
    Outline previous;
    for (int band = 0; band < 3; ++band) {
        const auto &inner = band ? previous : result.solid;
        auto outer = outline(caster, a, b, (band + 1) / 3.0f);
        result.left = outer.left;
        result.right = outer.right;
        for (std::size_t i = 0; i < outer.rows.size(); ++i) {
            const auto [left, right] = outer.rows[i];
            const int y = outer.top + static_cast<int>(i);
            const int row = y - inner.top;
            if (row < 0 || row >= static_cast<int>(inner.rows.size())) {
                result.fringe.push_back({y, {left, right}, band});
            } else {
                const auto core = inner.rows[row];
                if (left < core.left)
                    result.fringe.push_back({y, {left, core.left}, band});
                if (right > core.right)
                    result.fringe.push_back({y, {core.right, right}, band});
            }
        }
        previous = std::move(outer);
    }
    return result;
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

// A crown is a union of tapered capsules (a circle when both ends meet), in
// tiles from the crown centre: u runs away from the sun, v across it.
struct Limb {
    float u, v, du, dv;      // start, and the vector to the end
    float r0, dr;            // radius at the start, and its change to the end
    float scale, limit;      // 1 / length squared; squared reach of the soft edge
    float reach;             // distance from the centre that it can darken
};
struct Crown {
    std::array<Limb, 12> limbs;
    int count = 0;
    float bound = 0;                // radius around the centre that holds every limb
    float ragged = 0, soft = 0.5f;  // edge noise and blur, in tiles
    float shade = 0.58f, flecks = 0.6f;
};

// A shape depends only on the tree's own tile, so it holds still while the
// view scrolls. (dx, dy) points away from the sun: lobes and branches stay put
// in the world, while pointed and narrow crowns lie along the shadow.
inline Crown crown_shape(const Tree &tree, float dx, float dy) {
    constexpr float PI = static_cast<float>(sky::detail::PI);
    std::uint32_t state = static_cast<std::uint32_t>(tree.x) * 73856093u ^
                          static_cast<std::uint32_t>(tree.y) * 19349663u;
    const auto random = [&state](float low, float high) {
        state = state * 1664525u + 1013904223u;
        return low + (high - low) * static_cast<float>(state >> 16) / 65535.0f;
    };
    random(0, 1); // neighbouring seeds differ only after a step
    const float size = tree.radius * random(0.86f, 1.14f);
    const float turn = random(0, 2 * PI);

    Crown crown;
    switch (tree.habit) {
    case Habit::Columnar: crown.ragged = 0.25f * size; break;
    case Habit::Conifer: crown.ragged = 0.14f * size; crown.soft = 0.35f; crown.flecks = 0.3f; break;
    case Habit::Spreading: crown.ragged = 0.2f * size; crown.soft = 0.4f; break;
    case Habit::Palm: crown.ragged = 0.1f * size; crown.soft = 0.3f; crown.flecks = 0.2f; break;
    case Habit::Bare: crown.ragged = 0.06f; crown.soft = 0.25f; crown.shade = 0.5f; crown.flecks = 0; break;
    case Habit::Mushroom: crown.ragged = 0.06f; crown.soft = 0.4f; crown.shade = 0.64f; crown.flecks = 0; break;
    default: crown.ragged = 0.32f * size; break;
    }
    if (crown.flecks > 0) {
        crown.shade *= random(0.78f, 1.10f);
        crown.flecks *= random(0.65f, 1.45f);
        crown.soft *= random(0.76f, 1.18f);
    }
    const float margin = 0.5f * (crown.ragged + crown.soft);
    const auto limb = [&](float u0, float v0, float u1, float v1, float r0, float r1) {
        const float du = u1 - u0, dv = v1 - v0, length = du * du + dv * dv;
        const float widest = std::max(r0, r1) + margin;
        const float reach = std::max(std::sqrt(u0 * u0 + v0 * v0) + r0,
                                     std::sqrt(u1 * u1 + v1 * v1) + r1) + margin;
        crown.limbs[crown.count++] = {u0, v0, du, dv, r0, r1 - r0, length > 0 ? 1 / length : 0,
                                      widest * widest, reach};
        crown.bound = std::max(crown.bound, reach);
    };
    // A limb between two points given as world angle and distance.
    const auto spoke = [&](float from_angle, float from, float angle, float to, float r0, float r1) {
        const float x0 = std::cos(from_angle) * from, y0 = std::sin(from_angle) * from;
        const float x1 = std::cos(angle) * to, y1 = std::sin(angle) * to;
        limb(x0 * dx + y0 * dy, y0 * dx - x0 * dy, x1 * dx + y1 * dy, y1 * dx - x1 * dy, r0, r1);
    };
    const auto around = [&](int i, int n, float jitter) {
        return turn + (i + random(-jitter, jitter)) * 2 * PI / n;
    };

    switch (tree.habit) {
    case Habit::Broad: {
        // From a dense, round crown to an open fork with unequal lobes.
        const float gap = random(0, 1);
        const float core = (0.78f - 0.5f * gap) * size;
        spoke(0, 0, 0, 0, core, core);
        const int n = 3 + static_cast<int>(random(0, 3.99f));
        for (int i = 0; i < n; ++i) {
            const float angle = around(i, n, 0.32f);
            const float out = (random(0.33f, 0.66f) + gap * 0.26f) * size;
            const float r = random(0.27f, 0.53f) * size;
            spoke(angle, core * 0.7f, angle, out, 0.11f * size, r);
        }
        break;
    }
    case Habit::Columnar: // a slim upright oval
        limb(-0.5f * size, 0, random(0.55f, 0.85f) * size, random(-0.15f, 0.15f) * size,
             random(0.48f, 0.58f) * size, random(0.34f, 0.5f) * size);
        break;
    case Habit::Conifer: { // a pointed spine with staggered tiers of boughs
        limb(-0.35f * size, 0, random(1.5f, 1.8f) * size, 0, 0.42f * size, 0.02f);
        const int tiers = 2 + static_cast<int>(random(0, 2.99f));
        for (int tier = 0; tier < tiers; ++tier) {
            const float height = tier / static_cast<float>(tiers - 1);
            const float base = (-0.55f + 1.1f * height) * size;
            for (const float side : {-1.0f, 1.0f})
                limb(base + 0.5f * size, 0, base + random(-0.1f, 0.1f) * size,
                     side * (0.95f - 0.44f * height) * random(0.85f, 1.15f) * size,
                     (0.28f - 0.08f * height) * size, 0.02f);
        }
        break;
    }
    case Habit::Spreading: { // separate clumps on their own boughs
        const int n = 3 + static_cast<int>(random(0, 3.99f));
        const float lean = random(0.05f, 0.34f) * size;
        for (int i = 0; i < n; ++i) {
            const float angle = around(i, n, 0.29f);
            const float length = random(0.61f, 1.16f) * size;
            const float radius = random(0.28f, 0.57f) * size;
            spoke(turn, lean, angle, length, 0.12f * size, radius);
        }
        break;
    }
    case Habit::Palm: { // a star of narrow fronds
        spoke(0, 0, 0, 0, 0.22f * size, 0.22f * size);
        const int n = 5 + static_cast<int>(random(0, 2.99f));
        for (int i = 0; i < n; ++i)
            spoke(0, 0, around(i, n, 0.2f), random(1.05f, 1.4f) * size, 0.2f * size, 0.03f);
        break;
    }
    case Habit::Bare: { // crooked boughs, each with one twig
        const int n = 4 + static_cast<int>(random(0, 2.99f));
        for (int i = 0; i < n; ++i) {
            const float angle = around(i, n, 0.3f), length = random(0.85f, 1.35f) * size;
            const float fork = angle + random(-0.25f, 0.25f), mid = 0.6f * length;
            spoke(0, 0, fork, mid, 0.17f, 0.11f);
            spoke(fork, mid, angle + (i % 2 ? 0.4f : -0.4f), length, 0.11f, 0.05f);
        }
        break;
    }
    case Habit::Mushroom: { // a smooth, slightly oval cap
        const float r = 0.9f * size, shift = random(0.1f, 0.3f) * size;
        spoke(turn, shift, turn + PI, shift, r, r);
        break;
    }
    }
    return crown;
}

// The crown is thrown a short way from the trunk, slightly stretched along the
// sun, with a soft edge, flecks of light and a short trunk shadow. All noise is
// anchored to world tiles, so nothing crawls when scrolling.
inline void paint_tree(const Tree &tree, const Rect &view, float dx, float dy, float run,
                       int opacity, int stride, std::uint8_t *pixels) {
    const int w = view.w * SAMPLES, h = view.h * SAMPLES;
    const float reach = std::min(0.6f * tree.radius + 0.18f * run * tree.levels, 3.5f) *
                        std::min(run, 1.5f);
    const float stretch = 1 + std::min(0.45f, 0.18f * run);
    const float tx = tree.x + 0.5f, ty = tree.y + 0.5f;
    const float cx = tx + dx * reach, cy = ty + dy * reach;
    // Skip building a shape for a tree whose widest crown misses the view.
    const float most = tree.radius * 2.4f * stretch + reach + 1;
    if (tx + most <= view.x || tx - most >= view.x + view.w ||
        ty + most <= view.y || ty - most >= view.y + view.h)
        return;
    const Crown shape = crown_shape(tree, dx, dy);
    // Tight screen-aligned bounds avoid testing the empty corners of a
    // long trunk/crown pair. A tapered limb lies inside the convex hull of
    // its end disks, including the maximum displacement from leaf noise.
    float left = tx - 0.5f, right = tx + 0.5f, top = ty - 0.5f, bottom = ty + 0.5f;
    const auto include = [&](float u, float v, float radius) {
        const float x = cx + dx * stretch * u - dy * v;
        const float y = cy + dy * stretch * u + dx * v;
        const float r = (radius + 0.5f * (shape.soft + shape.ragged)) * stretch;
        left = std::min(left, x - r);
        right = std::max(right, x + r);
        top = std::min(top, y - r);
        bottom = std::max(bottom, y + r);
    };
    include(0, 0, 0.45f); // end of the trunk
    for (int i = 0; i < shape.count; ++i) {
        const auto &l = shape.limbs[i];
        include(l.u, l.v, l.r0);
        include(l.u + l.du, l.v + l.dv, l.r0 + l.dr);
    }
    const auto texel = [](float tiles, int limit) {
        return std::max(0, std::min(limit, static_cast<int>(tiles * SAMPLES)));
    };
    const int x0 = texel(left - view.x, w);
    const int x1 = texel(right - view.x + 1.0f / SAMPLES, w);
    const int y0 = texel(top - view.y, h);
    const int y1 = texel(bottom - view.y + 1.0f / SAMPLES, h);
    const auto smooth = [](float t) {
        t = std::max(0.0f, std::min(1.0f, t));
        return t * t * (3 - 2 * t);
    };
    const float stalk = tree.habit == Habit::Mushroom ? 0.34f : 0.28f;
    const float inverse_stretch = 1 / stretch, inverse_soft = 1 / shape.soft;
    for (int y = y0; y < y1; ++y) {
        const float wy = view.y + (y + 0.5f) / SAMPLES;
        for (int x = x0; x < x1; ++x) {
            const float wx = view.x + (x + 0.5f) / SAMPLES;
            const float u = ((wx - cx) * dx + (wy - cy) * dy) * inverse_stretch;
            const float v = (wy - cy) * dx - (wx - cx) * dy;
            float crown = 0;
            const float distance = u * u + v * v;
            if (distance < shape.bound * shape.bound) {
                float inside = -1e9f; // depth within the nearest limb
                for (int i = 0; i < shape.count; ++i) {
                    const Limb &limb = shape.limbs[i];
                    if (distance >= limb.reach * limb.reach)
                        continue;
                    const float pu = u - limb.u, pv = v - limb.v;
                    const float t = std::max(0.0f, std::min(1.0f,
                        (pu * limb.du + pv * limb.dv) * limb.scale));
                    const float ou = pu - limb.du * t, ov = pv - limb.dv * t;
                    const float square = ou * ou + ov * ov;
                    if (square < limb.limit) {
                        inside = std::max(inside, limb.r0 + limb.dr * t - std::sqrt(square));
                        if (inside >= 0.5f * (shape.ragged + shape.soft))
                            break; // fully covered even at the deepest notch
                    }
                }
                if (inside > -0.5f * (shape.ragged + shape.soft)) {
                    const float cluster = noise(wx * 1.6f, wy * 1.6f);
                    inside += shape.ragged * (cluster - 0.5f);
                    crown = shape.shade * smooth(inside * inverse_soft + 0.5f);
                    if (crown > 0 && shape.flecks > 0) {
                        // Groups of small gaps beneath sparse branches.
                        const float leaves = noise(wx * 3.7f + 31, wy * 3.7f);
                        crown *= 1 - shape.flecks * smooth((leaves - 0.30f - cluster * 0.38f) * 4);
                    }
                }
            }
            const float t = reach > 0 ? std::max(0.0f, std::min(1.0f,
                ((wx - tx) * dx + (wy - ty) * dy) / reach)) : 0;
            const float px = wx - tx - dx * reach * t, py = wy - ty - dy * reach * t;
            const float square = px * px + py * py;
            const float trunk = square < 0.17f ? 0.62f *
                smooth((stalk - 0.1f * t - std::sqrt(square)) / 0.2f + 0.5f) : 0;
            const float shade = std::max(crown, trunk);
            if (shade <= 0)
                continue;
            auto &pixel = pixels[static_cast<std::size_t>(y) * stride + x];
            pixel = std::min(pixel, static_cast<std::uint8_t>(255 - opacity * shade));
        }
    }
}

} // namespace detail
// One byte per sample of the last tree layer. Walls and receivers can change
// independently. Only the worker owns this data, never a published image.
struct TreeLayer {
    Rect view{};
    Step step{};
    std::vector<Tree> trees;
    std::vector<std::uint8_t> pixels;

    bool unchanged(const std::vector<Tree> &next, const Rect &r) const {
        // Exclude halo churn outside the overlap. This encloses paint_tree's
        // early-out even at maximum stretch (1.45) and reach (5.25).
        const auto near = [&](const Tree &t) {
            const float pad = 4 * t.radius + 7;
            return t.x + pad >= r.x && t.x - pad < r.x + r.w &&
                   t.y + pad >= r.y && t.y - pad < r.y + r.h;
        };
        auto a = trees.begin(), b = next.begin();
        for (;;) {
            a = std::find_if(a, trees.end(), near);
            b = std::find_if(b, next.end(), near);
            if (a == trees.end() || b == next.end())
                return a == trees.end() && b == next.end();
            if (!(*a++ == *b++))
                return false;
        }
    }

    void update(const Geometry &scene, const Step &sun, float dx, float dy) {
        const Rect v = scene.view;
        const int stride = v.w * SAMPLES;
        std::vector<std::uint8_t> layer(static_cast<size_t>(stride) * v.h * SAMPLES, 255);
        const auto offset = [](const Rect &bounds, int x, int y) {
            return (static_cast<size_t>(y - bounds.y) * SAMPLES * bounds.w + x - bounds.x) * SAMPLES;
        };
        const auto paint = [&](Rect r) {
            if (r.w <= 0 || r.h <= 0)
                return;
            auto *start = layer.data() + offset(v, r.x, r.y);
            for (const auto &tree : scene.trees)
                detail::paint_tree(tree, r, dx, dy, sun.run / 16.0f, sun.opacity, stride, start);
        };
        const Rect shared = intersect(view, v);
        if (step == sun && shared.w && shared.h && unchanged(scene.trees, shared)) {
            const auto *src = pixels.data() + offset(view, shared.x, shared.y);
            auto *dst = layer.data() + offset(v, shared.x, shared.y);
            for (int y = 0; y < shared.h * SAMPLES; ++y)
                std::copy_n(src + y * view.w * SAMPLES, shared.w * SAMPLES, dst + y * stride);
            const int bottom = shared.y + shared.h, right = shared.x + shared.w;
            paint({v.x, v.y, v.w, shared.y - v.y});
            paint({v.x, bottom, v.w, v.y + v.h - bottom});
            paint({v.x, shared.y, shared.x - v.x, shared.h});
            paint({right, shared.y, v.x + v.w - right, shared.h});
        } else {
            paint(v);
        }
        trees = scene.trees;
        pixels = std::move(layer);
        view = v;
        step = sun;
    }
};

namespace detail {

// The shadows on one level of ground.
inline Image rasterize_level(const Geometry &scene, const Step &sun, TreeLayer *cache) {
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
    std::array<std::uint8_t, 3> fringe{};
    for (int i = 0; i < 3; ++i)
        fringe[i] = static_cast<std::uint8_t>(255 - std::lround(sun.opacity * (0.72f - 0.30f * i)));
    for (const auto &stamp : stamps) {
        if (stamp.x + stamp.stencil->left >= w || stamp.x + stamp.stencil->right <= 0)
            continue;
        for (const auto &row : stamp.stencil->fringe) {
            const int y = stamp.y + row.y;
            const int left = std::max(0, stamp.x + row.span.left);
            const int right = std::min(w, stamp.x + row.span.right);
            if (y >= 0 && y < h && left < right) {
                auto *p = levels.data() + static_cast<std::size_t>(y) * w + left;
                const auto shade = fringe[row.band];
                for (int i = 0; i < right - left; ++i)
                    p[i] = std::min(p[i], shade);
            }
        }
    }
    const auto dark = static_cast<std::uint8_t>(255 - sun.opacity);
    for (const auto &stamp : stamps)
        detail::paint(stamp.stencil->solid, stamp.x, stamp.y, w, h, dark, levels.data());
    // A short wall projection can have less than half a sample of fringe.
    // Feather only its water receivers, before adding the tree silhouettes.
    if (!scene.water.empty() && !stamps.empty()) {
        const auto walls = levels;
        constexpr int weight[] = {1, 4, 6, 4, 1};
        for (const Rect &water : scene.water) {
            const Rect r = intersect(water, scene.view);
            const int left = (r.x - scene.view.x) * SAMPLES;
            const int top = (r.y - scene.view.y) * SAMPLES;
            for (int y = top; y < top + r.h * SAMPLES; ++y) {
                for (int x = left; x < left + r.w * SAMPLES; ++x) {
                    int sum = 0;
                    for (int j = -2; j <= 2; ++j) {
                        const auto *row = walls.data() + std::clamp(y + j, 0, h - 1) * w;
                        for (int i = -2; i <= 2; ++i)
                            sum += weight[j + 2] * weight[i + 2] * row[std::clamp(x + i, 0, w - 1)];
                    }
                    const int blurred = (sum + 128) / 256;
                    levels[y * w + x] = static_cast<std::uint8_t>(
                        255 - std::lround((255 - blurred) * WATER_WALL_SHADE));
                }
            }
        }
    }
    // Trees only ever darken, so a wall's shadow stays solid under a crown.
    if (cache && scene.trees.size() >= 32) {
        cache->update(scene, sun, dx, dy);
        std::transform(levels.begin(), levels.end(), cache->pixels.begin(), levels.begin(),
                       [](auto wall, auto tree) { return std::min(wall, tree); });
    } else {
        for (const auto &tree : scene.trees)
            detail::paint_tree(tree, scene.view, dx, dy, sun.run / 16.0f, sun.opacity, w,
                               levels.data());
    }
    // A ramp climbs toward its neighbour, so a wall there cannot blacken it.
    const auto slope = static_cast<std::uint8_t>(255 - std::lround(sun.opacity * SLOPE_SHADE));
    for (const Rect &ramp : scene.slopes) {
        const Rect r = intersect(ramp, scene.view);
        for (int y = 0; y < r.h * SAMPLES; ++y) {
            auto *row = levels.data() + static_cast<std::size_t>((r.y - scene.view.y) * SAMPLES + y) * w +
                        (r.x - scene.view.x) * SAMPLES;
            std::transform(row, row + r.w * SAMPLES, row,
                           [slope](std::uint8_t v) { return std::max(v, slope); });
        }
    }
    // Ambient skylight leaves a little more blue than red in deep shade.
    static constexpr auto palette = [] {
        std::array<std::uint32_t, 256> colors{};
        for (unsigned i = 0; i < colors.size(); ++i) {
            const unsigned loss = 255 - i;
            colors[i] = 0xff000000u | (i << 16) | ((i + loss / 32) << 8) | (i + loss / 10);
        }
        return colors;
    }();
    image.pixels.resize(levels.size());
    std::transform(levels.begin(), levels.end(), image.pixels.begin(),
                   [](std::uint8_t level) { return palette[level]; });
    return image;
}

} // namespace detail

// Each level of ground is shaded on its own, then copied into one picture.
inline Image rasterize(const Geometry &scene, const Step &sun, TreeLayer *cache = nullptr) {
    Image image = detail::rasterize_level(scene, sun, cache);
    const int stride = scene.view.w * SAMPLES;
    for (const auto &layer : scene.lower) {
        // Only as much of the picture as this level shows through.
        int x0 = scene.view.x + scene.view.w, y0 = scene.view.y + scene.view.h;
        int x1 = scene.view.x, y1 = scene.view.y;
        for (const Rect &receiver : layer.receivers) {
            const Rect r = intersect(receiver, scene.view);
            if (!r.w || !r.h)
                continue;
            x0 = std::min(x0, r.x), y0 = std::min(y0, r.y);
            x1 = std::max(x1, r.x + r.w), y1 = std::max(y1, r.y + r.h);
        }
        if (x1 <= x0 || y1 <= y0)
            continue;
        // Keep neighbouring wall samples for the water filter at the crop.
        const int pad = layer.water.empty() ? 0 : 1;
        const Rect box = intersect(scene.view, {x0 - pad, y0 - pad, x1 - x0 + 2 * pad, y1 - y0 + 2 * pad});
        const Image part = detail::rasterize_level(
            {box, layer.casters, layer.receivers, layer.trees, {}, layer.slopes, layer.water}, sun, nullptr);
        if (part.pixels.empty())
            continue;
        if (image.pixels.empty())
            image.pixels.assign(static_cast<std::size_t>(stride) * scene.view.h * SAMPLES, 0xffffffffu);
        for (const Rect &receiver : layer.receivers) {
            const Rect r = intersect(receiver, scene.view);
            for (int y = 0; y < r.h * SAMPLES; ++y) {
                const auto from = static_cast<std::size_t>((r.y - box.y) * SAMPLES + y) * box.w * SAMPLES +
                                  (r.x - box.x) * SAMPLES;
                const auto to = static_cast<std::size_t>((r.y - scene.view.y) * SAMPLES + y) * stride +
                                (r.x - scene.view.x) * SAMPLES;
                std::copy_n(part.pixels.begin() + from, r.w * SAMPLES, image.pixels.begin() + to);
            }
        }
        image.receivers.insert(image.receivers.end(), layer.receivers.begin(), layer.receivers.end());
    }
    return image;
}

} // namespace sun_shadow
