-- Test scene for light between levels and daylight at entrances
-- (throwaway world only, never save after running).
--   dflight-levels setup       build the scene in solid rock and show step 1
--   dflight-levels 1 ... 7     move the view to a step of docs/CHECK-LEVELS.md
--   dflight-levels open|close  open or close the hatch and the bridge
--   dflight-levels stop        remove the test lights, restore the settings
assert(dfhack.getDFPath():lower():find('df%-lab'), 'lab copy of the game only')
local arg = ({...})[1] or 'help'
scene = scene or {}
local S = scene

-- Half the scene's width and height, with a border of rock.
local HW, HH = 22, 10
-- Levels relative to S.z, the bottom of the shafts: rock above and below, and
-- the entrance on a level of its own.
local TOP, ENTRANCE, LOWEST, HIGHEST = 4, -2, -3, 5

local function dflight(...)
    local out, status = dfhack.run_command_silent('dflight', ...)
    if status ~= CR_OK then qerror(('dflight %s failed: %s'):format(table.concat({...}, ' '), out)) end
end

-- x, y from the scene's centre, level from S.z
local function set(x, y, level, tt, outside)
    x, y = S.x + x, S.y + y
    local block = dfhack.maps.getTileBlock(x, y, S.z + level)
    local d = block.designation[x % 16][y % 16]
    d.hidden, d.flow_size = false, 0
    d.outside, d.light, d.subterranean = outside or false, outside or false, not outside
    block.tiletype[x % 16][y % 16] = df.tiletype[tt]
end
local function fill(x1, x2, y1, y2, level, tt, outside)
    for y = y1, y2 do for x = x1, x2 do set(x, y, level, tt or 'StoneFloor1', outside) end end
end
local function torch(x, y, level)
    dflight('testlight', 'stand', tostring(S.x + x), tostring(S.y + y), tostring(S.z + level))
end

local function solid(x0, y0, z0)
    for z = z0 + HIGHEST, z0 + LOWEST, -1 do
        for y = y0 - HH, y0 + HH do for x = x0 - HW, x0 + HW do
            local block = dfhack.maps.getTileBlock(x, y, z)
            if not block or block.designation[x % 16][y % 16].water_table or
                df.tiletype.attrs[block.tiletype[x % 16][y % 16]].shape ~= df.tiletype_shape.WALL then
                return false
            end
        end end
    end
    return true
end

-- the highest place where the whole scene fits into untouched rock
local function find_site()
    local map = df.global.world.map
    for z = map.z_count - 1 - HIGHEST, -LOWEST, -1 do
        for y = HH + 1, map.y_count - HH - 2, 8 do
            for x = HW + 1, map.x_count - HW - 2, 8 do
                if solid(x, y, z) then return x, y, z end
            end
        end
    end
    qerror('no solid rock large enough for the scene: try another embark')
end

-- a building over a hole; its item is made on the floor beside it
local function cover(btype, item_type, x, y, level, size)
    local stone = dfhack.matinfo.find('INORGANIC:GRANITE')
    local item = dfhack.items.createItem(df.global.world.units.active[0], item_type, -1, stone.type, stone.index)
    item = item[1] or item
    dfhack.items.moveToGround(item, xyz2pos(S.x + x, S.y + y + size, S.z + level))
    local pos = xyz2pos(S.x + x, S.y + y, S.z + level)
    local b, err = dfhack.buildings.constructBuilding{type = btype, pos = pos, items = {item},
        width = size, height = size, direction = -1}   -- -1: a retracting bridge
    if not b then qerror(('could not place the %s: %s'):format(df.building_type[btype], err)) end
    dfhack.run_command_silent('build-now', ('%d,%d,%d'):format(pos.x, pos.y, pos.z))
    if b:getBuildStage() < b:getMaxBuildStage() then
        qerror(('the %s was not finished'):format(df.building_type[btype]))
    end
    return b.id
end

local function set_covers(closed)
    df.building.find(S.hatch).door_flags.closed = closed
    df.building.find(S.bridge).gate_flags.raised = not closed
end

-- Rooms are 7 x 7, in two rows: A B C D E above, F G H I below.
local function room(column, row, level)
    local x, y = (column - 3) * 8, row == 1 and -4 or 4
    fill(x - 3, x + 3, y - 3, y + 3, level)
    return x, y
end

