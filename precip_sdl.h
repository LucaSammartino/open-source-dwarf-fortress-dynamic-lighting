// df-lighting: SDL2 renderer for procedural rain, snow and fireflies.
// No DFHack or SDL includes; SDL2 functions are looked up at run time.
#pragma once

#include "precip.h"

struct SDL_Renderer;

namespace precip_sdl {

// Symbol lookup callback matching DFHack::LookupPlugin(sdl, name).
using Lookup = void *(*)(const char *name, void *user);

// Clipped visible map rectangle in world tiles and its SDL screen placement.
// Matches dflight.cpp's viewport geometry:
//   world_x  = *window_x + first_x,        world_y  = *window_y + first_y
//   world_z  = *window_z
//   w        = last_x - first_x + 1,       h        = last_y - first_y + 1
//   screen_x = renderer->origin_x + first_x * tile_px
//   screen_y = renderer->origin_y + first_y * tile_px
//   tile_px  = std::max(1, renderer->viewport_zoom_factor * 32 / 128)
struct Viewport {
    int world_x = 0;
    int world_y = 0;
    int world_z = 0;
    int w = 0;
    int h = 0;
    int screen_x = 0;
    int screen_y = 0;
    int tile_px = 1;
};

// Look up the required SDL2 functions. Call from any thread before draw().
// Returns false if a required SDL2 symbol is missing.
bool init(Lookup lookup, void *user);

// Draw active precipitation or fireflies anchored to world tiles, clipped to
// the map rectangle. Render thread only. seconds is real-time steady clock.
void draw(SDL_Renderer *renderer, const precip::Field &field, const Viewport &vp, double seconds);

// Destroy textures owned by renderer (if it still exists) and reset cached
// state. Render thread only; safe to call repeatedly on disable or shutdown.
void release(SDL_Renderer *renderer = nullptr);

} // namespace precip_sdl
