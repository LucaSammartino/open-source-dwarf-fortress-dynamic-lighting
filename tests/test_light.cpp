// Standalone tests for light.h, bounce.h, glow.h and fixtures.h.
// cl /nologo /std:c++17 /EHsc /W4 /WX /O2 test_light.cpp

#include "bounce.h"
#include "fixtures.h"
#include "fungi.h"
#include "glow.h"
#include "light.h"
#include "render_view.h"
#include "vertical.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

const light::Rgb AMBIENT = light::ambient_color(0.25f);

struct Map {
    int w, h;
    std::vector<light::Cell> cells;
    std::vector<light::Rgb> out;

    // '.' floor, '#' wall, 'F' fire, 'M' magma, 'H' hidden magma, 'h' hidden, 'S' sky
    explicit Map(const std::vector<std::string> &rows)
        : w(static_cast<int>(rows[0].size())), h(static_cast<int>(rows.size())), cells(w * h) {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                light::Cell &c = cells[y * w + x];
                const char ch = rows[y][x];
                c.opaque = ch == '#';
                c.hidden = ch == 'h' || ch == 'H';
                c.sky = ch == 'S';
                if (ch == 'F') c.emitter = light::fire();
                if (ch == 'M' || ch == 'H') c.emitter = light::magma();
            }
        out = light::solve(w, h, cells, AMBIENT);
    }
    const light::Rgb &at(int x, int y) const { return out[y * w + x]; }
    bool dark(int x, int y) const { return at(x, y) == AMBIENT; }
};

void shadow_behind_wall() {
    Map m({"F.#...."});
    CHECK(!m.dark(1, 0));
    CHECK(!m.dark(2, 0)); // the wall itself is lit
    CHECK(m.dark(3, 0));
    CHECK(m.dark(4, 0));
}

void diagonal_corner() {
    Map m({"F#.",
           "#..",
           "..."});
    CHECK(m.dark(1, 1));
    CHECK(m.dark(2, 2));
    // One wall at the corner does not block.
    Map open({"F#",
              ".."});
    CHECK(!open.dark(1, 1));
    // The inside corner of a room is lit.
    Map room({"##",
              "#F"});
    CHECK(!room.dark(0, 0));
}

void hidden_does_not_emit_or_transmit() {
    Map m({"H....."});
    for (int x = 0; x < m.w; ++x)
        CHECK(m.dark(x, 0));
    Map t({"F.h..."});
    CHECK(t.dark(2, 0));
    CHECK(t.dark(3, 0));
}

void sky_lit_and_spills() {
    Map m({"S.........."});
    CHECK(m.at(0, 0).r == 1.0f && m.at(0, 0).g == 1.0f && m.at(0, 0).b == 1.0f);
    CHECK(!m.dark(1, 0));
    CHECK(m.at(1, 0).r > m.at(3, 0).r);
    CHECK(m.dark(light::SKY_RADIUS + 1, 0));
}

void range_limit() {
    Map f({"F..........."});
    CHECK(f.at(light::FIRE_RADIUS, 0).r >= AMBIENT.r);
    CHECK(f.dark(light::FIRE_RADIUS + 1, 0));
    Map m({"M..........."});
    CHECK(m.dark(light::MAGMA_RADIUS + 1, 0));
    CHECK(f.at(3, 0).r > m.at(3, 0).r && f.at(3, 0).g > m.at(3, 0).g);
}

void combine_with_max() {
    Map one({"F...."});
    Map two({"F...F"});
    CHECK(two.at(1, 0) == one.at(1, 0));
}

void magma_lake() {
    Map m(std::vector<std::string>(5, "MMMMM......."));
    const light::Rgb self = light::magma().color; // interior is self-lit
    CHECK(m.at(2, 2).r == self.r && m.at(2, 2).g == self.g && m.at(2, 2).b == AMBIENT.b);
    CHECK(!m.dark(8, 2));                      // the shore still casts light
}

std::vector<light::Rgb> bounced(const Map &m, float strength = 0.5f) {
    return bounce::solve(m.w, m.h, m.cells, light::solve(m.w, m.h, m.cells, light::Rgb{}),
                         bounce::reach(strength));
}

bool none(const light::Rgb &c) { return c == light::Rgb{}; }

void bounce_round_a_corner() {
    Map m({"###########",
           "#F........#",
           "#########.#",
           "#########.#",
           "#########.#",
           "###########"});
    const auto b = bounced(m);
    const light::Rgb &far_end = b[4 * m.w + 9];
    CHECK(m.dark(9, 4));        // no direct light there
    CHECK(far_end.r > 0.03f);   // but bounce light
    CHECK(far_end.r > far_end.b * 2);           // and warm
    CHECK(b[2 * m.w + 9].r > far_end.r * 0.99f); // not brighter further on
}

void bounce_sealed_room() {
    Map m({"F....#.....",
           ".....#.....",
           ".....#....."});
    const auto b = bounced(m);
    for (int y = 0; y < m.h; ++y)
        for (int x = 5; x < m.w; ++x)
            CHECK(none(b[y * m.w + x]));
    CHECK(!none(b[1 * m.w + 4]));
}

// The fire's tile touches the rest only at a corner between two walls.
void bounce_diagonal_corner() {
    Map d({"F#..",
           "#...",
           "...."});
    const auto b = bounced(d);
    for (int y = 0; y < d.h; ++y)
        for (int x = 0; x < d.w; ++x)
            CHECK(none(b[y * d.w + x]) == !(x == 0 && y == 0));
}

void bounce_hidden() {
    Map emit({"H....."});
    for (const light::Rgb &c : bounced(emit))
        CHECK(none(c));
    Map block({"F..h......"});
    const auto b = bounced(block);
    for (int x = 3; x < block.w; ++x)
        CHECK(none(b[x]));
    const auto texels = bounce::pack(block.w, block.cells, b, 0, 0, block.w, 1);
    CHECK(texels[3] == 0);
    CHECK((texels[1] >> 24) == 255);
}

void bounce_daylight() {
    Map m({"SS############",
           "SS..........##"});
    const auto b = bounced(m);
    CHECK(m.dark(10, 1));          // beyond the reach of direct daylight
    CHECK(b[m.w + 10].r > 0.01f);
}

