// Standalone sky and sun-shadow tests.
// cl /nologo /std:c++17 /EHsc /W4 /WX /O2 test_sky.cpp
#include "settings.h"
#include "steady_sky.h"
#include "sun_shadow.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <vector>

namespace {

int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

bool near(float a, float b) { return std::abs(a - b) < 0.00001f; }

// Ticks an adventurer actually saw: the game called 255 of 1200 dawn.
void adventure_day() {
    const double days = sky::cycle_length(true, 7);
    CHECK(days == 1.0 && sky::cycle_length(false, 7) == 7.0);
    CHECK(sky::sample(17400, {}, days).elevation > 0); // noon
    CHECK(sky::sample(17400, {}, 7).elevation < 0);    // the bug: still night
    CHECK(sky::sample(16800, {}, days).elevation < 0); // midnight
}

void cycle() {
    const int period = 7 * sky::TICKS_PER_DAY;
    const auto midnight = sky::sample(0);
    const auto dawn = sky::sample(2540);
    const auto noon = sky::sample(period / 2);
    const auto dusk = sky::sample(5890);
    CHECK(midnight.elevation < 0 && midnight.shadow_strength == 0);
    CHECK(dawn.elevation > 0 && dawn.sun_x > 0.99f && dawn.sun_y > 0);
    CHECK(noon.elevation > dawn.elevation && near(noon.sun_x, 0) && near(noon.sun_y, 1));
    CHECK(dusk.elevation > 0 && dusk.sun_x < -0.99f && dusk.sun_y > 0);
    for (const sky::State &s : {midnight, dawn, noon, dusk})
        CHECK(near(s.sun_x * s.sun_x + s.sun_y * s.sun_y, 1));

    const light::Rgb dark = sky::outdoor_color(midnight);
    CHECK(dark.r > 0 && dark.r < dark.g && dark.g < dark.b && dark.b < 0.45f);
    CHECK(midnight.strength < dawn.strength && dawn.strength < noon.strength);
    for (const sky::State &s : {dawn, dusk})
        CHECK(s.color.r > s.color.g && s.color.g > s.color.b && s.color.b < noon.color.b);

    const auto literal_noon = sky::sample(sky::TICKS_PER_DAY / 2, {}, 1);
    CHECK(literal_noon.elevation > 0 && near(literal_noon.sun_y, 1));
    CHECK(sky::sample(sky::TICKS_PER_DAY / 2).elevation < 0);
    CHECK(near(sky::sample(period / 2, {}, 0).elevation, noon.elevation));
    CHECK(near(sky::sample(period / 2, {}, std::numeric_limits<double>::infinity()).elevation,
               noon.elevation));
    CHECK(near(sky::sample(sky::TICKS_PER_YEAR + period / 2).elevation, noon.elevation));
    const auto before_new_year = sky::sample(sky::TICKS_PER_YEAR - 1, {}, 5);
    const auto new_year = sky::sample(sky::TICKS_PER_YEAR, {}, 5);
    CHECK(std::abs(before_new_year.elevation - new_year.elevation) < 0.005f);
    CHECK(std::abs(before_new_year.sun_x - new_year.sun_x) < 0.005f);
    CHECK(std::abs(sky::sample(-1).sun_x - midnight.sun_x) < 0.005f);
}

void night_light() {
    const auto at = [](std::int64_t tick, float moon, sky::Weather weather = {}) {
        return sky::sample(tick, weather, sky::DEFAULT_CYCLE_DAYS, std::nullopt, moon).strength;
    };
    const int noon = 7 * sky::TICKS_PER_DAY / 2;
    CHECK(settings::Values{}.glass);
    CHECK(settings::Values{}.night / 100.0f == sky::DEFAULT_MOONLIGHT);
    CHECK(sky::sample(0).strength == sky::DEFAULT_MOONLIGHT);
    CHECK(at(0, 0) == 0);
    CHECK(near(at(0, 0.6f), 0.6f) && near(at(0, 0.6f, {sky::WeatherKind::Rain}), 0.6f));
    CHECK(at(noon, 0) == at(noon, sky::DEFAULT_MOONLIGHT));
    CHECK(at(noon, 0.8f, {sky::WeatherKind::Rain}) >= 0.8f - 0.00001f);

    const std::filesystem::path path = "test_settings.conf";
    settings::Values saved, loaded;
    CHECK(saved.rain && !saved.rain_always);
    CHECK(saved.fog && !saved.fog_always);
    saved.rain_always = true;
    saved.fog_always = true;
    saved.night = 70;
    saved.moon = false;
    saved.fungi = false;
    CHECK(settings::save(path, saved) && settings::load(path, loaded));
    CHECK(loaded.night == 70 && !loaded.moon && !loaded.fungi);
    CHECK(loaded.rain && loaded.rain_always);
    CHECK(loaded.fog && loaded.fog_always);
    std::filesystem::remove(path);
}

void moon_phases() {
    CHECK(near(sky::moon_fullness(0), 1.0f));
    CHECK(near(sky::moon_fullness(14), 0.0f));
    CHECK(near(sky::moon_fullness(7), 0.5f));
    CHECK(near(sky::moon_fullness(21), 0.5f));
    CHECK(sky::moon_fullness(27) > 0.98f && near(sky::moon_fullness(27), sky::moon_fullness(1)));
    CHECK(near(sky::moon_fullness(28), 1.0f) && near(sky::moon_fullness(-1), sky::moon_fullness(27)));
    CHECK(near(sky::moon_fullness(-14), 0.0f) && near(sky::moon_fullness(42), 0.0f));

    const float base = sky::DEFAULT_MOONLIGHT;
    const float full = sky::moonlight(base, 0);
    const float near_full = sky::moonlight(base, 27);
    const float half = sky::moonlight(base, 7);
    const float dark = sky::moonlight(base, 14);
    CHECK(near(full, base + 0.3f * base) && std::lround(full * 100.0f) == 49);
    CHECK(std::lround(near_full * 100.0f) == 49);
    CHECK(near(half, base) && near(sky::moonlight(base, 21), base));
    CHECK(near(dark, base - 0.3f * base) && std::lround(dark * 100.0f) == 27);
    CHECK(near(sky::moonlight(0.5f, 0), 0.65f) && near(sky::moonlight(0.5f, 14), 0.35f));
    CHECK(near(sky::moonlight(base, std::nullopt, true), base));
    CHECK(near(sky::moonlight(-0.5f, 0), 0.0f) && near(sky::moonlight(1.5f, 14), 1.0f));
    CHECK(near(sky::moonlight(std::numeric_limits<float>::quiet_NaN(), 0, false), base));

    for (int p = 0; p < sky::MOON_PHASES; ++p) {
        CHECK(sky::moonlight(0.0f, p) == 0.0f);
        CHECK(sky::moonlight(1.0f, p) == 1.0f);
        CHECK(near(sky::moonlight(base, p, false), base));
        CHECK(near(sky::moonlight(base, p), sky::moonlight(base, sky::MOON_PHASES - p)));
    }
    for (int p = 0; p < 14; ++p)
        CHECK(sky::moonlight(base, p) > sky::moonlight(base, p + 1));
    for (int p = 14; p < sky::MOON_PHASES - 1; ++p)
        CHECK(sky::moonlight(base, p) < sky::moonlight(base, p + 1));

    // Midnight reflects the moon phase; daytime stays unchanged.
    const auto night_full = sky::sample(0, {}, sky::DEFAULT_CYCLE_DAYS, std::nullopt, full);
    const auto night_half = sky::sample(0, {}, sky::DEFAULT_CYCLE_DAYS, std::nullopt, half);
    const auto night_new = sky::sample(0, {}, sky::DEFAULT_CYCLE_DAYS, std::nullopt, dark);
    CHECK(near(night_full.strength, full) && near(night_half.strength, base) &&
          near(night_new.strength, dark));
    CHECK(sky::outdoor_color(night_full).b > sky::outdoor_color(night_half).b &&
          sky::outdoor_color(night_half).b > sky::outdoor_color(night_new).b);
    CHECK(sky::spill_daylight(sky::outdoor_color(night_full)).color.b >
          sky::spill_daylight(sky::outdoor_color(night_new)).color.b);

    const int period = 7 * sky::TICKS_PER_DAY;
    for (const int season_tick : {0, 3 * sky::TICKS_PER_SEASON / 2, 7 * sky::TICKS_PER_SEASON / 2}) {
        const int noon = season_tick + period / 2;
        for (const sky::Weather w : {sky::Weather{sky::WeatherKind::Clear},
                                     sky::Weather{sky::WeatherKind::Cloudy, 0.5f},
                                     sky::Weather{sky::WeatherKind::Cloudy, 1.0f},
                                     sky::Weather{sky::WeatherKind::Snow},
                                     sky::Weather{sky::WeatherKind::Fog}}) {
            const auto a = sky::sample(noon, w, sky::DEFAULT_CYCLE_DAYS, std::nullopt, full);
            const auto b = sky::sample(noon, w, sky::DEFAULT_CYCLE_DAYS, std::nullopt, half);
            const auto c = sky::sample(noon, w, sky::DEFAULT_CYCLE_DAYS, std::nullopt, dark);
            CHECK(a.strength == b.strength && b.strength == c.strength);
            CHECK(a.color == b.color && b.color == c.color);
            CHECK(a.shadow_strength == b.shadow_strength && b.shadow_strength == c.shadow_strength);
        }
    }
}

void settings_compatibility() {
    const std::filesystem::path path = "legacy_settings.conf";
    std::ofstream(path) << "enabled 0\nglow 0\nbackend sdl\nambient 52\nbounce 0\ndaynight 0\n"
                           "daylength 2.125\nvisitors 1\nburnout 14\nrain 0\nclouds 0\nfog 0\n"
                           "fireflies 0\nwater 0\nnight 60\nfungi 0\n";
    settings::Values old;
    CHECK(settings::load(path, old) && old.shadows && old.moon);
    CHECK(!old.enabled && !old.glow && old.backend == settings::GlowBackend::Sdl);
    CHECK(old.ambient == 52 && old.bounce == 0 && old.night == 60 && old.burnout == 14);
    CHECK(!old.daynight && old.daylength == 2.125 && old.visitors && !old.dwarves && !old.fungi);
    CHECK(!old.rain_always && !settings::find_switch(old, "rain_always"));
    CHECK(!old.fog_always && !settings::find_switch(old, "fog_always"));
    CHECK(!old.rain && !old.clouds && !old.fog && !old.fireflies && !old.water);
    CHECK(settings::find_switch(old, "shadows") == &old.shadows);
    CHECK(settings::find_switch(old, "moon") == &old.moon);
    CHECK(settings::find_switch(old, "dwarves") == &old.dwarves);
    CHECK(!settings::find_switch(old, "enabled") && !settings::find_switch(old, "glow"));
    CHECK(old.glass && settings::find_switch(old, "glass") == &old.glass);
    old.glass = false;
    CHECK(old.glows && settings::find_switch(old, "glows") == &old.glows);
    old.glows = false;
    old.shadows = false;
    old.dwarves = true;
    settings::Values loaded;
    CHECK(settings::save(path, old) && settings::load(path, loaded));
    for (auto entry : settings::switches)
        CHECK(old.*entry.member == loaded.*entry.member);
    CHECK(loaded.daylength == old.daylength && loaded.burnout == old.burnout);
    std::ofstream(path) << "rain 1\nfog 1\n";
    settings::Values legacy;
    legacy.rain = legacy.fog = false;
    CHECK(settings::load(path, legacy) && legacy.rain && !legacy.rain_always);
    CHECK(legacy.fog && !legacy.fog_always);
    std::ofstream(path) << "shadows 2\nmoon 2\ndwarves 2\nambient 101\nnight -1\nbounce 55x\ndaylength 0\nwater 0 extra\n";
    settings::Values defaults;
    CHECK(settings::load(path, defaults) && defaults.shadows && defaults.moon && !defaults.dwarves && defaults.water);
    CHECK(defaults.night == 38 && defaults.ambient == 25 && defaults.bounce == 50);
    CHECK(defaults.daylength == sky::DEFAULT_CYCLE_DAYS);
    std::filesystem::remove(path);
}

void seasons() {
    const int period = 7 * sky::TICKS_PER_DAY;
    // The midpoints of summer and winter both fall on a synthetic midnight.
    const int summer = 3 * sky::TICKS_PER_SEASON / 2;
    const int winter = 7 * sky::TICKS_PER_SEASON / 2;
    const auto summer_noon = sky::sample(summer + period / 2);
    const auto winter_noon = sky::sample(winter + period / 2);
    CHECK(sky::sample(summer + period / 4).elevation > 0);
    CHECK(sky::sample(winter + period / 4).elevation < 0);
    CHECK(sky::sample(summer + 3 * period / 4).elevation > 0);
    CHECK(sky::sample(winter + 3 * period / 4).elevation < 0);
    CHECK(summer_noon.elevation > winter_noon.elevation);
    CHECK(summer_noon.color.r > summer_noon.color.b && winter_noon.color.r < winter_noon.color.b);
}

void blinking_weather() {
    sky::WeatherHistory history;
    const sky::RegionSky fog{2, 3, 1, true, true};
    CHECK(history.update(fog, 0, 1).fog);
    CHECK(history.update(fog, 1, 1).fog);
    CHECK(!history.update({}, 2, 1).fog);
    for (int tick = 10; tick < 1000; ++tick) {
        const auto sample = history.update(tick % 50 < 10 ? fog : sky::RegionSky{}, tick, 1);
        CHECK(!sample.fog && sample.stratus == 3 && sample.cumulus == 2);
    }
    CHECK(history.update({}, 1058, 1).stratus == 3);
    CHECK(history.update({}, 1059, 1).stratus == 0);
    for (int i = 0; i < 200; ++i)
        CHECK(!history.update(fog, 1100, 1).fog);
    CHECK(!history.update(fog, 1199, 1).fog);
    CHECK(history.update(fog, 1200, 1).fog);
    CHECK(history.update({}, 1201, 2).cumulus == 0);
    CHECK(history.update(fog, 15, 2).fog);
    CHECK(history.update({}, 16, 2).stratus == 3);
}

void weather_and_spill() {
    const int tick = 3 * sky::TICKS_PER_SEASON / 2 + 7 * sky::TICKS_PER_DAY / 2;
    const auto clear = sky::sample(tick);
    const auto clouds = sky::sample(tick, {sky::WeatherKind::Cloudy, 0.5f});
    const auto overcast = sky::sample(tick, {sky::WeatherKind::Cloudy, 1});
    const auto rain = sky::sample(tick, {sky::WeatherKind::Rain});
    const auto snow = sky::sample(tick, {sky::WeatherKind::Snow});
    const auto fog = sky::sample(tick, {sky::WeatherKind::Fog});
    CHECK(sky::sample(tick, {sky::WeatherKind::Cloudy, -1}).color == clear.color);
    CHECK(sky::sample(tick, {sky::WeatherKind::Cloudy, 2}).strength == overcast.strength);
    const float missing = std::numeric_limits<float>::quiet_NaN();
    CHECK(sky::sample(tick, {sky::WeatherKind::Cloudy, missing}).strength == clear.strength);
    CHECK(clear.strength > clouds.strength && clouds.strength > overcast.strength);
    CHECK(clouds.color.r - clouds.color.b < clear.color.r - clear.color.b);
    CHECK(clouds.shadow_strength < clear.shadow_strength &&
          clouds.shadow_diffuse > clear.shadow_diffuse);
    CHECK(overcast.shadow_strength == 0);
    CHECK(rain.strength < overcast.strength);
    CHECK(snow.strength >= clear.strength && snow.color.b > snow.color.r);
    CHECK(fog.strength < clear.strength && fog.shadow_strength == 0);

    const light::Rgb outside = sky::outdoor_color(clouds);
    CHECK(near(outside.r, clouds.color.r * clouds.strength));
    const light::Emitter spill = sky::spill_daylight(outside);
    CHECK(spill.radius == light::SKY_RADIUS && spill.source == light::Source::Natural);
    CHECK(near(spill.color.r, outside.r) && near(spill.color.g, outside.g) &&
          near(spill.color.b, outside.b * light::daylight().color.b));
    const auto night_spill = sky::spill_daylight(sky::outdoor_color(sky::sample(0)));
    CHECK(night_spill.color.b > night_spill.color.r && night_spill.color.b < spill.color.b);
}

using namespace sun_shadow;

sky::State sun(float x, float y, float run, float cloud = 0) {
    return {x, y, std::atan(1 / run), {1, 1, 1}, 1, 0.68f * (1 - cloud), cloud};
}

int shade(const Image &image, float x, float y) {
    if (image.pixels.empty())
        return 255;
    for (const Rect &r : image.receivers)
        if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) {
            const int sx = static_cast<int>((x - image.view.x) * SAMPLES);
            const int sy = static_cast<int>((y - image.view.y) * SAMPLES);
            return image.pixels[sy * image.view.w * SAMPLES + sx] & 255;
        }
    return 255;
}

