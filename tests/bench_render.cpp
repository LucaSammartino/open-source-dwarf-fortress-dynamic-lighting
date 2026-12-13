// CPU work only. Run with tests\run.bat bench_render.
#include "glow.h"
#include <array>
#include <chrono>
#include <cstdio>

template<class Fn>
void measure(const char *label, Fn fn) {
    std::array<double, 41> ms{};
    unsigned check = 0;
    for (double &value : ms) {
        const auto start = std::chrono::steady_clock::now();
        check += fn();
        value = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
    }
    std::sort(ms.begin(), ms.end());
    std::printf("%s %.3f ms median, check %u\n", label, ms[ms.size()/2], check);
}

int main() {
    constexpr int w = 200, h = 120;
    std::vector<light::Cell> cells(w * h);
    std::vector<light::Rgb> colors(w * h);
    for (int i = 0; i < w * h; ++i) {
        const int x = i % w, y = i / w;
        cells[i].opaque = x % 9 == 0 || y % 7 == 0;
        if (!cells[i].opaque && i % 17 == 1)
            cells[i].emitter = light::torch(7);
        colors[i] = light::ambient_color((i % 83) / 83.0f);
    }
    glow::Scene scene;
    measure("200x120 room occluders", [&] {
        glow::detail::fill_texels({w,h,cells}, scene);
        unsigned sum = 0;
        for (auto t : scene.texels)
            sum += t;
        return sum;
    });
    measure("200x120 tile corners", [&] {
        const auto rock = [&](int x, int y) { return cells[y*w+x].opaque; };
        const auto color = [&](int x, int y) { return colors[y*w+x]; };
        unsigned sum = 0;
        for (int y = 1; y < h; ++y)
            for (int x = 1; x < w; ++x) {
                const auto c = light::tile_point(x*2, y*2, color, rock, {});
                sum += static_cast<unsigned>((c.r + c.g + c.b) * 255);
            }
        return sum;
    });
    scene.lights = glow::detail::find_lights({w,h,cells}, 0, 0);
    std::printf("%zu lamps\n", scene.lights.size());
    glow::LightGrid grid;
    scene.w = w;
    scene.h = h;
    std::vector<glow::Frame> frames;
    for (const bool rebuild : {true, false}) {
        measure(rebuild ? "regions + animation rebuilt" : "regions + animation reused", [&] {
            if (rebuild)
                grid = {};
            grid.update(scene, 0, 0);
            frames.clear();
            for (auto &lamp : scene.lights)
                frames.push_back(glow::animate(lamp, 3.5f));
            unsigned sum = 0;
            for (int y = 0; y < h; y += glow::REGION)
                for (int x = 0; x < w; x += glow::REGION) {
                    for (int id : grid.at(x, y)) {
                        const auto &f = frames[id];
                        sum += static_cast<unsigned>((f.x + f.y + f.g + f.intensity) * 255);
                    }
                }
            return sum;
        });
    }
}
