// Standalone tests for precip.h.
// cl /nologo /std:c++17 /EHsc /W4 /WX /O2 test_precip.cpp
// g++ -std=c++17 -Wall -Wextra -Werror -O2 test_precip.cpp -o test_precip
#include "precip.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <utility>
#include <vector>

namespace {

int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

bool near(float a, float b, float eps = 1e-5f) {
    return std::abs(a - b) <= eps;
}

precip::Field make_uniform_field(int x0, int y0, int z, int w, int h, std::uint8_t flags,
                                 const precip::Conditions &cond) {
    precip::Field f;
    f.x0 = x0;
    f.y0 = y0;
    f.z = z;
    f.w = w;
    f.h = h;
    f.tiles.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), flags);
    f.conditions = cond;
    f.any_outdoor = (flags & precip::TILE_OUTDOOR) != 0u;
    f.any_habitat = (flags & precip::TILE_HABITAT) != 0u;
    return f;
}

void conditions_and_weather() {
    CHECK(precip::weather_intensity(sky::WeatherKind::Clear) == 0.0f);
    CHECK(precip::weather_intensity(sky::WeatherKind::Cloudy, 3, 3, 3, 100) == 0.0f);
    CHECK(precip::weather_intensity(sky::WeatherKind::Fog, 3, 3, 3, 100) == 0.0f);

    const float light_rain = precip::weather_intensity(sky::WeatherKind::Rain, 0, 0, 0, 0);
    const float med_rain = precip::weather_intensity(sky::WeatherKind::Rain, 1, 0, 0, 40);
    const float storm_rain = precip::weather_intensity(sky::WeatherKind::Rain, 3, 0, 1, 80);
    CHECK(light_rain >= 0.25f && light_rain < med_rain && med_rain < storm_rain &&
          storm_rain <= 1.0f);

    const float light_snow = precip::weather_intensity(sky::WeatherKind::Snow, 0, 1, 0, 20);
    const float heavy_snow = precip::weather_intensity(sky::WeatherKind::Snow, 0, 3, 2, 100);
    CHECK(light_snow >= 0.25f && light_snow < heavy_snow && heavy_snow <= 1.0f);

    CHECK(near(precip::weather_intensity(sky::WeatherKind::Rain, 0, 0, 0, 0, true), 0.75f));
    CHECK(near(precip::weather_intensity(sky::WeatherKind::Snow, 0, 0, 0, 0, true), 0.75f));

    CHECK(precip::wind_from_bits(false, false, false, false) > 0.20f);
    CHECK(precip::wind_from_bits(true, false, false, false) > 0.40f);
    CHECK(precip::wind_from_bits(true, false, true, false) > 0.80f);
    CHECK(precip::wind_from_bits(false, true, false, true) < -0.80f);

    const std::int64_t midsummer = 3 * sky::TICKS_PER_SEASON / 2;
    const std::int64_t midwinter = 7 * sky::TICKS_PER_SEASON / 2;
    CHECK(precip::firefly_activity(midsummer, -0.25f, sky::WeatherKind::Clear, true, 10030) > 0.99f);
    CHECK(precip::firefly_activity(midwinter, -0.25f, sky::WeatherKind::Clear, true, 10030) == 0.0f);
    CHECK(precip::firefly_activity(midsummer, 0.35f, sky::WeatherKind::Clear, true, 10030) == 0.0f);
    CHECK(precip::firefly_activity(midsummer, -0.25f, sky::WeatherKind::Rain, true, 10030) == 0.0f);
    CHECK(precip::firefly_activity(midsummer, -0.25f, sky::WeatherKind::Snow, true, 10030) == 0.0f);
    CHECK(precip::firefly_activity(midsummer, -0.25f, sky::WeatherKind::Cloudy, true, 10030) == 0.0f);
    CHECK(precip::firefly_activity(midsummer, -0.25f, sky::WeatherKind::Fog, true, 10030) == 0.0f);
    CHECK(precip::firefly_activity(midsummer, -0.25f, sky::WeatherKind::Clear, false, 10030) == 0.0f);
    CHECK(precip::firefly_activity(midsummer, -0.25f, sky::WeatherKind::Clear, true, 9990) == 0.0f);
    // Negative calendar ticks wrap cleanly.
    CHECK(precip::firefly_activity(-sky::TICKS_PER_YEAR + midsummer, -0.25f,
                                   sky::WeatherKind::Clear, true, 10030) > 0.99f);
    // Twilight ramp is smooth and strictly between 0 and 1.
    const float dusk =
        precip::firefly_activity(midsummer, -0.05f, sky::WeatherKind::Clear, true, 10030);
    CHECK(dusk > 0.1f && dusk < 0.9f);

    const auto sun_night = sky::sample(midsummer, {sky::WeatherKind::Clear});
    const auto cond = precip::make_conditions(midsummer, sun_night, {sky::WeatherKind::Clear}, true);
    CHECK(cond.firefly_intensity > 0.9f && cond.precip_intensity == 0.0f);
}

