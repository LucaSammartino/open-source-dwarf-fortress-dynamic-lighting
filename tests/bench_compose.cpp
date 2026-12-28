// CPU-only job consumption. DF reads and input fabrication are outside the timer.
#include "compose.h"

#include <array>
#include <chrono>
#include <cstdio>

int main() {
    constexpr int w = 218, h = 138, pad = 24, aw = w + 2 * pad, ah = h + 2 * pad;
    for (int depth : {0, 3}) {
        compose::Job base{};
        base.w = w;
        base.h = h;
        base.pad = pad;
        base.glowing = true;
        base.bounce_strength = 0.5f;
        base.cells.resize(aw * ah);
        for (int dz = 1; dz <= depth; ++dz) {
            std::vector<char> holes(aw * ah);
            for (int i = 0; i < aw * ah; i += 31)
                holes[i] = 1;
            base.openings.above.push_back(holes);
            base.openings.below.push_back(holes);
            for (int z : {-dz, dz}) {
                auto &cells = base.levels[z];
                cells.resize(aw * ah);
                for (int i = 0; i < aw * ah; i += 109)
                    cells[i].emitter = light::torch(6);
            }
        }
        compose::Cache cache;
        std::array<double, 31> ms{};
        unsigned check = 0;
        for (size_t i = 0; i < ms.size(); ++i) {
            auto job = base;
            job.cells[aw * 90 + 60 + i].emitter = light::fire();
            const auto start = std::chrono::steady_clock::now();
            const auto snapshot = compose::run(job, cache);
            ms[i] = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start).count();
            for (auto color : snapshot->light)
                check += static_cast<unsigned>(color.r * 255);
        }
        std::sort(ms.begin(), ms.end());
        std::printf("%d neighbouring levels, median %.3f ms, check %u\n",
                    depth * 2, ms[ms.size()/2], check);
    }

    // 200-citizen fort benchmark: tile solve, glow clustering, and compose cost.
    const auto bench_dwarves = [&](const char *name, const std::vector<gameplay::UnitLight> &dwarves,
                                   bool walls) {
        compose::Job base{};
        base.w = w;
        base.h = h;
        base.pad = pad;
        base.ambient = light::ambient_color(0.25f);
        base.glowing = true;
        base.bounce_strength = 0.5f;
        base.cells.resize(aw * ah);
        for (int y = 0; y < ah; ++y)
            for (int x = 0; x < aw; ++x) {
                auto &c = base.cells[y * aw + x];
                c.opaque = walls && ((x % 12 == 0 && y % 12 != 6) || (y % 12 == 0 && x % 12 != 6));
                if (!c.opaque && x % 48 == 6 && y % 48 == 6)
                    c.emitter = light::torch(7);
            }
        base.dwarves = dwarves;

        // Isolate tile apply_dwarf_lights and glow::build on inner (w x h).
        std::vector<light::Cell> inner(w * h);
        for (int y = 0; y < h; ++y)
            std::copy_n(base.cells.begin() + (y + pad) * aw + pad, w, inner.begin() + y * w);
        const auto direct = light::solve(w, h, inner, light::Rgb{});
        std::array<double, 21> solve_ms{}, glow_ms{}, warm_ms{}, nobounce_ms{};
        std::size_t lit_tiles = 0, glow_lights = 0, max_region = 0;
        for (size_t i = 0; i < solve_ms.size(); ++i) {
            auto cells = inner;
            auto out = direct;
            const auto t0 = std::chrono::steady_clock::now();
            lit_tiles = gameplay::apply_dwarf_lights(w, h, cells, out, dwarves,
                                                     [&](std::size_t k) { return direct[k]; });
            const auto t1 = std::chrono::steady_clock::now();
            const auto scene = glow::build(w, h, cells, 0, 0);
            const auto t2 = std::chrono::steady_clock::now();
            solve_ms[i] = std::chrono::duration<double, std::milli>(t1 - t0).count();
            glow_ms[i] = std::chrono::duration<double, std::milli>(t2 - t1).count();
            glow_lights = scene.lights.size();
            if (i == 0) {
                for (int ry = 0; ry < h; ry += glow::REGION)
                    for (int rx = 0; rx < w; rx += glow::REGION)
                        max_region = std::max(max_region,
                            glow::lights_for(scene.lights, float(rx), float(ry),
                                             float(rx + glow::REGION), float(ry + glow::REGION)).size());
            }
        }
        compose::Cache warm_cache, nobounce_cache;
        { auto prime = base; compose::run(prime, warm_cache); }
        for (size_t i = 0; i < warm_ms.size(); ++i) {
            auto job = base;
            // Shift citizens by 1 tile on alternating frames to mimic walking.
            if (i & 1)
                for (auto &d : job.dwarves)
                    if (d.index + 1 < job.inner_size())
                        ++d.index;
            const auto t0 = std::chrono::steady_clock::now();
            const auto snap = compose::run(job, warm_cache);
            const auto t1 = std::chrono::steady_clock::now();
            warm_ms[i] = std::chrono::duration<double, std::milli>(t1 - t0).count();

            auto nb = base;
            nb.bounce_strength = 0.0f;
            const auto t2 = std::chrono::steady_clock::now();
            const auto nb_snap = compose::run(nb, nobounce_cache);
            const auto t3 = std::chrono::steady_clock::now();
            nobounce_ms[i] = std::chrono::duration<double, std::milli>(t3 - t2).count();
            if (snap->light.empty() || nb_snap->light.empty())
                std::printf("unexpected empty snapshot\n");
        }
        std::sort(solve_ms.begin(), solve_ms.end());
        std::sort(glow_ms.begin(), glow_ms.end());
        std::sort(warm_ms.begin(), warm_ms.end());
        std::sort(nobounce_ms.begin(), nobounce_ms.end());
        std::printf("dwarves (%s, %zu inputs -> %zu lit tiles): apply %.3f ms, glow::build %.3f ms "
                    "(%zu lights, max %zu/region), compose warm %.3f ms, no-bounce %.3f ms\n",
                    name, dwarves.size(), lit_tiles, solve_ms[solve_ms.size() / 2],
                    glow_ms[glow_ms.size() / 2], glow_lights, max_region,
                    warm_ms[warm_ms.size() / 2], nobounce_ms[nobounce_ms.size() / 2]);
    };

    bench_dwarves("0 dwarves baseline", {}, false);

    std::vector<gameplay::UnitLight> stacked(200, {60 * w + 100, false});
    bench_dwarves("200 stacked on 1 tile", stacked, false);

    std::vector<gameplay::UnitLight> crowded;
    for (int y = 50; y < 60; ++y)
        for (int x = 90; x < 110; ++x)
            crowded.push_back({static_cast<std::size_t>(y) * w + x, false});
    bench_dwarves("200 in 20x10 hall", crowded, false);

    std::vector<gameplay::UnitLight> scattered;
    for (int i = 0; i < 200; ++i) {
        const int x = 10 + (i * 17) % (w - 20);
        const int y = 10 + (i * 11) % (h - 20);
        scattered.push_back({static_cast<std::size_t>(y) * w + x, false});
    }
    bench_dwarves("200 scattered in rooms", scattered, true);
}