// Scrolling by one tile must not change the bounce light in view noticeably.
void bounce_scrolling() {
    const int view = 40, h = 9, pad = bounce::pad(0.5f), w = view + 2 * pad;
    const auto world = [](int x, int y) {
        light::Cell c;
        c.opaque = y == 0 || y == 8 || (x % 11 == 0 && y != 4);
        if (x % 23 == 5 && y == 2)
            c.emitter = light::magma();
        return c;
    };
    const auto render = [&](int x0) {
        std::vector<light::Cell> cells(w * h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                cells[y * w + x] = world(x0 + x, y);
        return bounce::solve(w, h, cells, light::solve(w, h, cells, light::Rgb{}),
                             bounce::reach(0.5f));
    };
    float worst = 0;
    for (int x0 = 100; x0 < 160; ++x0) {
        const auto a = render(x0), b = render(x0 + 1);
        for (int y = 0; y < h; ++y)
            for (int x = pad + 1; x < pad + view; ++x)
                worst = std::max(worst, std::abs(a[y * w + x].r - b[y * w + x - 1].r));
    }
    std::printf("bounce: largest change from scrolling %.4f\n", worst);
    CHECK(worst < 0.01f);
}

// A 200 x 120 tile view, padded as in the plugin.
void bounce_timing(const char *name, int spacing, bool walls, float strength) {
    const int w = 200 + 2 * bounce::pad(strength), h = 120 + 2 * bounce::pad(strength);
    std::vector<light::Cell> cells(w * h);
    int emitters = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            light::Cell &c = cells[y * w + x];
            c.opaque = walls && ((x % 12 == 0 && y % 12 != 6) || (y % 12 == 0 && x % 12 != 6));
            if (!c.opaque && x % spacing == spacing / 2 && y % spacing == spacing / 2) {
                c.emitter = (x / spacing) & 1 ? light::fire() : light::magma();
                ++emitters;
            }
        }
    using Clock = std::chrono::steady_clock;
    const auto ms = [](Clock::duration d) {
        return std::chrono::duration<double, std::milli>(d).count();
    };
    double direct_ms = 1e9, bounce_ms = 1e9;
    unsigned sink = 0;
    for (int run = 0; run < 5; ++run) {
        const auto t0 = Clock::now();
        const auto direct = light::solve(w, h, cells, light::Rgb{});
        const auto t1 = Clock::now();
        const auto field = bounce::solve(w, h, cells, direct, bounce::reach(strength));
        const auto packed = bounce::pack(w, cells, field, 15, 15, w - 30, h - 30);
        const auto t2 = Clock::now();
        direct_ms = std::min(direct_ms, ms(t1 - t0));
        bounce_ms = std::min(bounce_ms, ms(t2 - t1));
        sink += packed[packed.size() / 2] & 255;
    }
    std::printf("timing %dx%d, %s, %d emitters: direct %.2f ms, bounce %.2f ms (best of 5)%s\n", w,
                h, name, emitters, direct_ms, bounce_ms, sink == ~0u ? "!" : "");
}

// As seen in game: a long two-wide corridor whose bend is 19 tiles from magma.
void bounce_reach() {
    std::vector<std::string> rows(4, std::string(48, '.'));
    rows[0] = rows[3] = std::string(48, '#');
    rows[1][0] = rows[1][1] = rows[2][0] = rows[2][1] = 'M';
    const Map m(rows);
    const auto half = bounced(m, 0.5f), full = bounced(m, 1.0f);
    CHECK(half[m.w + 20].r > 0.3f);
    CHECK(half[m.w + 36].r == 0);
    CHECK(full[m.w + 36].r > 0.15f);
}

// The tile layer inside rock: one floor tile at (0, 0) beside a wall at (1, 0).
void wall_fades_in_tile_layer() {
    const light::Rgb bright{1, 1, 1};
    const auto lit = [&](int x, int y) { return y == 0 && (x == 0 || x == 1) ? bright : AMBIENT; };
    const auto rock = [](int x, int y) { return !(x == 0 && y == 0); };
    const auto at = [&](int hx, int hy) {
        return light::tile_point(hx, hy, lit, rock, AMBIENT);
    };
    CHECK(at(2, 1).r > AMBIENT.r); // the open face
    CHECK(at(3, 1) == AMBIENT);    // the middle of the wall
    CHECK(at(4, 1) == AMBIENT);    // its far side
    CHECK(at(4, 2) == AMBIENT);
    CHECK(at(3, 3) == AMBIENT);    // the corner wall tile, away from the corner
    CHECK(at(2, 2).r > AMBIENT.r); // and at it
}

void fixture_names() {
    bool menu_slots[fixtures::KINDS] = {};
    for (int k = 0; k < fixtures::KINDS; ++k) {
        const int slot = fixtures::INFO[k].menu_order;
        CHECK(slot >= 0 && slot < fixtures::KINDS && !menu_slots[slot]);
        if (slot >= 0 && slot < fixtures::KINDS)
            menu_slots[slot] = true;
        const auto kind = static_cast<fixtures::Kind>(k);
        CHECK(fixtures::from_code(fixtures::INFO[k].code) == kind);
        CHECK(fixtures::from_command(fixtures::INFO[k].command) == kind);
        CHECK(fixtures::emitter(kind).radius <= light::MAX_RADIUS);
    }
    CHECK(fixtures::from_code("SOAP_MAKER") == fixtures::KINDS);
    CHECK(fixtures::from_command("") == fixtures::KINDS);
    CHECK(fixtures::emitter(fixtures::STAND).radius == 7);
    CHECK(fixtures::emitter(fixtures::WALL_N).radius == 6);
    CHECK(fixtures::emitter(fixtures::CHANDELIER).radius == 8);
    CHECK(fixtures::emitter(fixtures::CAMPFIRE).radius == 9);
    CHECK(fixtures::emitter(fixtures::LANTERN).radius == 8);
    CHECK(fixtures::from_command("campfire") == fixtures::CAMPFIRE);
    CHECK(fixtures::from_command("lantern") == fixtures::LANTERN);
    CHECK(fixtures::emitter(fixtures::WALL_N).dy < 0);
    CHECK(fixtures::emitter(fixtures::WALL_S).dy > 0);
    CHECK(fixtures::emitter(fixtures::WALL_E).dx > 0);
    CHECK(fixtures::emitter(fixtures::WALL_W).dx < 0);
}

