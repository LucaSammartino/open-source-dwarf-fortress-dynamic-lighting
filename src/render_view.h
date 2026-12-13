// The one clipped world-to-screen transform shared by all overlay passes.
#pragma once

#include <algorithm>
#include <memory>

namespace compose { struct Snapshot; }

namespace overlay {

struct Viewport {
    int world_x = 0, world_y = 0, world_z = 0;
    int w = 0, h = 0;
    int screen_x = 0, screen_y = 0;
    int tile_px = 1;

    int pixel_x(int wx) const { return screen_x + (wx - world_x) * tile_px; }
    int pixel_y(int wy) const { return screen_y + (wy - world_y) * tile_px; }
};

// DF reports inclusive last tiles. Empty intersections stay empty.
inline Viewport clip(int wx, int wy, int z, int width, int height, int left, int top,
                     int right, int bottom, int origin_x, int origin_y, int zoom) {
    const int x = std::clamp(left, 0, width), y = std::clamp(top, 0, height);
    const int px = std::max(1, zoom / 4);
    return {wx + x, wy + y, z, std::max(0, std::min(width - 1, right) - x + 1),
            std::max(0, std::min(height - 1, bottom) - y + 1),
            origin_x + x * px, origin_y + y * px, px};
}

// A map picture keeps its own camera and lighting until SDL draws it.
struct Frame {
    int x, y, z;
    std::shared_ptr<const compose::Snapshot> lighting;

    Viewport clip(int width, int height, int left, int top, int right, int bottom,
                  int origin_x, int origin_y, int zoom) const {
        return overlay::clip(x, y, z, width, height, left, top, right, bottom,
                             origin_x, origin_y, zoom);
    }
};

} // namespace overlay