void outdoor_and_roof_masking() {
    // 64x64 test field:
    //   y < 32, x < 32:  outdoor ground
    //   y < 32, x >= 32: outdoor open air (no ground, e.g. chasm)
    //   y >= 32:         indoor roofed / underground (0)
    precip::Field field;
    field.x0 = 0;
    field.y0 = 0;
    field.z = 10;
    field.w = 64;
    field.h = 64;
    field.tiles.assign(64 * 64, 0u);
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x)
            field.tiles[static_cast<std::size_t>(y) * 64 + static_cast<std::size_t>(x)] =
                precip::TILE_OUTDOOR | precip::TILE_GROUND;
        for (int x = 32; x < 64; ++x)
            field.tiles[static_cast<std::size_t>(y) * 64 + static_cast<std::size_t>(x)] =
                precip::TILE_OUTDOOR;
    }
    field.any_outdoor = true;
    field.any_habitat = false;

    const precip::ViewRect view{0, 0, 64, 64};
    std::vector<precip::Particle> particles;

    // Rain: streaks over all outdoor tiles (including open air), splashes ONLY on ground.
    field.conditions = {sky::WeatherKind::Rain, 0.90f, 0.0f, 0.35f, 0.8f};
    precip::generate(field, view, 1.25, particles);
    int streaks = 0, open_air_streaks = 0, splashes = 0;
    for (const auto &p : particles) {
        const int tx = static_cast<int>(std::floor(p.wx));
        const int ty = static_cast<int>(std::floor(p.wy));
        CHECK(field.is_outdoor(tx, ty));
        CHECK(ty < 32);
        if (p.kind == precip::Kind::RainStreak) {
            ++streaks;
            if (tx >= 32)
                ++open_air_streaks;
        } else if (p.kind == precip::Kind::RainSplash) {
            ++splashes;
            CHECK(field.is_ground(tx, ty));
            CHECK(tx < 32);
        }
    }
    CHECK(streaks > 20 && open_air_streaks > 5 && splashes > 3);

    // Snow: only over outdoor tiles.
    field.conditions = {sky::WeatherKind::Snow, 0.90f, 0.0f, -0.30f, 0.9f};
    precip::generate(field, view, 2.50, particles);
    int flakes = 0;
    for (const auto &p : particles) {
        const int tx = static_cast<int>(std::floor(p.wx));
        const int ty = static_cast<int>(std::floor(p.wy));
        CHECK(p.kind == precip::Kind::SnowFlake);
        CHECK(field.is_outdoor(tx, ty));
        CHECK(ty < 32);
        ++flakes;
    }
    CHECK(flakes > 20);

    // Fireflies: only over outdoor tiles near grass/water, never indoors or over distant bare stone.
    field.tiles.assign(64 * 64, 0u);
    for (int y = 4; y < 28; ++y) {
        for (int x = 4; x < 28; ++x)
            field.tiles[static_cast<std::size_t>(y) * 64 + static_cast<std::size_t>(x)] =
                precip::TILE_OUTDOOR | precip::TILE_GROUND | precip::TILE_HABITAT;
        for (int x = 36; x < 60; ++x)
            field.tiles[static_cast<std::size_t>(y) * 64 + static_cast<std::size_t>(x)] =
                precip::TILE_OUTDOOR | precip::TILE_GROUND;
    }
    field.any_outdoor = true;
    field.any_habitat = true;
    field.conditions = {sky::WeatherKind::Clear, 0.0f, 1.0f, 0.25f, 0.35f};

    int glows = 0, cores = 0;
    for (int step = 0; step < 12; ++step) {
        precip::generate(field, view, 0.4 * static_cast<double>(step), particles);
        int frame_glows = 0, frame_cores = 0;
        for (const auto &p : particles) {
            const int tx = static_cast<int>(std::floor(p.wx));
            const int ty = static_cast<int>(std::floor(p.wy));
            CHECK(field.is_outdoor(tx, ty));
            CHECK(p.wx < 32.0f); // never over bare stone at x >= 36
            CHECK(ty < 32);      // never indoors
            if (p.kind == precip::Kind::FireflyGlow)
                ++frame_glows;
            else if (p.kind == precip::Kind::FireflyCore)
                ++frame_cores;
            else
                CHECK(false);
        }
        CHECK(frame_glows == frame_cores);
        glows += frame_glows;
        cores += frame_cores;
    }
    CHECK(glows > 10 && glows == cores);
}

