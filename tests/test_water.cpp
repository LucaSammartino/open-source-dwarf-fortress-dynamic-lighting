// Standalone tests for water.h.
// MSVC: cl /nologo /std:c++17 /EHsc /W4 /WX /O2 test_water.cpp
// GCC:  g++ -std=c++17 -Wall -Wextra -Werror -O2 test_water.cpp -o test_water
#include "water.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

namespace {

int failures = 0;

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::printf("FAIL line %d: %s\n", __LINE__, #cond);                   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

struct ChannelMean {
    float r = 0.0f, g = 0.0f, b = 0.0f;
    float lum() const { return 0.2126f * r + 0.7152f * g + 0.0722f * b; }
};

float unpack_r(std::uint32_t px) { return static_cast<float>((px >> 16) & 255u) / 255.0f; }
float unpack_g(std::uint32_t px) { return static_cast<float>((px >> 8) & 255u) / 255.0f; }
float unpack_b(std::uint32_t px) { return static_cast<float>(px & 255u) / 255.0f; }

ChannelMean tile_mean(const water::Frame &f, const std::vector<std::uint32_t> &pixels,
                      int tx, int ty, bool center_only = false) {
    ChannelMean m;
    int count = 0;
    const int samples = (f.width - 2) / (f.tx1 - f.tx0);
    const int inset = center_only && samples > 2 ? 1 : 0;
    const int s0 = inset;
    const int s1 = samples - inset;
    for (int sy = s0; sy < s1; ++sy) {
        const int by = 1 + (ty - f.ty0) * samples + sy;
        for (int sx = s0; sx < s1; ++sx) {
            const int bx = 1 + (tx - f.tx0) * samples + sx;
            const std::uint32_t px =
                pixels[static_cast<std::size_t>(by) * static_cast<std::size_t>(f.width) +
                       static_cast<std::size_t>(bx)];
            m.r += unpack_r(px);
            m.g += unpack_g(px);
            m.b += unpack_b(px);
            ++count;
        }
    }
    if (count > 0) {
        const float inv = 1.0f / static_cast<float>(count);
        m.r *= inv;
        m.g *= inv;
        m.b *= inv;
    }
    return m;
}

float tile_max_add(const water::Frame &f, int tx, int ty, bool center_only = false) {
    float peak = 0.0f;
    const int samples = (f.width - 2) / (f.tx1 - f.tx0);
    const int inset = center_only && samples > 2 ? 1 : 0;
    const int s0 = inset;
    const int s1 = samples - inset;
    for (int sy = s0; sy < s1; ++sy) {
        const int by = 1 + (ty - f.ty0) * samples + sy;
        for (int sx = s0; sx < s1; ++sx) {
            const int bx = 1 + (tx - f.tx0) * samples + sx;
            const std::uint32_t px =
                f.add_pixels[static_cast<std::size_t>(by) * static_cast<std::size_t>(f.width) +
                             static_cast<std::size_t>(bx)];
            peak = std::max({peak, unpack_r(px), unpack_g(px), unpack_b(px)});
        }
    }
    return peak;
}

void dry_and_magma_ignored() {
    constexpr int w = 12, h = 10;
    std::vector<water::Cell> cells(static_cast<std::size_t>(w) * h);
    std::vector<light::Cell> lcells(static_cast<std::size_t>(w) * h);
    // Magma emits light but is never marked as water (flow == 0).
    lcells[5 * w + 5].emitter = light::magma();
    const water::Scene s = water::build(0, 0, w, h, cells, lcells, water::Sky{}, {0.25f, 0.25f, 0.30f});
    CHECK(!s.has_water);
    CHECK(s.cells.empty());
    CHECK(s.water_rects.empty());
    CHECK(s.lights.empty());

    water::Frame f;
    water::rasterize(s, {}, 0, 0, w, h, 1.0f, f);
    CHECK(f.mod_pixels.empty() && f.add_pixels.empty());

    // A single water tile next to magma: magma tile itself stays strictly neutral.
    cells[5 * w + 6].flow = 7;
    const water::Scene s2 = water::build(0, 0, w, h, cells, lcells, water::Sky{}, {0.25f, 0.25f, 0.30f});
    CHECK(s2.has_water);
    CHECK(s2.water_rects.size() == 1u);
    CHECK(s2.water_rects[0] == (water::Rect{6, 5, 1, 1}));
    const std::vector<light::Rgb> solved = light::solve(w, h, lcells, {0.25f, 0.25f, 0.30f});
    water::rasterize(s2, solved, 0, 0, w, h, 1.0f, f);
    const ChannelMean magma_mod = tile_mean(f, f.mod_pixels, 5, 5);
    const ChannelMean magma_add = tile_mean(f, f.add_pixels, 5, 5);
    CHECK(magma_mod.r == 1.0f && magma_mod.g == 1.0f && magma_mod.b == 1.0f);
    CHECK(magma_add.r == 0.0f && magma_add.g == 0.0f && magma_add.b == 0.0f);
    // Adjacent water tile receives tint and warm magma shimmer.
    const ChannelMean water_mod = tile_mean(f, f.mod_pixels, 6, 5);
    const ChannelMean water_add = tile_mean(f, f.add_pixels, 6, 5);
    CHECK(water_mod.b > water_mod.g && water_mod.g > water_mod.r);
    CHECK(water_add.r > water_add.b && water_add.r > 0.01f);
}

void depth_darker_and_bluer() {
    // Check analytic depth_tint monotonicity across flow_size 1..7 and open water below.
    const std::array<float, 6> depths{1.0f / 7.0f, 4.0f / 7.0f, 1.0f, 2.0f, 3.0f, 5.0f};
    float prev_lum = 2.0f;
    float prev_blue_ratio = 0.0f;
    for (float d : depths) {
        const light::Rgb c = water::depth_tint(d);
        const float lum = 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
        const float ratio = c.b / c.r;
        CHECK(c.b > c.g && c.g > c.r);
        CHECK(lum < prev_lum);
        CHECK(ratio > prev_blue_ratio);
        // Never crushes to unreadable black even at 5 z-levels.
        CHECK(c.r >= 0.25f && c.b >= 0.70f);
        prev_lum = lum;
        prev_blue_ratio = ratio;
    }

    // Also verify full rasterizer across isolated uniform patches at increasing depths.
    const auto measure_patch = [](std::uint8_t flow, std::uint8_t below, std::uint8_t drop) {
        constexpr int w = 7, h = 7;
        std::vector<water::Cell> cells(static_cast<std::size_t>(w) * h);
        for (auto &c : cells) {
            c.flow = flow;
            c.below_water = below;
            c.drop = drop;
            c.flags = water::FLAG_OUTSIDE;
        }
        std::vector<light::Cell> lcells(static_cast<std::size_t>(w) * h);
        for (auto &lc : lcells)
            lc.sky = true;
        const water::Scene s = water::build(10, 20, w, h, cells, lcells, water::Sky{}, {0.25f, 0.25f, 0.30f});
        const std::vector<light::Rgb> lit(static_cast<std::size_t>(w) * h, {1.0f, 1.0f, 1.0f});
        water::Frame f;
        water::rasterize(s, lit, 0, 0, w, h, 2.5f, f);
        return tile_mean(f, f.mod_pixels, 3, 3);
    };

    const ChannelMean d1 = measure_patch(1, 0, 0);
    const ChannelMean d4 = measure_patch(4, 0, 0);
    const ChannelMean d7 = measure_patch(7, 0, 0);
    const ChannelMean d14 = measure_patch(7, 7, 0);
    const ChannelMean d21 = measure_patch(7, 14, 0);
    const ChannelMean d7_drop = measure_patch(7, 0, 1);

    CHECK(d1.lum() > d4.lum() && d4.lum() > d7.lum() && d7.lum() > d14.lum() && d14.lum() > d21.lum());
    CHECK(d1.b / d1.r < d4.b / d4.r && d4.b / d4.r < d7.b / d7.r &&
          d7.b / d7.r < d14.b / d14.r && d14.b / d14.r < d21.b / d21.r);
    // Water seen 1 level below through open space is attenuated compared to level 0.
    CHECK(d7_drop.lum() > d7.lum());
}

void scroll_invariance() {
    // World grid 30x24 at (100, 200) vs shifted crop 20x16 at (105, 203).
    constexpr int w1 = 30, h1 = 24, x0_1 = 100, y0_1 = 200;
    constexpr int dx = 5, dy = 3;
    constexpr int w2 = 20, h2 = 16, x0_2 = x0_1 + dx, y0_2 = y0_1 + dy;

    std::vector<water::Cell> cells1(static_cast<std::size_t>(w1) * h1);
    std::vector<light::Cell> lcells1(static_cast<std::size_t>(w1) * h1);
    for (int y = 0; y < h1; ++y) {
        for (int x = 0; x < w1; ++x) {
            const std::size_t i = static_cast<std::size_t>(y) * w1 + x;
            const bool river = (x >= 7 && x <= 22 && y >= 5 && y <= 18);
            if (river) {
                cells1[i].flow = (x == 7 || x == 22) ? 4u : 7u;
                cells1[i].below_water = (x >= 10 && x <= 19) ? 7u : 0u;
                cells1[i].flags = water::FLAG_OUTSIDE;
                cells1[i].flow_dx = 1;
            }
            lcells1[i].sky = true;
        }
    }
    // Place a standing torch well inside both views so its reach is identical.
    lcells1[11 * w1 + 14].emitter = light::torch(6);

    const std::vector<light::Rgb> lit1 = light::solve(w1, h1, lcells1, {0.25f, 0.25f, 0.30f});
    const water::Sky sky = water::from_sky(sky::sample(4200), true);
    const water::Scene s1 = water::build(x0_1, y0_1, w1, h1, cells1, lcells1, sky, {0.25f, 0.25f, 0.30f});

    std::vector<water::Cell> cells2(static_cast<std::size_t>(w2) * h2);
    std::vector<light::Cell> lcells2(static_cast<std::size_t>(w2) * h2);
    std::vector<light::Rgb> lit2(static_cast<std::size_t>(w2) * h2);
    for (int y = 0; y < h2; ++y) {
        for (int x = 0; x < w2; ++x) {
            const std::size_t i1 = static_cast<std::size_t>(y + dy) * w1 + (x + dx);
            const std::size_t i2 = static_cast<std::size_t>(y) * w2 + x;
            cells2[i2] = cells1[i1];
            lcells2[i2] = lcells1[i1];
            lit2[i2] = lit1[i1];
        }
    }
    const water::Scene s2 = water::build(x0_2, y0_2, w2, h2, cells2, lcells2, sky, {0.25f, 0.25f, 0.30f});

    water::Frame f1, f2;
    water::rasterize(s1, lit1, dx + 2, dy + 2, dx + w2 - 2, dy + h2 - 2, 17.35f, f1);
    water::rasterize(s2, lit2, 2, 2, w2 - 2, h2 - 2, 17.35f, f2);

    CHECK(f1.width == f2.width && f1.height == f2.height);
    CHECK(f1.mod_pixels == f2.mod_pixels);
    CHECK(f1.add_pixels == f2.add_pixels);
}

void animation_and_wrap() {
    constexpr int w = 10, h = 10;
    std::vector<water::Cell> cells(static_cast<std::size_t>(w) * h);
    std::vector<light::Cell> lcells(static_cast<std::size_t>(w) * h);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        cells[i].flow = 7;
        cells[i].below_water = 7;
        cells[i].flags = water::FLAG_OUTSIDE;
        lcells[i].sky = true;
    }
    lcells[5 * w + 5].emitter = light::torch(5);
    const std::vector<light::Rgb> lit = light::solve(w, h, lcells, {0.25f, 0.25f, 0.30f});
    const water::Scene s =
        water::build(0, 0, w, h, cells, lcells, water::from_sky(sky::sample(4200)), {0.25f, 0.25f, 0.30f});

    water::Frame f0, f1, fwrap, fneg, fnan;
    water::rasterize(s, lit, 1, 1, w - 1, h - 1, 0.0f, f0);
    water::rasterize(s, lit, 1, 1, w - 1, h - 1, 1.25f, f1);
    water::rasterize(s, lit, 1, 1, w - 1, h - 1, water::PERIOD_SEC, fwrap);
    water::rasterize(s, lit, 1, 1, w - 1, h - 1, -1.5f, fneg);
    water::rasterize(s, lit, 1, 1, w - 1, h - 1, std::numeric_limits<float>::quiet_NaN(), fnan);

    CHECK(f0.mod_pixels != f1.mod_pixels);
    CHECK(f0.add_pixels != f1.add_pixels);
    // Exact seamless periodicity across PERIOD_SEC.
    CHECK(f0.mod_pixels == fwrap.mod_pixels);
    CHECK(f0.add_pixels == fwrap.add_pixels);
    CHECK(fneg.mod_pixels.size() == f0.mod_pixels.size());
    CHECK(fnan.mod_pixels == f0.mod_pixels);
}

void sun_moon_sky_shimmer() {
    constexpr int w = 12, h = 12;
    std::vector<water::Cell> cells(static_cast<std::size_t>(w) * h);
    std::vector<light::Cell> lcells(static_cast<std::size_t>(w) * h);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        cells[i].flow = 7;
        cells[i].below_water = 7;
        cells[i].flags = water::FLAG_OUTSIDE;
        lcells[i].sky = true;
    }

