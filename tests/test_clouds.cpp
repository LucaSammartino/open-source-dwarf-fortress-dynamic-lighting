// Standalone tests for clouds.h (no DFHack or SDL dependencies).
// MSVC: cl /nologo /std:c++17 /EHsc /W4 /WX /O2 test_clouds.cpp
// GCC:  g++ -std=c++17 -Wall -Wextra -Werror -O2 test_clouds.cpp -o test_clouds
#include "clouds.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

namespace {

int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

bool near(float a, float b, float eps = 1e-4f) {
    return std::abs(a - b) <= eps;
}

std::uint8_t ch_a(std::uint32_t px) { return static_cast<std::uint8_t>((px >> 24) & 255u); }
std::uint8_t ch_r(std::uint32_t px) { return static_cast<std::uint8_t>((px >> 16) & 255u); }
std::uint8_t ch_g(std::uint32_t px) { return static_cast<std::uint8_t>((px >> 8) & 255u); }
std::uint8_t ch_b(std::uint32_t px) { return static_cast<std::uint8_t>(px & 255u); }

void noise_seamless_and_drift() {
    const auto &lut = clouds::detail::tables();

    // Exact 1.0 periodicity on both axes, positive and negative.
    for (int i = 0; i < 32; ++i) {
        const float u = static_cast<float>(i) * 0.03125f;
        const float v = static_cast<float>((i * 7) % 32) * 0.03125f;
        const float a0 = clouds::detail::sample_lut(lut.a.data(), u, v);
        CHECK(near(a0, clouds::detail::sample_lut(lut.a.data(), u + 1.0f, v), 1e-5f));
        CHECK(near(a0, clouds::detail::sample_lut(lut.a.data(), u - 1.0f, v), 1e-5f));
        CHECK(near(a0, clouds::detail::sample_lut(lut.a.data(), u, v + 1.0f), 1e-5f));
        CHECK(near(a0, clouds::detail::sample_lut(lut.a.data(), u, v - 1.0f), 1e-5f));
        CHECK(a0 >= 0.0f && a0 <= 1.0f);
    }

    // Smooth continuity across zero, negative, and period wrap boundaries.
    constexpr std::array<float, 8> seams{-256.0f, -192.0f, 0.0f, 48.0f, 73.0f, 128.0f, 192.0f, 256.0f};
    for (float s : seams) {
        const float c_lo = clouds::sample_cloud_field(s - 0.05f, 17.5f, 12.3, 1.0f);
        const float c_hi = clouds::sample_cloud_field(s + 0.05f, 17.5f, 12.3, 1.0f);
        CHECK(std::abs(c_hi - c_lo) < 0.05f);
        const float f_lo = clouds::sample_fog_noise(19.2f, s - 0.05f, 8.7);
        const float f_hi = clouds::sample_fog_noise(19.2f, s + 0.05f, 8.7);
        CHECK(std::abs(f_hi - f_lo) < 0.05f);
    }

    // Non-finite and large uptime inputs stay bounded and finite.
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    for (double t : {nan, inf, -inf, -5000.0, 0.0, 1.0e7}) {
        const float c = clouds::sample_cloud_field(-42.5f, 311.5f, t, 1.0f);
        const float f = clouds::sample_fog_noise(-42.5f, 311.5f, t);
        CHECK(std::isfinite(c) && c >= 0.0f && c <= 1.0f);
        CHECK(std::isfinite(f) && f >= 0.0f && f <= 1.0f);
    }

    // Advancing real time drifts the noise field smoothly.
    float diff_cloud = 0.0f;
    float diff_fog = 0.0f;
    for (int i = 0; i < 64; ++i) {
        const float wx = static_cast<float>(i) * 3.0f;
        const float wy = static_cast<float>(i) * 1.5f;
        diff_cloud += std::abs(clouds::sample_cloud_field(wx, wy, 0.0) -
                               clouds::sample_cloud_field(wx, wy, 10.0));
        diff_fog += std::abs(clouds::sample_fog_noise(wx, wy, 0.0) -
                             clouds::sample_fog_noise(wx, wy, 10.0));
    }
    CHECK(diff_cloud > 2.0f);
    CHECK(diff_fog > 2.0f);
}

void weather_and_daynight() {
    const int noon_tick = 7 * sky::TICKS_PER_DAY / 2;
    const int night_tick = 0;

    const auto clear_day = clouds::derive_params({sky::WeatherKind::Clear}, sky::sample(noon_tick));
    const auto clear_night = clouds::derive_params({sky::WeatherKind::Clear}, sky::sample(night_tick));
    CHECK(!clear_day.has_clouds() && !clear_day.has_weather_fog());
    CHECK(!clear_night.has_clouds() && !clear_night.has_weather_fog());

    const float nan_f = std::numeric_limits<float>::quiet_NaN();
    CHECK(!clouds::derive_params({sky::WeatherKind::Cloudy, 0.0f}, sky::sample(noon_tick)).has_clouds());
    CHECK(!clouds::derive_params({sky::WeatherKind::Cloudy, -0.5f}, sky::sample(noon_tick)).has_clouds());
    CHECK(!clouds::derive_params({sky::WeatherKind::Cloudy, nan_f}, sky::sample(noon_tick)).has_clouds());

    const auto cirrus = clouds::derive_params({sky::WeatherKind::Cloudy, 0.2f},
                                              sky::sample(noon_tick, {sky::WeatherKind::Cloudy, 0.2f}));
    const auto partly = clouds::derive_params({sky::WeatherKind::Cloudy, 0.5f},
                                              sky::sample(noon_tick, {sky::WeatherKind::Cloudy, 0.5f}));
    const auto overcast = clouds::derive_params({sky::WeatherKind::Cloudy, 1.0f},
                                                sky::sample(noon_tick, {sky::WeatherKind::Cloudy, 1.0f}));
    const auto clamped = clouds::derive_params({sky::WeatherKind::Cloudy, 3.0f},
                                               sky::sample(noon_tick, {sky::WeatherKind::Cloudy, 1.0f}));
    CHECK(cirrus.has_clouds() && partly.has_clouds() && overcast.has_clouds());
    CHECK(cirrus.cloud_depth < partly.cloud_depth);
    CHECK(overcast.cloud_overcast > 0.99f && near(overcast.cloud_depth, clamped.cloud_depth));

    const auto rain = clouds::derive_params({sky::WeatherKind::Rain},
                                            sky::sample(noon_tick, {sky::WeatherKind::Rain}));
    const auto snow = clouds::derive_params({sky::WeatherKind::Snow},
                                            sky::sample(noon_tick, {sky::WeatherKind::Snow}));
    const auto fog_day = clouds::derive_params({sky::WeatherKind::Fog},
                                               sky::sample(noon_tick, {sky::WeatherKind::Fog}));
    const auto fog_night = clouds::derive_params({sky::WeatherKind::Fog},
                                                 sky::sample(night_tick, {sky::WeatherKind::Fog}));
    CHECK(rain.has_clouds() && rain.cloud_speed > partly.cloud_speed);
    CHECK(snow.has_clouds());
    CHECK(!fog_day.has_clouds() && fog_day.has_weather_fog());
    CHECK(!fog_night.has_clouds() && fog_night.has_weather_fog());
    // Night fog is darker and cooler than daytime fog so it does not wash out night.
    CHECK(fog_night.fog_color.r < fog_day.fog_color.r * 0.6f);
    CHECK(fog_night.fog_color.b > fog_night.fog_color.r);

    // Night clouds: only faint moonlit variation.
    const auto cloudy_night = clouds::derive_params(
        {sky::WeatherKind::Cloudy, 0.5f},
        sky::sample(night_tick, {sky::WeatherKind::Cloudy, 0.5f}));
    CHECK(cloudy_night.has_clouds());
    CHECK(cloudy_night.cloud_depth > 0.01f && cloudy_night.cloud_depth <= 0.06f);
    CHECK(cloudy_night.cloud_depth < partly.cloud_depth * 0.2f);

    // Daytime shadows carry a cool sky tint (blue drops less than red); night is neutral.
    const light::Rgb m_day = clouds::cloud_multiplier(partly.cloud_depth, partly.cloud_cool);
    const light::Rgb m_night = clouds::cloud_multiplier(cloudy_night.cloud_depth, cloudy_night.cloud_cool);
    CHECK(m_day.b > m_day.r && m_day.r < 0.75f);
    CHECK(near(m_night.r, m_night.b, 0.005f) && m_night.r > 0.93f);
}

void cloud_shadows_masking_and_overcast() {
    // Cover a full 128x128 primary cloud period outdoors (x in [21..151], y in [4..133]).
    constexpr int w = 152, h = 134;
    std::vector<light::Cell> cells(static_cast<std::size_t>(w) * h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            auto &c = cells[static_cast<std::size_t>(y) * w + x];
            c.sky = x >= 20; // x < 20 is indoors
            if (x == 20)
                c.opaque = true; // wall separating indoor and outdoor
            if (y < 4)
                c.hidden = true; // undiscovered strip
        }
    }