void occluder_distances() {
    // Compare every centre and neighbour pattern against direct box distances.
    constexpr int n = glow::SUB;
    for (int bits = 0; bits < 512; ++bits) {
        std::vector<light::Cell> cells(9);
        for (int i = 0; i < 9; ++i)
            cells[i].opaque = (bits & (1 << i)) != 0;
        const auto scene = glow::build(3, 3, cells, 0, 0);
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const float px = 1 + (x + 0.5f) / n, py = 1 + (y + 0.5f) / n;
                float d = 1;
                for (int i = 0; i < 9; ++i) {
                    if (cells[i].opaque == cells[4].opaque)
                        continue;
                    const float dx = std::max(0.f, std::abs(px - (i % 3 + 0.5f)) - 0.5f);
                    const float dy = std::max(0.f, std::abs(py - (i / 3 + 0.5f)) - 0.5f);
                    d = std::min(d, std::sqrt(dx * dx + dy * dy));
                }
                const auto t = scene.texels[(y + n) * 3 * n + x + n];
                CHECK(((t >> 16) & 255) == glow::detail::byte(0.5f + (cells[4].opaque ? -d : d) * 0.5f));
            }
    }
    int calls = 0;
    const auto c = light::tile_point(0, 0,
        [&](int x, int y) { ++calls; return light::Rgb{float(x+1), float(y+1), 1}; },
        [](int, int) { return false; }, {});
    CHECK(calls == 4 && c.r == 0.5f && c.g == 0.5f && c.b == 1);
}

void fixture_lights() {
    // Both the fallback tile solver and the animated glow must carry the dye.
    for (auto kind : {fixtures::COPPER_TORCH, fixtures::IRON_TORCH, fixtures::TIN_TORCH}) {
        std::vector<light::Cell> grid(9);
        grid[4].emitter = fixtures::emitter(kind);
        const auto tile = light::solve(3, 3, grid, {})[3];
        const auto scene = glow::build(3, 3, grid, 21, 18);
        CHECK(scene.lights.size() == 1);
        for (float t : {0.0f, 0.15f, 1.0f, 9.5f}) {
            const auto f = glow::animate(scene.lights.front(), t);
            if (kind == fixtures::COPPER_TORCH) {
                CHECK(tile.g > tile.b && tile.b > tile.r);
                CHECK(f.g > f.b && f.b > f.r);
            } else if (kind == fixtures::TIN_TORCH) {
                CHECK(tile.r > tile.b && tile.b > tile.g);
                CHECK(f.r > f.b && f.b > f.g);
            } else {
                CHECK(tile.b > tile.g && tile.g > tile.r);
                CHECK(f.b > f.g && f.g > f.r);
            }
        }
    }
    CHECK(fixtures::emitter(fixtures::IRON_CHANDELIER) == light::chandelier());

    // Campfire: warm orange-amber flickering light, radius 9.
    // Lantern: steady amber light, radius 8.
    {
        std::vector<light::Cell> grid(9);
        grid[4].emitter = fixtures::emitter(fixtures::CAMPFIRE);
        const auto cf_scene = glow::build(3, 3, grid, 12, 14);
        CHECK(cf_scene.lights.size() == 1);
        const auto &cf = cf_scene.lights.front();
        CHECK(cf.fire && !cf.candle && cf.fixture && cf.radius == 9.0f);
        CHECK(cf.tint.r > cf.tint.g && cf.tint.g > cf.tint.b && cf.tint.g < light::AMBER.g);
        grid[4].emitter = fixtures::emitter(fixtures::LANTERN);
        const auto ln_scene = glow::build(3, 3, grid, 12, 14);
        CHECK(ln_scene.lights.size() == 1);
        const auto &ln = ln_scene.lights.front();
        CHECK(ln.candle && !ln.fire && ln.fixture && ln.radius == 8.0f);
        CHECK(ln.tint.r > ln.tint.g && ln.tint.g > ln.tint.b);
        for (float t : {0.0f, 0.2f, 1.3f, 7.7f}) {
            const auto f = glow::animate(ln, t);
            CHECK(std::fabs(f.intensity / ln.intensity - 1.0f) <= glow::CANDLE_FLICKER + 0.0001f);
            CHECK(f.x == ln.x && f.y == ln.y && f.radius == ln.radius);
        }
    }

    // Neighbouring fixtures stay separate lights, at their own places.
    std::vector<light::Cell> cells(5 * 3);
    cells[5 + 1].emitter = fixtures::emitter(fixtures::WALL_W);
    cells[5 + 2].emitter = fixtures::emitter(fixtures::CHANDELIER);
    cells[5 + 3].emitter = fixtures::emitter(fixtures::STAND);
    const glow::Scene s = glow::build(5, 3, cells, 0, 0);
    CHECK(s.lights.size() == 3);
    if (s.lights.size() != 3)
        return;
    CHECK(s.lights[0].fire && !s.lights[0].candle && s.lights[0].x < 1.2f);
    CHECK(s.lights[1].candle && !s.lights[1].fire && s.lights[1].x == 2.5f);
    CHECK(s.lights[2].fire && s.lights[2].radius == 7);
    for (const std::uint32_t texel : s.texels)
        CHECK((texel >> 24) == 0); // a fixture tile does not shine all over
    // The chandelier neither blocks nor shades.
    const auto both = light::solve(5, 3, cells, light::Rgb{});
    CHECK(both[5 + 4].r >= fixtures::emitter(fixtures::STAND).color.r * 0.8f);
}

// A big irregular magma area: far more lights than one region takes.
void separate_sources() {
    std::vector<light::Cell> cells(9);
    cells[0].emitter = cells[4].emitter = light::magma();
    CHECK(glow::build(3, 3, cells, 0, 0).lights.size() == 1);
    cells[1].opaque = true;
    cells[3].hidden = true;
    CHECK(glow::build(3, 3, cells, 0, 0).lights.size() == 2);
    for (auto &c : cells) {
        c = {};
        c.emitter = light::magma();
    }
    cells[4].emitter = light::fire();
    const auto scene = glow::build(3, 3, cells, 0, 0);
    CHECK(scene.lights.size() == 2 && scene.lights.back().fire);
}

