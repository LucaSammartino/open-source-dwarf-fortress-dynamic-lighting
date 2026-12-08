// Standalone tests for light.h and bounce.h.
// cl /nologo /std:c++17 /EHsc /W4 /WX /O2 test_light.cpp

#include "bounce.h"
#include "light.h"

#include <chrono>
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

} // namespace

int main() {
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