    const int noon = 7 * sky::TICKS_PER_DAY / 2;
    // Clear weather produces an inactive, empty scene.
    const auto clear_scene = clouds::build(w, h, cells, 0, 0, {sky::WeatherKind::Clear}, sky::sample(noon));
    CHECK(!clear_scene.active() && clear_scene.flags.empty());

    // All-underground scene stays inactive even in cloudy weather.
    std::vector<light::Cell> cave(64, light::Cell{});
    const auto cave_scene = clouds::build(8, 8, cave, 0, 0, {sky::WeatherKind::Cloudy, 0.5f},
                                          sky::sample(noon, {sky::WeatherKind::Cloudy, 0.5f}));
    CHECK(!cave_scene.active() && cave_scene.flags.empty());

    // Partly cloudy day: outdoor ground has soft cool-tinted shadows; indoor/wall/hidden stay white.
    const sky::Weather partly{sky::WeatherKind::Cloudy, 0.5f};
    const auto scene = clouds::build(w, h, cells, 0, 0, partly, sky::sample(noon, partly));
    CHECK(scene.clouds_active() && !scene.fog_active());
    std::vector<std::uint32_t> px;
    clouds::rasterize_clouds(scene, {0, 0, w, h}, 5.0, px);
    CHECK(px.size() == static_cast<std::size_t>(w) * h);

