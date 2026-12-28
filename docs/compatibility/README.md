# Working with other mods

Which Steam Workshop mods to support, and in what order. The list for players is
[COMPATIBLE-MODS.md](../COMPATIBLE-MODS.md). The Steam page links to it, so do not move or rename it.

[workshop-mods.csv](workshop-mods.csv) lists all 1,608 mods on the Workshop on
2026-12-28, by current subscribers.

**[RESULTS.md](RESULTS.md) says what was tested in the game and how it went.** The
groups in the list come from our own code and the mods' Workshop pages, not from tests. The 100 most popular mods and
about 25 smaller ones that touch the map or lights were sorted by hand; the rest
by keywords in their tags and summaries. The `sorted_by` column says which.

## Why most mods are fine

The plugin darkens and tints the finished map picture, so new art is lit like the
old. It reads walls, water, magma, fire and doors from the game, not from art.
All our raws start with `DFL_`. Of the 100 most popular mods, 77 have no visible
overlap, 13 needed a look in game and 10 needed a change on our side.

## Work on our side, in order

### 1. Torches for every playable civilisation

**Built, and checked in game with all nine mods from the top 100.** `mod/objects/entity_dfl.txt`
gives the torches to `MOUNTAIN`, the vanilla dwarves, only. When a fort loads, the plugin permits
them for that fort's own civilisation, so no list of mods is needed.

Helps: Stella Elves (13,509), Intro's Kobold Civ (9,117), The Aeramore Expansion
(6,881), Forthammer Fantasy (6,392), Topples' Lizardmen (5,869), All Races
Playable (4,373), Succubus Dungeon (4,251), All Animal People (4,019), Masterfork
Overhaul (3,892), and dozens of smaller ones.

Our `info.txt` requires only `vanilla_buildings`. Do not add `vanilla_entities` or
`vanilla_items` back: overhauls such as Masterfork replace them, and the game then
refuses to create a world with both mods.

### 2. Let other mods add lights

[Candlelight for Dynamic Lighting](https://steamcommunity.com/sharedfiles/filedetails/?id=3863994528),
by another author, already lights the candles of Wax Extended (1,018) through our
`dflight testlight` command. Its page names the limits: candles are as bright as
torches, colours are mixed from two lights, and lights can only be removed all at
once.

**Built, and checked in game (2026-12-28).** Mods can now add, change and remove lights with
their own colour, strength and size: see [MOD-LIGHTS.md](../MOD-LIGHTS.md). Each mod
only controls its own. **Keep `testlight` working as it is**, or Candlelight breaks:
its lights must also outlast a reload of our plugin, because Candlelight cannot notice one.

This helps once a mod's author uses it, or once we do so for them. Decoration
Emporium (356) and Ancestral Candles And Hird (14) have lights that stay dark today.

### 3. Modded furnaces

**Built, and checked in game with the Crematorium (4,662).** Workshops and furnaces from
other mods light up while a job there uses fuel or makes ash or charcoal, or while a
magma-powered one works. This goes by what the job does, so no list of mods is needed.
Not checked: a modded workshop that burns nothing should stay dark.

### 4. Mods that draw weather or water

**Built, and checked in game.** Rain Visuals (2,642) draws rain and snow, and Detailed
Weather (1,500) also fog, so both doubled ours. Our rain, snow and fog now pause while
one of them draws the same thing, and the DFHack console says so once per fort. `dflight rain on`
and `dflight fog on` bring ours back. Flowing Waves (1,446) and Improved Water (38) go
well together with our water.

## Still to check in game

| Mods | Subscribers | Look for |
| --- | --- | --- |
| Flowing Water, Water Flow Indicator Arrows | 22,112 and 6,610 | flow still visible under our water |
| DFCN Chinese translation | 5,009 | the light panel opens |
| Stone Tint, Dwarf Walking, Dwarf Actions, Better Bedrock | 1,724 and fewer | their drawing is lit, not full bright |

## Real conflict

[Torchlight](https://steamcommunity.com/sharedfiles/filedetails/?id=3864669189)
(6) is a second full lighting mod. Running both should darken the map twice.
**Built, and checked in game with Torchlight's data files:** if a fort's world uses Torchlight while our
lighting is on, a message in the game and in the DFHack console says how to turn one
of them off. It recognises Torchlight by its mod ID, its name or its Workshop number.

More Gore Expanded (22) takes over map drawing with its own plugin, so it may
clash too. Check it if it grows.