constexpr int summer = 3 * sky::TICKS_PER_SEASON / 2;
constexpr std::array<double, 3> phases{0.247, 0.5, 0.753};

void shadow_shapes() {
    const Rect view{0, 0, 42, 36};
    Geometry scene{view, {{{20, 14, 1, 3}, 0, 2}}, {{0, 0, 20, 36}, {21, 0, 21, 36}}};
    const auto west = rasterize(scene, quantize(sun(1, 0, 8)));
    const auto east = rasterize(scene, quantize(sun(-1, 0, 8)));
    const auto short_shadow = rasterize(scene, quantize(sun(1, 0, 2)));
    CHECK(shade(west, 19.9375f, 15.5f) < 100); // first sub-tile sample touches the base
    CHECK(shade(west, 20.5f, 15.5f) == 255); // wall top
    CHECK(shade(west, 21.5f, 15.5f) == 255);
    CHECK(shade(west, 12.0625f, 15.5f) < 100 && shade(west, 11.5f, 15.5f) == 255);
    CHECK(shade(east, 21.0625f, 15.5f) < 100 && shade(east, 28.5f, 15.5f) < 100);
    CHECK(shade(east, 18.5f, 15.5f) == 255 && shade(east, 29.5f, 15.5f) == 255);
    CHECK(shade(short_shadow, 18.0625f, 15.5f) < 100 && shade(short_shadow, 17.5f, 15.5f) == 255);

    scene.receivers = {view};
    const auto morning = rasterize(scene, quantize(sky::sample(summer, {}, 7, phases[0])));
    const auto noon = rasterize(scene, quantize(sky::sample(summer, {}, 7, phases[1])));
    const auto evening = rasterize(scene, quantize(sky::sample(summer, {}, 7, phases[2])));
    CHECK(shade(morning, 17.75f, 14.25f) < 150 && shade(evening, 23.25f, 14.25f) < 150);
    CHECK(shade(morning, 23.25f, 14.25f) == 255 && shade(evening, 17.75f, 14.25f) == 255);
    CHECK(shade(noon, 20.5f, 13.75f) < 100 && shade(noon, 20.5f, 13.25f) == 255);
    CHECK(shade(noon, 20.5f, 17.25f) == 255 && shade(noon, 17.75f, 14.25f) == 255);

    scene.casters.push_back({{17, 16, 3, 1}, 0, 2});
    const auto ell = rasterize(scene, quantize(sun(0, -1, 2)));
    CHECK(shade(ell, 17.5f, 18.5f) < 100 && shade(ell, 20.5f, 18.5f) < 100);
    CHECK(shade(ell, 17.5f, 15.5f) == 255 && shade(ell, 16.5f, 18.5f) == 255);

    const auto diagonal_step = quantize(sun(1, 1, 7));
    const auto diagonal = rasterize(scene, diagonal_step);
    CHECK(shade(diagonal, 17.0625f, 11.0625f) < 100);
    CHECK(shade(diagonal, 17.0625f, 9.8125f) == 255);
    CHECK(shade(diagonal, 16.5625f, 10.5625f) < 100); // same straight diagonal edge
    scene.view = {3, 4, 33, 25};
    const auto crop = rasterize(scene, diagonal_step);
    for (int y = 4 * SAMPLES; y < 29 * SAMPLES; ++y)
        for (int x = 3 * SAMPLES; x < 36 * SAMPLES; ++x) {
            const float wx = (x + 0.5f) / SAMPLES, wy = (y + 0.5f) / SAMPLES;
            CHECK(shade(diagonal, wx, wy) == shade(crop, wx, wy));
        }
}

