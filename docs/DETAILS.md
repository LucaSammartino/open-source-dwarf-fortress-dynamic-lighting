# Open Source Dwarf Fortress Dynamic Lighting

Open-source lighting for Dwarf Fortress, as a DFHack plugin. MIT licence.

Target: Dwarf Fortress 53.18, DFHack 53.18-r1.

## Build and data files

On Windows use MSVC v143 (VS 2022), CMake, and Strawberry Perl. On Linux use
DFHack's build toolchain and SDL2 headers. The plugin uses the C++ standard
selected by DFHack 53.18-r1. The standalone solvers and harnesses use C++17.

Linux support is new and has yet to be confirmed on a real Linux PC or Steam Deck.
Please report any problems. On Linux, both `dflight glow auto` and `dflight glow sdl`
use SDL. The Linux workflow builds `dflight.plug.so` with GCC 11 and tests it
under Xvfb with software rendering.

1. Clone DFHack at tag `53.18-r1` with submodules.
2. Link this folder to `dfhack/plugins/external/df-lighting` and add
   `add_subdirectory(df-lighting)` to `dfhack/plugins/external/CMakeLists.txt`.
3. Configure and build the `dflight` target in Release.
   If `codegen.pl` crashes with exit code -1073741819 (seen with Strawberry Perl
   5.42), replace its last line, `exit $errorlevel;`, with
   `STDOUT->flush(); require POSIX; POSIX::_exit($errorlevel);`.
4. The install rules place the plugin in `hack/plugins/`, `data/chandelier.png`
   in `hack/data/dflight/`, all 25 PNGs from `data/icons/` in
   `hack/data/dflight/icons/`, and `workshop/dflight-uninstall.lua` in
   `hack/scripts/`. Use the same paths for a manual install.
5. For craftable torches and fixtures, install `mod/` as a Dwarf Fortress mod
   and select it when creating a world. The plugin's lighting also works
   without the fixture mod.

## Use

    enable dflight                   enable and remember
    disable dflight                  disable and remember
    gui/dflight                      settings window
    dflight                          print settings, active backend and update timings
    dflight ambient <0-100>           underground and indoor light level (default 25)
    dflight night <0-100>             outdoor light level at night (default 38)
    dflight moon on|off               moon phases vary outdoor night brightness (default on)
    dflight glass on|off              coloured glass and floor patterns (default on)
    dflight fungi on|off              glowing cavern plants (default on)
    dflight glows on|off              extra material, ghost and creature lights (default on)
    dflight glow                     toggle glow (default on)
    dflight glow auto                SDL on Linux, Direct3D 9 with SDL fallback on Windows
    dflight glow sdl                 force the SDL glow backend
    dflight glow d3d9                force the Direct3D 9 glow backend on Windows
    dflight glow on|off              switch glow on or off using the selected backend
    dflight bounce <0-100>            bounce light with glow (default 50, 0 off)
    dflight daynight on|off           seasonal day/night lighting (default on)
    dflight shadows on|off            sun shadows from trees and walls (default on)
    dflight daylength <game days>     cycle length (default 7, fractions allowed);
                                      adventure mode always uses 1
    dflight time <0-1|auto>           test phase (0 midnight, 0.5 noon, auto follows time)
    dflight moonphase <0-27|auto>     test moon phase (0 full, 14 new, auto follows calendar)
    dflight weather <clear|cloudy|rain|snow|fog|auto>
                                     preview sky lighting and weather effects
    dflight rain on|off|auto          rain, splashes, and snow (default auto)
    dflight clouds on|off             drifting cloud shadows (default on)
    dflight fog on|off|auto           outdoor fog, local mist, and steam (default auto)
    dflight fireflies on|off          warm-season fireflies (default on)
    dflight water on|off              water tint, ripples, and shimmer (default on)
    dflight visitors on|off           torchlight around visitors (default off, display only)
    dflight dwarves on|off            dim warm light around fort citizens in the dark (default off, display only)
    dflight burnout on|off|<days>     torch lifetime (default off, on uses 7, 0 off)
    dflight fixtures                 count fixtures by status
    dflight test                     toggle the alignment test pattern
    dflight testlight stand <x> <y> <z>
                            light a tile as a fixture would, without the mod
                            (stand, copper, iron, tin, chandelier, iron_chandelier,
                             campfire, lantern, wall_n, wall_s, wall_e, wall_w or a
                             wall name prefixed with copper_, iron_ or tin_, e.g. tin_wall_n)
    dflight testlight clear remove the test lights (they are never saved)
    dflight uninstall                remove the plugin and its DFHack files
    dflight uninstall lights         also clear saved light records in the loaded fort (save to keep)
    dflight-uninstall                run the uninstaller directly (also works when the plugin did not load)

