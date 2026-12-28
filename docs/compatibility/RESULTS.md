# Tests with real Workshop mods

Played in separate test copies of the game on 2026-12-28: DF 53.18, DFHack 53.18-r1,
Dynamic Lighting 0.18 with a build of `main` at a76c71a (after PR 15), one new world per race mod.
The three fixes named below were tested again on a build that has them.
"Seen" means it was on screen or printed by the game. Anything worked out from files
or code is marked "inferred".

## Race mods

For each: create a world, embark as the race, let a citizen make torches at the
carpenter's workshop, build one from **Build > Lighting**, look at it by night, save,
return to the title and load again.

| Mod (version) | Played as | Result |
| --- | --- | --- |
| Playable Races: Stella Elves (0.21) | `SM_CV_STELLA` | Works |
| Intro's Kobold Civ (1.47) | `DRAGONY` | Works |
| The Aeramore Expansion (7.41) | `AMAZON` | Works. It replaces the vanilla dwarf civilisation |
| Forthammer Fantasy (0.1.8.0) | `TOMB_KINGS` | Lights work. The mod has a crash of its own, see below |
| Topples' Lizardmen (1.2.2) | `TO_CV_LIZARDMAN` | Works. Needs a medium world to get a lizardman civilisation |
| All Races Playable (50.03) | `EVIL`, goblins | Works |
| Succubus Dungeon (20.2) | `SUCCUBUS` | Works |
| All Animal People (1.8) | `GOOD_DOG_ANIMAL_PEOPLE` | Works |
| Masterfork Overhaul (1.8.44) | `PLAINS`, humans | **Fixed.** Works with the change below |

Seen in all of them: the console line that the lights are now available, 22 lights and
the torch task permitted, a torch made and built by the race itself, and the torch
still standing and lit after loading. For Aeramore the full list in the Build menu was
not looked at separately.

**Masterfork.** The game refused to create a world with both mods, because ours
required `vanilla_entities` and `vanilla_items`, which Masterfork replaces. Those two
lines are gone from `mod/info.txt`. A world with only the vanilla data and our
mod is still accepted. Not tested: Dynamic Lighting placed before Masterfork.

**Forthammer crash.** Loading a fort in the same game session in which it was saved
crashed three times out of three. One of those was without our mod and with
the plugin unloaded, so it is not ours. After restarting the game the save loads fine.

## Art mods

Compared with lighting off, by day and by night near a torch. No clash found.

