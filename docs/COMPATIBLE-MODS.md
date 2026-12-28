# Mods that work with Dynamic Lighting

This list is for Dynamic Lighting 0.19 on Dwarf Fortress 53.18 with DFHack 53.18-r1 (last updated 2026-12-28). Every tested mod below was played with ours in test copies of the game on 2026-12-28, using 0.18 and the builds that became 0.19. Other versions of these mods may behave differently.

## Tested and working

### Races and overhauls

Their citizens can make and build our torches, if the world was created with Dynamic Lighting too.

| Mod | Tested version |
| --- | --- |
| [Playable Races: Stella Elves](https://steamcommunity.com/sharedfiles/filedetails/?id=2912281926) | 0.21 |
| [Intro's Kobold Civ](https://steamcommunity.com/sharedfiles/filedetails/?id=2902807802) | 1.47 |
| [All Races Playable](https://steamcommunity.com/sharedfiles/filedetails/?id=2898713241) | 50.03 |
| [Succubus Dungeon](https://steamcommunity.com/sharedfiles/filedetails/?id=2950544248) | 20.2 |
| [All Animal People](https://steamcommunity.com/sharedfiles/filedetails/?id=3412625442) | 1.8 |

### Map art

Load these after the game's own (vanilla) data.

| Mod | Tested version |
| --- | --- |
| [Rounded Hills](https://steamcommunity.com/sharedfiles/filedetails/?id=2900381145) | 1.7.2 |
| [Detailed Landscapes](https://steamcommunity.com/sharedfiles/filedetails/?id=2908779064) | 2.4 |

### Water

| Mod | Tested version |
| --- | --- |
| [Improved Water](https://steamcommunity.com/sharedfiles/filedetails/?id=3845811090) | 1.0 |
| [Flowing Waves](https://steamcommunity.com/sharedfiles/filedetails/?id=3829998283) | 1.3 |
| [Water Flow Indicator Arrows](https://steamcommunity.com/sharedfiles/filedetails/?id=3420018178) | 1.0 |

### Workshops and lights

| Mod | Tested version |
| --- | --- |
| [Crematorium](https://steamcommunity.com/sharedfiles/filedetails/?id=2912301122) | 1.0 |

## Tested and working, with a note

| Mod | Tested version | What to know |
| --- | --- | --- |
| [Masterfork Overhaul](https://steamcommunity.com/sharedfiles/filedetails/?id=3590564120) | 1.8.44 | Needs 0.19. Load Dynamic Lighting after it (loading before was not tested). |
| [Forthammer Fantasy](https://steamcommunity.com/sharedfiles/filedetails/?id=3344395331) | 0.1.8.0 | Has its own crash when loading a fort in the same session it was saved, even without our mod. Restart the game first. |
| [The Aeramore Expansion](https://steamcommunity.com/sharedfiles/filedetails/?id=2901156884) | 7.41 | Replaces the vanilla dwarf civilisation. |
| [Topples' Lizardmen](https://steamcommunity.com/sharedfiles/filedetails/?id=3022911723) | 1.2.2 | Needs a medium world to get a lizardman civilisation. |
| [Perspective Walls](https://steamcommunity.com/sharedfiles/filedetails/?id=2913113231) | 1.16 | Load before `vanilla_environment` in the mod list (needed by the mod itself). |
| [Perspective Walls Rewalled](https://steamcommunity.com/sharedfiles/filedetails/?id=3641516321) | 1.1.1 | Load before `vanilla_environment` in the mod list (needed by the mod itself). |
| [Workshops without floors](https://steamcommunity.com/sharedfiles/filedetails/?id=2911904106) | 1.1 | Load after the vanilla building art, or world creation crashes (also happens without our mod). |
| [Transparent Glass Floors](https://steamcommunity.com/sharedfiles/filedetails/?id=2978122014) | 1.0 | A torch-lit room below a glass floor looks dark from above. |
| [See-Through Smoothing Designations](https://steamcommunity.com/sharedfiles/filedetails/?id=2898549749) | 1.1 | Thin smoothing outlines are faint in unlit rooms (also subtle without our lighting). |
| [See-Through Smoothing Designations w/ Priority](https://steamcommunity.com/sharedfiles/filedetails/?id=2903048024) | 1.0 | Thin smoothing outlines are faint in unlit rooms (also subtle without our lighting). |
| [Reduced Z-Level Fog](https://steamcommunity.com/sharedfiles/filedetails/?id=2898829756) | 1.0 | By day, our sun shadow covers much of a deep pit. |
| [Bourbon's Dark Depths](https://steamcommunity.com/sharedfiles/filedetails/?id=2899395329) | 1.1 | Its darkness adds to ours, so deep pits get nearly black. |
| [Rain Visuals](https://steamcommunity.com/sharedfiles/filedetails/?id=3779888168) | 2.10.0 | Needs 0.19: our rain and snow pause while its rain is on, so nothing is drawn twice. To show both, set ours to On in `gui/dflight`. Only tested by day, with rain. |
| [Detailed Weather](https://steamcommunity.com/sharedfiles/filedetails/?id=3838268998) | 2.1 | Needs 0.19: our rain, snow and fog pause while it draws them. To show both, set ours to On in `gui/dflight`. Light rain is hard to see under our dark rainy sky. Adventure mode, leaves, blossom, settled snow and lower quality settings were not tested. |
| [Flowing Water](https://steamcommunity.com/sharedfiles/filedetails/?id=3419529410) | 1.0 | Our ripples mostly cover its faint river waves; run `dflight water off` to see them. Brooks and torchlight beside it were not tested. |
| [Candlelight for Dynamic Lighting](https://steamcommunity.com/sharedfiles/filedetails/?id=3863994528) | 0.1 | Needs 0.19 so candles stay lit if lighting is reloaded. Tested with [Wax Extended](https://steamcommunity.com/sharedfiles/filedetails/?id=3269182369) 1.21. |

## Do not combine

- [Torchlight](https://steamcommunity.com/sharedfiles/filedetails/?id=3864669189): another full lighting mod. Using both can make the map too dark. Use only one (the game shows a warning if a fort has both).
- [DFCore](https://steamcommunity.com/sharedfiles/filedetails/?id=3845981410): not compatible with Dynamic Lighting.

## Not tested

Any mod not on this page has not been tested. Most mods probably cause no trouble because our lighting is drawn over the finished map picture, but that is an expectation, not a test result.

Untested mods that touch the map or interface include [DFCN Chinese translation](https://steamcommunity.com/sharedfiles/filedetails/?id=3811193379), [Stone Tint](https://steamcommunity.com/sharedfiles/filedetails/?id=3782099990), [Dwarf Walking](https://steamcommunity.com/sharedfiles/filedetails/?id=3826773394), [Better Bedrock](https://steamcommunity.com/sharedfiles/filedetails/?id=3849932507) and [More Gore Expanded](https://steamcommunity.com/sharedfiles/filedetails/?id=3856022223).

Dynamic Lighting has code made to work with [Dwarf Actions](https://steamcommunity.com/sharedfiles/filedetails/?id=3842882430) and [Adventure Mode - First Person](https://steamcommunity.com/sharedfiles/filedetails/?id=3840624974), but we have no recorded test to show here.

## Something wrong?

Report a problem or a mod clash on [GitHub Issues](https://github.com/LucaSammartino/open-source-dwarf-fortress-dynamic-lighting/issues).

For the full test notes, see [compatibility/RESULTS.md](compatibility/RESULTS.md).