The plugin starts enabled with automatic glow on a first install. It saves
the enable state, lighting settings, and effect switches in `dfhack-config/dflight.conf`. The
time, moon phase and weather overrides, alignment pattern, and test fixtures last for
the current session. Test fixtures are cleared when the map unloads, but stay when
the plugin is reloaded.

`gui/dflight` also has **Bright preset** (`night` 80, `ambient` 60, `bounce` 75)
and **Performance preset** (`bounce` 0 and `shadows`, `clouds`, `fog`,
`fireflies`, `water`, and `rain` off, leaving lighting, day/night and glow alone).
Before applying a preset, the window saves your previous values for the settings
it touches in `dfhack-config/dflight-preset.json`; clicking the active preset
again restores them, even after reopening the window or restarting the game.
Switching directly between presets still remembers your values from before the
first preset, and **Reset to defaults** clears the saved preset.

Run `dflight` to see whether a time, moon phase or weather preview is still active.
Restore the simulation with `dflight time auto`, `dflight moonphase auto` and `dflight weather auto`.

The test pattern is a checkerboard on world tiles with a magenta tile every 10
tiles. It should stay stuck to the terrain while scrolling and zooming.

## What is lit

- Outdoor light follows a seasonal cycle. The sun rises in the east, sets in
  the west, and casts shadows from walls and trees. Clouds, rain, snow, and
  fog affect outdoor color and direct sunlight. Daylight spills about six
  tiles indoors. Turning day/night off restores full outdoor light.
- Magma (also seen through open space up to three levels down), fires, fire
  creatures, and working furnaces and forges cast light. So do workshops and
  furnaces from other mods while a job there uses fuel or makes ash or charcoal,
  or while a magma-powered one works. Water, smoke, steam,
  and mist absorb light as it passes through them.
- Walls are lit on their open faces, fading out within the tile, and cast shadows.
- Undiscovered tiles never emit or pass light.
- Carved and constructed fortifications (stone or ice) are walls that light
  passes through.
- Closed doors, closed floodgates and the wall of a raised bridge stop direct,
  glow and bounce light. Open doors, windows, grates and bars pass it. A closed
  hatch or a lowered bridge hides the magma below it.

## Glass and window light

Daylight spilling indoors, lamps, fire and magma pick up colour as they pass
through finished windows and glass grates. Each pane absorbs some of the
other colours, so two panes in a row combine. Clear and crystal glass absorb
at most about 6% per channel. Gem windows average the filters of their cut
gems. Colours come from solid material colours, including modded materials
marked `IS_GLASS`. Bars and non-glass grates cast shadows without tinting.

On lit floors, the strongest direct ray through a frame projects a
window sash, lattice or stripes, straight out from the wall it sits in. The drawing uses distances from the frame
in world tiles and fades with the light. It stays steady during flame flicker.
Bounce and light carried through openings keep the colour. A floor grate
or bars can project straight down onto the next floor. Diffuse bounce
casts no pattern. The SDL and Direct3D glow passes
read the same filters from the shadow map. No extra emitter occupies the
window tile. `dflight glass off` disables both tint and patterns.

## Dark areas

Two settings decide how dark the darkest places get; neither ever lowers light
from a lamp, fire or daylight.

- `ambient` is the floor everywhere without a view of the sky: underground,
  roofed rooms on the surface, rock and undiscovered tiles, on every z-level.
