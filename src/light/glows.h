// Faint, steady light on the viewed level only.
#pragma once

#include "light.h"

namespace glows {

constexpr light::Rgb METAL{0.23f, 0.38f, 0.45f};
constexpr light::Rgb BARRIER{0.46f, 0.31f, 0.43f};
constexpr light::Rgb GHOST{0.38f, 0.43f, 0.46f};

struct Tile {
    int x, y;
    light::Rgb color;
};

inline bool luminous(bool deep, bool divine, bool metal) {
    // The raw deep ore can be stone. Divine materials need not be metals.
    return deep || (divine && metal);
}

// DF foreground, background, bright. Keep the old hue for missing or black ink.
inline light::Rgb ink(int fg, int bright, light::Rgb fallback) {
    constexpr light::Rgb palette[] = {
        {0,0,0}, {0.2f,0.3f,1}, {0.2f,1,0.2f}, {0.2f,1,1},
        {1,0.2f,0.2f}, {1,0.2f,1}, {1,0.6f,0.2f}, {1,1,1},
        {0.7f,0.7f,0.7f}, {0.5f,0.6f,1}, {0.5f,1,0.5f}, {0.5f,1,1},
        {1,0.5f,0.5f}, {1,0.5f,1}, {1,1,0.5f}, {1,1,1},
    };
    if (fg < 0 || fg > 7 || bright < 0 || bright > 1 || (!fg && !bright))
        return fallback;
    return light::scaled(palette[fg + 8 * bright], std::max({fallback.r, fallback.g, fallback.b}));
}

inline bool visible_ghost(bool announced, bool waiting, bool caged, bool hidden, bool visible) {
    return announced && !waiting && !caged && !hidden && visible;
}

inline bool symbol(int tile) {
    return tile > 0 && tile != 32 && tile != 255;
}

inline light::Emitter tinted(light::Emitter e, int fg, int bright) {
    if (e.source == light::Source::Candle) {
        const auto color = ink(fg, bright, e.color);
        if (!(color == e.color)) {
            e.color = color;
            e.source = light::Source::TintedCandle;
        }
    }
    return e;
}

// Never enter the emitter grid. Max keeps a whole floor as dim as one tile.
inline void apply(int w, int h, const std::vector<light::Cell> &cells,
                  const std::vector<Tile> &tiles, std::vector<light::Rgb> &light) {
    for (const auto &tile : tiles) {
        const int x = tile.x, y = tile.y;
        if (x < 0 || x >= w || y < 0 || y >= h)
            continue;
        const int i = y * w + x;
        if (cells[i].hidden || cells[i].emitter.radius)
            continue;
        const auto raise = [&](int j, float scale) {
            if (cells[j].hidden || cells[j].emitter.radius || (j != i && cells[j].opaque))
                return;
            auto &c = light[j];
            c.r = std::max(c.r, scale * tile.color.r);
            c.g = std::max(c.g, scale * tile.color.g);
            c.b = std::max(c.b, scale * tile.color.b);
        };
        raise(i, 1);
        const float spill = 0.78f * cells[i].transmission;
        if (x > 0) raise(i - 1, spill);
        if (x + 1 < w) raise(i + 1, spill);
        if (y > 0) raise(i - w, spill);
        if (y + 1 < h) raise(i + w, spill);
    }
}

} // namespace glows