    int min_out = 255, max_out = 0;
    bool saw_cool_tint = false;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::uint32_t p = px[static_cast<std::size_t>(y) * w + x];
            if (x <= 20 || y < 4) {
                CHECK(p == 0xffffffffu);
            } else {
                const int r = ch_r(p);
                const int g = ch_g(p);
                const int b = ch_b(p);
                min_out = std::min(min_out, g);
                max_out = std::max(max_out, g);
                CHECK(ch_a(p) == 255u && b >= r);
                if (b > r)
                    saw_cool_tint = true;
            }
        }
    }
    CHECK(min_out < 210 && max_out >= 250 && saw_cool_tint);

    // Overcast (coverage = 1.0) still shows rolling brightness variation rather than flat darkness.
    const sky::Weather overcast{sky::WeatherKind::Cloudy, 1.0f};
    const auto ov_scene = clouds::build(w, h, cells, 0, 0, overcast, sky::sample(noon, overcast));
    clouds::rasterize_clouds(ov_scene, {0, 0, w, h}, 5.0, px);
    int ov_min = 255, ov_max = 0;
    for (int y = 4; y < h; ++y) {
        for (int x = 21; x < w; ++x) {
            const int g = ch_g(px[static_cast<std::size_t>(y) * w + x]);
            ov_min = std::min(ov_min, g);
            ov_max = std::max(ov_max, g);
        }
    }
    CHECK(ov_max - ov_min >= 20 && ov_min >= 180);

    // Night cloudy scene: faint moonlit variation only.
    const auto night_scene = clouds::build(w, h, cells, 0, 0, partly, sky::sample(0, partly));
    clouds::rasterize_clouds(night_scene, {0, 0, w, h}, 5.0, px);
    int n_min = 255, n_max = 0;
    for (int y = 4; y < h; ++y) {
        for (int x = 21; x < w; ++x) {
            const int g = ch_g(px[static_cast<std::size_t>(y) * w + x]);
            n_min = std::min(n_min, g);
            n_max = std::max(n_max, g);
        }
    }
    CHECK(n_min >= 240 && n_min < n_max);
}