- `night` is the strength of the blue moonlight on tiles open to the sky on an
  average (half moon) night. With `dflight moon on` (the default), nights follow
  the game's 28-day lunar calendar, brighter around a full moon (phase 0) and
  darker around a new moon (phase 14); at the default 38%, night ranges from
  about 49% to 27%, while 0% and 100% stay fixed. Turn `dflight moon off` for a
  constant night level. Bad weather never makes the day darker than the night.
  Water, smoke and mist, cloud shadows and fog still darken what lies under
  them, in proportion.

## Extra glows

`dflight glows off` restores the previous creature lighting and turns off the
extra sources below. The switch is saved and starts on. The separate
`dflight glow` command controls soft shadows and the glow rendering pass.

- Discovered adamantine walls, floors and constructions give off a cool blue
  light. The plugin checks the feature or mineral assignment at that square,
  or the construction's own material. It recognises `DEEP_SPECIAL` ore and
  its thread metal, plus `DIVINE` materials marked `IS_METAL`.
- The underworld's glowing barriers and glowing floors have a pink tint.
  Eerie pits have none.
- Active ghosts give off pale light only after announcement and while visible.
  Creatures can also glow from a species glow symbol, a game-marked glow
  such as eyes, or body layers made of the same luminous materials.

These faint lights reach at most one open tile in each cardinal direction on
the viewed level. They never stack, bounce, travel between levels or compete
with existing emitters, including Lua lights. The worker applies them after
building the glow scene, so a metal floor adds no lights to the renderer.

Existing luminous creatures keep their reach and use the caste's glow
foreground and brightness when supplied, falling back to the species glow
colour for a species glow symbol. Fire and magma keep their original colours.

## Glowing caverns

Living cavern plants give off a weak coloured light, on discovered tiles only.

| Plant | Colour | Plant | Colour |
| --- | --- | --- | --- |
| fungiwood | yellow-green | spore tree | teal |
| tower-cap | pale cyan | blood thorn | crimson |
| tunnel tube | violet | goblin-cap | rose |
| black-cap | deep indigo | nether-cap | cold blue |

Shrubs (plump helmet, dimple cup, pig tail, cave wheat, sweet pod, quarry bush)
and floor growth (cave moss, floor fungi, underlichen) show only a faint colour
on their own tile.