void check_scroll_pair(const precip::Field &field, const precip::ViewRect &a,
                       const precip::ViewRect &b, double seconds) {
    std::vector<precip::Particle> pa, pb;
    precip::generate(field, a, seconds, pa);
    precip::generate(field, b, seconds, pb);

    const float ix0 = static_cast<float>(std::max(a.x, b.x) + 2);
    const float iy0 = static_cast<float>(std::max(a.y, b.y) + 2);
    const float ix1 = static_cast<float>(std::min(a.x + a.w, b.x + b.w) - 2);
    const float iy1 = static_cast<float>(std::min(a.y + a.h, b.y + b.h) - 2);

    const auto filter_and_sort = [&](const std::vector<precip::Particle> &src) {
        std::vector<precip::Particle> out;
        for (const auto &p : src) {
            if (p.wx >= ix0 && p.wx <= ix1 && p.wy >= iy0 && p.wy <= iy1)
                out.push_back(p);
        }
        std::sort(out.begin(), out.end(), [](const precip::Particle &l, const precip::Particle &r) {
            if (l.kind != r.kind)
                return static_cast<int>(l.kind) < static_cast<int>(r.kind);
            if (l.wx != r.wx)
                return l.wx < r.wx;
            return l.wy < r.wy;
        });
        return out;
    };

    const auto ia = filter_and_sort(pa);
    const auto ib = filter_and_sort(pb);
    CHECK(!ia.empty());
    CHECK(ia.size() == ib.size());
    const std::size_t n = std::min(ia.size(), ib.size());
    for (std::size_t i = 0; i < n; ++i) {
        CHECK(ia[i].kind == ib[i].kind);
        CHECK(near(ia[i].wx, ib[i].wx, 1e-5f));
        CHECK(near(ia[i].wy, ib[i].wy, 1e-5f));
        CHECK(near(ia[i].width, ib[i].width, 1e-5f));
        CHECK(near(ia[i].height, ib[i].height, 1e-5f));
        CHECK(near(ia[i].a, ib[i].a, 1e-5f));
    }
}

void world_scroll_invariance() {
    constexpr std::uint8_t all_flags =
        precip::TILE_OUTDOOR | precip::TILE_GROUND | precip::TILE_HABITAT;
    const precip::ViewRect posA{5, 5, 48, 32};
    const precip::ViewRect posB{14, 11, 48, 32};
    const precip::ViewRect negA{-24, -20, 48, 32};
    const precip::ViewRect negB{-17, -14, 48, 32};

    const std::array<precip::Conditions, 3> modes{{
        {sky::WeatherKind::Rain, 0.80f, 0.0f, 0.45f, 0.7f},
        {sky::WeatherKind::Snow, 0.80f, 0.0f, -0.35f, 0.8f},
        {sky::WeatherKind::Clear, 0.0f, 1.0f, 0.25f, 0.35f},
    }};
    for (const auto &cond : modes) {
        const auto field = make_uniform_field(-30, -25, 5, 120, 100, all_flags, cond);
        check_scroll_pair(field, posA, posB, 3.75);
        check_scroll_pair(field, negA, negB, 3.75);
    }
}