void cloud_shapes() {
    // An all-outdoor sheet one full layer-A period wide.
    constexpr int w = 256, h = 256;
    std::vector<light::Cell> cells(static_cast<std::size_t>(w) * h);
    for (auto &c : cells)
        c.sky = true;
    const int noon = 7 * sky::TICKS_PER_DAY / 2;
    const sky::Weather partly{sky::WeatherKind::Cloudy, 0.5f};
    const auto scene = clouds::build(w, h, cells, 0, 0, partly, sky::sample(noon, partly));
    constexpr int s = clouds::CLOUD_SAMPLES;
    constexpr std::size_t side = static_cast<std::size_t>(w) * s;
    const int full = static_cast<int>(
        clouds::detail::to_byte(1.0f - scene.params.cloud_depth));

    std::vector<std::uint32_t> px;
    for (double t : {0.0, 137.0, 911.0}) {
        clouds::rasterize_clouds(scene, {0, 0, w, h}, t, px, s);
        CHECK(px.size() == side * side);
        std::size_t covered = 0, edge = 0;
        int darkest = 255;
        for (std::uint32_t p : px) {
            const int g = ch_g(p);
            darkest = std::min(darkest, g);
            const float dark = static_cast<float>(255 - g) / static_cast<float>(255 - full);
            if (dark > 0.5f)
                ++covered;
            if (dark > 0.15f && dark < 0.7f)
                ++edge;
        }
        const double n = static_cast<double>(px.size());
        // About a third to half the sky, never darker than the peak depth,
        // and defined outlines: little of the area is in between.
        CHECK(covered > n * 0.30 && covered < n * 0.50);
        CHECK(darkest >= full - 1);
        CHECK(edge < n * 0.08);
    }

    // Anti-aliased: neighbouring samples never jump the whole way.
    int worst = 0;
    for (std::size_t y = 0; y < side; ++y)
        for (std::size_t x = 1; x < side; ++x)
            worst = std::max(worst, std::abs(ch_g(px[y * side + x]) - ch_g(px[y * side + x - 1])));
    CHECK(worst > 10 && worst < (255 - full) * 3 / 4);

    // Mix of sizes: count connected shadows by area (in square tiles).
    clouds::rasterize_clouds(scene, {0, 0, w, h}, 0.0, px, 1);
    std::vector<std::uint8_t> seen(px.size(), 0u);
    const int limit = (255 + full) / 2;
    int small = 0, large = 0;
    std::vector<int> stack;
    for (int start = 0; start < w * h; ++start) {
        if (seen[static_cast<std::size_t>(start)] || ch_g(px[static_cast<std::size_t>(start)]) >= limit)
            continue;
        int area = 0;
        stack.assign(1, start);
        seen[static_cast<std::size_t>(start)] = 1u;
        while (!stack.empty()) {
            const int i = stack.back();
            stack.pop_back();
            ++area;
            const int x = i % w, y = i / w;
            for (int n : {x > 0 ? i - 1 : i, x < w - 1 ? i + 1 : i, y > 0 ? i - w : i,
                          y < h - 1 ? i + w : i}) {
                const std::size_t k = static_cast<std::size_t>(n);
                if (!seen[k] && ch_g(px[k]) < limit) {
                    seen[k] = 1u;
                    stack.push_back(n);
                }
            }
        }
        if (area >= 4 && area <= 60)
            ++small;
        if (area >= 300)
            ++large;
    }
    std::printf("cloud shapes: %d small, %d large per 256x256 tiles\n", small, large);
    CHECK(small >= 20 && large >= 8);

    // No repeat at view-sized shifts.
    for (int shift : {80, 128, 192}) {
        int differing = 0;
        for (int y = 0; y < 45; ++y)
            for (int x = 0; x < 80 && x + shift < w; ++x) {
                const bool a = ch_g(px[static_cast<std::size_t>(y) * w + x]) < limit;
                const bool b = ch_g(px[static_cast<std::size_t>(y) * w + x + shift]) < limit;
                differing += a != b;
            }
        CHECK(differing > 300);
    }
    CHECK(clouds::cloud_samples(80, 45) == s && clouds::cloud_samples(480, 270) < s);
}

