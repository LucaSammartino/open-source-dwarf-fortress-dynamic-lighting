// df-lighting: SDL2 rendering for drifting cloud shadows and fog/mist.
// No DFHack or SDL includes; SDL2 functions are looked up at run time.
#pragma once

#include "clouds.h"

#include <memory>

struct SDL_Renderer;

namespace clouds_sdl {

// Symbol lookup callback matching DFHack::LookupPlugin(sdl, name).
using Lookup = void *(*)(const char *name, void *user);

// Look up the required SDL2 functions. Call from any thread before draw().
// Returns false if a required SDL2 symbol is missing.
bool init(Lookup lookup, void *user);

// Draw drifting cloud shadows over outdoor ground (SDL_BLENDMODE_MOD).
// Render thread only. Call after draw_lighting() and before draw_glow().
// map is the clipped viewport in world tiles; px, py is its screen origin in
// SDL renderer coordinates; tile_px is the screen size of one tile; seconds is
// real wall-clock time (keeps animating while the game is paused).
void draw_clouds(SDL_Renderer *renderer, const std::shared_ptr<const clouds::Scene> &scene,
                 const clouds::Rect &map, int px, int py, int tile_px, double seconds);

// Draw drifting pale fog/mist thinned around light sources (SDL_BLENDMODE_BLEND).
// Render thread only. Call after draw_lighting() (before draw_glow() so torches
// glow cleanly through the thinned haze, or after draw_glow() if preferred).
void draw_fog(SDL_Renderer *renderer, const std::shared_ptr<const clouds::Scene> &scene,
              const clouds::Rect &map, int px, int py, int tile_px, double seconds);

// Convenience helper: draws cloud shadows and then fog/mist.
void draw(SDL_Renderer *renderer, const std::shared_ptr<const clouds::Scene> &scene,
          const clouds::Rect &map, int px, int py, int tile_px, double seconds);

// Release all SDL textures and cached CPU buffers. Render thread only; safe to
// call repeatedly or on disable/shutdown. Pass the live SDL_Renderer if it still
// exists so its textures are destroyed, or nullptr if the renderer has gone.
void release(SDL_Renderer *renderer = nullptr);

} // namespace clouds_sdl
