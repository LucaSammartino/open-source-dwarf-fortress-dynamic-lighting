-- Mushroom grove showcase (throwaway world only, never save).
assert(dfhack.getDFPath():lower():find('df%-lab'), 'lab copy of the game only')
local map = df.global.world.map
local cx, cy = map.x_count // 2, map.y_count // 2
local z = df.global.world.units.active[0].pos.z - 17

local function set(x, y, tt, liquid)
    local b = dfhack.maps.ensureTileBlock(cx + x, cy + y, z)
    local bx, by = (cx + x) % 16, (cy + y) % 16
    local d = b.designation[bx][by]
    d.hidden, d.outside, d.light, d.subterranean = false, false, false, true
    d.flow_size = liquid and 7 or 0
    if liquid then d.liquid_type = df.tile_liquid.Magma end
    b.occupancy[bx][by].no_grow = false
    b.tiletype[bx][by] = df.tiletype[tt]
end
for y = -19, 19 do for x = -34, 34 do
    set(x, y, (math.abs(x) > 31 or math.abs(y) > 16) and 'StoneWall' or 'SoilFloor1')
end end

local function plant(id, x, y)
    dfhack.run_command_silent('plant', 'create', id, ('%d,%d,%d'):format(cx + x, cy + y, z), '-c')
end
-- two rows of four groves, close enough that neighbouring colours mix
local trees = {'TOWER_CAP', 'TUNNEL_TUBE', 'FUNGIWOOD', 'SPORE_TREE',
               'BLACK_CAP', 'GOBLIN_CAP', 'BLOOD_THORN', 'NETHER_CAP'}
local spots = {{0, 0}, {3, -2}, {-3, 1}, {2, 3}, {-2, -3}, {5, 1}, {-5, -1}, {0, -5}, {1, 5}}
for i, id in ipairs(trees) do
    local gx = -26 + ((i - 1) % 4) * 10
    local gy = i <= 4 and -9 or 9
    for _, p in ipairs(spots) do plant(id, gx + p[1], gy + p[2]) end
end
local shrubs = {'MUSHROOM_HELMET_PLUMP', 'MUSHROOM_CUP_DIMPLE', 'GRASS_TAIL_PIG',
                'GRASS_WHEAT_CAVE', 'POD_SWEET', 'BUSH_QUARRY'}
for i, id in ipairs(shrubs) do
    for n = 0, 5 do plant(id, -29 + (i - 1) * 7 + n % 3 * 2, 15 - n // 3) end
end

-- a wall with a wide doorway; beyond it colours meet magma and torchlight
for y = -16, 16 do if math.abs(y) > 2 then set(11, y, 'StoneWall') end end
for i, tree in ipairs(trees) do
    local gx = 15 + ((i - 1) % 2) * 5
    local gy = -12 + ((i - 1) // 2) * 8
    plant(tree, gx, gy); plant(tree, gx + 2, gy + 2); plant(tree, gx - 1, gy + 3)
end
for y = -2, 2 do set(29, y, 'StoneFloor1', true); set(30, y, 'StoneFloor1', true) end
local wood, id
for _, p in ipairs(df.global.world.raws.plants.trees) do
    wood = dfhack.matinfo.find('PLANT:' .. p.id .. ':WOOD')
    if wood then break end
end
for _, def in ipairs(df.global.world.raws.buildings.workshops) do
    if def.code == 'DFL_STAND_TORCH' then id = def.id end
end
for _, p in ipairs({{26, -12}, {26, 12}}) do
    set(p[1], p[2], 'StoneFloor1')
    local pos = xyz2pos(cx + p[1], cy + p[2], z)
    local item = dfhack.items.createItem(df.global.world.units.active[0], df.item_type.WOOD, -1, wood.type, wood.index)
    item = item[1] or item
    dfhack.items.moveToGround(item, pos)
    dfhack.buildings.constructBuilding{type = df.building_type.Workshop,
        subtype = df.workshop_type.Custom, custom = id, pos = pos, items = {item}}
    dfhack.run_command_silent('build-now')
end

local n = 0
for _, p in ipairs(df.global.world.plants.all) do if p.pos.z == z then n = n + 1 end end
df.global.pause_state = true
dfhack.run_command_silent('dflight', 'weather', 'clear')
dfhack.gui.revealInDwarfmodeMap(xyz2pos(cx, cy, z), true)
df.global.gps.force_full_display_count = 1
print('grove', n, 'plants at', cx, cy, z)