void canopy_and_weather() {
    const Rect view{0, 0, 64, 32};
    Geometry scene{view, {{{30, 15, 1, 1}, 0, 6, true}, {{30, 14, 3, 1}, 6, 6},
                          {{30, 15, 1, 2}, 6, 6}, {{32, 16, 1, 1}, 8, 8}}, {view}};
    const auto image = rasterize(scene, quantize(sun(1, 0, 3)));
    CHECK(shade(image, 30.0625f, 15.5f) < 100); // trunk joins its base to the canopy
    CHECK(shade(image, 25.5f, 15.5f) < 100 && shade(image, 25.5f, 14.5f) == 255);
    CHECK(shade(image, 21.5f, 14.5f) < 100 && shade(image, 23.5f, 14.5f) < 100);
    CHECK(shade(image, 22.5f, 16.5f) == 255); // canopy's notch remains clear
    CHECK(shade(image, 20.5f, 16.5f) < 100 && shade(image, 20.5f, 14.5f) == 255);
    CHECK(shade(image, 30.5f, 14.5f) == 255); // offset from the actual branches

    scene.casters = {{{40, 15, 1, 3}, 0, 2}};
    const auto low = rasterize(scene, quantize(sun(1, 0, 25)));
    const auto cloudy = rasterize(scene, quantize(sun(1, 0, 25, 0.5f)));
    // A connected wall casts the same shadow regardless of stamp order.
    const auto core = low.pixels[(15 * SAMPLES + 4) * view.w * SAMPLES + 17 * SAMPLES];
    CHECK((core & 255) > ((core >> 8) & 255) && ((core >> 8) & 255) > ((core >> 16) & 255));
    const int near = shade(low, 17.5f, 14.9375f);
    const int mid = shade(low, 17.5f, 14.8125f);
    const int far = shade(low, 17.5f, 14.6875f);
    CHECK(near < mid && mid < far && far < 255);
    auto joined = scene;
    joined.casters.push_back({{40, 17, 1, 2}, 0, 2});
    const auto joined_step = quantize(sun(1, 0.3f, 25));
    const auto forward = rasterize(joined, joined_step);
    std::reverse(joined.casters.begin(), joined.casters.end());
    CHECK(forward.pixels == rasterize(joined, joined_step).pixels);
    CHECK(shade(low, 39.5f, 14.9375f) == 255 && shade(low, 17.5f, 14.9375f) < 255);
    CHECK(shade(low, 17.5f, 14.5625f) == 255 && shade(cloudy, 17.5f, 14.5625f) < 255);
    CHECK(shade(cloudy, 17.5f, 15.5f) > shade(low, 17.5f, 15.5f));
    CHECK(shade(cloudy, 17.5f, 14.5625f) > shade(cloudy, 17.5f, 15.5f));
    CHECK(quantize(sun(1, 0.001f, 25.01f)) == quantize(sun(1, 0, 25)));

    // A caster outside the view can still project into it. Near the horizon
    // even a tall caster stops at the configured reach, plus its penumbra.
    scene.view = {0, 0, 18, 32};
    scene.receivers = {scene.view};
    scene.casters = {{{40, 15, 1, 3}, 0, 2 * MAX_LEVELS}};
    const auto capped = rasterize(scene, quantize(sun(1, 0, 25)));
    CHECK(shade(capped, 8.0625f, 15.5f) < 100 && shade(capped, 7.125f, 15.5f) == 255);
    for (const auto &missing : {sky::sample(0), sky::sample(summer, {sky::WeatherKind::Cloudy, 1}, 7, 0.5),
                                sky::sample(summer, {sky::WeatherKind::Rain}, 7, 0.5),
                                sky::sample(summer, {sky::WeatherKind::Fog}, 7, 0.5)})
        CHECK(rasterize(scene, quantize(missing)).pixels.empty());
}