| Mod (version) | Result |
| --- | --- |
| See-Through Smoothing Designations (1.1), and the version with Priority (1.0) | Works. The thin outlines are faint in unlit rooms; they are subtle without our light too |
| Rounded Hills (1.7.2) | Works |
| Detailed Landscapes (2.4) | Works |
| Reduced Z-Level Fog (1.0), Bourbon's Dark Depths (1.1) | Works. By day our sun shadow covers much of a deep pit |
| Perspective Walls (1.16), Perspective Walls Rewalled (1.1.1) | Works. The front face of a wall takes the torch light |
| Workshops without floors (1.1) | Works |
| Transparent Glass Floors (1.0) | Works. A torch-lit room below a glass floor looks dark from above. Inferred: vanilla glass floors do the same |
| Flowing Water (1.0), Water Flow Indicator Arrows (1.0) | Works. See [River art mods](#river-art-mods) |
| DFCN Chinese translation | **Not tested.** It installs its own compiled programs, which cannot be read before running them |

Load order matters for these mods, with or without ours: both Perspective Walls mods go
before `vanilla_environment`, the others after the vanilla data. Workshops without
floors crashes world creation when it comes before the vanilla building art, also
without our mod.

## Lights and workshops from other mods

| Mod (version) | Result |
| --- | --- |
| Candlelight for Dynamic Lighting (Workshop 3863994528) | **Fixed.** Works with the change below |
| Crematorium (1.0) | Works. Dark when idle, a warm glow while it burns, dark afterwards. Seen with a real job that used fuel and made ash; the vanilla smelter looks the same |
| Torchlight (Workshop 3864669189) | **Real conflict, as expected.** Our warning shows in the game and in the DFHack console |

**Candlelight.** Plain, red, blue and purple candles light in their own colour, and
removing a candle removes its light. After `reload dflight` the lights never came
back, because the plugin dropped them and Candlelight cannot notice that. They now
stay through a reload, and still go when the map unloads. Seen with the fix: the
picture is the same before and after a reload, and the candles are lit again after
saving and loading.

**Torchlight.** Only its data files were loaded, not its program, so the double
darkening is inferred. The console warning also came once too often, while the game
was saving. It now comes once per load. When a fort is loaded a second time, DFHack
counts the message in the game as a repeat of the first instead of adding a line.

## Rain and water mods

Looked at by day and by night with both effects on, only theirs, only ours, and neither.
Rain Visuals was only looked at by day. All of this was seen. Detailed Weather has its own section below.

| Mod (version) | Result |
| --- | --- |
| Rain Visuals (2.10.0) | **Fixed.** Rain was drawn twice, its blue drops and our streaks and rings. Ours now pauses while the mod's overlay is on, and comes back when it is turned off |
| Improved Water (1.0) | Works, on a pond and at the sea. Its fine lines and waves lie together with our soft ripples, and get dark at night like the rest |
| Flowing Waves (1.3) | Works. Its waves run up the beach and get dark at night. We draw no waves on the beach, so nothing is doubled there |

For the two water mods, `dflight water off` removes only our ripples, for players who prefer the
mod's look alone.

Our rain, snow and fog are now `auto` by default. `dflight rain on` and `dflight fog on` draw ours
next to the other mod's, and `off` hides ours. The settings window has the same three choices.

## Detailed Weather

Version 2.1 (Workshop 3838268998, by Poss), with Detailed Landscapes 2.4, in a new fort in a separate test
copy of the game. **Rain, snow and fog were drawn twice. Fixed:** ours pause while the mod draws them.

Seen in the game:

- Rain was doubled without its compiled file, snow and fog with it.
- With the fix, only the mod's rain and fog show, and `dflight` says what is paused and why. Each of ours
  comes back when that part of the mod is turned off. Checked again for snow with the 0.19 package:
  by day only the mod's flakes show, `dflight rain on` adds ours, and ours return when its weather is off.
- The mod's rain is lit by our torches and goes dark at night like the rest of the map.
- Light rain from the mod is hard to see under our dark rainy sky.
- In fog, a few squares next to the wagon stay clear. They do so with our lighting off too.
- No crash or script error in about half an hour, with a save and two loads.

What it installs: when a fort loads it asks first. On "Install" it copies one file,
`dfhooks_detailed_weather.dll`, from its own folder into the Dwarf Fortress folder, and the game loads that at
the next start. It also wrote a version file and two logs there, and its settings in `dfhack-config`.
`detailed_weather uninstall` is its command to take the file out (not tried).

Read, not proven: the mod comes with the file's source code, which draws into the game's map picture and
writes a log. The file is not signed, it lists no network functions, and we did not check that it was
built from that source.

Not tested: adventure mode, falling leaves and blossom, settled snow, and its lower quality profiles.

## River art mods

Tested later the same day with the plugin build used for the art mods above (older than PR 18), one world per mod because both replace the same art.

| Mod (version) | Result |
| --- | --- |
| Flowing Water (1.0) | Works. Its pale waves are faint, and our ripples mostly cover them. `dflight water off` brings them back |
| Water Flow Indicator Arrows (1.0) | Works. The arrows stay readable by day with our ripples on. They get dark at night like the rest, and a torch lights the water near it |

**Why the art was missing before.** The first test looked at the water's own level. There the game
draws only the water and its depth numbers, with no flow art. Seen now: the art shows on a
river viewed from the ground level above it, where players normally look, also with our lighting off.
Ponds show none. The channels dug for the first test had no lasting flow direction, which is
probably why they showed none either (inferred). Both mods were loaded after the vanilla data.

Seen: both mods with lighting off, by day and by night, with our ripples on and off. Only the Arrows
were looked at beside a light, a test light and not a built torch. Not tested: brooks, which both
mods also cover, and Flowing Water beside a torch.

By day some water tiles in the corners of a river bank are dark squares with hard edges. That is our own
sun shadow, not a clash: with the Arrows, `dflight shadows off` removed them.

## A crash when starting a fort, not ours

The embark crash with a divide by zero, first noted here as unexplained, came back. It stops at the
same address inside the game each time, just after the map has loaded.

| Fort started | Our plugin | Mods | Result |
| --- | --- | --- | --- |
| Right after creating the world | On | Ours and Flowing Water | Crash |
| Right after creating the world | On | Ours and Arrows | Crash |
| Right after creating the world | Unloaded | Arrows only | Crash |
| Right after creating the world | Unloaded | None | Crash |
| After restarting the game | Unloaded until the map loaded | Ours and Flowing Water | Fine |
| After restarting the game | On | Ours and Flowing Water | Fine |
| After restarting the game | On | Arrows only | Fine |

So neither our mod nor the water mods cause it. DFHack was loaded every time, and a script chose the
embark site, so the game alone was not tested. The cause is not known. Restarting the game between
creating a world and starting the fort avoided it in all three tries.
