#pragma once
#include "fixtures.h"
#include <algorithm>
#include <cstdint>
namespace flames {
// Stands in for a colour on a light that is switched off or burned out.
inline constexpr int OFF = 9;

// Shade ramp keeps the flame readable without diluting its selected hue.
inline std::uint32_t tint(std::uint32_t pixel, fixtures::Colour colour) {
    if (colour == fixtures::Colour::Amber || colour == fixtures::Colour::WarmWhite)
        return pixel;
    constexpr unsigned char ramps[9][3] = {
        {255,132,16},{24,255,80},{40,100,255},{255,24,38},{255,132,16},
        {255,240,16},{12,240,255},{215,30,255},{245,248,255}};
    const auto &c = ramps[static_cast<int>(colour)];
    const unsigned value = std::max({pixel&255u,(pixel>>8)&255u,(pixel>>16)&255u});
    return (pixel&0xff000000u) | (c[0]*value/255) | ((c[1]*value/255)<<8) |
           ((c[2]*value/255)<<16);
}
// Only standing and wall torches swap viewport textures for colour designs.
inline bool swaps_texture(fixtures::Kind kind) {
    return kind != fixtures::KINDS &&
           kind != fixtures::CHANDELIER && kind != fixtures::IRON_CHANDELIER &&
           kind != fixtures::CAMPFIRE && kind != fixtures::LANTERN;
}
// Shared variants across materials: standing, north, south, east, west.
inline int direction(fixtures::Kind kind) {
    const auto w=fixtures::wall_offset(kind);
    return w.dy<0 ? 1 : w.dy>0 ? 2 : w.dx>0 ? 3 : w.dx<0 ? 4 : 0;
}
inline int design(fixtures::Colour colour) {
    const int c=static_cast<int>(colour);
    return c>=1 && c<=3 ? c-1 : c>=5 && c<=8 ? c-2 : -1;
}
inline int appearance(bool burning, fixtures::Colour colour) {
    const int d=design(colour);
    return d<0 ? (burning ? -1 : 0) : 1+d*2+int(burning);
}
// What to draw on a flame pixel: OFF, a colour, or -1 to keep the native art.
inline int look(bool burning, fixtures::Colour colour) {
    if (!burning) return OFF;
    if (colour == fixtures::Colour::Amber || colour == fixtures::Colour::WarmWhite) return -1;
    return static_cast<int>(colour);
}
inline std::uint32_t paint(std::uint32_t pixel, int look) {
    return look == OFF ? 0 : tint(pixel, static_cast<fixtures::Colour>(look));
}
inline int index(int x,int y,int w,int h) {
    return x>=0 && y>=0 && x<w && y<h ? x*h+y : -1; // DF viewports are column-major
}
}
