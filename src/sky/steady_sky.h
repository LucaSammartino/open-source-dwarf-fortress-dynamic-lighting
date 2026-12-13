#pragma once

#include <cstdint>
#include <optional>

namespace sky {

struct RegionSky {
    int cumulus = 0, stratus = 0, front = 0;
    bool fog = false, cirrus = false;
};

// DF's regional mist can blink on for 10 ticks every 30 to 80 ticks.
// Require sustained fog and hold increases in cloud cover for 100 ticks.
// Pausing, scrolling and repeatedly sampling a tick must not advance time.
class WeatherHistory {
    static constexpr std::int64_t HOLD = 100;
    std::optional<std::uint64_t> seen_epoch;
    std::optional<std::int64_t> fog_since;
    std::int64_t last_tick = 0, cumulus_at = 0, stratus_at = 0;
    int cumulus = 0, stratus = 0;

public:
    RegionSky update(RegionSky raw, std::int64_t tick, std::uint64_t epoch) {
        const bool fresh = seen_epoch != epoch || tick < last_tick;
        seen_epoch = epoch;
        last_tick = tick;
        if (!raw.fog)
            fog_since.reset();
        else if (fresh)
            fog_since = tick - HOLD; // show a loaded save's fog immediately
        else if (!fog_since)
            fog_since = tick;
        const auto hold = [&](int value, int &held, std::int64_t &at) {
            if (fresh || value >= held || tick - at >= HOLD) {
                held = value;
                at = tick;
            }
            return held;
        };
        raw.cumulus = hold(raw.cumulus, cumulus, cumulus_at);
        raw.stratus = hold(raw.stratus, stratus, stratus_at);
        raw.fog = fog_since && tick - *fog_since >= HOLD;
        return raw;
    }
};

} // namespace sky
