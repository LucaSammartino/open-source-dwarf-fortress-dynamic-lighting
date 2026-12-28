#pragma once

#include "fixtures.h"
#include "sky.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace gameplay {

using sky::TICKS_PER_DAY;
using sky::TICKS_PER_YEAR;
constexpr int DEFAULT_BURN_DAYS = 7;
constexpr int DARK_VISION = 10000;
constexpr float DARK_LIMIT = 0.35f;
constexpr int DWARF_RADIUS = 4;

inline std::int64_t game_tick(int year, int year_tick) {
    return static_cast<std::int64_t>(year) * TICKS_PER_YEAR + year_tick;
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

using fixtures::wall_offset;

inline bool is_torch(fixtures::Kind kind) {
    return kind != fixtures::CAMPFIRE && fixtures::emitter(kind).source == light::Source::Torch;
}

inline bool visitor_eligible(bool visiting, bool sentient, bool citizen, bool hostile,
                             bool dwarf, int low_light_vision) {
    return visiting && sentient && !citizen && !hostile && !dwarf && low_light_vision < DARK_VISION;
}

inline bool dwarf_eligible(bool citizen, bool animal, bool hostile,
                           bool caged, bool chained, bool projectile) {
    return citizen && !animal && !hostile && !caged && !chained && !projectile;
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

// Other mods' workshops and furnaces have no common name for fire. What they do
// tells: a job that uses up fuel, or leaves ash or charcoal, burns something.
inline bool reaction_burns(bool uses_fuel, bool makes_ash, bool makes_charcoal) {
    return uses_fuel || makes_ash || makes_charcoal;
}

inline light::Emitter workshop_light(bool magma) {
    return magma ? light::Emitter{{1.0f, 0.57f, 0.24f}, 7, light::Source::Candle}
                 : light::Emitter{{0.80f, 0.53f, 0.24f}, 5, light::Source::Candle};
}

inline light::Emitter visitor_light() { return light::torch(5); }

inline light::Emitter dwarf_light() {
    return {{0.58f, 0.43f, 0.22f}, DWARF_RADIUS, light::Source::Dwarf};
}

struct UnitLight {
    std::size_t index = 0;
    bool outside = false;
    bool operator==(const UnitLight &o) const {
        return index == o.index && outside == o.outside;
    }
};

// Adds dim warm lights for fort citizens in darkness to a snapshot's cells and
// solved tile lighting. direct_at(index) returns the baseline direct light
// (without ambient or other dwarves) at that cell. Duplicate tiles are skipped.
template <typename DirectAt>
inline std::size_t apply_dwarf_lights(int w, int h, std::vector<light::Cell> &cells,
                                      std::vector<light::Rgb> &out,
                                      const std::vector<UnitLight> &dwarves,
                                      const DirectAt &direct_at) {
    if (dwarves.empty() || w <= 0 || h <= 0)
        return 0;
    const auto lamp = dwarf_light();
    std::vector<std::size_t> lit;
    lit.reserve(dwarves.size());
    for (const auto &dwarf : dwarves) {
        if (dwarf.index >= cells.size())
            continue;
        auto &cell = cells[dwarf.index];
        if (cell.hidden || cell.opaque || cell.emitter.radius >= lamp.radius)
            continue;
        if (!visitor_needs_light(dwarf.outside, direct_at(dwarf.index)))
            continue;
        cell.emitter = lamp;
        light::detail::brighten(out[dwarf.index], cell.pane.frame == light::Frame::None ?
                                lamp.color : cell.pane.filter(lamp.color), cell.transmission);
        lit.push_back(dwarf.index);
    }
    if (lit.empty())
        return 0;
    const light::detail::Grid g{w, h, cells};
    for (const std::size_t idx : lit) {
        const int x = static_cast<int>(idx % w);
        const int y = static_cast<int>(idx / w);
        light::detail::spread<true>(g, out, x, y, lamp, false, nullptr, nullptr);
    }
    return lit.size();
}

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