void fog_light_thinning_and_occlusion() {
    constexpr int w = 48, h = 48;
    std::vector<light::Cell> cells(static_cast<std::size_t>(w) * h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            auto &c = cells[static_cast<std::size_t>(y) * w + x];
            c.sky = x >= 6; // x < 6 is indoors
            if (x == 6)
                c.opaque = true; // indoor/outdoor wall
            if (y < 2)
                c.hidden = true;
        }
    }
    // Place a standing torch outdoors at (20, 24), and a solid wall at x = 23.
    cells[24 * w + 20].emitter = light::torch(light::STAND_TORCH_RADIUS);
    for (int y = 16; y <= 32; ++y)
        cells[static_cast<std::size_t>(y) * w + 23].opaque = true;

    const sky::Weather fog{sky::WeatherKind::Fog};
    const auto sun = sky::sample(7 * sky::TICKS_PER_DAY / 2, fog);
    const auto scene = clouds::build(w, h, cells, 0, 0, fog, sun);
    CHECK(!scene.clouds_active() && scene.fog_active());
    CHECK(scene.lights.size() == 1u);

    clouds::FogField field;
    clouds::prepare_fog(scene, {0, 0, w, h}, field);
    // Right at torch: strongly thinned (~0.18).
    const float at_torch = field.base[24 * w + 20];
    // 2 tiles west (clear line of sight): moderately thinned.
    const float near_open = field.base[24 * w + 18];
    // 4 tiles west (clear line of sight): less thinned.
    const float mid_open = field.base[24 * w + 16];
    // Far away: full fog (1.0).
    const float far_open = field.base[24 * w + 40];
    // 4 tiles east, behind the solid wall at x = 23: must NOT be thinned!
    const float behind_wall = field.base[24 * w + 24];

    CHECK(at_torch < 0.25f && at_torch > 0.10f);
    CHECK(at_torch < near_open && near_open < mid_open && mid_open < far_open);
    CHECK(near(far_open, 1.0f));
    CHECK(near(behind_wall, 1.0f));

    std::vector<std::uint32_t> px;
    clouds::rasterize_fog(scene, field, 3.0, px);
    CHECK(px.size() == static_cast<std::size_t>(w) * h);

    // Indoor, wall, and hidden tiles have alpha == 0 AND carry fog RGB (zero dark fringing).
    const std::uint32_t expected_rgb = clouds::detail::pack_rgb(scene.params.fog_color);
    CHECK(expected_rgb != 0u);
    CHECK(ch_a(px[24 * w + 2]) == 0u && (px[24 * w + 2] & 0x00ffffffu) == expected_rgb);
    CHECK(ch_a(px[24 * w + 6]) == 0u && (px[24 * w + 6] & 0x00ffffffu) == expected_rgb);
    CHECK(ch_a(px[0 * w + 20]) == 0u && (px[0 * w + 20] & 0x00ffffffu) == expected_rgb);
    CHECK(ch_a(px[24 * w + 23]) == 0u && (px[24 * w + 23] & 0x00ffffffu) == expected_rgb);

    // Outdoor far fog is visibly thicker than fog at the torch.
    CHECK(ch_a(px[24 * w + 20]) > 0u);
    CHECK(ch_a(px[24 * w + 20]) * 2 < ch_a(px[24 * w + 40]));
    CHECK(ch_a(px[24 * w + 40]) <= static_cast<int>(clouds::MAX_FOG_ALPHA * 255.0f) + 1);

    // Same tile without the torch has ~5.5x higher fog alpha (same noise sample).
    cells[24 * w + 20].emitter = {};
    const auto unlit_scene = clouds::build(w, h, cells, 0, 0, fog, sun);
    clouds::FogField unlit_field;
    clouds::prepare_fog(unlit_scene, {0, 0, w, h}, unlit_field);
    std::vector<std::uint32_t> unlit_px;
    clouds::rasterize_fog(unlit_scene, unlit_field, 3.0, unlit_px);
    CHECK(ch_a(px[24 * w + 20]) * 4 < ch_a(unlit_px[24 * w + 20]));
}

