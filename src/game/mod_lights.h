// df-lighting: lights that other mods add through Lua. Plain C++, no DFHack
// includes. Core thread only.
#pragma once

#include "light.h"

#include <algorithm>
#include <map>
#include <string>

namespace mod_lights {

constexpr int MAX_RADIUS = 16; // a chandelier at the panel's largest size
constexpr int MAX_STRENGTH = 150;
constexpr std::size_t MAX_LIGHTS = 4096; // per mod

struct Light {
    int x = 0, y = 0, z = 0;
    light::Emitter emitter;
    bool operator==(const Light &o) const {
        return x == o.x && y == o.y && z == o.z && emitter == o.emitter;
    }
};

// The colour gives only the hue: its strongest channel counts as full, and
// strength (in percent) sets the brightness. Radius 0 means a value was invalid.
inline light::Emitter emitter(light::Rgb color, double strength, double radius, bool flicker) {
    const auto channel = [](float c) { return c >= 0 && c <= 1; };
    const float peak = std::max({color.r, color.g, color.b});
    if (!channel(color.r) || !channel(color.g) || !channel(color.b) || !(peak > 0) ||
        !(strength >= 1 && strength <= MAX_STRENGTH) || !(radius >= 1 && radius <= MAX_RADIUS))
        return {};
    return {light::scaled(color, static_cast<float>(strength) / 100.0f / peak),
            static_cast<int>(radius),
            flicker ? light::Source::Torch : light::Source::TintedCandle};
}

// Every light belongs to one mod, which can only change or remove its own.
class Registry {
    std::map<std::string, std::map<std::string, Light>> mods;

public:
    enum class Result { Unchanged, Changed, Full };

    Result set(const std::string &mod, const std::string &id, const Light &light) {
        auto &lights = mods[mod];
        const auto found = lights.find(id);
        if (found == lights.end()) {
            if (lights.size() >= MAX_LIGHTS)
                return Result::Full;
            lights.emplace(id, light);
            return Result::Changed;
        }
        if (found->second == light)
            return Result::Unchanged;
        found->second = light;
        return Result::Changed;
    }

    bool remove(const std::string &mod, const std::string &id) {
        const auto found = mods.find(mod);
        if (found == mods.end() || !found->second.erase(id))
            return false;
        if (found->second.empty())
            mods.erase(found);
        return true;
    }

    // Returns how many lights went out.
    std::size_t clear(const std::string &mod) {
        const auto found = mods.find(mod);
        if (found == mods.end())
            return 0;
        const auto count = found->second.size();
        mods.erase(found);
        return count;
    }

    void reset() { mods.clear(); }

    int largest_radius() const {
        int radius = 0;
        each([&](const Light &l) { radius = std::max(radius, l.emitter.radius); });
        return radius;
    }

    template <typename Visit>
    void each(const Visit &visit) const {
        for (const auto &mod : mods)
            for (const auto &entry : mod.second)
                visit(entry.second);
    }

    template <typename Visit>
    void each_mod(const Visit &visit) const {
        for (const auto &mod : mods)
            visit(mod.first, mod.second.size());
    }
};

// Several mods can light one tile: the larger light wins, then the brighter one,
// whatever order they were added in.
inline bool outshines(const light::Emitter &a, const light::Emitter &b) {
    const auto peak = [](const light::Rgb &c) { return std::max({c.r, c.g, c.b}); };
    return a.radius != b.radius ? a.radius > b.radius : peak(a.color) > peak(b.color);
}

} // namespace mod_lights
