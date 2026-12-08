#pragma once

#include "fixtures.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string_view>

namespace gameplay {

constexpr int TICKS_PER_DAY = 1200;
constexpr int TICKS_PER_YEAR = 336 * TICKS_PER_DAY;
constexpr int DEFAULT_BURN_DAYS = 7;
constexpr int DARK_VISION = 10000;
constexpr float DARK_LIMIT = 0.35f;

inline std::int64_t game_tick(int year, int year_tick) {
    return static_cast<std::int64_t>(year) * TICKS_PER_YEAR + year_tick;
}

// Fixed 06:00 to 18:00 daylight for the fortress clock.
inline bool is_night(int year_tick) {
    const int tick = year_tick % TICKS_PER_DAY;
    return tick < TICKS_PER_DAY / 4 || tick >= 3 * TICKS_PER_DAY / 4;
}

enum class BurnPhase { Lit, BurnedOut, NeedsFuel };

inline BurnPhase burn_phase(std::int64_t now, std::int64_t last_lit, int days,
                            std::optional<std::int64_t> burned_at = std::nullopt) {
    if (days <= 0)
        return BurnPhase::Lit;
    if (burned_at)
        return now - *burned_at < TICKS_PER_DAY ? BurnPhase::BurnedOut : BurnPhase::NeedsFuel;
    const auto lifetime = static_cast<std::int64_t>(days) * TICKS_PER_DAY;
    return now - last_lit < lifetime ? BurnPhase::Lit : BurnPhase::BurnedOut;
}

struct WallOffset { int dx, dy; };

inline WallOffset wall_offset(fixtures::Kind kind) {
    switch (kind) {
    case fixtures::WALL_N: return {0, -1};
    case fixtures::WALL_S: return {0, 1};
    case fixtures::WALL_E: return {1, 0};
    case fixtures::WALL_W: return {-1, 0};
    default: return {0, 0};
    }
}

inline bool is_torch(fixtures::Kind kind) {
    return kind == fixtures::STAND || (kind >= fixtures::WALL_N && kind <= fixtures::WALL_W);
}

inline bool visitor_eligible(bool visiting, bool sentient, bool citizen, bool hostile,
                             bool dwarf, int low_light_vision) {
    return visiting && sentient && !citizen && !hostile && !dwarf && low_light_vision < DARK_VISION;
}

inline bool visitor_location(bool outside, bool subterranean, bool night) {
    return outside ? night : subterranean;
}

inline bool visitor_needs_light(bool outside, const light::Rgb &direct) {
    return outside || std::max({direct.r, direct.g, direct.b}) < DARK_LIMIT;
}

inline bool workshop_job_active(bool working, bool suspended, bool construction, int timer) {
    return working && !suspended && !construction && timer >= 0;
}

enum class Heat { None, Fire, Magma };

inline Heat creature_heat(std::string_view id) {
    if (id == "IMP_FIRE" || id == "ELEMENTMAN_FIRE" || id == "SNAKE_FIRE")
        return Heat::Fire;
    if (id == "ELEMENTMAN_MAGMA")
        return Heat::Magma;
    return Heat::None;
}

inline Heat body_layer_heat(std::string_view token) {
    if (token == "FLAME")
        return Heat::Fire;
    if (token == "MAGMA")
        return Heat::Magma;
    return Heat::None;
}

inline light::Emitter creature_light(Heat heat, bool burning, bool generates_light, bool glows) {
    if (burning || heat == Heat::Fire)
        return light::fire();
    if (heat == Heat::Magma)
        return light::magma();
    if (generates_light)
        return {{0.45f, 0.65f, 0.28f}, 3, light::Source::Candle};
    if (glows)
        return {{0.42f, 0.30f, 0.18f}, 2, light::Source::Candle};
    return {};
}

inline light::Emitter workshop_light(bool magma) {
    return magma ? light::Emitter{{1.0f, 0.57f, 0.24f}, 7, light::Source::Candle}
                 : light::Emitter{{0.80f, 0.53f, 0.24f}, 5, light::Source::Candle};
}

inline light::Emitter visitor_light() { return light::torch(5); }

enum class Cloud { None, Smoke, Steam, Mist, Dust };

inline float water_transmission(int depth) {
    return 1.0f - 0.08f * std::clamp(depth, 0, 7);
}

// A density of 100 gives the full loss. Overlapping media multiply.
inline float cloud_transmission(Cloud cloud, int density) {
    float loss = 0.0f;
    switch (cloud) {
    case Cloud::None: break;
    case Cloud::Smoke: loss = 0.75f; break;
    case Cloud::Steam: loss = 0.45f; break;
    case Cloud::Mist: loss = 0.30f; break;
    case Cloud::Dust: loss = 0.60f; break;
    }
    return 1.0f - loss * (std::clamp(density, 0, 100) / 100.0f);
}

} // namespace gameplay