void real_time_motion_and_blinking() {
    constexpr std::uint8_t all_flags =
        precip::TILE_OUTDOOR | precip::TILE_GROUND | precip::TILE_HABITAT;
    const precip::ViewRect view{0, 0, 40, 40};
    std::vector<precip::Particle> t0, t1;

    // Slanted rain moves over real time.
    const auto rain_field = make_uniform_field(
        0, 0, 1, 40, 40, all_flags, {sky::WeatherKind::Rain, 0.8f, 0.0f, 0.65f, 0.8f});
    precip::generate(rain_field, view, 1.00, t0);
    precip::generate(rain_field, view, 1.05, t1);
    CHECK(!t0.empty() && !t1.empty());
    bool any_moved = false;
    for (const auto &p : t0) {
        if (p.kind == precip::Kind::RainStreak) {
            CHECK(p.dir_x > 0.05f && p.dir_y > 0.80f);
            CHECK(near(p.dir_x * p.dir_x + p.dir_y * p.dir_y, 1.0f, 1e-4f));
        }
    }
    if (t0.size() != t1.size()) {
        any_moved = true;
    } else {
        for (std::size_t i = 0; i < t0.size(); ++i) {
            if (!near(t0[i].wx, t1[i].wx, 1e-3f) || !near(t0[i].wy, t1[i].wy, 1e-3f)) {
                any_moved = true;
                break;
            }
        }
    }
    CHECK(any_moved);

    // Snow sways and drifts over real time.
    const auto snow_field = make_uniform_field(
        0, 0, 1, 40, 40, all_flags, {sky::WeatherKind::Snow, 0.8f, 0.0f, 0.25f, 0.9f});
    precip::generate(snow_field, view, 1.00, t0);
    precip::generate(snow_field, view, 1.40, t1);
    CHECK(!t0.empty() && !t1.empty());
    bool snow_moved = t0.size() != t1.size();
    for (std::size_t i = 0; !snow_moved && i < t0.size(); ++i) {
        if (!near(t0[i].wx, t1[i].wx, 1e-3f) || !near(t0[i].wy, t1[i].wy, 1e-3f))
            snow_moved = true;
    }
    CHECK(snow_moved);

    // Fireflies blink over real time (visible count fluctuates across 6 seconds).
    const auto ff_field = make_uniform_field(
        0, 0, 1, 24, 24, all_flags, {sky::WeatherKind::Clear, 0.0f, 1.0f, 0.28f, 0.35f});
    const precip::ViewRect ff_view{0, 0, 24, 24};
    std::size_t min_count = 100000, max_count = 0;
    for (int i = 0; i < 30; ++i) {
        precip::generate(ff_field, ff_view, 0.2 * static_cast<double>(i), t0);
        min_count = std::min(min_count, t0.size());
        max_count = std::max(max_count, t0.size());
    }
    CHECK(max_count > 0 && max_count > min_count);
}