void local_mist_and_magma_clustering() {
    constexpr int w = 32, h = 32;
    std::vector<light::Cell> cells(static_cast<std::size_t>(w) * h); // all underground
    std::vector<std::uint8_t> mist(static_cast<std::size_t>(w) * h, 0u);
    for (int y = 8; y < 18; ++y)
        for (int x = 8; x < 18; ++x)
            mist[static_cast<std::size_t>(y) * w + x] = 220u;
    cells[12 * w + 12].emitter = light::torch(light::STAND_TORCH_RADIUS);
    cells[10 * w + 10].hidden = true;

    // 10x10 magma lake far from mist to verify natural emitter clustering.
    for (int y = 20; y < 30; ++y)
        for (int x = 20; x < 30; ++x)
            cells[static_cast<std::size_t>(y) * w + x].emitter = light::magma();

    const auto scene = clouds::build(w, h, cells, 100, -50, {sky::WeatherKind::Clear},
                                     sky::sample(0), &mist);
    CHECK(!scene.clouds_active() && scene.fog_active());
    // 100 magma tiles + 1 torch must collapse to far fewer than 100 lights.
    CHECK(scene.lights.size() > 1u && scene.lights.size() < 25u);

    clouds::FogField field;
    clouds::prepare_fog(scene, {100, -50, w, h}, field);
    CHECK(field.base[10 * w + 10] == 0.0f);          // hidden tile gets no mist
    CHECK(field.base[12 * w + 12] < field.base[17 * w + 17] * 0.4f); // torch thins cave mist
    CHECK(field.outdoor[17 * w + 17] == 0u);

    std::vector<std::uint32_t> px;
    clouds::rasterize_fog(scene, field, 4.0, px);
    const std::uint32_t mist_rgb = clouds::detail::pack_rgb(scene.params.mist_color);
    CHECK(ch_a(px[17 * w + 17]) > 0u && (px[17 * w + 17] & 0x00ffffffu) == mist_rgb);
    CHECK(ch_a(px[0]) == 0u && (px[0] & 0x00ffffffu) == mist_rgb);
}