void lake_lights() {
    const int w = 120, h = 80;
    std::vector<light::Cell> cells(w * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (y % 8 < 3)
                cells[y * w + x].emitter = light::magma();
    cells[44 * w + 60].emitter = fixtures::emitter(fixtures::STAND);
    const glow::Scene s = glow::build(w, h, cells, 0, 0);
    CHECK(s.lights.size() > 300); // none dropped for being far from the middle
    for (int y = 0; y + glow::REGION <= h; y += glow::REGION)
        for (int x = 0; x + glow::REGION <= w; x += glow::REGION) {
            const auto found = glow::lights_for(s.lights, float(x), float(y),
                                                float(x + glow::REGION), float(y + glow::REGION));
            CHECK(!found.empty() && found.size() < size_t(glow::MAX_LIGHTS));
        }
    glow::LightGrid grid;
    auto scene = s;
    for (int offset = -8; offset <= 8; ++offset) {
        if (offset == 0)
            scene.lights.insert(scene.lights.end(), 80, scene.lights[0]);
        grid.update(scene, offset, -offset);
        const int x0 = glow::detail::floor_div(offset, 8) * 8 - offset;
        const int y0 = glow::detail::floor_div(-offset, 8) * 8 + offset;
        for (int y = y0; y < h; y += 8)
            for (int x = x0; x < w; x += 8)
                CHECK(grid.at(x, y) == glow::lights_for(scene.lights, float(x), float(y),
                                                         float(x + 8), float(y + 8)));
    }
    scene.lights.clear();
    grid.update(scene, 8, -8);
    CHECK(grid.at(0, 0).empty());
    // A fixture survives any amount of magma.
    std::vector<glow::Light> crowd(200);
    for (glow::Light &l : crowd) {
        l.x = l.y = 4;
        l.radius = 6;
    }
    crowd.back().x = 12;
    crowd.back().fixture = true;
    const auto kept = glow::lights_for(crowd, 0, 0, 8, 8);
    CHECK(kept.size() == size_t(glow::MAX_LIGHTS) && kept[0] == 199);
}

void raised_bridges() {
    using namespace fixtures;
    CHECK(raised_bridge_wall(WEST, 2, 2, 5, 4, 2, 3) && !raised_bridge_wall(WEST, 2, 2, 5, 4, 3, 3));
    CHECK(raised_bridge_wall(EAST, 2, 2, 5, 4, 5, 3) && !raised_bridge_wall(EAST, 2, 2, 5, 4, 2, 3));
    CHECK(raised_bridge_wall(NORTH, 2, 2, 5, 4, 3, 2) && !raised_bridge_wall(NORTH, 2, 2, 5, 4, 3, 4));
    CHECK(raised_bridge_wall(SOUTH, 2, 2, 5, 4, 3, 4) && !raised_bridge_wall(SOUTH, 2, 2, 5, 4, 3, 2));
    CHECK(!raised_bridge_wall(RETRACTING, 2, 2, 5, 4, 2, 2));
    CHECK(!raised_bridge_wall(WEST, 2, 2, 5, 4, 2, 5));
}

// Walking in from the entrance, direct plus bounce never gets brighter.
void bounce_entrance() {
    Map m({"##############",
           "SSSS..........",
           "SSSS..........",
           "##############"});
    // White, then the skies of a summer noon, a winter noon and a sunset (sky.h).
    for (const light::Rgb sky : {light::Rgb{1, 1, 1}, light::Rgb{0.98f, 0.96f, 0.86f},
                                 light::Rgb{0.83f, 0.88f, 0.94f}, light::Rgb{0.9f, 0.6f, 0.36f}}) {
        for (light::Cell &c : m.cells) {
            c.sky_color = sky;
            c.sky_spill = light::daylight();
            c.sky_spill.color.r *= sky.r;
            c.sky_spill.color.g *= sky.g;
            c.sky_spill.color.b *= sky.b;
        }
        const auto b = bounced(m);
        const auto direct = light::solve(m.w, m.h, m.cells, light::Rgb{});
        const auto shown = [&](int x) {
            const float fill = std::pow(b[m.w + x].r, 0.7f); // as the shader brightens
            return std::max(direct[m.w + x].r, 0.25f) * (1.0f + std::min(1.0f, fill));
        };
        CHECK(b[m.w + 3].r == 0); // outdoors
        // The slack covers where daylight sinks below the ambient level.
        for (int x = 4; x < m.w; ++x)
            CHECK(shown(x) <= shown(x - 1) + 0.02f);
    }
}

// A stack of one-row levels, [0] at the lowest dz.
// '.' floor, ' ' open space, '#' wall, 'T' torch, 'M' magma, 'h' hidden floor,
// 'o' hidden open space, 'c' open space under a closed hatch or lowered bridge
struct Stack {
    int lowest, w;
    std::vector<std::string> levels;
    std::vector<int> asked; // levels whose cells were read

    Stack(int lowest_, std::vector<std::string> rows)
        : lowest(lowest_), w(static_cast<int>(rows[0].size())), levels(std::move(rows)) {}

    char at(int dz, int x) const {
        const int i = dz - lowest;
        return i >= 0 && i < static_cast<int>(levels.size()) ? levels[i][x] : '#';
    }
    std::vector<light::Cell> cells(int dz) const {
        std::vector<light::Cell> out(w);
        for (int x = 0; x < w; ++x) {
            const char ch = at(dz, x);
            out[x].opaque = ch == '#';
            out[x].hidden = ch == 'h' || ch == 'o';
            if (ch == 'T') out[x].emitter = fixtures::emitter(fixtures::STAND);
            if (ch == 'M') out[x].emitter = light::magma();
        }
        return out;
    }
    std::vector<light::Cell> view() {
        std::vector<light::Cell> v = cells(0);
        vertical::apply(
            w, 1, v,
            [&](int dz) {
                std::vector<char> holes(w);
                for (int x = 0; x < w; ++x)
                    holes[x] = at(dz, x) == ' ';
                return holes;
            },
            [&](int dz) {
                asked.push_back(dz);
                return cells(dz);
            });
        return v;
    }
    float lit(int x) { return light::solve(w, 1, view(), light::Rgb{})[x].r; }
};

void vertical_shapes() {
    using vertical::Shape;
    CHECK(vertical::opaque(Shape::Wall) && !vertical::opaque(Shape::Fortification));
    CHECK(!vertical::open_floor(Shape::Fortification) && !vertical::open_floor(Shape::Other));
    CHECK(vertical::open_floor(Shape::Open) && vertical::open_floor(Shape::DownStair));
    std::vector<light::Cell> cells(5);
    cells[0].emitter = light::fire();
    cells[2].opaque = vertical::opaque(Shape::Fortification);
    CHECK(light::solve(5, 1, cells, light::Rgb{})[4].r > 0);
    CHECK(bounce::solve(5, 1, cells, light::solve(5, 1, cells, light::Rgb{}), 20)[3].r > 0);
}

void vertical_downward() {
    const float one = Stack(0, {"..........", "T. ......."}).lit(2);
    CHECK(one > 0.3f);
    CHECK(one < 0.75f);
    CHECK(Stack(0, {"..........", "T. ......."}).lit(5) > 0); // spreads from the opening
    CHECK(Stack(0, {"..........", "T........."}).lit(2) == 0); // solid floor
    CHECK(Stack(0, {"..........", "T.c......."}).lit(2) == 0); // hatch or bridge
    CHECK(Stack(0, {"..........", "T.o......."}).lit(2) == 0); // hidden opening
    CHECK(Stack(0, {"..h.......", "T. ......."}).lit(2) == 0); // hidden below
    CHECK(Stack(0, {"..........", "h. ......."}).lit(2) == 0);
    CHECK(Stack(0, {"..#.......", "T. ......."}).lit(1) == 0); // wall under the hole
}

void vertical_shaft() {
    float last = 1;
    for (int depth = 1; depth <= vertical::LEVELS; ++depth) {
        std::vector<std::string> rows{"....."};
        for (int k = 1; k < depth; ++k)
            rows.push_back("## ##");
        rows.push_back(".T ..");
        const float down = Stack(0, rows).lit(2);
        CHECK(down > 0.15f && down < last);
        last = down;
    }
    last = 1;
    for (int depth = 1; depth <= vertical::LEVELS; ++depth) {
        std::vector<std::string> rows{".T..."};
        for (int k = 1; k < depth; ++k)
            rows.push_back("## ##");
        rows.push_back(".. ..");
        const float up = Stack(-depth, rows).lit(2);
        CHECK(up > 0.15f && up < last);
        last = up;
    }
    CHECK(Stack(-2, {".T...", "##.##", ".. .."}).lit(2) == 0); // floor half way
}

void vertical_upward() {
    CHECK(Stack(-1, {"T....", ".. .."}).lit(2) > 0.3f);
    CHECK(Stack(-1, {"T....", "..c.."}).lit(2) == 0);
    CHECK(Stack(-1, {"T....", "..o.."}).lit(2) == 0);
    CHECK(Stack(-1, {"T.h..", ".. .."}).lit(2) == 0);
    // Light does not go down a hole and come back up another.
    CHECK(Stack(-1, {".....", "T . ."}).lit(3) == Stack(0, {"T . ."}).lit(3));
    // Nothing is read without an opening.
    Stack closed(-1, {"T....", ".....", "T...."});
    closed.view();
    CHECK(closed.asked.empty());
}

// Magma already seen from above keeps its own emitter, and nothing is added.
void vertical_magma_once() {
    Stack s(-1, {"..M..", ".. .."});
    std::vector<light::Cell> v = s.cells(0);
    v[2].emitter = light::magma(1);
    vertical::apply(
        5, 1, v, [&](int dz) { return std::vector<char>{0, 0, char(dz == 0), 0, 0}; },
        [&](int dz) { return s.cells(dz); });
    CHECK(v[2].emitter == light::magma(1));
    for (int x : {0, 1, 3, 4})
        CHECK(v[x].emitter.radius == 0);
    const glow::Scene g = glow::build(5, 1, v, 0, 0);
    CHECK(g.lights.size() == 1);
}

void vertical_glow() {
    const glow::Scene g = glow::build(6, 1, Stack(-1, {"...T..", "...  ."}).view(), 0, 0);
    CHECK(g.lights.size() == 1 && g.lights[0].fire && !g.lights[0].fixture);
    for (const std::uint32_t texel : g.texels)
        CHECK((texel >> 24) == 0);
}

// A large view: rooms with torches on seven levels, joined by openings.
void vertical_timing(const char *name, int view_w, int view_h, int spacing) {
    const int pad = light::MAX_RADIUS + 1 + vertical::PAD;
    const int w = view_w + 2 * pad, h = view_h + 2 * pad;
    std::vector<light::Cell> level(static_cast<size_t>(w) * h);
    std::vector<char> holes(level.size(), 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int i = y * w + x;
            level[i].opaque = (x % 12 == 0 && y % 12 != 6) || (y % 12 == 0 && x % 12 != 6);
            if (x % 12 == 3 && y % 12 == 3)
                level[i].emitter = fixtures::emitter(fixtures::STAND);
            holes[i] = !level[i].opaque && x % spacing < 3 && y % spacing < 3 &&
                       level[i].emitter.radius == 0;
        }
    double best = 1e9;
    size_t added = 0;
    for (int run = 0; run < 5; ++run) {
        std::vector<light::Cell> v = level;
        const auto t0 = std::chrono::steady_clock::now();
        vertical::apply(
            w, h, v, [&](int) { return holes; }, [&](int) { return level; });
        const auto t1 = std::chrono::steady_clock::now();
        const auto out = light::solve(w, h, v, AMBIENT);
        const auto t2 = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        if (ms < best)
            best = ms;
        added = 0;
        for (const light::Cell &c : v)
            added += c.emitter.source == light::Source::Shaft;
        if (run == 4)
            std::printf("timing vertical %dx%d, %s: levels %.2f ms (best of 5), then viewed "
                        "level %.2f ms, %zu secondary emitters\n", w, h, name, best,
                        std::chrono::duration<double, std::milli>(t2 - t1).count(), added);
        CHECK(out.size() == v.size());
    }
}

void flicker_bounds() {
    std::vector<light::Cell> cells(4);
    cells[0].emitter = light::torch(light::STAND_TORCH_RADIUS);
    const glow::Light torch = glow::build(4, 1, cells, 40, 50).lights.at(0);
    cells[0].emitter = light::magma();
    const glow::Light magma = glow::build(4, 1, cells, 40, 50).lights.at(0);
    cells[0].emitter = light::chandelier();
    const glow::Light candle = glow::build(4, 1, cells, 40, 50).lights.at(0);
    // Daylight through an opening, at noon and at sunset.
    for (const light::Rgb c : {light::Rgb{1, 1, 0.96f}, light::Rgb{1, 0.67f, 0.40f}}) {
        cells[0].emitter = {c, 5, light::Source::Shaft};
        const glow::Light day = glow::build(4, 1, cells, 40, 50).lights.at(0);
        const glow::Frame a = glow::animate(day, 1.0f), b = glow::animate(day, 7.3f);
        CHECK(a.intensity == day.intensity && b.intensity == day.intensity);
        CHECK(a.x == day.x && a.radius == day.radius && a.g == b.g);
    }
    float low = 2, high = 0, magma_step = 0, torch_step = 0;
    float last_torch = glow::animate(torch, 0).intensity;
    float last_magma = glow::animate(magma, 0).intensity;
    for (int i = 1; i < 20000; ++i) {
        const float t = i * 0.05f;
        const glow::Frame f = glow::animate(torch, t), m = glow::animate(magma, t);
        const float k = f.intensity / torch.intensity;
        low = std::min(low, k);
        high = std::max(high, k);
        CHECK(k >= 0.899f && k <= 1.101f);
        CHECK(std::fabs(f.radius / torch.radius - 1) <= 0.0301f);
        CHECK(std::fabs(f.x - torch.x) <= 0.071f && std::fabs(f.y - torch.y) <= 0.071f);
        // Dips are more orange, flares more yellow.
        CHECK((f.g - 0.66f) * (k - 1) >= -1e-6f && (f.b - 0.26f) * (k - 1) >= -1e-6f);
        CHECK(std::fabs(m.intensity / magma.intensity - 1) <= 0.0701f && m.g == 0.46f);
        CHECK(std::fabs(glow::animate(candle, t).intensity / candle.intensity - 1) <= 0.0151f);
        torch_step += std::fabs(f.intensity / torch.intensity - last_torch / torch.intensity);
        magma_step += std::fabs(m.intensity / magma.intensity - last_magma / magma.intensity);
        last_torch = f.intensity;
        last_magma = m.intensity;
    }
    CHECK(low < 0.94f && high > 1.06f);
    CHECK(magma_step * 4 < torch_step);
    // Deterministic, and different from place to place.
    CHECK(glow::animate(torch, 12.3f).intensity == glow::animate(torch, 12.3f).intensity);
    glow::Light other = torch;
    other.seed = glow::detail::seed(41, 50);
    CHECK(glow::animate(other, 12.3f).intensity != glow::animate(torch, 12.3f).intensity);
}

void contact_shading() {
    // A one-tile corridor, an open floor beside a wall, and a lone diagonal wall.
    const char *rows[] = {"###..", "...#.", "###.."};
    const auto wall = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < 5 && y < 3 && rows[y][x] == '#';
    };
    CHECK(light::contact_shade(3, 3, wall) == 1.0f); // middle of the corridor
    CHECK(light::contact_shade(3, 2, wall) == light::CONTACT_SHADE[2]);
    CHECK(light::contact_shade(2, 2, wall) == light::CONTACT_SHADE[2]);
    CHECK(light::contact_shade(6, 2, wall) == light::CONTACT_SHADE[3]); // inside corner
    CHECK(light::contact_shade(8, 4, wall) == light::CONTACT_SHADE[1]);
    CHECK(light::contact_shade(8, 0, wall) == 1.0f);
    CHECK(light::touches_wall(4, 0, wall) && !light::touches_wall(6, 1, wall));
    for (int hy = -1; hy <= 7; ++hy)
        for (int hx = -1; hx <= 11; ++hx) {
            const float k = light::contact_shade(hx, hy, wall);
            CHECK(k >= 0.72f && k <= 1.0f);
        }
}

