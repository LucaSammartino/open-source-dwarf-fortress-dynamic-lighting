# Adding lights from another mod

For mod authors. A DFHack Lua script can add its own lights to Dynamic Lighting:
candles, lanterns, glowing crystals. No world raws are needed.

Status: unit tests only, not yet checked in game. Not in a release yet (the last
one is 0.18).

```lua
local MOD = 'my_mod_id'  -- use your mod's ID

-- nil when Dynamic Lighting is missing or too old
local function lighting()
    local dflight = {}
    if pcall(dfhack.open_plugin, dflight, 'dflight') and dflight.modLightsVersion then
        return dflight
    end
end

local dflight = lighting()
if dflight then
    dflight.setModLight(MOD, 'candle-' .. item.id, {
        x = pos.x, y = pos.y, z = pos.z,
        color = {1, 0.7, 0.3},  -- red, green, blue from 0 to 1
        strength = 40,          -- percent
        radius = 3,             -- tiles
    })
end
```

## Functions

`setModLight(mod, id, light)` adds a light, or changes the one your mod already has
under that id. It returns `true`, or `false` and a reason (`no such tile` or
`too many lights`). Wrong values raise a Lua error.

| Field | Meaning | Default |
| --- | --- | --- |
| `x`, `y`, `z` | map tile | required |
| `color` | hue only: `{0.5, 0.25, 0}` is the same as `{1, 0.5, 0}` | torch amber |
| `strength` | brightness, 1 to 150. Our own torches are 100 | 60 |
| `radius` | reach in tiles, 1 to 16, rounded down. A standing torch is 7 | 4 |
| `flicker` | `true` flickers like a flame, `false` is steady | `true` |

`removeModLight(mod, id)` removes one light and returns whether there was one.

`clearModLights(mod)` removes all lights of your mod and returns how many.

`modLightsVersion()` returns 1. It goes up when something is added; what is
described here keeps working.

## Good to know

- Lights are not saved. They are gone when the map unloads or the plugin reloads,
  so add them again when a map loads (`SC_MAP_LOADED`).
- A light stays where you put it. If its item moves, set it again.
- Setting the same light again costs almost nothing, so you can call this on a timer.
- A mod cannot see or change another mod's lights. Each can have 4,096.
- One tile shows one light. Magma, fire and our own torches come first, then the
  largest mod light.
- Lights on undiscovered tiles stay dark until the tile is discovered.
- It is meant for fortress mode.
- `dflight fixtures` in the DFHack console lists how many lights each mod has.

`dflight testlight` still works as before. It is for trying things by hand: anyone
can clear all test lights at once, so mods should use the functions above.