    const int noon_tick = 3 * sky::TICKS_PER_SEASON / 2 + 7 * sky::TICKS_PER_DAY / 2;
    const sky::State clear_day = sky::sample(noon_tick, {sky::WeatherKind::Clear});
    const sky::State overcast_day = sky::sample(noon_tick, {sky::WeatherKind::Cloudy, 1.0f});
    const sky::State clear_night = sky::sample(0, {sky::WeatherKind::Clear});

    const auto run = [&](const sky::State &st) {
        const light::Rgb oc = sky::outdoor_color(st);
        const std::vector<light::Rgb> lit(static_cast<std::size_t>(w) * h, oc);
        const water::Scene s = water::build(0, 0, w, h, cells, lcells, water::from_sky(st, true), {0.25f, 0.25f, 0.30f});
        water::Frame f;
        water::rasterize(s, lit, 1, 1, w - 1, h - 1, 0.75f, f);
        return f;
    };

    const water::Frame f_day = run(clear_day);
    const water::Frame f_overcast = run(overcast_day);
    const water::Frame f_night = run(clear_night);

    float max_day = 0.0f, max_overcast = 0.0f, max_night = 0.0f;
    float night_r = 0.0f, night_b = 0.0f;
    for (int y = 2; y < h - 2; ++y) {
        for (int x = 2; x < w - 2; ++x) {
            max_day = std::max(max_day, tile_max_add(f_day, x, y));
            max_overcast = std::max(max_overcast, tile_max_add(f_overcast, x, y));
            max_night = std::max(max_night, tile_max_add(f_night, x, y));
            const ChannelMean nm = tile_mean(f_night, f_night.add_pixels, x, y);
            night_r += nm.r;
            night_b += nm.b;
        }
    }
    // Clear sun produces stronger peak glints than overcast sky.
    CHECK(max_day > max_overcast && max_overcast > 0.01f);
    // Clear night produces cool blue-dominant moonlight shimmer.
    CHECK(max_night > 0.02f && night_b > night_r * 1.4f);
}

