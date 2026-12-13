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
}
