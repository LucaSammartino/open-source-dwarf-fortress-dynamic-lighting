#include "conflicts.h"
#include "gameplay_logic.h"
#include "glow.h"
#include "glows.h"
#include "mod_lights.h"
#include "panel.h"
#include "weather_mods.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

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

void test_glows() {
    using namespace glows;
    check(luminous(true, false, false) && luminous(false, true, true) &&
          !luminous(false, true, false) && !luminous(false, false, true), "Deep ore and divine metal");
    check(visible_ghost(true, false, false, false, true) &&
          !visible_ghost(false, false, false, false, true) &&
          !visible_ghost(true, true, false, false, true) &&
          !visible_ghost(true, false, true, false, true) &&
          !visible_ghost(true, false, false, true, true) &&
          !visible_ghost(true, false, false, false, false), "Only revealed, visible ghosts");
    check(!symbol(0) && !symbol(32) && !symbol(255) && symbol(42), "Ignore blank glow symbols");
    const auto old = gameplay::creature_light(gameplay::Heat::None, false, false, true);
    const auto blue = tinted(old, 1, 1);
    check(blue.radius == old.radius && blue.source == light::Source::TintedCandle &&
          blue.color.b > blue.color.r && tinted(old, 0, 0) == old &&
          tinted(light::fire(), 1, 1) == light::fire() && tinted(light::magma(), 1, 1) == light::magma(),
          "Tint both lighting passes without changing heat");
    const auto red = ink(4, 1, GHOST);
    check(red.r > red.g && red.r == GHOST.b && ink(0, 0, GHOST) == GHOST &&
          ink(-1, 1, GHOST) == GHOST && ink(8, 0, GHOST) == GHOST, "Glow foreground and fallback");

    std::vector<light::Cell> cells(9);
    std::vector<light::Rgb> field(9);
    cells[4].hidden = true;
    glows::apply(3, 3, cells, {{1, 1, METAL}}, field);
    check(field == std::vector<light::Rgb>(9), "No hint of hidden metal");
    cells[4].hidden = false;
    cells[4].opaque = true;
    cells[1].hidden = cells[3].opaque = true;
    cells[5].emitter = light::fire();
    glows::apply(3, 3, cells, std::vector<Tile>(1000, {1, 1, METAL}), field);
    check(field[4] == METAL && field[7].b > 0 && field[7].b < METAL.b &&
          field[1].b == 0 && field[3].b == 0 && field[5].b == 0 && field[8].b == 0,
          "Only open neighbours and no stacking");
    for (auto emitter : {light::torch(7), light::fire(), light::magma(), light::chandelier(),
                         mod_lights::emitter({1,0,0}, 1, 1, false)}) {
        cells[4].emitter = emitter;
        field.assign(9, {});
        glows::apply(3, 3, cells, {{1, 1, GHOST}, {1, 1, BARRIER}}, field);
        check(field == std::vector<light::Rgb>(9), "Existing light wins even at radius one");
    }
}

void test_sheet_cover() {
    check(!LightCover{}.contains(0,0), "No click guard without a painted sheet");
    for (const auto &cover : {LightCover{101, {85,8,143,63}, {126,5,129,7}},
                              LightCover{101, {31,8,89,43}, {72,5,75,7}}}) {
        const auto &r = cover.body;
        check(cover.contains(r.left,r.top) && cover.contains(r.right,r.bottom) &&
              cover.contains(r.left+12,9) && cover.contains(r.left+38,12),
              "Both edges, tabs and Add new task are covered");
        check(cover.contains(cover.links.left,5) && cover.contains(cover.links.right,7),
              "Cover the stockpile link button");
        check(!cover.contains(r.left+8,6) && !cover.contains(cover.links.right+1,6) &&
              !cover.contains(cover.links.right+5,6) && !cover.contains(r.left-1,9) &&
              !cover.contains(r.right+1,9) && !cover.contains(r.left,r.bottom+1),
              "Leave the name, quill, removal and outside clicks alone");
    }
}

