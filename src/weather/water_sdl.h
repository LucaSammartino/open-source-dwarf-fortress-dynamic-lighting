// df-lighting: SDL2 water depth, ripples, glints and light shimmer pass.
// No DFHack or SDL includes; SDL2 functions are looked up at run time.
#pragma once

#include "water.h"

#include <memory>
#include <string>
#include <vector>

struct SDL_Renderer;

namespace water_sdl {

// Symbol lookup callback matching DFHack::LookupPlugin(sdl, name).
using Lookup = void *(*)(const char *name, void *user);

// Look up the required SDL2 functions. Call from any thread before draw().
// Returns false with a message if a required function is missing.
bool init(Lookup lookup, void *user, std::string &error);

// Draw the water depth tint, slow ripples, glints and surface light shimmer
// over the clipped map viewport. Render thread only.
//   scene      water snapshot anchored at world tile (scene.x0, scene.y0)
//   tile_light row-major solved light grid (scene.w * scene.h), matching Snapshot::light
//   map        clipped viewport rectangle in WORLD tiles
//   px, py     screen pixel coordinates of world tile (map.x, map.y)
//   tile_px    screen pixels per tile (from viewport_zoom_factor * 32 / 128)
//   seconds    real-time clock in seconds (keeps advancing while DF is paused)
// Returns false with a message on SDL failure.
bool draw(SDL_Renderer *renderer, const std::shared_ptr<const water::Scene> &scene,
          const std::shared_ptr<const std::vector<light::Rgb>> &tile_light, const water::Rect &map,
          int px, int py, int tile_px, float seconds, std::string &error);

// Destroy all SDL textures and clear cached CPU buffers. Render thread only;
// safe to call repeatedly. Pass the live SDL_Renderer if it still exists so its
// textures are destroyed, or nullptr if the renderer has already gone.
void release(SDL_Renderer *renderer = nullptr);

} // namespace water_sdl