void intensity_and_caps() {
    constexpr std::uint8_t all_flags =
        precip::TILE_OUTDOOR | precip::TILE_GROUND | precip::TILE_HABITAT;
    std::vector<precip::Particle> light_out, heavy_out;

    // Rain intensity increases streak count.
    const precip::ViewRect med_view{0, 0, 80, 50};
    precip::generate(
        make_uniform_field(0, 0, 2, 80, 50, all_flags,
                           {sky::WeatherKind::Rain, 0.25f, 0.0f, 0.3f, 0.8f}),
        med_view, 2.0, light_out);
    precip::generate(
        make_uniform_field(0, 0, 2, 80, 50, all_flags,
                           {sky::WeatherKind::Rain, 1.00f, 0.0f, 0.3f, 0.8f}),
        med_view, 2.0, heavy_out);
    CHECK(heavy_out.size() > light_out.size());

    // Snow intensity increases flake count.
    precip::generate(
        make_uniform_field(0, 0, 2, 80, 50, all_flags,
                           {sky::WeatherKind::Snow, 0.25f, 0.0f, 0.2f, 0.8f}),
        med_view, 2.0, light_out);
    precip::generate(
        make_uniform_field(0, 0, 2, 80, 50, all_flags,
                           {sky::WeatherKind::Snow, 1.00f, 0.0f, 0.2f, 0.8f}),
        med_view, 2.0, heavy_out);
    CHECK(heavy_out.size() > light_out.size());

    // Huge zoomed-out view (320x200 = 64,000 tiles): caps hold AND all 4 quadrants populated.
    const precip::ViewRect huge{0, 0, 320, 200};
    const auto check_quadrants = [&](const std::vector<precip::Particle> &pts, int min_per_quad) {
        int q[4] = {0, 0, 0, 0};
        for (const auto &p : pts) {
            const int qi = (p.wx >= 160.0f ? 1 : 0) + (p.wy >= 100.0f ? 2 : 0);
            ++q[qi];
        }
        for (int i = 0; i < 4; ++i)
            CHECK(q[i] >= min_per_quad);
    };

    precip::generate(
        make_uniform_field(0, 0, 3, 320, 200, all_flags,
                           {sky::WeatherKind::Rain, 1.0f, 0.0f, 0.5f, 0.8f}),
        huge, 5.0, heavy_out);
    int r_streaks = 0, r_splashes = 0;
    for (const auto &p : heavy_out) {
        if (p.kind == precip::Kind::RainStreak)
            ++r_streaks;
        else if (p.kind == precip::Kind::RainSplash)
            ++r_splashes;
    }
    CHECK(r_streaks <= precip::MAX_RAIN_STREAKS);
    CHECK(r_splashes <= precip::MAX_RAIN_SPLASHES);
    CHECK(static_cast<int>(heavy_out.size()) <= precip::MAX_PARTICLES);
    check_quadrants(heavy_out, 30);

    precip::generate(
        make_uniform_field(0, 0, 3, 320, 200, all_flags,
                           {sky::WeatherKind::Snow, 1.0f, 0.0f, 0.4f, 0.8f}),
        huge, 5.0, heavy_out);
    CHECK(static_cast<int>(heavy_out.size()) <= precip::MAX_SNOW_FLAKES);
    CHECK(static_cast<int>(heavy_out.size()) <= precip::MAX_PARTICLES);
    check_quadrants(heavy_out, 30);

    precip::generate(
        make_uniform_field(0, 0, 3, 320, 200, all_flags,
                           {sky::WeatherKind::Clear, 0.0f, 1.0f, 0.25f, 0.35f}),
        huge, 5.0, heavy_out);
    CHECK(static_cast<int>(heavy_out.size()) <= 2 * precip::MAX_FIREFLIES);
    CHECK(static_cast<int>(heavy_out.size()) <= precip::MAX_PARTICLES);
    check_quadrants(heavy_out, 2);

    // Degenerate inputs must not crash or emit non-finite values.
    precip::Field empty;
    precip::generate(empty, med_view, 1.0, heavy_out);
    CHECK(heavy_out.empty());

    precip::Field bad = make_uniform_field(
        0, 0, 0, 10, 10, all_flags, {sky::WeatherKind::Rain, 1.0f, 0.0f, 0.3f, 0.8f});
    bad.tiles.pop_back(); // size mismatch
    precip::generate(bad, {0, 0, 10, 10}, 1.0, heavy_out);
    CHECK(heavy_out.empty());

    const auto ok = make_uniform_field(
        0, 0, 0, 20, 20, all_flags,
        {sky::WeatherKind::Rain, 2.5f, 0.0f, std::numeric_limits<float>::quiet_NaN(), 0.8f});
    precip::generate(ok, {0, 0, 20, 20}, std::numeric_limits<double>::quiet_NaN(), heavy_out);
    for (const auto &p : heavy_out) {
        CHECK(std::isfinite(p.wx) && std::isfinite(p.wy) && std::isfinite(p.a));
    }
    precip::generate(ok, {0, 0, 0, 20}, 1.0, heavy_out);
    CHECK(heavy_out.empty());
}