void torch_shimmer_and_wall_occlusion() {
    constexpr int w = 15, h = 9;
    const light::Rgb ambient = light::ambient_color(0.20f);
    std::vector<water::Cell> cells(static_cast<std::size_t>(w) * h);
    std::vector<light::Cell> lcells(static_cast<std::size_t>(w) * h);

    // Underground pools on both sides of a torch at (7, 4), with a solid wall at x = 9.
    for (int y = 2; y <= 6; ++y) {
        for (int x = 2; x <= 6; ++x)
            cells[static_cast<std::size_t>(y) * w + x].flow = 7;
        for (int x = 10; x <= 13; ++x)
            cells[static_cast<std::size_t>(y) * w + x].flow = 7;
        lcells[static_cast<std::size_t>(y) * w + 9].opaque = true;
    }
    // Extend wall full height so no light goes around it.
    for (int y = 0; y < h; ++y)
        lcells[static_cast<std::size_t>(y) * w + 9].opaque = true;

    lcells[4 * w + 7].emitter = light::torch(7);
    const std::vector<light::Rgb> solved = light::solve(w, h, lcells, ambient);
    const water::Scene s = water::build(0, 0, w, h, cells, lcells, water::Sky{}, ambient);

    water::Frame f;
    water::rasterize(s, solved, 0, 0, w, h, 0.5f, f);

    const ChannelMean lit_pool = tile_mean(f, f.add_pixels, 6, 4);
    const ChannelMean blocked_pool = tile_mean(f, f.add_pixels, 10, 4);

    // Unobstructed pool shimmers warmly (r > g > b) and far brighter than the walled-off pool.
    CHECK(lit_pool.r > lit_pool.g && lit_pool.g > lit_pool.b);
    CHECK(lit_pool.r > blocked_pool.r * 5.0f);
    // Blocked pool gets no warm torch shimmer at all (only faint cool ambient ripple).
    CHECK(blocked_pool.b >= blocked_pool.r);
}

