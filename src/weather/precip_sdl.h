// df-lighting: SDL2 renderer for procedural rain, snow and fireflies.
// No DFHack or SDL includes; SDL2 functions are looked up at run time.
#pragma once

#include "precip.h"
#include "render_view.h"

struct SDL_Renderer;

namespace precip_sdl {

// Symbol lookup callback matching DFHack::LookupPlugin(sdl, name).
using Lookup = void *(*)(const char *name, void *user);

using Viewport = overlay::Viewport;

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
