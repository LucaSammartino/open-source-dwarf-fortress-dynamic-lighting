#include "gameplay_logic.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {

void check(bool condition, const char *message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

bool near(float actual, float expected) {
    return std::abs(actual - expected) < 0.0001f;
}

void test_clock_and_burnout() {
    using namespace gameplay;
    check(visitor_location(true, false, sky::sample(0).elevation <= 0), "Seasonal midnight");
    check(!visitor_location(true, false, sky::sample(0, {}, 7, 0.5).elevation <= 0),
          "A noon preview keeps outdoor visitors unlit");
    const auto lit = game_tick(249, TICKS_PER_YEAR - 20);
    const auto expiration = game_tick(250, 2 * TICKS_PER_DAY - 20);
    check(expiration - lit == 2 * TICKS_PER_DAY, "A torch ages across New Year");
    check(burn_phase(expiration, lit, 0) == BurnPhase::Lit, "Burnout defaults to disabled");
    check(burn_phase(expiration - 1, lit, 2) == BurnPhase::Lit, "A full lifetime is lit");
    check(burn_phase(expiration, lit, 2) == BurnPhase::BurnedOut, "Expiry makes a torch dark");
    check(burn_phase(expiration + TICKS_PER_DAY - 1, lit, 2, expiration) == BurnPhase::BurnedOut,
          "Refuelling waits for one full dark day");
    const auto refill = expiration + TICKS_PER_DAY;
    check(burn_phase(refill, lit, 2, expiration) == BurnPhase::NeedsFuel, "Dark torch can take fuel");
    check(burn_phase(refill, lit, 10, expiration) == BurnPhase::NeedsFuel,
          "Changing the lifetime does not relight a burned-out torch");
    check(burn_phase(refill, lit, 0, expiration) == BurnPhase::Lit,
          "Disabling the feature suppresses the burn state");
    check(burn_phase(refill, refill, 2) == BurnPhase::Lit, "Refuelling restarts the lifetime");
    check(burn_phase(lit - 1, lit, 2) == BurnPhase::Lit, "A clock rewind cannot expire a torch");
}

void test_visitors_and_walls() {
    using namespace gameplay;
    check(visitor_eligible(true, true, false, false, false, 0), "Sentient visitor can carry");
    check(!visitor_eligible(false, true, false, false, false, 0), "Non-visitors cannot carry");
    check(!visitor_eligible(true, false, false, false, false, 0), "Animals cannot carry");
    check(!visitor_eligible(true, true, true, false, false, 0), "Citizens cannot carry");
    check(!visitor_eligible(true, true, false, true, false, 0), "Hostiles cannot carry");
    check(!visitor_eligible(true, true, false, false, true, 0), "Dwarves cannot carry");
    check(!visitor_eligible(true, true, false, false, false, DARK_VISION),
          "A caste with full night vision cannot carry");
    check(visitor_eligible(true, true, false, false, false, DARK_VISION - 1),
          "Imperfect low-light vision can qualify");

    check(visitor_location(true, false, true), "Outside at night qualifies");
    check(!visitor_location(true, true, false), "A sunlit opening fails even if subterranean");
    check(visitor_location(false, true, false), "An indoor subterranean tile qualifies");
    check(!visitor_location(false, false, true), "A roofed surface tile fails the location gate");
    check(visitor_needs_light(false, {}), "A dark underground tile needs light");
    check(!visitor_needs_light(false, {0.0f, DARK_LIMIT, 0.0f}), "Sufficient direct light wins");

    const char *sides[] = {"N", "S", "E", "W"};
    const fixtures::WallOffset offsets[] = {{0, -1}, {0, 1}, {1, 0}, {-1, 0}};
    int slot = 4;
    for (std::string metal : {"", "COPPER_", "IRON_", "TIN_"}) {
        const std::string prefix = "DFL_" + metal;
        const auto standing = fixtures::from_code(metal.empty() ? "DFL_STAND_TORCH" : prefix + "TORCH");
        const auto lamp = fixtures::emitter(standing);
        check(is_torch(standing) && lamp.radius == light::STAND_TORCH_RADIUS &&
              lamp.dx == 0 && lamp.dy == 0, "Standing lights burn fuel at the tile centre");
        for (int i = 0; i < 4; ++i) {
            const auto kind = fixtures::from_code(prefix + "WALL_TORCH_" + sides[i]);
            check(is_torch(kind), "Every wall colour consumes replacement fuel");
            check(fixtures::INFO[kind].menu_order == slot++, "Wall colours group in N/S/E/W order");
            const auto wall = wall_offset(kind);
            check(wall.dx == offsets[i].dx && wall.dy == offsets[i].dy, "Correct supporting wall");
            const auto glow = fixtures::emitter(kind);
            check(glow.color == lamp.color && glow.radius == light::WALL_TORCH_RADIUS &&
                  near(glow.dx, wall.dx * fixtures::WALL_OFFSET) &&
                  near(glow.dy, wall.dy * fixtures::WALL_OFFSET), "Glow follows colour and mount");
        }
    }
    check(!is_torch(fixtures::IRON_CHANDELIER) && !is_torch(fixtures::KINDS),
          "Chandeliers and unrelated buildings do not consume fuel");
    const auto stand = wall_offset(fixtures::STAND);
    const auto chandelier = wall_offset(fixtures::CHANDELIER);
    check(stand.dx == 0 && stand.dy == 0 && chandelier.dx == 0 && chandelier.dy == 0,
          "Standing and hanging fixtures have no wall requirement");
    check(is_torch(fixtures::STAND) && is_torch(fixtures::WALL_W) && !is_torch(fixtures::CHANDELIER),
          "Only standing and wall torches burn out");
}

void test_emitters() {
    using namespace gameplay;
    check(creature_heat("IMP_FIRE") == Heat::Fire && creature_heat("ELEMENTMAN_FIRE") == Heat::Fire &&
              creature_heat("SNAKE_FIRE") == Heat::Fire, "Vanilla fire creature IDs");
    check(creature_heat("ELEMENTMAN_MAGMA") == Heat::Magma, "Vanilla magma man ID");
    check(creature_heat("MAGMA_CRAB") == Heat::None, "Habitat alone does not make a creature glow");
    check(body_layer_heat("FLAME") == Heat::Fire && body_layer_heat("MAGMA") == Heat::Magma &&
              body_layer_heat("SKIN") == Heat::None, "Fire and magma tissue layers emit");
    check(creature_light(Heat::None, false, false, false).radius == 0, "Ordinary creature is dark");
    check(creature_light(Heat::None, true, false, false) == light::fire(), "Burning creature emits fire");
    check(creature_light(Heat::Magma, false, false, false) == light::magma(), "Magma creature emits");
    check(creature_light(Heat::None, false, true, false).radius == 3, "Light-generating creature emits");
    check(creature_light(Heat::None, false, false, true).radius == 2, "Glow markings emit weak light");
    const auto forge = workshop_light(false);
    const auto magma = workshop_light(true);
    check(workshop_job_active(true, false, false, 0), "Work in progress keeps the furnace on");
    check(!workshop_job_active(false, false, false, 10) &&
              !workshop_job_active(true, true, false, 10) &&
              !workshop_job_active(true, false, true, 10) &&
              !workshop_job_active(true, false, false, -1),
          "Queued, suspended, construction and unstarted jobs keep it dark");
    check(magma.color.r > forge.color.r && magma.radius > forge.radius && magma.radius <= light::MAX_RADIUS,
          "Magma workshops glow more strongly and remain in the light margin");
    check(visitor_light().source == light::Source::Torch && visitor_light().radius < light::STAND_TORCH_RADIUS,
          "A carried torch uses the torch glow and has a shorter reach");
}

void test_media() {
    using namespace gameplay;
    check(near(water_transmission(-1), 1.0f) && near(water_transmission(0), 1.0f), "Dry tiles are clear");
    check(near(water_transmission(1), 0.92f), "Shallow water gently dims light");
    check(near(water_transmission(7), 0.44f) && near(water_transmission(8), 0.44f), "Deep water caps");
    check(near(cloud_transmission(Cloud::None, 100), 1.0f), "Unrelated flows do not dim light");
    check(near(cloud_transmission(Cloud::Smoke, 100), 0.25f), "Dense smoke transmission");
    check(near(cloud_transmission(Cloud::Steam, 100), 0.55f), "Dense steam transmission");
    check(near(cloud_transmission(Cloud::Mist, 100), 0.70f), "Dense mist transmission");
    check(near(cloud_transmission(Cloud::Dust, 100), 0.40f), "Dense dust transmission");
    check(near(cloud_transmission(Cloud::Smoke, 50), 0.625f), "Cloud loss scales with density");
    check(near(cloud_transmission(Cloud::Smoke, -1), 1.0f) &&
              near(cloud_transmission(Cloud::Smoke, 101), 0.25f), "Cloud density clamps to 0 through 100");
    check(near(water_transmission(7) * cloud_transmission(Cloud::Smoke, 100), 0.11f),
          "Overlapping water and smoke compound attenuation");
}

} // namespace

int main() {
    test_clock_and_burnout();
    test_visitors_and_walls();
    test_emitters();
    test_media();
    std::cout << "gameplay tests passed\n";
}