void occupied_readability() {
    constexpr int w = 9, h = 7;
    std::vector<water::Cell> cells(static_cast<std::size_t>(w) * h);
    std::vector<light::Cell> lcells(static_cast<std::size_t>(w) * h);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        cells[i].flow = 7;
        cells[i].below_water = 14; // deep 3-level lake
        cells[i].flags = water::FLAG_OUTSIDE;
        lcells[i].sky = true;
    }
    // Same world tile evaluated unoccupied vs occupied (creature/item standing/swimming).
    const std::vector<light::Rgb> lit(static_cast<std::size_t>(w) * h, {1.0f, 1.0f, 1.0f});
    const water::Sky sky = water::from_sky(sky::sample(4200), true);
    const water::Scene s_free = water::build(0, 0, w, h, cells, lcells, sky, {0.25f, 0.25f, 0.30f});

    cells[3 * w + 4].flags |= water::FLAG_OCCUPIED;
    const water::Scene s_occ = water::build(0, 0, w, h, cells, lcells, sky, {0.25f, 0.25f, 0.30f});

    for (int samples : {1, 2, water::SAMPLES}) {
        water::Frame f_free, f_occ;
        water::rasterize(s_free, lit, 0, 0, w, h, 0.4f, f_free, samples);
        water::rasterize(s_occ, lit, 0, 0, w, h, 0.4f, f_occ, samples);
        const ChannelMean mod_free = tile_mean(f_free, f_free.mod_pixels, 4, 3, true);
        const ChannelMean mod_occ = tile_mean(f_occ, f_occ.mod_pixels, 4, 3, true);
        const float add_free = tile_max_add(f_free, 4, 3, true);
        const float add_occ = tile_max_add(f_occ, 4, 3, true);
        CHECK(mod_occ.lum() > mod_free.lum() + 0.12f);
        CHECK(add_occ < add_free * 0.65f);
    }
}

