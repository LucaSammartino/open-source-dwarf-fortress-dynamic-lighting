// df-lighting: rules for buildings that give or block light. Plain C++, no DFHack
// includes.
#pragma once

#include "light.h"

#include <string>

namespace fixtures {

enum Kind { STAND, WALL_N, WALL_S, WALL_E, WALL_W, CHANDELIER,
            COPPER_TORCH, IRON_TORCH, IRON_CHANDELIER, KINDS };

// How far a wall torch's glow sits from the tile centre, towards its wall.
constexpr float WALL_OFFSET = 0.35f;

struct Info {
    const char *code;    // the custom workshop's raw token
    const char *command; // its name in "dflight testlight"
    int menu_order;      // standing torches, wall brackets, then ceiling lights
};

constexpr Info INFO[KINDS] = {
    {"DFL_STAND_TORCH", "stand", 0},
    {"DFL_WALL_TORCH_N", "wall_n", 3},
    {"DFL_WALL_TORCH_S", "wall_s", 4},
    {"DFL_WALL_TORCH_E", "wall_e", 5},
    {"DFL_WALL_TORCH_W", "wall_w", 6},
    {"DFL_CHANDELIER", "chandelier", 7},
    {"DFL_COPPER_TORCH", "copper", 1},
    {"DFL_IRON_TORCH", "iron", 2},
    {"DFL_IRON_CHANDELIER", "iron_chandelier", 8},
};

// KINDS when the name is none of ours.
inline Kind from_code(const std::string &code) {
    for (int k = 0; k < KINDS; ++k)
        if (code == INFO[k].code)
            return static_cast<Kind>(k);
    return KINDS;
}

inline Kind from_command(const std::string &name) {
    for (int k = 0; k < KINDS; ++k)
        if (name == INFO[k].command)
            return static_cast<Kind>(k);
    return KINDS;
}

// North is towards smaller y.
inline light::Emitter emitter(Kind kind) {
    switch (kind) {
    case STAND:
        return light::torch(light::STAND_TORCH_RADIUS);
    case COPPER_TORCH:
        return {{0.14f, 1.0f, 0.52f}, light::STAND_TORCH_RADIUS, light::Source::Torch};
    case IRON_TORCH:
        return {{0.21f, 0.55f, 1.0f}, light::STAND_TORCH_RADIUS, light::Source::Torch};
    case WALL_N:
        return light::torch(light::WALL_TORCH_RADIUS, 0, -WALL_OFFSET);
    case WALL_S:
        return light::torch(light::WALL_TORCH_RADIUS, 0, WALL_OFFSET);
    case WALL_E:
        return light::torch(light::WALL_TORCH_RADIUS, WALL_OFFSET, 0);
    case WALL_W:
        return light::torch(light::WALL_TORCH_RADIUS, -WALL_OFFSET, 0);
    case IRON_CHANDELIER:
    case CHANDELIER:
        return light::chandelier();
    default:
        return {};
    }
}

// The values of df::building_bridgest::T_direction.
enum BridgeDirection { RETRACTING = -1, WEST = 0, EAST = 1, NORTH = 2, SOUTH = 3 };

// A raised bridge stands as a wall along one edge of its footprint; the rest of
// the footprint is clear. A retracting bridge leaves no wall at all.
inline bool raised_bridge_wall(int direction, int x1, int y1, int x2, int y2, int x, int y) {
    if (x < x1 || x > x2 || y < y1 || y > y2)
        return false;
    switch (direction) {
    case WEST:
        return x == x1;
    case EAST:
        return x == x2;
    case NORTH:
        return y == y1;
    case SOUTH:
        return y == y2;
    default:
        return false;
    }
}

} // namespace fixtures
