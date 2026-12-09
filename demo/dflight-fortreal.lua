-- In-memory showcase (never save after running): an underground fort with
-- hallways, rooms, doors, several kinds of light and plenty of darkness.
assert(df.global.world.cur_savegame.save_dir == 'region3', 'demo world only')
assert(df.global.world.cur_savegame.save_dir ~= 'Light', 'refusing to alter a real save')
local vp = df.global.gps.main_viewport
local cx = df.global.window_x + vp.dim_x // 2
local cy = df.global.window_y + vp.dim_y // 2
local z = df.global.window_z - 7
local function set(x, y, tt, magma)
    local block = dfhack.maps.getTileBlock(cx + x, cy + y, z)
    local bx, by = (cx + x) % 16, (cy + y) % 16
    local d = block.designation[bx][by]
    d.hidden, d.outside, d.light, d.subterranean, d.flow_size = false, false, false, true, 0
    block.tiletype[bx][by] = df.tiletype[tt]
    if magma then d.flow_size, d.liquid_type = 7, df.tile_liquid.Magma end
end
local function fill(x1, x2, y1, y2, tt, magma)
    for y = y1, y2 do for x = x1, x2 do set(x, y, tt or 'StoneFloor1', magma) end end
end
fill(-25, 25, -13, 13, 'StoneWall')
fill(-23, 23, -1, 0)                    -- main hallway
fill(-23, -14, -11, -4)                 -- dining hall
fill(-19, -19, -3, -2)
fill(-10, -3, -10, -4)                  -- bedroom with a closed door
fill(-7, -7, -3, -2)
fill(1, 10, -11, -4)                    -- store room, door open
fill(5, 5, -3, -2)
fill(14, 23, -11, -4)                   -- forge with a magma pool
fill(18, 18, -3, -2)
fill(20, 22, -10, -8, 'StoneFloor1', true)
fill(-23, -15, 3, 11)                   -- unlit room: darkness
fill(-19, -19, 1, 2)
fill(-11, 3, 3, 11)                     -- pillared hall
fill(-4, -4, 1, 2)
for _, x in ipairs({-8, -4, 0}) do
    for _, y in ipairs({5, 9}) do set(x, y, 'StoneWall') end
end
fill(7, 12, 3, 11)                      -- guard room behind fortifications
fill(13, 13, 5, 9, 'StoneFortification')
fill(14, 23, 3, 11)                     -- dark gallery lit only through them
fill(9, 9, 1, 2)
df.global.window_z = z

local function door(x, y, closed)
    local m = dfhack.matinfo.find('INORGANIC:GRANITE')
    local item = dfhack.items.createItem(df.global.world.units.active[0], df.item_type.DOOR, -1, m.type, m.index)
    item = item[1] or item
    dfhack.items.moveToGround(item, xyz2pos(cx, cy, z))
    local b = dfhack.buildings.constructBuilding{type = df.building_type.Door,
        pos = xyz2pos(cx + x, cy + y, z), items = {item}}
    dfhack.run_command('build-now')
    b.door_flags.closed = closed
end
door(-19, -2, false); door(-7, -2, true); door(5, -2, false); door(18, -2, false)
door(-19, 1, true); door(-4, 1, false); door(9, 1, true)

local codes = {stand = 'DFL_STAND_TORCH', wall_n = 'DFL_WALL_TORCH_N', wall_s = 'DFL_WALL_TORCH_S',
               wall_e = 'DFL_WALL_TORCH_E', wall_w = 'DFL_WALL_TORCH_W', chandelier = 'DFL_CHANDELIER'}
local wood
for _, p in ipairs(df.global.world.raws.plants.trees) do
    wood = dfhack.matinfo.find('PLANT:' .. p.id .. ':WOOD')
    if wood then break end
end
local function light(kind, x, y)
    local id
    for _, def in ipairs(df.global.world.raws.buildings.workshops) do
        if def.code == codes[kind] then id = def.id end
    end
    assert(id, 'this world lacks the fixtures mod')
    local item = dfhack.items.createItem(df.global.world.units.active[0], df.item_type.WOOD, -1, wood.type, wood.index)
    item = item[1] or item
    dfhack.items.moveToGround(item, xyz2pos(cx + x, cy + y, z))
    local b, err = dfhack.buildings.constructBuilding{type = df.building_type.Workshop,
        subtype = df.workshop_type.Custom, custom = id, pos = xyz2pos(cx + x, cy + y, z), items = {item}}
    print(codes[kind], b ~= nil, err)
    dfhack.run_command('build-now')
end
light('chandelier', -19, -8)            -- dining hall
light('wall_n', -7, -10)                -- bedroom, shut away
light('stand', 2, -10)                  -- store room corner
light('wall_w', -23, -1); light('wall_s', -11, 0); light('wall_s', 12, 0)  -- hallway
light('stand', -10, 7); light('stand', 2, 4)   -- pillared hall
light('wall_w', 7, 7); light('stand', 11, 7)   -- guard room
local fb = dfhack.maps.getTileBlock(cx + 16, cy - 6, z)
fb.tiletype[(cx + 16) % 16][(cy - 6) % 16] = df.tiletype.Campfire
for i, p in ipairs({{-21, -7}, {-17, -9}, {-6, 7}, {3, -1}, {10, 9}}) do
    local u = df.global.world.units.active[i - 1]
    if u then dfhack.units.teleport(u, xyz2pos(cx + p[1], cy + p[2], z)) end
end
df.global.world.reindex_pathfinding = true
df.global.gps.force_full_display_count = 1
print('fort scene')

