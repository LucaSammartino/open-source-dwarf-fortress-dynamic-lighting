// The only references here live on the core thread. read_job returns an
// owning copy with no DF data pointers for the composition worker.
#pragma once

#include "df/coord.h"
#include "compose.h"
#include "fixtures.h"
#include "mod_lights.h"
#include "settings.h"

namespace df { struct building_workshopst; }

namespace map_reader {

struct View {
    int x = 0, y = 0, z = 0, w = 0, h = 0;
    bool operator==(const View &o) const {
        return x == o.x && y == o.y && z == o.z && w == o.w && h == o.h;
    }
};

struct TestLight {
    fixtures::Kind kind;
    df::coord pos;
};

struct Inputs {
    const settings::Values &config;
    const std::vector<TestLight> &test_lights;
    const mod_lights::Registry &mod_lights;
    std::optional<double> time_override;
    std::optional<int> moon_phase;
    std::optional<sky::Weather> weather_override;
    std::uint64_t epoch, input_revision;
    std::int64_t tick;
    bool glowing, water_ready, precip_ready, clouds_ready, outdoor_fog;
};

std::int64_t game_tick();
std::optional<int> moon_phase();
fixtures::Kind fixture_kind(const df::building_workshopst *building);
compose::Job read_job(const View &view, const Inputs &inputs);

} // namespace map_reader
