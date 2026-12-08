// df-lighting: the weak glow of cavern plants. Plain C++, no DFHack.
//
// Added on top of the finished lighting, so it never takes part in bounce light
// or light between levels. Every glowing tile shows its own colour; only a few
// of them also light their surroundings, so a forest stays cheap.
#pragma once

#include "glow.h"
#include "light.h"
#include "precip.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <tuple>
#include <vector>

namespace fungi {

constexpr int SPACING = 4;      // one tile-lighting halo per species and square of world tiles
constexpr int RADIUS = 5;       // its reach
constexpr int GLOW_SPACING = 8; // one glow light per square of world tiles
constexpr float GLOW_RADIUS = 7.0f; // the brightest; dimmer plants reach less far
constexpr float HALO_LEVEL = 0.5f;  // dimmer plants light only their own tile
constexpr float TILE_PEAK = 0.78f;  // strength of the brightest plant's tile (torches: 1)

enum class Form { Tree, Shrub, Moss };

// The hue has its strongest channel at 1.
struct Species {
    const char *id; // plant raw id
    Form form;
    light::Rgb hue;
};

inline const Species *find(const char *id) {
    static const Species all[] = {
        {"FUNGIWOOD", Form::Tree, {0.74f, 1.00f, 0.24f}},   // yellow-green
        {"TOWER_CAP", Form::Tree, {0.55f, 0.94f, 1.00f}},   // pale cyan
        {"TUNNEL_TUBE", Form::Tree, {0.72f, 0.32f, 1.00f}}, // violet
        {"BLACK_CAP", Form::Tree, {0.34f, 0.24f, 1.00f}},   // deep indigo
        {"SPORE_TREE", Form::Tree, {0.12f, 1.00f, 0.70f}},  // teal
        {"BLOOD_THORN", Form::Tree, {1.00f, 0.10f, 0.20f}}, // crimson
        {"GOBLIN_CAP", Form::Tree, {1.00f, 0.38f, 0.62f}},  // rose
        {"NETHER_CAP", Form::Tree, {0.24f, 0.56f, 1.00f}},  // cold blue
        {"MUSHROOM_HELMET_PLUMP", Form::Shrub, {0.72f, 0.48f, 1.00f}}, // lavender
        {"MUSHROOM_CUP_DIMPLE", Form::Shrub, {0.40f, 0.48f, 1.00f}},   // blue
        {"GRASS_TAIL_PIG", Form::Shrub, {1.00f, 0.68f, 0.36f}},        // amber
        {"GRASS_WHEAT_CAVE", Form::Shrub, {0.82f, 1.00f, 0.68f}},      // pale green
        {"POD_SWEET", Form::Shrub, {1.00f, 0.52f, 0.78f}},             // pink
        {"BUSH_QUARRY", Form::Shrub, {0.55f, 1.00f, 0.58f}},           // green
        {"CAVE MOSS", Form::Moss, {0.22f, 1.00f, 0.66f}},   // sea green
        {"FLOOR FUNGI", Form::Moss, {0.84f, 0.52f, 1.00f}}, // mauve
        {"UNDERLICHEN", Form::Moss, {0.42f, 0.68f, 1.00f}}, // grey blue
    };
    for (const Species &s : all)
        if (std::strcmp(s.id, id) == 0)
            return &s;
    return nullptr;
}

// What one map tile shows. level 0 means no glow.
struct Tile {
    light::Rgb hue;
    float level = 0;
    std::uint32_t seed = 0;
    std::uint8_t species = 0; // any number telling hues apart
    bool tree = false;        // may get a halo, a glow light and motes
};

inline std::uint32_t seed(int x, int y, int z) {
    return glow::detail::mix(glow::detail::seed(x, y) + static_cast<std::uint32_t>(z) * 0x9e3779b9u);
}

inline float unit(std::uint32_t h) { return precip::detail::hash_unit(h); }

// One plant, or one patch of moss, at a world position: some bright, some dim,
// some dark, each a slightly different shade.
inline Tile individual(const Species &s, int x, int y, int z) {
    Tile t;
    t.seed = seed(x, y, z);
    for (const char *c = s.id; *c; ++c)
        t.species = static_cast<std::uint8_t>(t.species * 31 + *c);
    t.tree = s.form == Form::Tree;
    const float u = unit(t.seed);
    if (s.form == Form::Moss) // sparse faint specks
        t.level = u < 0.70f ? 0.0f : 0.28f + 0.50f * (u - 0.70f);
    else
        t.level = u < 0.18f ? 0.0f : u < 0.45f ? 0.36f : u < 0.82f ? 0.66f : 1.0f;
    if (s.form == Form::Shrub)
        t.level *= 0.45f;
    float channel[3] = {s.hue.r, s.hue.g, s.hue.b};
    float peak = 0;
    for (int i = 0; i < 3; ++i) {
        channel[i] *= 0.86f + 0.28f * unit(glow::detail::mix(t.seed + 1u + i));
        peak = std::max(peak, channel[i]);
    }
    t.hue = {channel[0] / peak, channel[1] / peak, channel[2] / peak};
    return t;
}

// The glow screened over the light already there (base), so that it shows its
// colour in the dark and all but vanishes beside a lamp. Glows combine by max.
inline light::Rgb screened(const light::Rgb &base, const light::Rgb &c, float k) {
    const auto one = [k](float under, float over) {
        return under + over * k * std::max(0.0f, 1.0f - under);
    };
    return {one(base.r, c.r), one(base.g, c.g), one(base.b, c.b)};
}

// A wide, soft pool that thins out into the dark.
inline void halo(const light::detail::Grid &g, const std::vector<light::Rgb> &base,
                 std::vector<light::Rgb> &out, int ex, int ey, const light::Rgb &color) {
    for (int y = std::max(0, ey - RADIUS); y <= std::min(g.h - 1, ey + RADIUS); ++y)
        for (int x = std::max(0, ex - RADIUS); x <= std::min(g.w - 1, ex + RADIUS); ++x) {
            const int d2 = (x - ex) * (x - ex) + (y - ey) * (y - ey);
            if (d2 > RADIUS * RADIUS || g.at(x, y).hidden)
                continue;
            const float f = 1.0f - std::sqrt(static_cast<float>(d2)) / (RADIUS + 1);
            const float k = f * std::sqrt(f);
            const int i = y * g.w + x;
            light::Rgb &dst = out[i];
            const light::Rgb most = screened(base[i], color, k);
            if (most.r <= dst.r && most.g <= dst.g && most.b <= dst.b)
                continue;
            light::detail::brighten(
                dst, screened(base[i], color, k * light::detail::line_of_sight(g, ex, ey, x, y)),
                1.0f);
        }
}

// cells and tiles are row-major, w * h, with their corner at world tile
// (world_x0, world_y0). out is the tile lighting. glow, if not null, gets the
// glow lights, and motes, if not null, the places spores drift from.
inline void apply(int w, int h, const std::vector<light::Cell> &cells,
                  const std::vector<Tile> &tiles, int world_x0, int world_y0,
                  std::vector<light::Rgb> &out, glow::Scene *glow,
                  std::vector<precip::Mote> *motes) {
    struct Source {
        int site, tile; // where it shines from, and whose colour
        int count;
    };
    using Squares = std::map<std::tuple<int, int, int>, Source>;
    Squares spread, lights;
    const auto square = [&](int i, int size, int species) {
        return std::make_tuple(glow::detail::floor_div(world_x0 + i % w, size),
                               glow::detail::floor_div(world_y0 + i / w, size), species);
    };
    const auto open = [&](int i) { return !cells[i].opaque && !cells[i].hidden; };
    // A light inside a wall is shadowed by it, so a trunk shines from an open
    // tile beside it.
    const auto beside = [&](int i) {
        const int x = i % w, y = i / w;
        const int next[4] = {y + 1 < h ? i + w : -1, x + 1 < w ? i + 1 : -1,
                             x > 0 ? i - 1 : -1, y > 0 ? i - w : -1};
        for (int j : next)
            if (j >= 0 && open(j))
                return j;
        return -1;
    };
    // The brightest plant of a square shines for it.
    const auto offer = [&](Squares &squares, int size, int species, int i, int site) {
        const auto added = squares.try_emplace(square(i, size, species), Source{site, i, 0});
        Source &s = added.first->second;
        ++s.count;
        if (tiles[i].level > tiles[s.tile].level) {
            s.site = site;
            s.tile = i;
        }
    };

    const std::vector<light::Rgb> base = out;
    for (int i = 0; i < w * h; ++i) {
        const Tile &t = tiles[i];
        if (t.level <= 0 || cells[i].hidden)
            continue;
        light::detail::brighten(
            out[i], screened(base[i], t.hue, TILE_PEAK * t.level * cells[i].transmission), 1.0f);
        if (!t.tree || t.level < HALO_LEVEL)
            continue;
        const int site = open(i) ? i : beside(i);
        if (site < 0)
            continue;
        offer(spread, SPACING, t.species, i, site);
        offer(lights, GLOW_SPACING, 0, i, site);
    }

    const light::detail::Grid grid{w, h, cells};
    for (const auto &entry : spread) {
        const int i = entry.second.site;
        const Tile &t = tiles[entry.second.tile];
        halo(grid, base, out, i % w, i / w, light::scaled(t.hue, 0.85f * TILE_PEAK * t.level));
        // About one in three of these places gives off spores.
        if (motes && unit(glow::detail::mix(t.seed ^ 0x6d2b79f5u)) < 0.35f)
            motes->push_back({world_x0 + i % w + 0.5f, world_y0 + i / w + 0.5f, t.hue.r, t.hue.g,
                              t.hue.b, t.seed});
    }
    if (!glow || glow->texels.empty())
        return;
    for (const auto &entry : lights) {
        const int i = entry.second.site;
        const Tile &t = tiles[entry.second.tile];
        glow::Light l;
        l.x = i % w + 0.5f;
        l.y = i / w + 0.5f;
        l.radius = GLOW_RADIUS * (0.55f + 0.45f * t.level);
        l.intensity = t.level * (0.24f + 0.028f * std::min(5, entry.second.count));
        l.seed = t.seed;
        l.fungus = true;
        l.tint = t.hue;
        glow->lights.push_back(l);
    }
}

} // namespace fungi
