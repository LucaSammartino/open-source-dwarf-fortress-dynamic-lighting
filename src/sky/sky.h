// df-lighting: time, weather and sky colour. No DFHack includes.
#pragma once

#include "light.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace sky {

constexpr int TICKS_PER_DAY = 1200;
constexpr int TICKS_PER_SEASON = 100800;
constexpr int TICKS_PER_YEAR = 4 * TICKS_PER_SEASON;
constexpr double DEFAULT_CYCLE_DAYS = 7;
constexpr float DEFAULT_MOONLIGHT = 0.38f; // outdoor light strength at night
constexpr int MOON_PHASES = 28; // DF world_data->moon_phase: 0..27, 0 full, 14 new

enum class WeatherKind { Clear, Cloudy, Rain, Snow, Fog };

inline const char *weather_name(WeatherKind kind) {
    switch (kind) {
    case WeatherKind::Clear: return "clear";
    case WeatherKind::Cloudy: return "cloudy";
    case WeatherKind::Rain: return "rain";
    case WeatherKind::Snow: return "snow";
    case WeatherKind::Fog: return "fog";
    }
    return "unknown";
}

struct Weather {
    WeatherKind kind = WeatherKind::Clear;
    float coverage = 0; // Cloudy only, from 0 (clear) to 1 (overcast)
};

struct State {
    // Unit horizontal direction toward the sun, east = +x and south = +y.
    // Elevation is in radians, positive when the sun is above the horizon.
    float sun_x, sun_y, elevation;
    light::Rgb color;
    float strength;
    float shadow_strength; // fraction of sky light a fully opaque shadow takes away
    float shadow_diffuse;  // cloud cover used to widen the penumbra
};

