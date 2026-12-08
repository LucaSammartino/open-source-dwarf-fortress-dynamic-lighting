# df-lighting

Open-source lighting for Dwarf Fortress, as a DFHack plugin. zlib licence.

Status: milestone 2 (light and shadow on the map) works in game on Windows
(checked 2026-12-07: alignment when scrolling and zooming, magma, wall shadows). Milestone 1 (dim the map, not the interface) works in game on Windows
(checked 2026-12-07).
The shader glow (`dflight glow`) works in game too.

Target: Dwarf Fortress 53.17, DFHack 53.17-r1.

## Build (Windows)

Needs the MSVC v143 toolset (VS 2022), CMake, and Strawberry Perl.

1. Clone DFHack at tag `53.17-r1` with submodules.
2. Link this folder to `dfhack/plugins/external/df-lighting` and add
   `add_subdirectory(df-lighting)` to `dfhack/plugins/external/CMakeLists.txt`.
3. Configure and build the `dflight` target (Release, x64).
   If `codegen.pl` crashes with exit code -1073741819 (seen with Strawberry Perl
   5.42), replace its last line, `exit $errorlevel;`, with
   `STDOUT->flush(); require POSIX; POSIX::_exit($errorlevel);`.
4. Copy `dflight.plug.dll` into DFHack's `hack/plugins` folder.

## Use

    enable dflight
    dflight                 print status
    dflight ambient 25      underground light level, 0 to 100 (default 25)
    dflight test            toggle the alignment test pattern
    dflight glow            toggle the shader glow (default off; Windows only)
    dflight bounce 50       bounce light with the glow, 0 to 100 (default 50, 0 off)
    disable dflight

The test pattern is a checkerboard on world tiles with a magenta tile every 10
tiles. It should stay stuck to the terrain while scrolling and zooming.

## What is lit

- Outdoor tiles are fully lit, and daylight spills about 6 tiles indoors.
- Magma (also seen through open space, up to 3 levels down) and fire cast light.
- Walls are lit on their open faces, fading out within the tile, and cast shadows.
- Undiscovered tiles never emit or pass light.

## Shader glow

Status: works in game on Windows (checked 2026-12-07: magma, campfire, soft
shadows, zoom, disable and reload; held the 50 FPS graphics cap on one NVIDIA
card). Window resize and alt-tab are untested.

`dflight glow` adds a Direct3D 9 pass (shader model 3.0, additive blend) over
the tile lighting: a warm per-pixel glow around magma and fire, soft shadows
against walls, brighter magma and flames, and a gentle flicker. It is weaker on
tiles open to the sky and draws nothing on undiscovered tiles. At most 32 light
clusters, the nearest to the middle of the view, are used. While lights are in
view the map is redrawn 20 times a second for the flicker. If the game is not
using Direct3D 9 or the shader cannot be used, one message is printed and the
glow stays off.

`glow.h` prepares the occluder map and lights, `glow_shader.h` holds the HLSL
and `glow_d3d9.cpp` draws it.

## Bounce light

Status: works in game on Windows (checked 2026-12-07 in a test corridor; 50 FPS while scrolling). Daylight at entrances is not checked.

While the glow is on, light from magma, fire and daylight also spills round
corners and through doorways as a warm fill, mostly where direct light does not
reach. It passes only between neighbouring open tiles (diagonally only if both
tiles beside the step are open), so sealed rooms and the far side of walls get
none. Undiscovered tiles take no part, and daylit tiles are not filled.

It fades evenly with the length of the path and ends after 20 to 44 tiles,
depending on the strength (32 at the default 50). Strengths below 50 are also
dimmer. The shader first brightens the map art by it, then adds a little colour.

`bounce.h` works it out on the CPU, one value per tile, reading as far beyond the
view as the light can travel, and only again when those tiles change (scrolling
counts). For a 200 x 120 view the solver takes about 2 ms on the development PC;
reading the extra tiles is not measured.

## Tests

`light.h` and `bounce.h` have no DFHack dependencies. The tests also print the
bounce solver's timing. From a VS x64 command prompt:

    cl /std:c++17 /EHsc /W4 /WX /O2 test_light.cpp
    .\test_light.exe

`glow_harness.cpp` compiles the shaders and renders test scenes on a real
Direct3D 9 device (it writes .bmp files to the current folder). From a VS x64
command prompt:

    cl /std:c++17 /EHsc /W4 /WX /O2 glow_harness.cpp glow_d3d9.cpp d3d9.lib user32.lib
    .\glow_harness.exe