void tone_and_dither() {
    CHECK(glow::tone(0) == 0);
    CHECK(std::fabs(glow::tone(0.5f) - (1.0f - std::exp(-0.85f))) < 0.001f);
    float last = 0;
    for (int i = 1; i <= 4000; ++i) {
        const float v = glow::tone(i * 0.005f);
        CHECK(v >= last && v <= 1.0f);
        last = v;
    }
    CHECK(last == 1.0f);
    float sum = 0;
    int small = 0;
    for (int y = 0; y < 256; ++y)
        for (int x = 0; x < 256; ++x) {
            const float d = glow::dither(static_cast<float>(x), static_cast<float>(y));
            CHECK(d >= -1.0f && d <= 1.0f);
            sum += d;
            small += std::fabs(d) < 0.5f;
        }
    CHECK(std::fabs(sum / 65536) < 0.02f);
    CHECK(small > 65536 * 7 / 10); // triangular: three quarters, uniform: a half
}

void crevices() {
    CHECK(glow::crevice(0) == glow::CREVICE_LEVEL && glow::crevice(-1) == glow::CREVICE_LEVEL);
    CHECK(glow::crevice(glow::CREVICE_REACH) == 1.0f && glow::crevice(1) == 1.0f);
    static_assert(glow::CREVICE_REACH < 0.5f); // the middle of a one-tile corridor
    float last = 0;
    for (int i = 0; i <= 100; ++i) {
        const float k = glow::crevice(i * 0.01f);
        CHECK(k >= last);
        last = k;
    }
}

