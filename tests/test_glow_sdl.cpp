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
    std::puts("SDL glow raster tests passed");
}