constexpr std::array<Habit, 7> habits{Habit::Broad, Habit::Columnar, Habit::Conifer,
    Habit::Spreading, Habit::Palm, Habit::Bare, Habit::Mushroom};

void tree_habits() {
    const Rect view{0, 0, 24, 24};
    const auto step = quantize(sun(1, 0, 1));
    const auto cast = [&](Tree tree, const Rect &area) {
        return rasterize({area, {}, {area}, {tree}}, step);
    };
    const auto dark = [](const Image &image) {
        return std::count_if(image.pixels.begin(), image.pixels.end(),
                             [](std::uint32_t p) { return (p & 255) < 220; });
    };
    std::vector<Image> images;
    for (const Habit habit : habits) {
        const Tree tree{12, 12, 2, 3, habit};
        images.push_back(cast(tree, view));
        const auto &image = images.back();
        CHECK(dark(image) > 100);
        CHECK(image.pixels == cast(tree, view).pixels);
        // Soft edged, short, and never darker than a crown or trunk should be.
        for (int y = 0; y < view.h * SAMPLES; ++y)
            for (int x = 0; x < view.w * SAMPLES; ++x) {
                const float wx = (x + 0.5f) / SAMPLES, wy = (y + 0.5f) / SAMPLES;
                const int level = shade(image, wx, wy);
                CHECK(level >= 255 - static_cast<int>(0.65f * step.opacity));
                if (std::hypot(wx - 12.5f, wy - 12.5f) > 10)
                    CHECK(level == 255);
            }
        // Scrolling must not change the shape, even with the tree off screen.
        const Rect crop{9, 7, 11, 13};
        const auto cropped = cast(tree, crop);
        for (int y = crop.y * SAMPLES; y < (crop.y + crop.h) * SAMPLES; ++y)
            for (int x = crop.x * SAMPLES; x < (crop.x + crop.w) * SAMPLES; ++x) {
                const float wx = (x + 0.5f) / SAMPLES, wy = (y + 0.5f) / SAMPLES;
                CHECK(shade(image, wx, wy) == shade(cropped, wx, wy));
            }
        // Neighbouring trees of one species differ.
        const auto other = cast({13, 12, 2, 3, habit}, {1, 0, 24, 24});
        CHECK(image.pixels != other.pixels);
    }
    for (std::size_t i = 0; i < images.size(); ++i)
        for (std::size_t j = i + 1; j < images.size(); ++j)
            CHECK(images[i].pixels != images[j].pixels);
    CHECK(dark(images[5]) < dark(images[0]) / 2 + dark(images[0]) / 8); // bare is sparse
    CHECK(dark(images[1]) < dark(images[0]));                           // columnar is narrow
    CHECK(!(Tree{1, 1, 1, 1, Habit::Bare} == Tree{1, 1, 1, 1})); // leaf fall redraws
}