void fungus_glow() {
    const fungi::Species *wood = fungi::find("FUNGIWOOD");
    CHECK(wood && !fungi::find("OAK") && fungi::find("CAVE MOSS"));
    // Every tree species has a hue of its own.
    const char *trees[] = {"FUNGIWOOD", "TOWER_CAP", "TUNNEL_TUBE", "BLACK_CAP", "SPORE_TREE",
                           "BLOOD_THORN", "GOBLIN_CAP", "NETHER_CAP"};
    for (const char *a : trees)
        for (const char *b : trees)
            CHECK(a == b || !(fungi::find(a)->hue == fungi::find(b)->hue));

    // Individuals differ, some are dark, and the world position decides.
    int dark = 0, bright = 0;
    for (int x = 0; x < 400; ++x) {
        const fungi::Tile t = fungi::individual(*wood, x, 7, 3);
        dark += t.level == 0;
        bright += t.level == 1;
        CHECK(t.level == fungi::individual(*wood, x, 7, 3).level);
        CHECK(std::max({t.hue.r, t.hue.g, t.hue.b}) == 1.0f && t.hue.g > t.hue.b);
    }
    CHECK(dark > 30 && dark < 130 && bright > 30 && bright < 130);

    // A 12 x 12 grove with a trunk on every third tile and one hidden tile.
    const int w = 32, h = 32;
    std::vector<light::Cell> cells(w * h);
    std::vector<fungi::Tile> tiles(w * h);
    for (int y = 0; y < 12; ++y)
        for (int x = 0; x < 12; ++x) {
            fungi::Tile &t = tiles[y * w + x];
            t.hue = {1.0f, 0.1f, 0.2f};
            t.level = 1;
            t.seed = fungi::seed(x, y, 0);
            t.tree = true;
            cells[y * w + x].opaque = (x + y) % 3 == 0;
        }
    cells[w + 1].hidden = true;
    std::vector<light::Rgb> out(cells.size(), AMBIENT);
    glow::Scene scene = glow::build(w, h, cells, 0, 0);
    std::vector<precip::Mote> motes;
    fungi::apply(w, h, cells, tiles, 0, 0, out, &scene, &motes);
    CHECK(out[0].r > AMBIENT.r && out[0].r < 1.0f);   // its colour, weak, trunks too
    CHECK(out[w + 1] == AMBIENT);                     // nothing on undiscovered tiles
    float beyond = 0; // a halo beyond the grove, where no trunk shades it
    for (int y = 0; y < 12; ++y)
        beyond = std::max(beyond, out[y * w + 12].r);
    CHECK(beyond > AMBIENT.r + 0.02f);
    CHECK(out[28 * w + 28] == AMBIENT);               // which ends
    CHECK(!scene.lights.empty() && scene.lights.size() <= 4); // clustered
    for (const glow::Light &l : scene.lights) {
        CHECK(l.fungus && !l.fixture && l.intensity < 0.65f);
        const int i = static_cast<int>(l.y) * w + static_cast<int>(l.x);
        CHECK(!cells[i].opaque && !cells[i].hidden);
        // A slow breath: coloured, bounded, and smooth from frame to frame.
        float low = 9, high = 0;
        for (int k = 0; k < 400; ++k) {
            const glow::Frame f = glow::animate(l, k * 0.05f);
            const glow::Frame next = glow::animate(l, k * 0.05f + 0.05f);
            CHECK(f.r == 1.0f && f.g == l.tint.g);
            CHECK(std::fabs(next.intensity - f.intensity) < 0.03f * l.intensity);
            low = std::min(low, f.intensity);
            high = std::max(high, f.intensity);
        }
        CHECK(high > 1.2f * l.intensity && low < 0.8f * l.intensity);
        CHECK(std::fabs(glow::animate(l, 0).intensity -
                        glow::animate(l, glow::FUNGUS_WRAP).intensity) < 0.002f);
    }
    // Never brightens what is already brighter.
    std::vector<light::Rgb> bright_out(cells.size(), {1, 1, 1});
    fungi::apply(w, h, cells, tiles, 0, 0, bright_out, nullptr, nullptr);
    CHECK((bright_out[0] == light::Rgb{1, 1, 1}));
    std::vector<light::Rgb> lamp(cells.size(), {0.9f, 0.7f, 0.4f});
    fungi::apply(w, h, cells, tiles, 0, 0, lamp, nullptr, nullptr);
    CHECK(lamp[0].r < 1.0f && lamp[0].g < 0.92f); // only a slight tint beside a lamp

    // Spores drift under a roof, only over discovered open tiles.
    CHECK(!motes.empty() && motes.size() <= 9);
    precip::Field field;
    field.w = w;
    field.h = h;
    field.tiles.assign(cells.size(), 0);
    for (size_t i = 0; i < cells.size(); ++i)
        if (!cells[i].opaque && !cells[i].hidden)
            field.tiles[i] = precip::TILE_SEEN;
    field.motes = motes;
    CHECK(field.active() && !field.weather_active());
    std::vector<precip::Particle> particles;
    size_t seen = 0;
    for (int k = 0; k < 100; ++k) {
        precip::generate(field, {0, 0, w, h}, k * 0.37, particles);
        seen += particles.size();
        for (const precip::Particle &p : particles)
            CHECK((field.at(static_cast<int>(p.wx), static_cast<int>(p.wy)) & precip::TILE_SEEN) &&
                  p.a <= 0.76f);
    }
    CHECK(seen > 0);
    field.motes.assign(2000, motes[0]);
    for (size_t i = 0; i < field.motes.size(); ++i)
        field.motes[i].seed = fungi::seed(static_cast<int>(i), 0, 0);
    precip::generate(field, {0, 0, w, h}, 1.0, particles);
    CHECK(particles.size() <= 2 * precip::MAX_MOTES);

    // Over the cap, fungi go first, however close they are.
    std::vector<glow::Light> lights(glow::MAX_LIGHTS + 1);
    for (glow::Light &l : lights) {
        l.x = l.y = 6;
        l.radius = 7;
    }
    lights[0].x = lights[0].y = 4;
    lights[0].fungus = true;
    const auto chosen = glow::lights_for(lights, 0, 0, 8, 8);
    CHECK(chosen.size() == glow::MAX_LIGHTS);
    CHECK(std::find(chosen.begin(), chosen.end(), 0) == chosen.end());
}

