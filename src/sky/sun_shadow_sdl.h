#pragma once

#include "sun_shadow.h"

#include <memory>

struct SDL_Renderer;

namespace sun_shadow_sdl {

using Lookup = void *(*)(const char *name, void *user);
bool init(Lookup lookup, void *user);

// map is the clipped viewport in world tiles. px, py is its screen origin.
// Draw and release run on the renderer thread.
void draw(SDL_Renderer *renderer, const std::shared_ptr<const sun_shadow::Image> &image,
          const sun_shadow::Rect &map, int px, int py, int tile_px);
void release(SDL_Renderer *renderer);

} // namespace sun_shadow_sdl