void pan_equivalence() {
    Geometry scene{{-5, 7, 42, 36}, {}, {}};
    for (int i = 0; i < 80; ++i)
        scene.trees.push_back({i % 10 * 4, i / 10 * 5, 2.6f, i % 8, habits[i % habits.size()]});
    TreeLayer cache;
    Step step = quantize(sun(1, 0.54f, 2));
    const auto compare = [&](Rect view) {
        scene.view = view;
        scene.receivers = {view};
        CHECK(rasterize(scene, step, &cache).pixels == rasterize(scene, step).pixels);
    };
    compare(scene.view);
    compare({-4, 6, 42, 36});
    scene.casters.push_back({{10, 10, 2, 5}, 0, 6});
    scene.trees.push_back({-100, -100, 2, 5});
    compare({-7, -2, 51, 42});
    compare({0, 0, 30, 30});
    scene.trees[23].habit = Habit::Bare;
    scene.trees[23].radius = 1;
    compare(scene.view);
    scene.trees.erase(scene.trees.begin() + 43);
    compare({-1, 3, 36, 31});
    step.bearing += 60;
    compare(scene.view);
    compare({150, -50, 15, 20});
}

void pan_timing() {
    TreeLayer cache;
    Geometry scene{{0, 0, 200, 120}, {}, {}};
    for (int y = 2; y < 120; y += 5)
        for (int x = 2; x < 200; x += 5)
            scene.trees.push_back({x, y, 1.6f, 3, habits[(x / 5 + y / 5 * 3) % habits.size()]});
    const Step step = quantize(sun(1, 0.54f, 2));
    std::array<double, 21> ms{};
    for (size_t i = 0; i < ms.size(); ++i) {
        scene.view.x = static_cast<int>(i % 2);
        scene.receivers = {scene.view};
        const auto start = std::chrono::steady_clock::now();
        const auto image = rasterize(scene, step, &cache);
        ms[i] = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        CHECK(!image.pixels.empty());
    }
    std::sort(ms.begin(), ms.end());
    std::printf("960 mixed trees one-tile pan: %.3f ms median\n", ms[ms.size() / 2]);
}

