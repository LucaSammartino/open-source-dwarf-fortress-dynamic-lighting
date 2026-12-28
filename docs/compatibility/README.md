# Working with other mods

Which Steam Workshop mods to support, and in what order.

[workshop-mods.csv](workshop-mods.csv) lists all 1,608 mods on the Workshop on
2026-12-28, by current subscribers.

**Nothing here has been tested in game yet.** The groups come from our own code
and the mods' Workshop pages, not from their files. The 100 most popular mods and
about 25 smaller ones that touch the map or lights were sorted by hand; the rest
by keywords in their tags and summaries. The `sorted_by` column says which.

## Why most mods are fine

The plugin darkens and tints the finished map picture, so new art is lit like the
old. It reads walls, water, magma, fire and doors from the game, not from art.
All our raws start with `DFL_`. Of the 100 most popular mods, 77 have no visible
overlap, 13 need a look in game and 10 need a change on our side.

## Work on our side, in order

### 1. Torches for every playable civilisation

**Built, and checked in game with a test race (2026-12-28).** `mod/objects/entity_dfl.txt` gives the torches
to `MOUNTAIN`, the vanilla dwarves, only. When a fort loads, the plugin now permits
them for that fort's own civilisation, so no list of mods is needed.

Helps: Stella Elves (13,509), Intro's Kobold Civ (9,117), The Aeramore Expansion
(6,881), Forthammer Fantasy (6,392), Topples' Lizardmen (5,869), All Races
Playable (4,373), Succubus Dungeon (4,251), All Animal People (4,019), Masterfork
Overhaul (3,892), and dozens of smaller ones.

The test race was a small home-made human civilisation: it made, built and kept its
torches through a save and a restart. Still to check with one of the mods above:
create a world with Dynamic Lighting and one of these mods, and embark as
the modded race. The DFHack console should say that the lights are now available.
Then look for "make torches" at a carpenter's workshop and for **Build > Lighting**,
make a torch, build it, and save and reload.

### 2. Let other mods add lights

[Candlelight for Dynamic Lighting](https://steamcommunity.com/sharedfiles/filedetails/?id=3863994528),
by another author, already lights the candles of Wax Extended (1,018) through our
`dflight testlight` command. Its page names the limits: candles are as bright as
torches, colours are mixed from two lights, and lights can only be removed all at
once.

**Built, and checked in game (2026-12-28).** Mods can now add, change and remove lights with
their own colour, strength and size: see [MOD-LIGHTS.md](../MOD-LIGHTS.md). Each mod
only controls its own. **Keep `testlight` working as it is**, or Candlelight breaks.

This helps once a mod's author uses it, or once we do so for them. Decoration
Emporium (356) and Ancestral Candles And Hird (14) have lights that stay dark today.

### 3. Modded furnaces

**Built, not yet checked in game.** Workshops and furnaces from other mods now light
up while a job there uses fuel or makes ash or charcoal, or while a magma-powered one
works. This goes by what the job does, so no list of mods is needed. The Crematorium
(4,662) should light up, because its page says it turns remains into ash.

To check: build a Crematorium in a dark room and cremate something. It should glow
while the dwarf works there and go dark afterwards. A modded workshop that burns
nothing should stay dark.

### 4. Mods that draw weather or water

Rain Visuals (2,642), Detailed Weather (1,500), Flowing Waves (1,446) and Improved
Water (38) draw what we also draw. Idea: when one is active, turn off our matching
effect and say so once. Until then, use `dflight rain off`, `fog off` or
`water off`.

## Check in game, most popular first

| Mods | Subscribers | Look for |
| --- | --- | --- |
| See-Through Smoothing Designations | 89,819 | designations readable on dark tiles |
| Rounded hills, Detailed Landscapes | 53,254 and 30,520 | shadows on slopes and tall grass |
| Reduced Z-Level Fog, Bourbon's Dark Depths | 42,792 and 28,032 | lower levels too dark |
| Perspective Walls, and its Rewalled update | 41,194 and 3,787 | light on the front face of walls |
| Flowing Water, Water Flow Indicator Arrows | 22,112 and 6,610 | flow still visible under our water |
| Workshops without floors, Transparent (Glass) Floors | 8,717 and 8,211 | light and shadow under them |
| DFCN Chinese translation | 5,009 | the light panel opens |
| Stone Tint, Dwarf Walking, Dwarf Actions, Better Bedrock | 1,724 and fewer | their drawing is lit, not full bright |

## Real conflict

[Torchlight](https://steamcommunity.com/sharedfiles/filedetails/?id=3864669189)
(6) is a second full lighting mod. Running both should darken the map twice.
**Built, not yet checked in game:** if a fort's world uses Torchlight while our
lighting is on, a message in the game and in the DFHack console says how to turn one
of them off. It recognises Torchlight by its mod ID, its name or its Workshop number.

More Gore Expanded (22) takes over map drawing with its own plugin, so it may
clash too. Check it if it grows.