namespace detail {

constexpr double PI = 3.14159265358979323846;

inline float smooth(float low, float high, float value) {
    const float t = std::clamp((value - low) / (high - low), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline light::Rgb mix(const light::Rgb &a, const light::Rgb &b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

} // namespace detail

// Adventure mode plays out single days: its calendar moves one game day per
// 24 hours of the adventurer's time, so a longer cycle would leave the sun
// standing still for a week of them. Fortress days flash by, hence the setting.
inline double cycle_length(bool adventure, double configured_days) {
    return adventure ? 1.0 : configured_days;
}

// Smooth lunar fullness in [0, 1] for DF's moon_phase (0..27; 27 and 0 full,
// 14 new).
inline float moon_fullness(int phase) {
    const int step = ((phase % MOON_PHASES) + MOON_PHASES) % MOON_PHASES;
    return static_cast<float>(0.5 * (1.0 + std::cos(2.0 * detail::PI * step / MOON_PHASES)));
}

// Effective outdoor night brightness in [0, 1]. `night` is the average
// (half-moon) level; full moon raises it and new moon lowers it, while 0 and 1
// stay fixed.
inline float moonlight(float night, std::optional<int> phase, bool enabled = true) {
    const float base = std::isfinite(night) ? std::clamp(night, 0.0f, 1.0f) : DEFAULT_MOONLIGHT;
    if (!enabled || !phase)
        return base;
    const float f = moon_fullness(*phase);
    return base + (f - 0.5f) * 0.6f * std::min(base, 1.0f - base);
}

// Tick zero is spring midnight. Pass an absolute calendar tick to keep cycles
// that do not divide the year aligned across a rollover. The season always
// comes from the tick within the year, independent of the chosen cycle length.
inline State sample(std::int64_t tick, Weather weather = {},
                    double cycle_days = DEFAULT_CYCLE_DAYS,
                    std::optional<double> phase_override = std::nullopt,
                    float moonlight = DEFAULT_MOONLIGHT) {
    double cycle_ticks = cycle_days * TICKS_PER_DAY;
    if (!std::isfinite(cycle_ticks) || cycle_ticks < 1)
        cycle_ticks = DEFAULT_CYCLE_DAYS * TICKS_PER_DAY;
    double phase = phase_override ? std::fmod(*phase_override, 1.0) :
                   std::fmod(static_cast<double>(tick), cycle_ticks) / cycle_ticks;
    if (phase < 0)
        phase += 1;

    const double year_phase = static_cast<double>(tick % TICKS_PER_YEAR) / TICKS_PER_YEAR;
    // The seasonal curve peaks in midsummer and bottoms out in midwinter.
    const double summer = std::sin(2 * detail::PI * (year_phase - 0.125));
    const double day_fraction = 0.5 + summer * 0.125;
    const double sunrise = (1 - day_fraction) / 2;
    const double from_sunrise = phase < sunrise ? phase + 1 - sunrise : phase - sunrise;
    const double arc = detail::PI * (from_sunrise <= day_fraction ? from_sunrise / day_fraction :
                       1 + (from_sunrise - day_fraction) / (1 - day_fraction));
    const double horizon = std::cos(detail::PI * day_fraction);
    const double height = std::cos(2 * detail::PI * (phase - 0.5)) - horizon;
    const double noon_angle = (56 + 12 * summer) * detail::PI / 180;
    const float elevation = static_cast<float>(height >= 0 ? height * noon_angle / (1 - horizon) :
                                               height * (detail::PI / 3) / (1 + horizon));

    const float season = static_cast<float>((summer + 1) / 2);
    const light::Rgb noon = detail::mix({0.88f, 0.94f, 1}, {1, 0.98f, 0.88f}, season);
    const float warm = 1 - detail::smooth(0.0f, 0.45f, elevation);
    light::Rgb day = detail::mix(noon, {1, 0.67f, 0.40f}, warm);
    float brightness = 0.94f + 0.04f * season;
    float diffuse = 0;
    switch (weather.kind) {
    case WeatherKind::Clear:
        break;
    case WeatherKind::Cloudy: {
        const float cover = std::isnan(weather.coverage) ? 0.0f :
                            std::clamp(weather.coverage, 0.0f, 1.0f);
        day = detail::mix(day, {1, 1, 1}, cover * 0.75f);
        brightness *= 1 - 0.28f * cover;
        diffuse = cover;
        break;
    }
    case WeatherKind::Rain:
        day = detail::mix(day, {0.87f, 0.93f, 1}, 0.70f);
        brightness *= 0.52f;
        diffuse = 1;
        break;
    case WeatherKind::Snow:
        day = detail::mix(day, {0.86f, 0.95f, 1}, 0.80f);
        brightness = std::min(1.0f, brightness * 1.10f);
        diffuse = 0.90f;
        break;
    case WeatherKind::Fog:
        day = detail::mix(day, {0.95f, 0.97f, 1}, 0.85f);
        brightness *= 0.75f;
        diffuse = 1;
        break;
    }

    brightness = std::max(brightness, moonlight); // no weather is darker than the night
    const float day_t = detail::smooth(-0.15f, 0.52f, elevation);
    return {static_cast<float>(std::cos(arc)), static_cast<float>(std::sin(arc)), elevation,
            detail::mix({0.40f, 0.59f, 1}, day, detail::smooth(-0.16f, 0.10f, elevation)),
            moonlight * (1.0f - day_t) + brightness * day_t,
            0.68f * (1 - diffuse) * detail::smooth(0.0f, 0.06f, elevation),
            diffuse};
}

inline light::Rgb outdoor_color(const State &state) {
    return light::scaled(state.color, state.strength);
}

// Use for a daylight emitter at an entrance, with outdoor_color() at its source.
// The existing light solver supplies the distance falloff and line of sight.
inline light::Emitter spill_daylight(const light::Rgb &color) {
    light::Emitter emitter = light::daylight();
    emitter.color.r *= color.r;
    emitter.color.g *= color.g;
    emitter.color.b *= color.b;
    return emitter;
}

} // namespace sky