void tree_timing() {
    constexpr Rect view{0, 0, 200, 120};
    for (const bool mixed : {false, true}) {
        Geometry scene{view, {}, {view}};
        for (int y = 2; y < view.h; y += 5)
            for (int x = 2; x < view.w; x += 5)
                scene.trees.push_back({x, y, 1.6f, 3,
                    mixed ? habits[(x / 5 + y / 5 * 3) % habits.size()] : Habit::Broad});
        std::array<double, 21> ms{};
        for (double &elapsed : ms) {
            const auto start = std::chrono::steady_clock::now();
            const auto image = rasterize(scene, quantize(sun(1, 0.54f, 2)));
            elapsed = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start).count();
            CHECK(!image.pixels.empty());
        }
        std::sort(ms.begin(), ms.end());
        std::printf("%zu %s trees: %.3f ms median\n", scene.trees.size(),
                    mixed ? "mixed" : "broad", ms[ms.size() / 2]);
    }
}

template<int zoom>
void mask_preview(const Image &image, const char *path, bool tree_grid) {
    const int width = image.view.w * SAMPLES * zoom, height = image.view.h * SAMPLES * zoom;
    const int stride = (3 * width + 3) & ~3;
    std::vector<unsigned char> bytes(54 + stride * height, 0);
    const auto field = [&](int index, unsigned value) {
        for (int i = 0; i < 4; ++i)
            bytes[index + i] = static_cast<unsigned char>(value >> (8 * i));
    };
    bytes[0] = 'B'; bytes[1] = 'M';
    field(2, static_cast<unsigned>(bytes.size()));
    field(10, 54); field(14, 40); field(18, width); field(22, height);
    bytes[26] = 1; bytes[28] = 24;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const int level = shade(image, (x + 0.5f) / (SAMPLES * zoom), (y + 0.5f) / (SAMPLES * zoom));
            const int i = 54 + (height - 1 - y) * stride + 3 * x;
            const bool line = tree_grid && x % (8 * SAMPLES * zoom) == 0;
            bytes[i] = static_cast<unsigned char>(line ? 0 : 110 * level / 255);
            bytes[i + 1] = static_cast<unsigned char>(line ? 0 : 170 * level / 255);
            bytes[i + 2] = static_cast<unsigned char>(line ? 0 : 140 * level / 255);
        }
    std::ofstream bmp(path, std::ios::binary);
    bmp.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    bmp.close();
    CHECK(bmp.good());
}

// One column per habit, three trees of each, under a morning sun.
void tree_preview() {
    constexpr Rect map{0, 0, 56, 24};
    Geometry scene{map, {}, {map}};
    for (std::size_t i = 0; i < habits.size(); ++i)
        for (int row = 0; row < 3; ++row)
            scene.trees.push_back({static_cast<int>(i) * 8 + 2, row * 8 + 3, 2.2f, 3, habits[i]});
    const auto image = rasterize(scene, quantize(sun(-1, -0.4f, 1.2f)));
    mask_preview<3>(image, "tree_shapes.bmp", true);
}

void river_corner() {
    // The bank steps one tile east at y=3. Noon projects that step
    // exactly one tile north into the water seen from the level above.
    Geometry scene{{0, 0, 6, 5}, {}, {}};
    scene.lower.push_back({{{{0, 0, 2, 3}, 0, 2}, {{0, 3, 3, 2}, 0, 2}},
                           {{2, 0, 4, 3}, {3, 3, 3, 2}}});
    const auto noon = quantize(sun(0, 1, 1));
    const auto before = rasterize(scene, noon);
    mask_preview<6>(before, "river_before.bmp", false);
    scene.lower[0].water = scene.lower[0].receivers;
    const auto after = rasterize(scene, noon);
    mask_preview<6>(after, "river_after.bmp", false);
    const float half = 0.5f / SAMPLES;
    CHECK(shade(before, 3 - half, 2.5f) < 110 && shade(before, 3 + half, 2.5f) == 255);
    const int center = shade(after, 2.5f, 2.5f);
    CHECK(std::abs((255 - center) - 0.4f * (255 - shade(before, 2.5f, 2.5f))) <= 1);
    CHECK(shade(after, 3 - half, 2.5f) > center && shade(after, 3 + half, 2.5f) < 255);
    CHECK(shade(after, 2.5f, 2 + half) > center && shade(after, 2.5f, 2 - half) < 255);
    CHECK(shade(after, 3.5f, 2.5f) == 255);
}

