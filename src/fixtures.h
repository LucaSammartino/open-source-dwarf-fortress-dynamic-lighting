// df-lighting: rules for buildings that give or block light. Plain C++, no DFHack
// includes.
#pragma once

#include "light.h"

#include <algorithm>
#include <optional>
#include <string>

namespace fixtures {

enum Kind { STAND, WALL_N, WALL_S, WALL_E, WALL_W, CHANDELIER,
            COPPER_TORCH, IRON_TORCH, IRON_CHANDELIER, TIN_TORCH,
            COPPER_WALL_N, COPPER_WALL_S, COPPER_WALL_E, COPPER_WALL_W,
            IRON_WALL_N, IRON_WALL_S, IRON_WALL_E, IRON_WALL_W,
            TIN_WALL_N, TIN_WALL_S, TIN_WALL_E, TIN_WALL_W,
            CAMPFIRE, LANTERN, KINDS };

// How far a wall torch's glow sits from the tile centre, towards its wall.
constexpr float WALL_OFFSET = 0.35f;

constexpr light::Rgb GREEN{0.14f, 1.0f, 0.52f};
constexpr light::Rgb BLUE{0.21f, 0.55f, 1.0f};
constexpr light::Rgb YELLOW{0.85f, 0.95f, 0.08f};
constexpr light::Rgb CYAN{0.06f, 0.90f, 0.95f};
constexpr light::Rgb PURPLE{1.0f, 0.10f, 0.95f};
constexpr light::Rgb WHITE{0.82f, 0.85f, 0.90f};

constexpr light::Rgb RED{1.0f, 0.075f, 0.12f};

// North is towards smaller y. The support check and the glow use the same side.
struct WallOffset { int dx, dy; };

struct Info {
    const char *code;    // the custom workshop's raw token
    const char *command; // its name in "dflight testlight"
    int menu_order;      // standing torches, wall brackets, then ceiling lights
    light::Rgb torch_color = light::AMBER;
    WallOffset wall = {0, 0};
};

constexpr Info INFO[KINDS] = {
    {"DFL_STAND_TORCH", "stand", 0},
    {"DFL_WALL_TORCH_N", "wall_n", 4, light::AMBER, {0, -1}},
    {"DFL_WALL_TORCH_S", "wall_s", 5, light::AMBER, {0, 1}},
    {"DFL_WALL_TORCH_E", "wall_e", 6, light::AMBER, {1, 0}},
    {"DFL_WALL_TORCH_W", "wall_w", 7, light::AMBER, {-1, 0}},
    {"DFL_CHANDELIER", "chandelier", 20},
    {"DFL_COPPER_TORCH", "copper", 1, GREEN},
    {"DFL_IRON_TORCH", "iron", 2, BLUE},
    {"DFL_IRON_CHANDELIER", "iron_chandelier", 21},
    {"DFL_TIN_TORCH", "tin", 3, RED},
    {"DFL_COPPER_WALL_TORCH_N", "copper_wall_n", 8, GREEN, {0, -1}},
    {"DFL_COPPER_WALL_TORCH_S", "copper_wall_s", 9, GREEN, {0, 1}},
    {"DFL_COPPER_WALL_TORCH_E", "copper_wall_e", 10, GREEN, {1, 0}},
    {"DFL_COPPER_WALL_TORCH_W", "copper_wall_w", 11, GREEN, {-1, 0}},
    {"DFL_IRON_WALL_TORCH_N", "iron_wall_n", 12, BLUE, {0, -1}},
    {"DFL_IRON_WALL_TORCH_S", "iron_wall_s", 13, BLUE, {0, 1}},
    {"DFL_IRON_WALL_TORCH_E", "iron_wall_e", 14, BLUE, {1, 0}},
    {"DFL_IRON_WALL_TORCH_W", "iron_wall_w", 15, BLUE, {-1, 0}},
    {"DFL_TIN_WALL_TORCH_N", "tin_wall_n", 16, RED, {0, -1}},
    {"DFL_TIN_WALL_TORCH_S", "tin_wall_s", 17, RED, {0, 1}},
    {"DFL_TIN_WALL_TORCH_E", "tin_wall_e", 18, RED, {1, 0}},
    {"DFL_TIN_WALL_TORCH_W", "tin_wall_w", 19, RED, {-1, 0}},
    {"DFL_CAMPFIRE", "campfire", 22, light::CAMPFIRE_AMBER},
    {"DFL_LANTERN", "lantern", 23},
};

// KINDS when the name is none of ours.
inline Kind from_code(const std::string &code) {
    for (int k = 0; k < KINDS; ++k)
        if (code == INFO[k].code)
            return static_cast<Kind>(k);
    return KINDS;
}

// Appends the ids that a list lacks, in order. Returns how many were added.
template <typename Ids>
int add_missing(Ids &ids, const Ids &wanted) {
    int added = 0;
    for (const auto id : wanted)
        if (std::find(ids.begin(), ids.end(), id) == ids.end()) {
            ids.push_back(id);
            ++added;
        }
    return added;
}

inline Kind from_command(const std::string &name) {
    for (int k = 0; k < KINDS; ++k)
        if (name == INFO[k].command)
            return static_cast<Kind>(k);
    return KINDS;
}

inline WallOffset wall_offset(Kind kind) {
    return kind == KINDS ? WallOffset{} : INFO[kind].wall;
}

inline light::Emitter emitter(Kind kind) {
    if (kind == KINDS)
        return {};
    if (kind == CHANDELIER || kind == IRON_CHANDELIER)
        return light::chandelier();
    if (kind == CAMPFIRE)
        return {light::CAMPFIRE_AMBER, light::CAMPFIRE_RADIUS, light::Source::Torch};
    if (kind == LANTERN)
        return {light::scaled(light::AMBER, 0.90f), light::LANTERN_RADIUS,
                light::Source::TintedCandle};
    const auto wall = wall_offset(kind);
    const int radius = wall.dx || wall.dy ? light::WALL_TORCH_RADIUS : light::STAND_TORCH_RADIUS;
    return {INFO[kind].torch_color, radius, light::Source::Torch,
            wall.dx * WALL_OFFSET, wall.dy * WALL_OFFSET};
}

// Stored as integers in the site's per-building records. Every light starts amber
// (chandeliers included). WarmWhite is the original chandelier colour, kept only so
// old records keep their number; it can no longer be chosen and reverts to the default.
enum class Colour { Amber=0, Green=1, Blue=2, Red=3, WarmWhite=4, Yellow=5, Cyan=6, Purple=7, White=8 };
constexpr const char *METALS[] = {"", "COPPER", "IRON", "TIN", "", "GOLD", "ZINC", "NICKEL", "SILVER"};

struct Controls {
    bool on = true;
    int intensity = 100;
    int size = 100;
    Colour colour = Colour::Amber;
};

inline Controls defaults(Kind kind) {
    if (kind == CHANDELIER || kind == IRON_CHANDELIER)
        return {true, 100, 100, Colour::Amber};
    const auto rgb = emitter(kind).color;
    return {true, 100, 100, rgb == GREEN ? Colour::Green : rgb == BLUE ? Colour::Blue :
                            rgb == RED ? Colour::Red : Colour::Amber};
}

inline std::optional<Controls> parse_controls(int version, int on, int intensity, int size, int colour) {
    if (version != 1 || (on != 0 && on != 1) || colour < 0 || colour > static_cast<int>(Colour::White) ||
        intensity < 0 || size < 0)
        return std::nullopt;
    return Controls{on != 0, std::clamp(intensity, 10, 150), std::clamp(size, 40, 200),
                    static_cast<Colour>(colour)};
}

inline bool needs_bar(Colour current, Colour target) {
    return target != current && target != Colour::Amber && target != Colour::WarmWhite;
}

inline bool usable_bar(bool available, int stack, int dimension) {
    return available && stack == 1 && dimension == 150;
}

inline light::Emitter adjusted(Kind kind, const Controls &settings) {
    if (!settings.on || kind == KINDS)
        return {};
    auto e = emitter(kind);
    const bool steady = light::is_candle(e.source);
    const light::Rgb amber = kind == CAMPFIRE ? light::CAMPFIRE_AMBER : light::AMBER;
    const light::Rgb colours[] = {amber, GREEN, BLUE, RED, e.color, YELLOW, CYAN, PURPLE, WHITE};
    e.color = colours[static_cast<int>(settings.colour)];
    if (steady && settings.colour != Colour::WarmWhite) {
        e.color = light::scaled(e.color, 0.90f);
        e.source = light::Source::TintedCandle;
    }
    e.color = light::scaled(e.color, settings.intensity / 100.0f);
    e.radius = (e.radius * settings.size + 50) / 100;
    return e;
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