void test_controls() {
    using namespace fixtures;
    for (int k = 0; k < KINDS; ++k) {
        const auto kind = static_cast<Kind>(k);
        auto state = defaults(kind);
        const bool lamp = kind == CHANDELIER || kind == IRON_CHANDELIER;
        auto original = emitter(kind);
        if (lamp) { // chandeliers deliberately start amber, tinted like every other colour
            original.color = light::scaled(light::AMBER, 0.90f);
            original.source = light::Source::TintedCandle;
        }
        check(adjusted(kind, state) == original, "Default controls give the intended starting light");
        state.on = false;
        std::vector<light::Cell> cells(1);
        cells[0].emitter = adjusted(kind, state);
        check(!cells[0].emitter.radius && glow::build(1,1,cells,0,0).lights.empty() &&
              light::solve(1,1,cells,light::Rgb{})[0] == light::Rgb{}, "Off skips tile and glow lights");
    }
    check(!parse_controls(0,1,100,100,0) && !parse_controls(1,-1,100,100,1) &&
          !parse_controls(1,1,-1,100,1) && !parse_controls(1,1,100,100,9),
          "Reject unknown, incomplete and corrupt records");
    const char *metals[] = {"", "COPPER", "IRON", "TIN", "", "GOLD", "ZINC", "NICKEL", "SILVER"};
    for (int c=0; c<=8; ++c) {
        auto saved = parse_controls(1,0,70,130,c);
        check(saved && static_cast<int>(saved->colour)==c && !saved->on &&
              saved->intensity==70 && saved->size==130, "Version 1 old and new records round trip");
        const auto colour = static_cast<Colour>(c);
        check(std::string(METALS[c])==metals[c], "Each colour uses its own metal");
        check(needs_bar(Colour::Amber,colour)==(c!=0 && c!=4) &&
              !needs_bar(colour,colour) && !needs_bar(colour,Colour::Amber), "Colour costs and no refunds");
        check(needs_bar(colour,defaults(COPPER_TORCH).colour)==(c!=1), "Reset to metal requires payment");
        auto stand = adjusted(STAND,{true,100,100,colour});
        auto wall = adjusted(WALL_N,{true,100,100,colour});
        auto candle = adjusted(CHANDELIER,{true,100,100,colour});
        if (c!=4) check(stand.color==wall.color && candle.color==light::scaled(stand.color,0.90f) &&
              candle.source==light::Source::TintedCandle, "All colours tint walls and chandeliers equally");
    }
    auto low = parse_controls(1,0,1,22,2);
    auto high = parse_controls(1,1,199,999,3);
    check(low && !low->on && low->size == 40 && low->intensity == 10 &&
          low->colour == Colour::Blue && high && high->size == 200 && high->intensity == 150,
          "Clamp both slider ranges when loading");
    check(!needs_bar(Colour::Blue, Colour::Amber) && !needs_bar(Colour::Red, Colour::Red) &&
          needs_bar(Colour::Red, Colour::Blue) && needs_bar(Colour::Amber, defaults(COPPER_TORCH).colour),
          "Amber and unchanged colours are free. Reset cannot evade a bar charge");
    check(usable_bar(true,1,150) && !usable_bar(false,1,150) && !usable_bar(true,2,150) &&
          !usable_bar(true,1,149), "Require a whole, available, single bar");
    std::vector<light::Cell> cells(1);
    auto &e = cells[0].emitter;
    e = adjusted(WALL_W, *high);
    check(e.radius == 12 && e.dx == -WALL_OFFSET && near(e.color.r,1.5f) &&
          near(e.color.g,RED.g*1.5f), "Size and intensity preserve direction");
    check(defaults(CHANDELIER).colour == Colour::Amber && defaults(IRON_CHANDELIER).colour == Colour::Amber &&
          defaults(STAND).colour == Colour::Amber && defaults(CAMPFIRE).colour == Colour::Amber &&
          defaults(LANTERN).colour == Colour::Amber && !needs_bar(Colour::Green, defaults(CHANDELIER).colour) &&
          !needs_bar(Colour::Green, defaults(CAMPFIRE).colour) && !needs_bar(Colour::Blue, defaults(LANTERN).colour),
          "Torches, chandeliers, campfires and lanterns start amber, and resetting to amber is free");
    e = adjusted(CHANDELIER, *high);
    auto lamp = glow::build(1,1,cells,0,0).lights.at(0);
    check(lamp.candle && lamp.radius == 16 && near(lamp.intensity,0.9f) &&
          near(glow::animate(lamp,0).g,RED.g), "Tint chandelier without changing its animation");
    e = adjusted(CAMPFIRE, *high);
    lamp = glow::build(1,1,cells,0,0).lights.at(0);
    check(lamp.fire && !lamp.candle && lamp.radius == 18 && near(lamp.intensity,1.125f) &&
          near(glow::animate(lamp,0).r,RED.r), "Recolour and resize campfire while keeping flicker");
    e = adjusted(LANTERN, *high);
    lamp = glow::build(1,1,cells,0,0).lights.at(0);
    check(lamp.candle && !lamp.fire && lamp.radius == 16 && near(lamp.intensity,0.9f) &&
          near(glow::animate(lamp,0).g,RED.g), "Recolour and resize lantern while keeping steady glow");
    e = adjusted(STAND, {true,50,50,Colour::Amber});
    lamp = glow::build(1,1,cells,0,0).lights.at(0);
    check(lamp.radius == 4 && near(lamp.intensity,0.375f) && near(lamp.tint.g,0.66f),
          "Dim amber without changing its tint");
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
    check(!is_torch(fixtures::IRON_CHANDELIER) && !is_torch(fixtures::CAMPFIRE) &&
          !is_torch(fixtures::LANTERN) && !is_torch(fixtures::KINDS),
          "Chandeliers, campfires, lanterns and unrelated buildings do not consume fuel");
    const auto stand = wall_offset(fixtures::STAND);
    const auto chandelier = wall_offset(fixtures::CHANDELIER);
    const auto campfire = wall_offset(fixtures::CAMPFIRE);
    const auto lantern = wall_offset(fixtures::LANTERN);
    check(stand.dx == 0 && stand.dy == 0 && chandelier.dx == 0 && chandelier.dy == 0 &&
          campfire.dx == 0 && campfire.dy == 0 && lantern.dx == 0 && lantern.dy == 0,
          "Standing, hanging, campfire and lantern fixtures have no wall requirement");
    check(is_torch(fixtures::STAND) && is_torch(fixtures::WALL_W) && !is_torch(fixtures::CHANDELIER) &&
          !is_torch(fixtures::CAMPFIRE) && !is_torch(fixtures::LANTERN),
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
    const auto citizen = dwarf_light();
    check(citizen.source == light::Source::Dwarf && citizen.radius == DWARF_RADIUS &&
              citizen.radius < visitor_light().radius && citizen.color.r < visitor_light().color.r &&
              citizen.color.r > citizen.color.g && citizen.color.g > citizen.color.b && citizen.color.b > 0,
          "Citizen light is smaller, dimmer and warm");
}

void test_dwarves() {
    using namespace gameplay;
    check(dwarf_eligible(true, false, false, false, false, false), "Sane fort citizen qualifies");
    check(!dwarf_eligible(false, false, false, false, false, false), "Non-citizens do not qualify");
    check(!dwarf_eligible(true, true, false, false, false, false), "Animals do not qualify");
    check(!dwarf_eligible(true, false, true, false, false, false), "Hostile units do not qualify");
    check(!dwarf_eligible(true, false, false, true, false, false), "Caged units do not qualify");
    check(!dwarf_eligible(true, false, false, false, true, false), "Chained units do not qualify");
    check(!dwarf_eligible(true, false, false, false, false, true), "Projectiles do not qualify");

    const int w = 24, h = 5;
    std::vector<light::Cell> cells(w * h);
    cells[2 * w + 2].emitter = fixtures::emitter(fixtures::STAND); // lit area on the left
    cells[2 * w + 12].emitter = visitor_light(); // visitor torch in the middle
    cells[2 * w + 22].hidden = true;
    cells[2 * w + 23].opaque = true;
    cells[4 * w + 20].sky = true;
    cells[4 * w + 20].sky_color = {0.25f, 0.31f, 0.38f}; // night moonlight >= DARK_LIMIT
    cells[4 * w + 20].sky_spill = sky::spill_daylight(cells[4 * w + 20].sky_color);

    const auto direct = light::solve(w, h, cells, light::Rgb{});
    const light::Rgb ambient = light::ambient_color(0.25f);
    std::vector<light::Rgb> out = light::solve(w, h, cells, ambient);

    // Duplicate dwarves on one dark tile (18, 2), a neighbour (19, 2), one near a
    // fixture (4, 2), one on a visitor's tile (12, 2), one next to the visitor (14, 2),
    // one on hidden/opaque tiles, and one outdoors at night (20, 4).
    std::vector<UnitLight> dwarves{
        {2 * w + 4, false},
        {2 * w + 12, false},
        {2 * w + 14, false},
        {2 * w + 18, false},
        {2 * w + 18, false},
        {2 * w + 18, false},
        {2 * w + 19, false},
        {2 * w + 22, false},
        {2 * w + 23, false},
        {4 * w + 20, true},
    };
    const std::size_t placed = apply_dwarf_lights(w, h, cells, out, dwarves,
                                                  [&](std::size_t i) { return direct[i]; });
    check(placed == 3, "Only dark unique open tiles and outdoor-night tiles are lit");
    check(cells[2 * w + 4].emitter.radius == 0, "Fixture light keeps nearby citizen unlit");
    check(cells[2 * w + 12].emitter == visitor_light(), "Visitor torch wins on a shared tile");
    check(cells[2 * w + 14].emitter.radius == 0, "Visitor torch light keeps nearby citizen unlit");
    check(cells[2 * w + 18].emitter == dwarf_light() && cells[2 * w + 19].emitter == dwarf_light(),
          "Adjacent citizens in darkness both stay lit");
    check(near(out[2 * w + 18].r, dwarf_light().color.r) &&
              near(out[2 * w + 19].r, dwarf_light().color.r),
          "Crowded citizens do not wash out above the dim warm colour");
    check(cells[2 * w + 22].emitter.radius == 0 && cells[2 * w + 23].emitter.radius == 0,
          "Hidden and opaque tiles are skipped");
    check(cells[4 * w + 20].emitter == dwarf_light() && out[4 * w + 20].r > 0.5f,
          "Outdoor night citizen gets warm light over moonlight");
    // Radius is 4: reaches 4 tiles (18 - 4 = 14 already lit by visitor; check up to y=0, d=2, and x=18, d=4).
    std::vector<light::Cell> lone(11);
    std::vector<light::Rgb> lone_direct(11), lone_out(11, light::Rgb{});
    apply_dwarf_lights(11, 1, lone, lone_out, {{0, false}}, [&](std::size_t i) { return lone_direct[i]; });
    check(lone_out[DWARF_RADIUS].r > 0.0f && lone_out[DWARF_RADIUS + 1].r == 0.0f,
          "Citizen light stops at its radius");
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

void test_permissions() {
    const std::vector<int> wanted{7, 8, 9};
    std::vector<int> none, some{3, 8}, all{9, 7, 8, 1};
    check(fixtures::add_missing(none, wanted) == 3 && none == wanted, "A modded race gets every light");
    check(fixtures::add_missing(some, wanted) == 2 && some == std::vector<int>{3, 8, 7, 9},
          "A race keeps its own buildings and gets only what it lacks");
    check(fixtures::add_missing(all, wanted) == 0 && all == std::vector<int>{9, 7, 8, 1},
          "The vanilla dwarves are left alone");
    check(fixtures::add_missing(some, wanted) == 0, "A second run changes nothing");
    check(fixtures::add_missing(none, {}) == 0, "A world without the mod adds nothing");
}

void test_mod_lights() {
    using namespace mod_lights;
    const auto candle = emitter({0.5f, 0.25f, 0}, 60, 3, true);
    check(candle.radius == 3 && near(candle.color.r, 0.6f) && near(candle.color.g, 0.3f) &&
          candle.source == light::Source::Torch, "Colour is the hue, strength the brightness");
    check(emitter({0, 0, 1}, 100, 16, false).source == light::Source::TintedCandle, "Steady light");
    const float nan = std::nanf("");
    for (const auto &bad : {emitter({0, 0, 0}, 60, 3, true), emitter({2, 0, 0}, 60, 3, true),
                            emitter({1, -1, 0}, 60, 3, true), emitter({nan, 1, 0}, 60, 3, true),
                            emitter({1, 1, 1}, 0, 3, true), emitter({1, 1, 1}, 151, 3, true),
                            emitter({1, 1, 1}, nan, 3, true), emitter({1, 1, 1}, 60, 0, true),
                            emitter({1, 1, 1}, 60, 17, true), emitter({1, 1, 1}, 60, nan, true)})
        check(bad.radius == 0, "Invalid values give no light");

    using Result = Registry::Result;
    Registry lights;
    check(lights.largest_radius() == 0, "No lights, no extra border");
    check(lights.set("a", "1", {5, 6, 7, candle}) == Result::Changed, "Add");
    check(lights.set("a", "1", {5, 6, 7, candle}) == Result::Unchanged, "The same again is free");
    check(lights.set("a", "1", {5, 6, 8, candle}) == Result::Changed, "Move");
    check(lights.set("b", "1", {1, 1, 1, emitter({1, 1, 1}, 60, 9, true)}) == Result::Changed,
          "Mods do not share ids");
    check(lights.largest_radius() == 9, "The border follows the largest light");
    check(!lights.remove("a", "2") && !lights.remove("c", "1"), "Nothing to remove");
    check(lights.clear("a") == 1 && lights.clear("a") == 0, "Clearing removes a mod's own lights");
    check(lights.largest_radius() == 9, "Another mod's lights stay");
    check(lights.remove("b", "1") && lights.largest_radius() == 0, "Remove one");
    for (std::size_t i = 0; i < MAX_LIGHTS; ++i)
        lights.set("a", std::to_string(i), {1, 1, 1, candle});
    check(lights.set("a", "more", {1, 1, 1, candle}) == Result::Full, "One mod has a limit");
    check(lights.set("a", "0", {2, 1, 1, candle}) == Result::Changed, "A full mod can still move one");
    check(lights.set("b", "1", {1, 1, 1, candle}) == Result::Changed, "Other mods still have room");
    lights.reset();
    int left = 0;
    lights.each([&](const Light &) { ++left; });
    check(left == 0, "Unloading the map removes all");

    check(outshines(candle, {}) && !outshines({}, candle), "Any light beats none");
    check(outshines(emitter({1, 1, 1}, 90, 3, true), candle) &&
          outshines(emitter({1, 1, 1}, 10, 4, true), candle), "Larger, then brighter");
}

void test_burning_reactions() {
    using gameplay::reaction_burns;
    check(!reaction_burns(false, false, false), "A modded workbench stays dark");
    check(reaction_burns(true, false, false), "Using fuel is burning");
    check(reaction_burns(false, true, false) && reaction_burns(false, false, true),
          "So is leaving ash or charcoal");
}

void test_weather_modes() {
    using weather_mods::draw;
    using weather_mods::parse_mode;
    bool enabled = false, always = false;
    check(parse_mode("on", enabled, always) && enabled && always, "On forces drawing");
    check(parse_mode("auto", enabled, always) && enabled && !always, "Auto clears forced drawing");
    check(parse_mode("off", enabled, always) && !enabled && !always, "Off disables drawing");
    check(!parse_mode("yes", enabled, always), "Reject unknown weather modes");
    check(draw(true, false, false, false), "Auto draws when alone");
    check(!draw(true, false, true, false), "Auto yields to another mod");
    check(draw(true, true, true, false), "On draws alongside another mod");
    check(draw(true, false, true, true), "Auto draws weather previews");
    check(!draw(false, false, false, true), "Off hides previews too");
}

void test_conflicts() {
    using conflicts::is_torchlight;
    check(is_torchlight("torchlight", "Anything", "") && is_torchlight("some_id", "Torchlight", "") &&
          is_torchlight("SNOW_TORCHLIGHT", "", ""), "By id or name, in any case");
    check(is_torchlight("x", "y", "[ID:x]\n[STEAM_FILE_ID:3864669189]\n"), "By its Workshop number");
    check(!is_torchlight("df_lighting_fixtures", "Dynamic Lighting", "[STEAM_FILE_ID:3854490667]"),
          "Not ourselves");
    check(!is_torchlight("vanilla_items", "Vanilla Items", "") &&
          !is_torchlight("candles", "Torchlight holders", ""), "Not a mod that only mentions it");
}

} // namespace

int main() {
    test_glows();
    test_sheet_cover();
    test_controls();
    test_clock_and_burnout();
    test_visitors_and_walls();
    test_emitters();
    test_dwarves();
    test_media();
    test_permissions();
    test_mod_lights();
    test_burning_reactions();
    test_weather_modes();
    test_conflicts();
    std::cout << "gameplay tests passed\n";
}