void add_tree(Geometry &scene, int x, int y, int height, bool broad) {
    scene.casters.push_back({{x, y, 1, 1}, 0, height, true});
    scene.casters.push_back({{x - 1, y, 3, 1}, height, height});
    scene.casters.push_back({{x, y - 1, 1, 3}, height, height});
    scene.casters.push_back({{x - 1, y - 1, 1, 1}, height, height});
    if (broad) {
        scene.casters.push_back({{x - 2, y - 1, 1, 2}, height, height});
        scene.casters.push_back({{x + 1, y - 1, 1, 2}, height, height});
        scene.casters.push_back({{x, y - 2, 2, 1}, height, height});
    }
}

void timing() {
    constexpr Rect view{0, 0, 200, 120};
    constexpr Rect expanded{-HALO, -HALO, view.w + 2 * HALO, view.h + 2 * HALO};
    for (const bool dense : {false, true}) {
        Geometry scene{view, {}, {view}};
        std::vector<std::uint8_t> walls(expanded.w * expanded.h);
        const int spacing = dense ? 13 : 25;
        for (int y = 0; y < expanded.h; ++y)
            for (int x = 0; x < expanded.w; ++x) {
                if ((x % spacing == 0 && y % spacing != 6) || (y % spacing == 0 && x % spacing != 6))
                    walls[y * expanded.w + x] = dense ? 3 : 1;
                if (x % spacing == 8 && y % spacing == 8)
                    add_tree(scene, x + expanded.x, y + expanded.y, (x % 2) + 5, dense);
            }
        rectangles(expanded, walls, [&](const Rect &r, std::uint8_t height) {
            scene.casters.push_back({r, 0, 2 * height});
        });
        for (const float run : {2.0f, 7.0f, 16.0f}) {
            const auto step = quantize(sun(1, 0.54f, run));
            std::array<double, 61> ms{};
            for (double &elapsed : ms) {
                const auto start = std::chrono::steady_clock::now();
                const auto image = rasterize(scene, step);
                elapsed = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - start).count();
                CHECK(image.pixels.size() == view.w * view.h * SAMPLES * SAMPLES);
                CHECK(std::any_of(image.pixels.begin(), image.pixels.end(),
                                  [](std::uint32_t pixel) { return pixel != 0xffffffffu; }));
            }
            std::sort(ms.begin(), ms.end());
            std::printf("sun raster %dx%d, %zu casters, %.0f tiles/z: %.3f ms median, %.3f ms p95, %.3f ms max\n",
                        view.w, view.h, scene.casters.size(), static_cast<double>(run),
                        ms[ms.size() / 2], ms[57], ms.back());
        }
    }
}

