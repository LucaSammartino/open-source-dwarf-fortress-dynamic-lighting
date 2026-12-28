# Open Source Dwarf Fortress Dynamic Lighting

> **Disclaimer:** this project was made entirely by AI. Claude planned, built,
> tested and documented it, with help from Codex and Gemini workers. No human
> wrote or reviewed any code; a human only asked for features. Use it at your
> own risk.

Dynamic lighting for Dwarf Fortress, as a DFHack plugin (53.18-r1). MIT licence.

- Torchlight and magma glow with soft shadows, bounce light and light across z-levels
- **Build > Lighting** with standing and wall torches in amber, green, blue and red, chandeliers, campfires and lanterns
- Glass and gem windows colour passing light. Frames, grates and bars cast soft
  patterns on lit floors. Use `dflight glass off` to disable both effects.
- Day/night cycle with seasons, moon phases and sun shadows, also from trees and buildings on lower levels
- Rain, snow, fog, cloud shadows, fireflies and animated water
- Bioluminescent caverns: each fungus tree its own colour, breathing slowly, with drifting spores
- Faint light from exposed adamantine, glowing barriers and floors, visible ghosts and more creatures. Turn it off with `dflight glows off`.
- Optional (off by default): torchlight that follows non-dwarf visitors in the dark while your fort has a spare torch. It is only a light: visitors do not actually carry a torch. `dflight visitors on` turns it on.
- Optional (off by default): a smaller, dim warm light around your fort's own citizens in the dark, with no torch required (`dflight dwarves on`, display only).

**Settings window:** type `gui/dflight` in the DFHack console. It includes
**Bright** and **Performance** presets; click an active preset again to restore
your own settings.

**Too dark?** In the DFHack console, `dflight ambient 50` brightens underground
and indoor areas (default 25), and `dflight night 60` brightens nights outdoors
(default 38). Both take 0 to 100.

**Dense forests slow to scroll?** Try `dflight shadows off` to keep the
day/night cycle and lamp shadows while skipping sun shadows. Restore them
with `dflight shadows on`. Run `dflight` to check the current settings and timings.

**Removing it?** Type `dflight uninstall` in the DFHack console (or `dflight-uninstall` if the plugin did not load), then quit and unsubscribe.

[Install, commands and technical details](docs/DETAILS.md)

**Get it:** [Dynamic Lighting on the Steam Workshop](https://steamcommunity.com/sharedfiles/filedetails/?id=3854490667) (requires DFHack). The newer torch colours, wall torches, iron chandelier, campfire, lantern and Lighting menu entries need a newly generated world.

Linux support is new and has yet to be confirmed on a real Linux PC or Steam Deck. Glow uses SDL on Linux. Please report any problems.

To remove it on Linux, run `dflight uninstall` in the DFHack console (or `dflight-uninstall` if the plugin did not load), then quit and unsubscribe. To remove it by hand instead, unsubscribe or remove the local mod, close the game, then delete `hack/plugins/dflight.plug.so`, `hack/data/dflight/`, `hack/scripts/gui/dflight.lua` and `hack/scripts/dflight-uninstall.lua`.

## Video

A 2-minute tour: the settings window, then the effects. Click to watch.

[![Watch the tour](docs/screenshots/tour-thumb.jpg)](https://www.youtube.com/watch?v=kMJy_BYEwpc)

## Screenshots

Some scenes were set up by script to show an effect.

**Lower levels:** trees and buildings on the ground below cast shadows too.
![Shadows seen from one level up](docs/screenshots/lower-shadows.jpg)

**Wall torches:** every colour comes as a standing torch and as wall torches for all four wall sides. Amber, green, blue and red rooms.
![Wall torches in four colours](docs/screenshots/wall-torches.jpg)

**Lighting menu:** all 24 lights have their own category in the Build menu.

**Light panel:** click any light to rename it, switch it on or off, change its intensity and size, or change its colour for one metal bar (tin for red, gold for yellow, copper for green, zinc for cyan, iron for blue, nickel for purple, silver for white; amber is free). It works on lights you have already built.

![Light panel](docs/screenshots/light-panel.jpg)

### Flame colours and torch designs

The panel colour changes both the flame and the stand or wall bracket on existing
wood, copper, iron and tin torches. Amber keeps each fixture's original drawing.
Green has a twisting vine, blue a pointed silver holder, red a heavy brazier,
yellow a solar ring, cyan a cage lantern, purple a crescent, and white a fluted altar.
The shapes remain visible when switched off or burned out, with no flame.
All four wall directions are supported. Chandeliers keep their shape and take the colour in their candle flames.
Campfires and lanterns change light colour in the panel while keeping their own art and flame colour.
No new world or building raws are needed for these panel-selected designs.

![The eight torch colours and designs](docs/screenshots/torch-designs.png)

Original pixel art is authored in `mod/make_designs.py` and embedded in the plugin;
run `python mod/make_designs.py` after editing it. Add
`docs/screenshots/torch-designs.png` to that command to redraw the sheet above.
No additional runtime asset ships.

![Lighting category in the Build menu](docs/screenshots/lighting-menu.jpg)

**Coloured torches:** wood burns amber, a copper bar green and an iron bar blue. Below them, the two chandeliers.
![Amber, green and blue torches and two chandeliers](docs/screenshots/light-colors.jpg)

**Settings window:** presets, sliders and toggles, with a reset to defaults button.
![Settings window](docs/screenshots/settings.jpg)

**Underground:** torches, chandelier and magma, with doors and pillars blocking light.
![Underground fort lit by torches](docs/screenshots/underground.jpg)

**Mushroom grove:** each fungus tree has its own colour, mixing with its neighbours' and with magma.
![Glowing mushroom grove](docs/screenshots/mushroom-grove.jpg)

**Cavern:** a magma lake beside dark water.
![Magma lake in a cavern](docs/screenshots/cavern.jpg)

**Day and night:** the same spot at noon, dusk, night and dawn.
![Noon, dusk, night and dawn](docs/screenshots/day-night.jpg)

**Night on the surface:** moonlight, with warm pools around the torches.
![Torches at night](docs/screenshots/night-torches.jpg)

**Tree shadows** under a clear sky.
![Tree shadows](docs/screenshots/tree-shadows.jpg)

**Rain** with splashes.
![Rain](docs/screenshots/rain.jpg)

**Snow.**
![Snow](docs/screenshots/snow.jpg)

**Fog.**
![Fog](docs/screenshots/fog.jpg)

**Fireflies** on warm, clear nights.
![Fireflies](docs/screenshots/fireflies.jpg)