void scroll_invariance() {
    // Negative world origin to also exercise negative coordinate wrapping.
    constexpr int w = 64, h = 64, x0 = -30, y0 = -20;
    std::vector<light::Cell> cells(static_cast<std::size_t>(w) * h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            auto &c = cells[static_cast<std::size_t>(y) * w + x];
            c.sky = (x > 4 && y > 4);
            if (x == 30 && y >= 15 && y <= 45)
                c.opaque = true;
        }
    }
    cells[25 * w + 26].emitter = light::torch(light::STAND_TORCH_RADIUS);
    cells[35 * w + 38].emitter = light::chandelier();

    const int noon = 7 * sky::TICKS_PER_DAY / 2;
    const clouds::Rect reg_a{x0 + 6, y0 + 6, 36, 36};
    const clouds::Rect reg_b{x0 + 15, y0 + 11, 36, 36};
    const clouds::Rect common = clouds::intersect(reg_a, reg_b);
    CHECK(common.w == 27 && common.h == 31);

    // Cloud shadows: bit-for-bit identical across shifted viewports.
    const sky::Weather cloudy{sky::WeatherKind::Cloudy, 0.55f};
    const auto c_scene = clouds::build(w, h, cells, x0, y0, cloudy, sky::sample(noon, cloudy));
    std::vector<std::uint32_t> ca, cb;
    clouds::rasterize_clouds(c_scene, reg_a, 19.75, ca);
    clouds::rasterize_clouds(c_scene, reg_b, 19.75, cb);
    for (int wy = common.y; wy < common.y + common.h; ++wy) {
        for (int wx = common.x; wx < common.x + common.w; ++wx) {
            const std::uint32_t pa = ca[static_cast<std::size_t>(wy - reg_a.y) * reg_a.w + (wx - reg_a.x)];
            const std::uint32_t pb = cb[static_cast<std::size_t>(wy - reg_b.y) * reg_b.w + (wx - reg_b.x)];
            CHECK(pa == pb);
        }
    }

    clouds::rasterize_clouds(c_scene, reg_a, 19.75, ca, 4);
    clouds::rasterize_clouds(c_scene, reg_b, 19.75, cb, 4);
    for (int y = common.y * 4; y < (common.y + common.h) * 4; ++y) {
        for (int x = common.x * 4; x < (common.x + common.w) * 4; ++x) {
            CHECK(ca[static_cast<std::size_t>(y - reg_a.y * 4) * (reg_a.w * 4) + (x - reg_a.x * 4)] ==
                  cb[static_cast<std::size_t>(y - reg_b.y * 4) * (reg_b.w * 4) + (x - reg_b.x * 4)]);
        }
    }

    // Fog with lights & walls: bit-for-bit identical across shifted viewports.
    const sky::Weather fog{sky::WeatherKind::Fog};
    const auto f_scene = clouds::build(w, h, cells, x0, y0, fog, sky::sample(noon, fog));
    clouds::FogField fa, fb;
    clouds::prepare_fog(f_scene, reg_a, fa);
    clouds::prepare_fog(f_scene, reg_b, fb);
    std::vector<std::uint32_t> fpa, fpb;
    clouds::rasterize_fog(f_scene, fa, 19.75, fpa);
    clouds::rasterize_fog(f_scene, fb, 19.75, fpb);
    for (int wy = common.y; wy < common.y + common.h; ++wy) {
        for (int wx = common.x; wx < common.x + common.w; ++wx) {
            const std::uint32_t pa = fpa[static_cast<std::size_t>(wy - reg_a.y) * reg_a.w + (wx - reg_a.x)];
            const std::uint32_t pb = fpb[static_cast<std::size_t>(wy - reg_b.y) * reg_b.w + (wx - reg_b.x)];
            CHECK(pa == pb);
        }
    }
}

