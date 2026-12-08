// df-lighting: the weak glow of phosphorescent fungi. Plain C++, no DFHack.
//
// Added on top of the finished lighting, so it never takes part in bounce light
// or light between levels. Every fungus tile shows its own glow; only a few of
// them also light their surroundings, so a forest stays cheap.
#pragma once

#include "glow.h"
#include "light.h"

#include <algorithm>
#include <map>
#include <utility>
#include <vector>

namespace fungi {

constexpr int SPACING = 4;      // one tile-lighting source per square of world tiles
constexpr int RADIUS = 3;       // its reach
constexpr int GLOW_SPACING = 6; // one glow light per square of world tiles
constexpr float GLOW_RADIUS = 3.5f;

// Yellow-green, a little above the default underground light level.
inline light::Rgb color() { return {0.34f, 0.46f, 0.12f}; }

// cells and mask are row-major, w * h, with their corner at world tile
// (world_x0, world_y0); mask is 1 on fungus tiles. out is the tile lighting.
// glow, if not null, gets the glow lights.
inline void apply(int w, int h, const std::vector<light::Cell> &cells,
                  const std::vector<char> &mask, int world_x0, int world_y0,
                  std::vector<light::Rgb> &out, glow::Scene *glow) {
    struct Source {
        int site;
        int count = 0;
    };
    using Squares = std::map<std::pair<int, int>, Source>;
    Squares spread, lights;
    const auto square = [&](int i, int size) {
        return std::make_pair(glow::detail::floor_div(world_x0 + i % w, size),
                              glow::detail::floor_div(world_y0 + i / w, size));
    };
    const auto open = [&](int i) { return !cells[i].opaque && !cells[i].hidden; };
    // A glow light inside a wall is shadowed by it, so a trunk shines from an
    // open tile beside it.
    const auto beside = [&](int i) {
        const int x = i % w, y = i / w;
        const int next[4] = {y + 1 < h ? i + w : -1, x + 1 < w ? i + 1 : -1,
                             x > 0 ? i - 1 : -1, y > 0 ? i - w : -1};
        for (int j : next)
            if (j >= 0 && open(j))
                return j;
        return -1;
    };

    for (int i = 0; i < w * h; ++i) {
        if (!mask[i] || cells[i].hidden)
            continue;
        light::detail::brighten(out[i], color(), cells[i].transmission);
        const auto added = spread.try_emplace(square(i, SPACING), Source{i});
        if (!added.second && open(i) && !open(added.first->second.site))
            added.first->second.site = i;
        if (!glow)
            continue;
        const int site = open(i) ? i : beside(i);
        if (site >= 0)
            ++lights.try_emplace(square(i, GLOW_SPACING), Source{site}).first->second.count;
    }

    const light::detail::Grid grid{w, h, cells};
    for (const auto &entry : spread) {
        const int i = entry.second.site;
        light::detail::spread(grid, out, i % w, i / w, {color(), RADIUS});
    }
    if (!glow || glow->texels.empty())
        return;
    for (const auto &entry : lights) {
        const int i = entry.second.site;
        glow::Light l;
        l.x = i % w + 0.5f;
        l.y = i / w + 0.5f;
        l.radius = GLOW_RADIUS;
        l.intensity = 0.14f + 0.02f * std::min(5, entry.second.count);
        l.steady = true;
        l.fungus = true;
        glow->lights.push_back(l);
    }
}

} // namespace fungi
