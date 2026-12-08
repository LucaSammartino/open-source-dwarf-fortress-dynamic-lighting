// df-lighting: CPU + SDL2 streaming-texture glow pass (no Direct3D required).
// No DFHack or SDL includes; SDL2 functions are looked up at run time.
#pragma once

#include "glow.h"

#include <cstdint>
#include <string>
#include <vector>

struct SDL_Renderer;

namespace glow_sdl {

constexpr int SAMPLES = 2; // samples per tile each way (4 samples per tile)

// A rectangle in SDL renderer coordinates and the snapshot tiles it shows.
struct Quad {
    float left = 0, top = 0, right = 0, bottom = 0;
    float tile_left = 0, tile_top = 0, tile_right = 0, tile_bottom = 0;
};

// Symbol lookup callback matching DFHack::LookupPlugin(sdl, name).
using Lookup = void *(*)(const char *name, void *user);

// Look up the required SDL2 functions. Call from any thread before draw().
// Returns false with a message if a required function is missing.
bool init(Lookup lookup, void *user, std::string &error);

// Blend the glow (and bounce light when bounce > 0) onto the current SDL
// render target. Render thread only. Recomputes the CPU textures only when the
// scene, visible tile rectangle, bounce strength or flicker step changes.
// Returns false with a message on failure.
bool draw(SDL_Renderer *renderer, const glow::Scene &scene, int world_x0, int world_y0,
          const Quad &quad, float seconds, std::string &error, float bounce = 0.0f);

// Drop every SDL texture and cached CPU buffer. Render thread only; safe to
// call repeatedly. Pass the live SDL_Renderer if it still exists so its
// textures are destroyed, or nullptr if the renderer has already gone.
void release(SDL_Renderer *renderer = nullptr);

// Pure-CPU rasterization into ARGB8888 buffers ((tx1 - tx0) * SAMPLES by
// (ty1 - ty0) * SAMPLES) for standalone tests and benchmarks without SDL.
// If bounce_out is non-null and bounce > 0 with scene.bounce present, fills it
// with the multiplicative brighten pass (dst * (1 + fill)); otherwise clears it.
void rasterize(const glow::Scene &scene, int world_x0, int world_y0, int tx0, int ty0, int tx1,
               int ty1, float seconds, float bounce, std::vector<std::uint32_t> &glow_out,
               std::vector<std::uint32_t> *bounce_out = nullptr);

} // namespace glow_sdl