void timing() {
    constexpr int w = 220, h = 140;
    const clouds::Rect region{9, 9, 202, 122}; // 200x120 viewport + 1-tile filter border
    std::vector<light::Cell> cells(static_cast<std::size_t>(w) * h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            auto &c = cells[static_cast<std::size_t>(y) * w + x];
            c.sky = true;
            if ((x % 23 == 0 && y % 23 != 11) || (y % 23 == 0 && x % 23 != 11))
                c.opaque = true;
        }
    }
    for (int i = 0; i < 20; ++i) {
        const int tx = 15 + (i * 19) % (w - 30);
        const int ty = 15 + (i * 13) % (h - 30);
        cells[static_cast<std::size_t>(ty) * w + tx].opaque = false;
        cells[static_cast<std::size_t>(ty) * w + tx].emitter =
            light::torch(light::STAND_TORCH_RADIUS);
    }

    const int noon = 7 * sky::TICKS_PER_DAY / 2;
    const sky::Weather cloudy{sky::WeatherKind::Cloudy, 0.5f};
    const auto c_scene = clouds::build(w, h, cells, 0, 0, cloudy, sky::sample(noon, cloudy));
    const sky::Weather fog{sky::WeatherKind::Fog};
    const auto f_scene = clouds::build(w, h, cells, 0, 0, fog, sky::sample(noon, fog));

    const auto b0 = std::chrono::steady_clock::now();
    const clouds::detail::CloudMaps built;
    const auto b1 = std::chrono::steady_clock::now();
    std::printf("cloud map build (once): %.1f ms\n",
                std::chrono::duration<double, std::milli>(b1 - b0).count());

    std::vector<std::uint32_t> px;
    clouds::FogField field;
    constexpr std::size_t RUNS = 51;
    std::array<double, RUNS> t_cloud{}, t_prep{}, t_fog{}, t_cloud_scene{}, t_fog_scene{};
    for (std::size_t i = 0; i < RUNS; ++i) {
        const double sec = static_cast<double>(i) * 0.05;
        auto s0 = std::chrono::steady_clock::now();
        clouds::rasterize_clouds(c_scene, region, sec, px,
                                 clouds::cloud_samples(region.w, region.h));
        auto s1 = std::chrono::steady_clock::now();
        clouds::prepare_fog(f_scene, region, field);
        auto s2 = std::chrono::steady_clock::now();
        clouds::rasterize_fog(f_scene, field, sec, px);
        auto s3 = std::chrono::steady_clock::now();
        t_cloud[i] = std::chrono::duration<double, std::milli>(s1 - s0).count();
        t_prep[i]  = std::chrono::duration<double, std::milli>(s2 - s1).count();
        t_fog[i]   = std::chrono::duration<double, std::milli>(s3 - s2).count();
        const auto c = clouds::build(w, h, cells, 0, 0, cloudy, sky::sample(noon, cloudy));
        const auto s4 = std::chrono::steady_clock::now();
        const auto f = clouds::build(w, h, cells, 0, 0, fog, sky::sample(noon, fog));
        const auto s5 = std::chrono::steady_clock::now();
        CHECK(c.clouds_active() && f.fog_active());
        t_cloud_scene[i] = std::chrono::duration<double, std::milli>(s4 - s3).count();
        t_fog_scene[i] = std::chrono::duration<double, std::milli>(s5 - s4).count();
    }
    std::sort(t_cloud.begin(), t_cloud.end());
    std::sort(t_prep.begin(), t_prep.end());
    std::sort(t_fog.begin(), t_fog.end());
    std::sort(t_cloud_scene.begin(), t_cloud_scene.end());
    std::sort(t_fog_scene.begin(), t_fog_scene.end());
    std::printf("cloud scene %dx%d: %.3f ms median, %.3f ms max\n",
                w, h, t_cloud_scene[RUNS / 2], t_cloud_scene.back());
    std::printf("fog scene %dx%d: %.3f ms median, %.3f ms max\n",
                w, h, t_fog_scene[RUNS / 2], t_fog_scene.back());
    std::printf("clouds %dx%d at 4 samples/tile: %.3f ms median, %.3f ms max\n",
                region.w, region.h, t_cloud[RUNS / 2], t_cloud.back());
    std::printf("fog prepare %dx%d (20 torches): %.3f ms median, %.3f ms max\n",
                region.w, region.h, t_prep[RUNS / 2], t_prep.back());
    std::printf("fog raster %dx%d: %.3f ms median, %.3f ms max\n",
                region.w, region.h, t_fog[RUNS / 2], t_fog.back());
}

} // namespace

int main() {
    noise_seamless_and_drift();
    weather_and_daynight();
    cloud_shadows_masking_and_overcast();
    cloud_shapes();
    fog_light_thinning_and_occlusion();
    local_mist_and_magma_clustering();
    scroll_invariance();
    timing();
    if (failures)
        std::printf("%d check(s) failed\n", failures);
    else
        std::printf("all clouds tests passed\n");
    return failures ? 1 : 0;
}
