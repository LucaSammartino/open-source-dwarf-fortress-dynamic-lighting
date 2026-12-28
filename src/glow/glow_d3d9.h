// df-lighting: Direct3D 9 side of the glow pass. No DFHack or SDL includes.
#pragma once

#include "glow.h"

#include <string>

struct IDirect3DDevice9;

namespace glow {

// A rectangle in render-target pixels and the snapshot tiles it shows.
struct Quad {
    float left, top, right, bottom;
    float tile_left, tile_top, tile_right, tile_bottom;
};

struct Clip {
    int left, top, right, bottom; // render-target pixels
};

// Compile the shaders. Needs no device; call from any one thread before draw().
// Returns false with a message on failure and on platforms without Direct3D.
bool compile(std::string &error);

// Add the glow to the current render target. Render thread only. All device
// state is put back as it was. Returns false with a message on failure.
// bounce is the indirect light strength, 0 to 1.
bool draw(IDirect3DDevice9 *device, const Scene &scene, int world_x0, int world_y0,
          const Quad &quad, const Clip &clip, float seconds, std::string &error,
          float bounce = 0.0f);

// True while the device cannot draw, such as with the game minimised. Nothing can be
// created on it until its owner resets it.
bool device_lost(IDirect3DDevice9 *device);

// Drop every device resource. Render thread only; safe to call repeatedly.
void release();

// Give back a reference, as from SDL_RenderGetD3D9Device.
void release_device(IDirect3DDevice9 *device);

// Keep this library loaded until the process exits.
bool pin_module();

} // namespace glow