void dwarf_glow() {
    const light::Emitter dwarf{{0.58f, 0.43f, 0.22f}, 4, light::Source::Dwarf};

    // Single citizen: centered, steady, dim, non-fixture, no surface shine.
    std::vector<light::Cell> single(9);
    single[4].emitter = dwarf;
    const auto one = glow::build(3, 3, single, 10, 20);
    CHECK(one.lights.size() == 1 && !one.animated());
    if (one.lights.size() == 1) {
        const auto &l = one.lights[0];
        CHECK(l.x == 1.5f && l.y == 1.5f && l.radius == 4.0f && l.steady && l.fire && !l.fixture);
        CHECK(l.intensity > 0.1f && l.intensity < 0.3f);
    }
    for (const std::uint32_t texel : one.texels)
        CHECK((texel >> 24) == 0);

    // Two citizens in the same 3x3 open square (even with an empty tile between them)
    // merge into one steady glow light with no intensity inflation.
    std::vector<light::Cell> pair(9);
    pair[0].emitter = pair[2].emitter = dwarf;
    const auto merged = glow::build(3, 3, pair, 0, 0);
    CHECK(merged.lights.size() == 1 && merged.lights[0].x == 1.5f && merged.lights[0].y == 0.5f);
    CHECK(merged.lights[0].intensity == one.lights[0].intensity);

    // A wall or diagonal wall pair inside a 3x3 square keeps citizens on opposite sides separate.
    std::vector<light::Cell> walled(9);
    walled[0].emitter = walled[2].emitter = dwarf;
    walled[1].opaque = walled[4].opaque = walled[7].opaque = true;
    CHECK(glow::build(3, 3, walled, 0, 0).lights.size() == 2);

    std::vector<light::Cell> diag(9);
    diag[0].emitter = diag[4].emitter = dwarf;
    diag[1].opaque = diag[3].opaque = true;
    CHECK(glow::build(3, 3, diag, 0, 0).lights.size() == 2);

    // Crowded 20x10 hall with 200 citizens clusters cleanly and never crowds out a fixture.
    const int w = 24, h = 14;
    std::vector<light::Cell> hall(w * h);
    for (int y = 2; y < 12; ++y)
        for (int x = 2; x < 22; ++x)
            hall[y * w + x].emitter = dwarf;
    const auto crowded = glow::build(w, h, hall, 0, 0);
    CHECK(!crowded.animated() && crowded.lights.size() <= 32);
    for (int y = 0; y < h; y += glow::REGION)
        for (int x = 0; x < w; x += glow::REGION)
            CHECK(glow::lights_for(crowded.lights, float(x), float(y),
                                   float(x + glow::REGION), float(y + glow::REGION)).size() <
                  size_t(glow::MAX_LIGHTS));
}

} // namespace