void rect_merging_and_light_pruning() {
    constexpr int w = 24, h = 16;
    std::vector<water::Cell> cells(static_cast<std::size_t>(w) * h);
    std::vector<light::Cell> lcells(static_cast<std::size_t>(w) * h);

    // L-shaped lake with a 1-tile bridge cutout + an isolated pond.
    for (int y = 2; y <= 7; ++y)
        for (int x = 2; x <= 6; ++x)
            cells[static_cast<std::size_t>(y) * w + x].flow = 7;
    for (int y = 5; y <= 7; ++y)
        for (int x = 7; x <= 11; ++x)
            cells[static_cast<std::size_t>(y) * w + x].flow = 7;
    cells[4 * w + 4].flow = 0; // dry bridge/pillar tile
    cells[12 * w + 18].flow = 3; // isolated shallow puddle

    // One torch near the lake, one torch far away on dry rock.
    lcells[3 * w + 7].emitter = light::torch(6);
    lcells[14 * w + 2].emitter = light::torch(4);

    const water::Scene s = water::build(0, 0, w, h, cells, lcells, water::Sky{}, {0.25f, 0.25f, 0.30f});
    CHECK(s.has_water);
    // Only the nearby torch survives pruning.
    CHECK(s.lights.size() == 1u);

    // Verify water_rects partition the exact set of water tiles with zero overlaps.
    std::vector<int> cover(static_cast<std::size_t>(w) * h, 0);
    for (const water::Rect &r : s.water_rects) {
        CHECK(r.w > 0 && r.h > 0);
        for (int y = r.y; y < r.y + r.h; ++y)
            for (int x = r.x; x < r.x + r.w; ++x)
                ++cover[static_cast<std::size_t>(y) * w + x];
    }
    for (std::size_t i = 0; i < cells.size(); ++i)
        CHECK(cover[i] == (cells[i].is_water() ? 1 : 0));
}