local function build()
    for level = LOWEST, HIGHEST do fill(-HW, HW, -HH, HH, level, 'StoneWall') end

    for level = 0, TOP do
        local x, y = room(1, 1, level)              -- A: a torch above an open shaft
        if level > 0 then set(x, y, level, 'OpenSpace') end
        if level == TOP then torch(x - 1, y, level) end

        x, y = room(2, 1, level)                    -- B: a torch below an open shaft
        if level > 0 then set(x, y, level, 'OpenSpace') else torch(x - 1, y, level) end

        x, y = room(3, 1, level)                    -- C: a torch above a staircase
        set(x, y, level, level == TOP and 'StoneStairD' or level > 0 and 'StoneStairUD' or 'StoneStairU')
        if level == TOP then torch(x - 1, y, level) end
    end

    local below = TOP - 1
    local x, y = room(4, 1, TOP)                    -- D: a torch above a ramp
    set(x, y, TOP, 'RampTop'); torch(x - 1, y, TOP)
    room(4, 1, below); set(x, y, below, 'StoneRamp')

    x, y = room(5, 1, TOP); torch(x - 1, y, TOP)    -- E: a torch above a solid floor
    room(5, 1, below)

    x, y = room(1, 2, TOP); torch(x - 1, y, TOP)    -- F: a torch above a hatch
    room(1, 2, below); set(x, y, TOP, 'OpenSpace')
    S.hatch = cover(df.building_type.Hatch, df.item_type.HATCH_COVER, x, y, TOP, 1)

    x, y = room(2, 2, TOP); torch(x - 1, y, TOP)    -- G: a torch above a bridge
    room(2, 2, below); fill(x, x + 1, y, y + 1, TOP, 'OpenSpace')
    S.bridge = cover(df.building_type.Bridge, df.item_type.BLOCKS, x, y, TOP, 2)

    x, y = room(3, 2, TOP); torch(x - 3, y, TOP)    -- H: two halves joined only by the room below
    fill(x, x, y - 3, y + 3, TOP, 'StoneWall')
    room(3, 2, below); set(x - 2, y, TOP, 'OpenSpace'); set(x + 2, y, TOP, 'OpenSpace')

    x, y = room(4, 2, TOP)                          -- I: daylight beside an indoor staircase
    fill(x - 3, x - 2, y - 3, y + 3, TOP, 'StoneFloor1', true)
    set(x, y, TOP, 'StoneStairD')
    room(4, 2, below); set(x, y, below, 'StoneStairU')

    -- the entrance: open sky, a long corridor, a side passage, a side room, a sealed room
    fill(-21, -17, -8, 8, ENTRANCE, 'StoneFloor1', true)
    fill(-16, 8, 0, 2, ENTRANCE)
    fill(-9, -7, 3, 8, ENTRANCE)
    set(-11, -1, ENTRANCE, 'StoneFloor1'); fill(-14, -8, -7, -2, ENTRANCE)
    fill(-5, 1, 4, 8, ENTRANCE)
end

-- The saved settings the scene changes, with the plugin's defaults.
local defaults = {ambient = 25, bounce = 50, glow = 1, daynight = 1, shadows = 1}
local function read_settings()
    local values = copyall(defaults)
    local f = io.open('dfhack-config/dflight.conf')
    if f then
        for line in f:lines() do
            local key, value = line:match('^(%a+) (%d+)%s*$')
            if defaults[key] then values[key] = tonumber(value) end
        end
        f:close()
    end
    return values
end
local function apply_settings(values)
    for _, key in ipairs{'ambient', 'bounce'} do dflight(key, tostring(values[key])) end
    for _, key in ipairs{'glow', 'daynight', 'shadows'} do dflight(key, values[key] == 1 and 'on' or 'off') end
end

-- level shown, ambient, title
local steps = {
    {TOP, 10, 'the torches (top level)'},
    {TOP - 1, 10, 'one level below the torches'},
    {TOP - 2, 10, 'two levels below'},
    {TOP - 3, 10, 'three levels below'},
    {TOP - 4, 10, 'four levels below'},
    {TOP - 1, 10, 'daylight down the staircase in room I'},
    {ENTRANCE, 25, 'daylight at an entrance'},
}

local function need_scene()
    local hatch = S.hatch and S.bridge and df.building.find(S.hatch)
    if not hatch or hatch:getType() ~= df.building_type.Hatch or hatch.z ~= S.z + TOP then
        qerror('build the scene first: dflight-levels setup')
    end
end

local function show(n)
    need_scene()
    local step = steps[n]
    set_covers(true)
    apply_settings{ambient = step[2], bounce = 50, glow = 1, daynight = 1, shadows = 0}
    dflight('time', '0.5'); dflight('weather', 'clear')
    df.global.pause_state = true
    dfhack.gui.revealInDwarfmodeMap(xyz2pos(S.x, S.y, S.z + step[1]), true)
    df.global.gps.force_full_display_count = 1
    print(('step %d: %s, z %d'):format(n, step[3], S.z + step[1]))
end

local function setup()
    assert(dfhack.isMapLoaded(), 'load a throwaway fort first')
    if not require('plugins.dflight').isEnabled() then qerror('run "enable dflight" first') end
    df.global.pause_state = true
    S.hatch, S.bridge = nil, nil
    S.x, S.y, S.z = find_site()
    S.before = S.before or read_settings()
    dflight('testlight', 'clear')
    build()
    df.global.world.reindex_pathfinding = true
    print(('scene built at %d, %d, %d; never save this world'):format(S.x, S.y, S.z))
    print(('your settings: ambient %d, bounce %d, glow %d, daynight %d, shadows %d'):format(
        S.before.ambient, S.before.bounce, S.before.glow, S.before.daynight, S.before.shadows))
    show(1)
end

local function stop()
    dflight('testlight', 'clear'); dflight('time', 'auto'); dflight('weather', 'auto')
    if S.before then apply_settings(S.before) end
    S.before, S.hatch, S.bridge = nil, nil, nil
    print('settings restored; quit without saving')
end

if arg == 'setup' then setup()
elseif arg == 'stop' then stop()
elseif arg == 'open' or arg == 'close' then
    need_scene()
    set_covers(arg == 'close')
    df.global.gps.force_full_display_count = 1
    print('hatch and bridge: ' .. arg)
elseif steps[tonumber(arg)] then show(tonumber(arg))
else print('usage: dflight-levels setup | 1-' .. #steps .. ' | open | close | stop') end
