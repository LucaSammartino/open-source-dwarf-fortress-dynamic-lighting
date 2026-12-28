// The actual SDL fallback rasterizer, without creating an SDL renderer.
#include "glow_sdl.h"
#include "bounce.h"

#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s\n", #x); return 1; } } while (0)
#include <cstdio>

int main() {
    constexpr int w = 24, h = 12;
    std::vector<light::Cell> cells(w * h);
    cells[5 * w + 9].emitter = light::magma();
    cells[5 * w + 8].hidden = true;
    cells[5 * w + 8].emitter = light::fire();
    for (int y = 0; y < h; ++y)
        cells[y * w + 11].opaque = true;
    auto scene = glow::build(w, h, cells, 0, 0);
    const auto direct = light::solve(w, h, cells, {});
    scene.bounce = bounce::pack(w, cells, bounce::solve(w, h, cells, direct, 32), 0, 0, w, h);
    std::vector<std::uint32_t> pixels, fill;
    glow_sdl::rasterize(scene, 0, 0, 0, 0, w, h, 1, 0.5f, pixels, &fill);
    const auto red = [&](int x, int y) { return (pixels[(y * 2) * w * 2 + x * 2] >> 16) & 255; };
    CHECK(pixels.size() == 4 * w * h && pixels.size() == fill.size());
    CHECK(red(9, 5) > 100 && red(8, 5) == 0 && red(12, 5) == 0);
    CHECK((fill[10 * w * 2 + 24] & 0xffffff) == 0);

    // Even bounce light in a closed corridor two tiles wide: the samples beside
    // the walls get less of it than those along the middle, on both sides alike.
    std::vector<light::Cell> hall(w * h);
    for (int i = 0; i < w * h; ++i)
        hall[i].opaque = i / w != 5 && i / w != 6;
    auto even = glow::build(w, h, hall, 0, 0);
    even.bounce.assign(w * h, 0);
    for (int i = 5 * w; i < 7 * w; ++i)
        even.bounce[i] = 0xff404040u;
    glow_sdl::rasterize(even, 0, 0, 0, 0, w, h, 1, 0.5f, pixels, &fill);
    const auto lift = [&](int row) { return static_cast<int>(fill[row * w * 2 + w] & 255); };
    CHECK(lift(10) == lift(13) && lift(11) == lift(12));
    CHECK(lift(10) > 0 && lift(10) < lift(11));

    glow_sdl::rasterize(scene, 0, 0, -5, 1, -2, 2, 1, 0, pixels, &fill);
    CHECK(pixels.empty() && fill.empty());

    // Shift the snapshot origin across the old 8-bit wrap, keeping the
    // same magma source and the same crop in world space.
    const auto crop = [&](int origin) {
        std::vector<light::Cell> lake(w * h);
        const int x = 265 - origin;
        lake[5 * w + x].emitter = light::magma();
        auto s = glow::build(w, h, lake, origin, 0);
        glow_sdl::rasterize(s, origin, 0, x - 3, 2, x + 4, 9, 3.25f, 0, pixels);
        return pixels;
    };
    CHECK(crop(255) == crop(256));
    std::vector<light::Cell> room(w * h);
    room[5 * w + 8].emitter = light::torch(7);
    const auto through = [&](light::Pane pane) {
        room[5 * w + 9].pane = pane;
        auto s = glow::build(w, h, room, 0, 0);
        glow_sdl::rasterize(s, 0, 0, 0, 0, w, h, 1, 0, pixels);
        return red(10, 5);
    };
    const auto plain = through({});
    CHECK(plain > 0 && through({light::Frame::Bars}) == plain);
    CHECK(through(light::pane(light::Frame::Grate, {0, 1, 0}, false)) < plain / 2);
    std::puts("SDL glow raster tests passed");
}