void window_light() {
    using namespace light;
    const Pane green = pane(Frame::Window, {0, 1, 0}, false);
    CHECK(pane(Frame::Window, {0, 1, 0}, true).r <= 4);
    CHECK(green.r > 38 && !green.g);
    PaneMix mix;
    mix.add(green);
    mix.add(pane(Frame::Window, {1, 0, 0}, false));
    const auto mixed = mix.finish(Frame::Window);
    CHECK(mixed.r == mixed.g && mixed.b > mixed.r);
    std::vector<Cell> c(7);
    c[2].pane = green;
    std::vector<Projection> patches;
    for (const auto &e : {torch(7), fire(), magma(), light::daylight()}) {
        c[0].sky = e == light::daylight();
        c[0].emitter = c[0].sky ? Emitter{} : e;
        const auto lit = solve(7, 1, c, {}, &patches);
        CHECK(lit[1].r >= lit[1].g && lit[3].g > lit[3].r);
        CHECK(!patches.empty());
        if (patches.empty()) return;
        CHECK(patches[1].strength == 0 && patches[2].strength == 0);
        CHECK(patches[3].dx == 1 && patches[3].dy == 0);
        CHECK(shade(patches[3], 0, 0) < shade(patches[3], 0, 0.25f));
    }
    c[0].sky = false;
    c[0].emitter = fire();
    const auto lit = solve(7, 1, c, {});
    const auto fill = bounce::solve(7, 1, c, lit, 32);
    CHECK(fill[5].g > fill[5].r);
    std::vector<Cell> below(7);
    std::vector<char> holes(7);
    holes[3] = 1;
    vertical::apply_through(7, 1, below, {{holes}, {}}, [&](int) { return c; });
    CHECK(below[3].emitter.color.g > below[3].emitter.color.r);
    const auto scene = glow::build(7, 1, below, 0, 0);
    CHECK(scene.lights.size() == 1);
    if (!scene.lights.empty()) {
        const auto glow = glow::animate(scene.lights[0], 0);
        CHECK(glow.g > glow.r);
    }
    std::vector<Cell> upper(7);
    upper[3].sky = true;
    upper[3].pane = pane(Frame::Grate, {0, 1, 0}, false);
    below.assign(7, {});
    vertical::apply_through(7, 1, below, {{holes}, {}}, [&](int) { return upper; });
    const auto down = solve(7, 1, below, {}, &patches);
    CHECK(down[3].g > down[3].r);
    CHECK(!patches.empty() && patches[3].frame == Frame::Grate && patches[3].strength > 0);
    CHECK(below[3].pane.frame == Frame::None);
    below.assign(7, {});
    below[3].emitter = torch(4);
    vertical::apply_through(7, 1, below, {{holes}, {}}, [&](int) { return upper; });
    CHECK(below[3].emitter == torch(4) && below[3].floor == Floor::Solid);
    c[2].hidden = true;
    const auto blocked = solve(7, 1, c, {}, &patches);
    CHECK(patches.empty() && blocked[3] == Rgb{});
    const auto hidden = glow::build(7, 1, c, 0, 0);
    c[2].pane = {};
    CHECK(hidden == glow::build(7, 1, c, 0, 0));
    c[2].hidden = false;
    const auto plain = solve(7, 1, c, {});
    c[2].pane = {Frame::Bars};
    CHECK(plain == solve(7, 1, c, {}, &patches));
    CHECK(!patches.empty());
}

int main() {
    window_light();
    const auto view = overlay::clip(-3, 12, 4, 70, 50, 3, 5, 50, 60, 10, -8, 68);
    CHECK(view.w == 48 && view.h == 45 && view.world_z == 4);
    CHECK(view.world_x == 0 && view.world_y == 17 && view.tile_px == 17);
    CHECK(view.pixel_x(-1) == 44 && view.pixel_y(18) == 94);
    CHECK(overlay::clip(0, 0, 0, 5, 5, 6, 0, 7, 4, 0, 0, 128).w == 0);
    CHECK(overlay::clip(0, 0, 0, 5, 5, -2, -2, 0, 0, 0, 0, 128).h == 1);
    fungus_glow();
    dwarf_glow();
    flicker_bounds();
    contact_shading();
    tone_and_dither();
    crevices();
    vertical_shapes();
    vertical_downward();
    vertical_shaft();
    vertical_upward();
    vertical_magma_once();
    vertical_glow();
    vertical_timing("few openings", 200, 120, 24);
    vertical_timing("many openings", 200, 120, 6);
    fixture_names();
    occluder_distances();
    fixture_lights();
    raised_bridges();
    separate_sources();
    lake_lights();
    bounce_entrance();
    bounce_round_a_corner();
    bounce_sealed_room();
    bounce_diagonal_corner();
    bounce_hidden();
    bounce_daylight();
    bounce_scrolling();
    bounce_reach();
    wall_fades_in_tile_layer();
    bounce_timing("rooms", 6, true, 0.5f);
    bounce_timing("open", 6, false, 0.5f);
    bounce_timing("few emitters", 25, true, 0.5f);
    bounce_timing("open, strength 100", 6, false, 1.0f);
    shadow_behind_wall();
    diagonal_corner();
    hidden_does_not_emit_or_transmit();
    sky_lit_and_spills();
    range_limit();
    combine_with_max();
    magma_lake();
    if (failures)
        std::printf("%d check(s) failed\n", failures);
    else
        std::printf("all light tests passed\n");
    return failures ? 1 : 0;
}