void procedural_atlases() {
    std::vector<std::uint32_t> blend, add;
    precip::build_blend_atlas(blend);
    precip::build_add_atlas(add);

    CHECK(blend.size() == static_cast<std::size_t>(precip::BLEND_ATLAS_W) *
                              static_cast<std::size_t>(precip::BLEND_ATLAS_H));
    CHECK(add.size() == static_cast<std::size_t>(precip::ADD_ATLAS_W) *
                            static_cast<std::size_t>(precip::ADD_ATLAS_H));

    const auto check_atlas = [](const std::vector<std::uint32_t> &px, int w, int cells) {
        for (std::uint32_t v : px)
            CHECK((v & 0x00ffffffu) == 0x00ffffffu);
        for (int c = 0; c < cells; ++c) {
            std::uint32_t peak = 0;
            for (int y = 0; y < precip::SPRITE_SIZE; ++y) {
                for (int x = 0; x < precip::SPRITE_SIZE; ++x) {
                    const std::uint32_t a =
                        px[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) +
                           static_cast<std::size_t>(c * precip::SPRITE_SIZE + x)] >>
                        24;
                    if (x < 2 || x >= precip::SPRITE_SIZE - 2 || y < 2 ||
                        y >= precip::SPRITE_SIZE - 2) {
                        CHECK(a == 0u);
                    }
                    peak = std::max(peak, a);
                }
            }
            CHECK(peak >= 200u);
        }
    };

    check_atlas(blend, precip::BLEND_ATLAS_W, precip::BLEND_CELLS);
    check_atlas(add, precip::ADD_ATLAS_W, precip::ADD_CELLS);
}

void timing() {
    constexpr int w = 200, h = 120;
    constexpr std::uint8_t all_flags =
        precip::TILE_OUTDOOR | precip::TILE_GROUND | precip::TILE_HABITAT;
    const precip::ViewRect view{100, 150, w, h};
    const std::array<std::pair<const char *, precip::Conditions>, 3> cases{{
        {"rain", {sky::WeatherKind::Rain, 1.0f, 0.0f, 0.4f, 0.7f}},
        {"snow", {sky::WeatherKind::Snow, 1.0f, 0.0f, -0.3f, 0.9f}},
        {"fireflies", {sky::WeatherKind::Clear, 0.0f, 1.0f, 0.28f, 0.35f}},
    }};

    std::vector<precip::Particle> out;
    out.reserve(precip::MAX_PARTICLES);
    for (const auto &entry : cases) {
        const auto field = make_uniform_field(100, 150, 10, w, h, all_flags, entry.second);
        std::array<double, 51> ms{};
        std::size_t last_count = 0;
        for (std::size_t i = 0; i < ms.size(); ++i) {
            const auto start = std::chrono::steady_clock::now();
            precip::generate(field, view, 0.033 * static_cast<double>(i), out);
            ms[i] = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - start)
                        .count();
            last_count = out.size();
        }
        std::sort(ms.begin(), ms.end());
        std::printf("precip %s %dx%d (%zu particles): %.3f ms median, %.3f ms max\n",
                    entry.first, w, h, last_count, ms[ms.size() / 2], ms.back());
    }
}

} // namespace

int main() {
    conditions_and_weather();
    outdoor_and_roof_masking();
    world_scroll_invariance();
    real_time_motion_and_blinking();
    intensity_and_caps();
    procedural_atlases();
    timing();
    if (failures)
        std::printf("%d check(s) failed\n", failures);
    else
        std::printf("all precip tests passed\n");
    return failures ? 1 : 0;
}