void preview() {
    constexpr Rect map{0, 0, 60, 35};
    const std::vector<Rect> walls{{16, 8, 1, 3}, {32, 7, 1, 6}, {33, 12, 5, 1}, {39, 22, 7, 7}};
    const std::array<Rect, 2> trees{{{16, 25, 1, 1}, {27, 18, 1, 1}}};
    Geometry scene{map, {}, {}};
    std::vector<std::uint8_t> ground(map.w * map.h, 1);
    for (const auto &r : walls) {
        scene.casters.push_back({r, 0, r.w >= 6 ? 5 : 2});
        for (int y = r.y; y < r.y + r.h; ++y)
            for (int x = r.x; x < r.x + r.w; ++x)
                ground[y * map.w + x] = 0;
    }
    rectangles(map, ground, [&](const Rect &r, std::uint8_t) { scene.receivers.push_back(r); });
    add_tree(scene, trees[0].x, trees[0].y, 6, true);
    add_tree(scene, trees[1].x, trees[1].y, 5, false);

    constexpr int header = 28, gap = 4;
    constexpr int panel_w = map.w * SAMPLES, panel_h = map.h * SAMPLES;
    constexpr int width = 3 * panel_w + 2 * gap, height = panel_h + header;
    constexpr int stride = (3 * width + 3) & ~3;
    std::vector<unsigned char> bytes(54 + stride * height, 0);
    const auto field = [&](int index, unsigned value) {
        for (int i = 0; i < 4; ++i)
            bytes[index + i] = static_cast<unsigned char>(value >> (8 * i));
    };
    bytes[0] = 'B'; bytes[1] = 'M';
    field(2, static_cast<unsigned>(bytes.size()));
    field(10, 54); field(14, 40); field(18, width); field(22, height);
    bytes[26] = 1; bytes[28] = 24;
    const auto pixel = [&](int x, int y, int r, int g, int b) {
        const int i = 54 + (height - 1 - y) * stride + 3 * x;
        bytes[i] = static_cast<unsigned char>(b);
        bytes[i + 1] = static_cast<unsigned char>(g);
        bytes[i + 2] = static_cast<unsigned char>(r);
    };
    constexpr const char *labels[] = {"MORNING", "NOON", "EVENING"};
    constexpr const char *letters = "EGIMNORV";
    constexpr std::array<std::array<unsigned, 7>, 8> glyphs{{
        {{31, 16, 16, 30, 16, 16, 31}}, {{14, 17, 16, 23, 17, 17, 15}},
        {{31, 4, 4, 4, 4, 4, 31}}, {{17, 27, 21, 21, 17, 17, 17}},
        {{17, 25, 21, 19, 17, 17, 17}}, {{14, 17, 17, 17, 17, 17, 14}},
        {{30, 17, 17, 30, 20, 18, 17}}, {{17, 17, 17, 17, 17, 10, 4}}
    }};
    for (int p = 0; p < 3; ++p) {
        const auto state = sky::sample(summer, {}, 7, phases[p]);
        const auto image = rasterize(scene, quantize(state));
        const int offset = p * (panel_w + gap);
        for (int y = 0; y < panel_h; ++y) {
            for (int x = 0; x < panel_w; ++x) {
                const int tx = x / SAMPLES, ty = y / SAMPLES;
                const int variation = (tx * 103 + ty * 73 + tx * ty * 113) % 22;
                const int speck = ((x * 113 ^ y * 149) % 49 == 0) ? 14 : 0;
                int r = 100 + variation + speck, g = 134 + variation + speck, b = 91 + variation;
                for (const auto &wall : walls) {
                    if (tx < wall.x || tx >= wall.x + wall.w || ty < wall.y || ty >= wall.y + wall.h)
                        continue;
                    const int edge = x % SAMPLES == 0 || y % SAMPLES == 0 ? -17 : 0;
                    r = 176 + edge + variation; g = 168 + edge + variation; b = 155 + edge + variation;
                    if (wall.w >= 6 && ty > wall.y && ty < wall.y + wall.h - 1) {
                        r = 157 + edge + variation; g = 100 + edge + variation; b = 70 + edge + variation;
                    }
                }
                const float wx = (x + 0.5f) / SAMPLES, wy = (y + 0.5f) / SAMPLES;
                int level = shade(image, wx, wy);
                for (const auto &tree : trees) {
                    const float dx = wx - (tree.x + 0.5f), dy = wy - (tree.y + 0.5f);
                    if (dx * dx + dy * dy < 0.64f) {
                        level = 255;
                        const int lit = dx + dy > 0 ? 12 : 0;
                        r = 45 + variation + lit; g = 90 + variation + lit; b = 39 + variation;
                    }
                }
                pixel(offset + x, header + y, static_cast<int>(r * level * state.color.r / 255),
                      static_cast<int>(g * level * state.color.g / 255),
                      static_cast<int>(b * level * state.color.b / 255));
            }
        }
        for (int y = 0; y < header; ++y)
            for (int x = 0; x < panel_w; ++x)
                pixel(offset + x, y, 29, 36, 31);
        int x = offset + 12;
        for (const char *label = labels[p]; *label; ++label, x += 12) {
            const auto &glyph = glyphs[std::find(letters, letters + 8, *label) - letters];
            for (int row = 0; row < 14; ++row)
                for (int col = 0; col < 10; ++col)
                    if (glyph[row / 2] & (16u >> (col / 2)))
                        pixel(x + col, 7 + row, 240, 238, 216);
        }
    }
    std::ofstream bmp("sun_preview.bmp", std::ios::binary);
    bmp.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    bmp.close();
    CHECK(bmp.good());
}

// Ground seen below the viewed level is shaded by what stands on it, and by
// nothing from another level's list.
void lower_ground() {
    const Rect view{0, 0, 42, 36};
    Geometry scene{view, {}, {{0, 0, 20, 36}}};
    scene.lower.push_back({{{{30, 14, 1, 3}, 0, 2}}, {{20, 0, 10, 36}, {31, 0, 11, 36}}});
    const Step west = quantize(sun(1, 0, 8));
    const auto image = rasterize(scene, west);
    CHECK(shade(image, 29.9375f, 15.5f) < 100);
    CHECK(shade(image, 19.5f, 15.5f) == 255); // the shadow stops on its own ground
    CHECK(shade(image, 10.5f, 15.5f) == 255);

    scene.casters = {{{10, 14, 1, 3}, 0, 2}};
    const auto both = rasterize(scene, west);
    CHECK(shade(both, 9.9375f, 15.5f) < 100 && shade(both, 29.9375f, 15.5f) < 100);

    Geometry other = scene;
    CHECK(other == scene);
    other.lower[0].casters.clear();
    CHECK(!(other == scene));

    scene.casters.clear();
    scene.lower[0].casters.clear();
    scene.lower[0].trees = {{25, 15, 1.5f, 3}};
    CHECK(shade(rasterize(scene, west), 25.5f, 15.5f) < 255);

    // A ramp at the foot of a wall is darkened, not blacked out.
    scene.lower[0].trees.clear();
    scene.lower[0].casters = {{{30, 14, 1, 3}, 0, 2}};
    scene.lower[0].slopes = {{29, 15, 1, 1}};
    const auto ramp = rasterize(scene, west);
    CHECK(shade(ramp, 29.9375f, 15.5f) > 160 && shade(ramp, 29.9375f, 15.5f) < 255);
    CHECK(shade(ramp, 28.5f, 15.5f) < 100);
}

} // namespace

int main() {
    settings_compatibility();
    night_light();
    moon_phases();
    adventure_day();
    cycle();
    seasons();
    blinking_weather();
    weather_and_spill();
    shadow_shapes();
    canopy_and_weather();
    tree_habits();
    lower_ground();
    river_corner();
    timing();
    tree_timing();
    pan_equivalence();
    pan_timing();
    preview();
    tree_preview();
    if (failures)
        std::printf("%d check(s) failed\n", failures);
    else
        std::printf("all sky tests passed\n");
    return failures ? 1 : 0;
}