Each plant is bright, medium, dim or dark and has its own shade, fixed by where
it grows. The brighter trees and saplings cast a soft halo, 5 tiles far, and
some shed slow drifting spores. With `dflight glow` they also have glow lights
that breathe over 6 to 12 seconds, out of step with each other. Neighbours share
halos (per species, 4 x 4 tiles) and glow lights (8 x 8 tiles, the brightest
plant's colour); glow lights are dropped first where a square has too many. The light does not bounce and does not pass to
other z-levels. Without glow the colours and spores remain but nothing pulses.
Status: checked in game on Windows (2026-12-08).

## Weather and water

Rain, splashes, snow, drifting cloud shadows, fog, and fireflies appear on
discovered outdoor tiles. Fog thins near lights that reach it, including when
glow is off. Visible mist and steam flows also carry local haze, even indoors.
Fireflies favor grass, plants, and water on clear, warm nights.
`dflight weather auto` follows the embark, and the other weather modes preview
the chosen conditions with the effect switches applied. Weather overlays can
run with day/night lighting off. Fireflies use the day/night cycle.

By default, `dflight rain auto` pauses our rain, splashes, and snow while
Rain Visuals or Detailed Weather draws them. `dflight fog auto` pauses our
outdoor fog while Detailed Weather draws fog. Local mist and steam continue,
and the sky still darkens. Run `dflight` to see which mod draws each effect.

Use `dflight rain on` or `dflight fog on` to draw both mods' effects together.
A `dflight weather` preview also draws our effects in auto mode.
`dflight rain off` hides our precipitation and `dflight fog off` hides our
fog, mist, and steam, even during previews.

Water gains a blue depth tint, moving ripples, and shimmer from the sky and
nearby lights. The effect softens over creatures and items. Water can appear
indoors or outdoors and includes brooks and water visible one level down.

These SDL2 effects are anchored to world tiles and keep moving while the game
is paused. They are clipped to the main map viewport. Tile lighting draws
first, followed by water, sun shadows, cloud shadows, fog, glow, chandeliers,
and particles.

## Sun shadows

Walls cast straight-edged shadows from their bases. Tree trunks connect the
base to a canopy projected from the branches, twigs and leaf cells above.
The shadows point west in the morning, are shorter and point north at noon,
and point east in the evening. The penumbra widens with distance from the
caster, fading through three bands into direct light. Shadows retain a cool
skylight tint. Each visible ground level receives its own shadows, up to eight
levels below the camera. Ramps limit the darkness at a wall base.
On water, wall shadows have feathered edges even at bank corners and retain
40% of their darkness. Tree shadows keep their usual strength.
Cloud cover softens and fades the shadows, and they disappear under
overcast skies, rain or fog. Wall tops and underground tiles are excluded.

Use `dflight shadows off` to skip sun-shadow geometry and rasterization while
keeping the day/night cycle and lamp shadows. This can help in dense forests.

The plugin reads geometry on the core thread and rasterizes shadows on the worker
at eight samples per tile along each axis. It reuses the result until the view,
geometry or quantized sun changes. When scrolling through dense forests under
the same sun, unchanged trees keep their shadow samples in the overlapping area.
Casters can reach 32 tiles, and tree and wall geometry
is scanned up to eight levels above the viewed one. SDL2 composites the result
with linear filtering before the glow pass. It works with either glow backend
and with glow off. The tile solver still supplies sky colour and interior light.

## Light between levels

Status: checked in game on Windows (2026-12-28).
Steps for the in-game check: [CHECK-LEVELS.md](CHECK-LEVELS.md).

Light passes up and down through open space, channelled holes, down and up/down
stairs and the open tops of ramps, up to 3 levels each way, keeping three
quarters of its strength per level. It then spreads out from the opening. Solid
floors, closed hatches and lowered bridges stop it, as do undiscovered tiles.
Daylight that DF does not already mark as outside (the spill at an indoor
stairwell, say) travels the same way. Magma seen from above is drawn as before;
no second light is added on those tiles.

`vertical.h` solves the neighbouring levels and puts a dimmer emitter at each
opening on the viewed one. Light from above is only carried down and light from
below only up, so it does not go down one hole and come back up another. Levels
are only read where there are openings. In the tests, for a 200 x 120 view with
torches on all seven levels, solving them takes 5 to 7 ms; reading the map in
game is not measured. `dflight` prints the time of the last and worst map update.

## Fixtures

The `mod` folder adds buildings (custom workshops) that the plugin lights once
they are fully built on a discovered tile. The Carpenter's **make torches**
reaction makes two torch items from one log. With the plugin enabled in
graphics mode, open **Build > Lighting** using the lantern icon. Standing torches
come first, then wall torches by colour, chandeliers, campfires and lanterns. Pick the side with
the supporting wall. For example, place a **Red Wall Torch (N)** on the floor
immediately south of the wall. Smelt cassiterite for tin bars.

Any civilisation can use them. The raws give the lights to the vanilla dwarves
only, so when a fort loads, the plugin permits them for the fort's own
civilisation, modded ones included, whether the lighting is on or off. This
stays in memory: neither the save nor any raw file is edited. The world still
has to be created with the fixture mod.
Status: checked in game on Windows with a home-made test race (2026-12-28).

| Building | Materials | Light | Radius |
| --- | --- | --- | --- |
| Amber Wood Torch | 1 torch | amber | 7 |
| Green Copper Torch | 1 torch and 1 copper bar | green | 7 |
| Blue Iron Torch | 1 torch and 1 iron bar | blue | 7 |
| Red Tin Torch | 1 torch and 1 tin bar | red | 7 |
| Amber Wall Torch (N/S/E/W) | 1 torch | amber | 6 |
| Green Wall Torch (N/S/E/W) | 1 torch and 1 copper bar | green | 6 |
| Blue Wall Torch (N/S/E/W) | 1 torch and 1 iron bar | blue | 6 |
| Red Wall Torch (N/S/E/W) | 1 torch and 1 tin bar | red | 6 |
| Chandelier | 1 log | amber | 8 |
| Iron Chandelier | 1 log and 1 iron bar | amber | 8 |
| Campfire | 1 log | warm orange-amber | 9 |
| Lantern | 1 torch and 1 iron bar | amber (steady) | 8 |

DF stores building definitions in the world. Create a new world with these
raws for the extra recipes, including campfires and lanterns. Older worlds
(including 0.19 worlds) keep working as before with their original building
codes, materials and tooltips, and only newly generated worlds offer campfires
and lanterns. Disabling the plugin returns the entries to Workshops.

Fixtures cast no shadows themselves. The flicker, and a wall torch's glow
sitting towards its wall, need `dflight glow`; the tile lighting is steady and
centred on the tile.

With visitor torchlight enabled (`dflight visitors on`, off by default),
eligible non-dwarven visitors are lit by a torch-sized light that follows them,
as long as the fort has at least one spare torch (a Dynamic Lighting torch that
is not forbidden, owned or in use; torches in stockpile bins count) and they
are underground in darkness or outdoors during the lighting cycle's night.
This is a display effect only: visitors do not pick up, hold or carry a torch,
the torch stays in your stock, and their sprites and behaviour do not change.
The spare torch is just the condition that the fort has made torches. Visitors
who are dwarves, citizens, hostile or good at seeing in the dark are left out.

With `dflight dwarves on` (off by default, fortress mode only), the fort's own
citizens (whatever race the fort plays) get a smaller, dim warm light in the
same dark underground areas or outdoors at night. This is a display effect only,
needs no torch in stock, and works on its own or alongside `dflight visitors`.
Dead, caged, chained, hostile and hidden-tile citizens are left out, and
crowded citizens share glow lights so a busy hall does not wash out.

With burnout enabled, standing and wall
torches go dark when their lifetime expires. After at least one game day a
fixture can relight by consuming a spare torch from fort stock. Torch ages are
stored with the fortress site. Chandeliers, campfires and lanterns burn indefinitely.

A chandelier hangs above dwarves and items, so the plugin draws it itself, over
2 x 2 tiles, from a 64-pixel frame in `hack/data/dflight/chandelier.png`.
The building graphic is only a faint floor shadow. `mod/make_art.py` generates all the art.

Other mods can add lights of their own: see [MOD-LIGHTS.md](MOD-LIGHTS.md).

### Adjust one light

Click a finished light to see its controls. The building icon, name,
rename quill and remove button stay in the header. The panel covers the
stockpile link button, workshop tabs, task controls and item list. Clicking
the covered area only operates light controls. Other workshops keep their
usual sheets.

The DLL checks the native sheet corners and labels before drawing. If the
layout is different or too small, it falls back to the small panel below
**Add new task** on **Tasks** and leaves the workshop controls visible.
Pending building jobs, including removal, keep their native sheet. Restore
the DFHack overlay with `overlay enable dflight.light` if needed.

* Click **On** or **Off**. Off leaves the building in place without emitting
  light. Turning it back on keeps its settings. Wall support and burnout
  still apply. Off torches take no replacement fuel while off.
* Click or drag either slider in steps of 10 percentage points. **Intensity**
  runs from 10% to 150%. **Size** runs from 40% to 200% of the radius in
  the table, rounded to whole tiles. Larger lights reach more tiles and
  cost more to draw.
* Click a colour to apply it immediately. Amber is free. Red costs one tin bar, yellow one gold bar, green one
  copper bar, cyan one zinc bar, blue one iron bar, purple (magenta) one
  nickel bar and neutral white one silver bar. No refunds.
  The original construction materials stay in the building.
* **Reset** turns the light on and restores both sliders and the original
  colour. The name stays. Returning to a different metal colour still costs
  its bar. If none is available, nothing changes. Chandeliers, campfires and
  lanterns reset to amber for free. Chandeliers saved with the old warm white
  now start amber too. Campfires and lanterns keep their own art and flame
  colour when recoloured in the panel; only their emitted light changes colour.

A spare bar is a whole, single bar on a revealed tile, including one in
an available bin. Reserved, forbidden, owned, carried and installed items
do not count. The panel refreshes stock twice a second and checks it again
on click. No hauling job or route check is involved.

The colour table reads down the left column, then down the right.
Saved colour IDs 0-4 retain their original meanings; yellow, cyan, purple
and white use 5-8. Record version remains 1. Older worlds need only the
new plugin to select these colours, with no new buildings or raws.

The DLL supplies the overlay. DFHack stores overrides under
`dflight/lights/<building id>` at the fortress site. Unchanged lights use
the table above. The core thread reads the records, removes stale entries
and copies adjusted emitters into the map snapshot. An off light contributes
no emitter. The worker receives no building or item pointers.


## Glow

`dflight glow` adds soft shadows and glow over the tile lighting, with brighter
magma and flames and gentle flicker. Outdoor glow becomes stronger at night.
Undiscovered tiles receive no glow. Connected groups of similar fire or magma
sources share lights within 3 x 3 squares. Each fixture has its own light. The
Direct3D pass draws squares of 8 x 8 world tiles, each with the lights that can
reach it (at most 64, fixtures first), so there is no limit for the whole view
and a magma lake looks the same wherever it is on screen. Animated lights
request redraws up to 20 times a second. Automatic mode
uses the Direct3D 9 shader pass where available and switches to the SDL2 glow
if the active renderer or shader cannot support it.

`glow.h` prepares the occluder map and lights. `glow_d3d9.cpp` runs the HLSL
pass. `glow_sdl.cpp` rasterizes at two samples per tile per axis and composites
through streaming textures. The SDL fallback visits each light within its
radius without the Direct3D region cap. SDL software renderers use additive
bounce fill.

## Bounce light

Status: works in game on Windows (checked 2026-12-07 in a test corridor; 50 FPS while scrolling). Daylight at entrances was checked in game on 2026-12-28 with step 7 of [CHECK-LEVELS.md](CHECK-LEVELS.md).

While the glow is on, light from magma, fire and daylight also spills round
corners and through doorways as a warm fill, mostly where direct light does not
reach. It passes only between neighbouring open tiles (diagonally only if both
tiles beside the step are open), so sealed rooms and the far side of walls get
none. Undiscovered tiles take no part. Daylit tiles are not filled, and the fill
fades in with distance from daylight, so an entrance has no bright edge.

It fades evenly with the length of the path and ends after 20 to 44 tiles,
depending on the strength (32 at the default 50). Strengths below 50 are also
dimmer. The shader first brightens the map art by it, then adds a little colour.

Floors get less of it within about a third of a tile of a wall, down to 60% at
the wall, so rooms keep dark edges where the fill would flatten them. Light that
comes straight from a lamp, fire or magma is not reduced there. The Direct3D pass
also dithers the brightening, so that long fades show no steps. Status: checked
in game on Windows (2026-12-28).

`bounce.h` works it out on the CPU, one value per tile, reading as far beyond the
view as the light can travel, and only again when those tiles change (scrolling
counts). For a 200 x 120 view the solver takes about 2 ms on the development PC;
reading the extra tiles is not measured.

## Performance

The map is read on the game's core thread, and the lighting is then composed on
a worker thread. While the game is paused and the view is unchanged the map is
only read once a second, so an edit made by a script can take that long to show.
`dflight` prints the time of the last and worst map update.

For a comparison, run `dflight`, pan across the same area for several seconds,
then run it again. The peak map read is time on the core thread gathering inputs.
The worker peak covers composition of snapshots the core thread collected.
Core wait measures blocking for a new view after jumps, zooms or level changes.
A timeout means the worker had not finished in 250 ms. These peaks reset on
each report and can come from different frames. They exclude GPU rendering.

Stepping onto a level with a dense planting of giant mushrooms can stall for
a moment. On a test level with 130 of them, pressing the level key froze the
game for about half a second, and the time was the same with everything on,
with the fungus lights off, with glow off and with the plugin disabled. The
stall comes from the game itself.

## Steam Workshop package

    powershell -ExecutionPolicy Bypass -File tools\package-workshop.ps1 -Dll <dflight.plug.dll>

Add `-LinuxPlugin <path to dflight.plug.so>` to include the Linux build under
`plugin/linux64/`. Without it, the package is Windows only and the installer
leaves Linux installations untouched.

This puts the mod folder in `dist/workshop/df_lighting`: the fixture mod, the
Windows plugin, optional Linux plugin, images, `plugin/dflight-uninstall.lua`,
`scripts_modinstalled/dflight-install.lua` and the `gui/dflight` window. To
publish, copy it to `<DF folder>/mods/mod_upload/` and upload it from the game.
Players also need DFHack.

DFHack only loads plugins from its own folder, so on startup the script copies
the plugin, images, `gui/dflight`, and `dflight-uninstall` there and loads the
plugin. It does nothing if the mod was built for another DFHack version (set
with `-DFHackVersion` when packaging).

To remove the plugin cleanly, run `dflight uninstall` in the DFHack console (or
`dflight-uninstall` if the plugin failed to load, e.g. after a DFHack update),
then quit the game and unsubscribe. When installed from the mod, the
uninstaller writes an override script at
`dfhack-config/scripts/dflight-install.lua` so neither the current nor any older
mod installer copies the files back while you are still subscribed; it then
unloads the plugin, removes `hack/plugins/dflight.plug.so` on Linux or
`hack/plugins/dflight.plug.dll` on Windows (renaming the DLL to
`dflight.plug.dll.removed` if Windows keeps it locked; DFHack does not load
`.removed` files), and deletes only our installed data, config, and script files
without touching saves, mod folders, or DFHack's own files. What stays on disk
afterward is `dfhack-config/scripts/dflight-install.lua` (safe to delete after
unsubscribing; it does nothing once the mod folder is gone), your saves, and the
mod folders (Steam removes the Workshop copy when you unsubscribe). Run
`dflight uninstall lights` while a fort is loaded to also delete our saved light
settings and torch burn records in that fort, then save the game for that to
stick. Typing `dflight-install` by hand, resubscribing, or receiving a mod
update removes the override script and installs again. If you unsubscribe
without running `dflight uninstall`, the copied plugin stays on disk and still
loads at startup with lighting off; to remove it by hand after closing DF,
delete `hack/plugins/dflight.plug.so` on Linux or
`hack/plugins/dflight.plug.dll` on Windows, along with `hack/data/dflight/`,
`hack/scripts/gui/dflight.lua`, and `hack/scripts/dflight-uninstall.lua`.

The installer checks the plugin and its images and the window script before swapping files. A lock
or failed swap stops the update. If a retry reports leftover `.dflight-old`
or `.dflight-new` files, close DF before inspecting them. The former are
backups, the latter are staged files. Keep the backup if its live file is
missing. The subscription marker is `hack/data/dflight/source.txt`. A missing
marker indicates a manual install. A broken marker or an unrelated source
folder keeps automatic startup off.

`mod/make_art.py` regenerates art and fixture raws with Pillow. Release
metadata lives in `mod/info.txt` and is maintained separately. Packaging
requires the existing Workshop ID and a description without embedded colons.

For each upload, raise `NUMERIC_VERSION` in `mod/info.txt`.

## Layout

    src/            plugin entry point and shared headers
    src/light/      tile light, bounce light, z-levels
    src/glow/       glow and soft shadows (Direct3D 9 and SDL)
    src/sky/        day/night cycle and sun shadows
    src/weather/    rain, snow, fireflies, clouds, fog, water
    src/game/       map reads, torches, burnout, visitors, build-menu icons
    tests/          standalone tests and the glow harness
    demo/           DFHack scripts that build and play the showcase tour
    data/           images the plugin loads at run time
    mod/            the Dwarf Fortress mod with the buildable fixtures

## Tests

From a VS x64 command prompt:

    tests\run.bat

This builds and runs the standalone tests, then `glow_harness`, which compiles
the shaders and renders test scenes on a real Direct3D 9 device. Run a single
test with, for example, `tests\run.bat test_light`. Output goes to
`build-tests`, including the `.bmp` previews that `test_sky` and the harness
write.

Set `SDL2_INCLUDE_DIR` to the folder containing DFHack's `SDL_render.h`
before running the suite to include the SDL CPU rasterizer tests. No SDL DLL
is required for that test. Additional checks from the repository root are

    tests\run.bat bench_render
    tests\run.bat bench_compose
    powershell -ExecutionPolicy Bypass -File tools\check-plugin.ps1 -Project <path-to-dflight.vcxproj>
    lua tests\test_install.lua
    lua tests\test_uninstall.lua
    lua tests\test_presets.lua
    powershell -ExecutionPolicy Bypass -File tests\test_package.ps1 -Lua <path-to-lua.exe>

The syntax check uses the generated Release x64 project, with this checkout's
sources. The Workshop tests use Lua 5.3 or later, Python and Pillow. They use
mock DFHack commands and dummy files under `build-tests`.

## Showcase tour

The scripts in `demo/` rewrite the map around the fort. They only run in a save
folder named `region3`: use a throwaway world and never save it afterwards.
Create it with the fixture mod, copy the scripts to `dfhack-config/scripts/`,
embark, then run:

    enable dflight
    dflight-demo setup
    dflight-grove
    dflight-demo start      about 2 minutes, repeating; dflight-demo stop ends it

## Research

See [docs/research](research/README.md), and [working with other mods](compatibility/README.md).

## Colour-selected fixture textures

Standing and wall torches use native viewport texture replacement in `game/flames.cpp`.
The fortress render hook restores prior substitutions before DF renders, then substitutes
copies of the building layers after DF has composed them. Main and all eight lower
viewports are covered, including signposts seen through openings. Creature, item, cursor
and interface layers are never touched. Native composition retains zoom, scroll, clipping
and occlusion. Generated material textures are accepted only when their alpha silhouette
matches the raw's built fixture; unrelated graphics are left alone.

`mod/make_designs.py`, next to the original `make_art.py`, authors seven original designs:
vine, pointed silver spear, heavy brazier, solar ring, cage lantern, crescent and marble
altar (green, blue, red, yellow, cyan, purple, white). It generates `game/torch_designs.h`:
7 colours x 5 mount directions x 2 burning states x 32x32 RGBA pixels. Flame coordinates
are explicitly authored in each design, never inferred from body colours. Off tiles are
rendered from the body alone, restoring its outline and any pixels behind the flame.
`flame_logic.h` maps materials to a shared direction and colour/burning appearance key.
The 20 torch kinds in FIXTURES (wood/copper/iron/tin, each standing and N/S/E/W) all use
the selected design. Campfires and lanterns are skipped and keep their own building art.
Amber and legacy WarmWhite keep each kind's original frame; metal-native flames
are translated back to amber using explicit authored flame pixels.
`flame_masks.h` removes only its native flame when extinguished. That mask is generated
by `python tools/generate-flame-masks.py` from the original art before wall enamel
substitution. No raw IDs, construction recipes or persistence versions change.

Texture creation and the single initial handle resolution happen only on the core thread,
in a loaded map, outside reshape and post-init texture clear. Only newly created owned
handles are resolved; overlay callbacks never look up handles. Reserved surfaces remain
owned by DFHack until shutdown, with at most 512 generated copies per plugin lifetime.
Every use validates slot bounds and surface identity; unavailable or stale slots fall
back to native art. Content hashes identify copies across world loads. No viewport
pointer survives a call. No new texture calls occur during world generation.

There are at most 16 generated appearances per torch source (seven lit/off pairs,
amber off, and amber lit for material raws with coloured flames), so 20 kinds need
at most 320 slots for one source texture per kind. Additional material
texture content variants share the same 512-entry cap. DFHack 53.18-r1 reserves 10,000
slots globally; the plugin also loads up to 25 menu icons (only for fixtures present in the
world). Other plugins can consume that
shared reserve; safe fallback and slot checks remain necessary. No handles or texture
positions are serialized. A full plugin unload retains DFHack-owned surfaces until
process shutdown, so repeated unload/reload cycles may consume additional slots.

The generated header is compiled into the existing DLL. Workshop packaging needs no
new runtime file. Regenerate it with `python mod/make_designs.py`; validate with
`python tests/test_designs.py` and `tests/run.bat`.

Chandeliers retain their existing render-thread SDL sprite path and clipping; a per-colour
atlas cache changes only the source atlas's exclusive flame alpha (240). Wax, frame and
chains are unchanged. Atlas textures are released through the existing render-thread
cleanup and rebuilt for a new renderer. Above-level visibility remains existing behaviour.