void timing() {
    const auto bench = [](const char *label, int w, int h, bool full_ocean) {
        std::vector<water::Cell> cells(static_cast<std::size_t>(w) * h);
        std::vector<light::Cell> lcells(static_cast<std::size_t>(w) * h);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const std::size_t i = static_cast<std::size_t>(y) * w + x;
                const bool is_w = full_ocean || (x >= w / 3 && x < w / 3 + w / 6);
                if (is_w) {
                    cells[i].flow = 7;
                    cells[i].below_water = 7;
                    cells[i].flags = water::FLAG_OUTSIDE;
                    cells[i].flow_dx = 1;
                }
                lcells[i].sky = true;
            }
        }
        for (int k = 0; k < 8; ++k) {
            const int lx = full_ocean ? (k * 23 + 10) % w : (w / 3 - 1);
            const int ly = (k * 13 + 5) % h;
            lcells[static_cast<std::size_t>(ly) * w + lx].emitter = light::torch(7);
        }
        const std::vector<light::Rgb> lit(static_cast<std::size_t>(w) * h, {0.95f, 0.92f, 0.88f});
        const auto sun = water::from_sky(sky::sample(4200));
        water::Scene s;
        std::array<double, 25> build_ms{};
        const auto elapsed = [](auto start) {
            return std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start).count();
        };
        for (double &ms : build_ms) {
            const auto t0 = std::chrono::steady_clock::now();
            s = water::build(100, 200, w, h, cells, lcells, sun, {0.25f, 0.25f, 0.30f});
            ms = elapsed(t0);
        }
        std::sort(build_ms.begin(), build_ms.end());
        std::printf("water %s scene (%dx%d): %.3f ms median, %.3f ms max\n",
                    label, w, h, build_ms[build_ms.size() / 2], build_ms.back());
        for (int samples : {1, 2, water::SAMPLES}) {
            water::Frame f;
            std::array<double, 25> ms{};
            for (std::size_t run = 0; run < ms.size(); ++run) {
                const auto t0 = std::chrono::steady_clock::now();
                water::rasterize(s, lit, 0, 0, w, h, static_cast<float>(run) * 0.05f, f, samples);
                ms[run] = elapsed(t0);
                CHECK(!f.mod_pixels.empty());
            }
            std::sort(ms.begin(), ms.end());
            std::printf("water %s (%dx%d, %dx%d samples): %.3f ms median, %.3f ms max\n",
                        label, w, h, samples, samples, ms[ms.size() / 2], ms.back());
        }
    };
    bench("river", 120, 80, false);
    bench("ocean", 200, 120, true);
}

} // namespace

int main() {
    dry_and_magma_ignored();
    depth_darker_and_bluer();
    scroll_invariance();
    animation_and_wrap();
    sun_moon_sky_shimmer();
    torch_shimmer_and_wall_occlusion();
    occupied_readability();
    rect_merging_and_light_pruning();
    timing();
    if (failures)
        std::printf("%d check(s) failed\n", failures);
    else
        std::printf("all water tests passed\n");
    return failures ? 1 : 0;
}
