-- Live showcase tour (throwaway world only, never save after running).
--   dflight-demo setup | start | stop | surface | lab | water | fort | grove | cave
-- Run dflight-grove once after setup to build the mushroom grove.
assert(df.global.world.cur_savegame.save_dir == 'region3', 'demo world only')
local gui = require('gui')
local widgets = require('gui.widgets')
local arg = ({...})[1] or 'start'
demo = demo or {run = 0}
local S = demo
local WATER, MAGMA = df.tile_liquid.Water, df.tile_liquid.Magma

local function set(x, y, z, tt, liquid, depth)
    local block = dfhack.maps.ensureTileBlock(x, y, z)
    local bx, by = x % 16, y % 16
    local d = block.designation[bx][by]
    d.hidden = false
    if z < S.z then d.outside, d.light, d.subterranean = false, false, true
    else d.outside, d.light, d.subterranean = true, true, false end
    d.flow_size = depth or 0
    if depth then d.liquid_type = liquid end
    block.tiletype[bx][by] = df.tiletype[tt]
end

-- relative to the stage centre
local function at(x, y, z, tt, liquid, depth) set(S.cx + x, S.cy + y, z, tt or 'StoneFloor1', liquid, depth) end
local function fill(x1, x2, y1, y2, z, tt, liquid, depth)
    for y = y1, y2 do for x = x1, x2 do at(x, y, z, tt, liquid, depth) end end
end

local codes = {stand = 'DFL_STAND_TORCH', wall_n = 'DFL_WALL_TORCH_N', wall_s = 'DFL_WALL_TORCH_S',
               wall_e = 'DFL_WALL_TORCH_E', wall_w = 'DFL_WALL_TORCH_W', chandelier = 'DFL_CHANDELIER'}
local function light(kind, x, y, z)
    local wood, id
    for _, p in ipairs(df.global.world.raws.plants.trees) do
        wood = dfhack.matinfo.find('PLANT:' .. p.id .. ':WOOD')
        if wood then break end
    end
    for _, def in ipairs(df.global.world.raws.buildings.workshops) do
        if def.code == codes[kind] then id = def.id end
    end
    local pos = xyz2pos(S.cx + x, S.cy + y, z)
    local item = dfhack.items.createItem(df.global.world.units.active[0], df.item_type.WOOD, -1, wood.type, wood.index)
    item = item[1] or item
    dfhack.items.moveToGround(item, pos)
    local b = dfhack.buildings.constructBuilding{type = df.building_type.Workshop,
        subtype = df.workshop_type.Custom, custom = id, pos = pos, items = {item}}
    if not b then print('could not place', kind, x, y, z) end
    dfhack.run_command_silent('build-now')
end

-- flat ground at the dwarves' level with the most tree trunks around it
local function find_site()
    local map, z = df.global.world.map, S.z
    local kind = {}
    for x = 0, map.x_count - 1 do for y = 0, map.y_count - 1 do
        local tt = dfhack.maps.getTileType(x, y, z)
        local k = 'bad'
        if tt then
            local a = df.tiletype.attrs[tt]
            if df.tiletype[tt]:find('Trunk') then k = 'trunk'
            elseif a.shape == df.tiletype_shape.FLOOR or a.shape == df.tiletype_shape.SHRUB
                or a.shape == df.tiletype_shape.SAPLING or a.shape == df.tiletype_shape.PEBBLES
                or a.shape == df.tiletype_shape.BOULDER then k = 'floor' end
        end
        kind[x * 1000 + y] = k
    end end
    local best, bx, by = -1e9, S.cx, S.cy
    for x = 34, map.x_count - 35, 3 do for y = 24, map.y_count - 25, 3 do
        if math.abs(x - S.cx) > 36 or math.abs(y - S.cy) > 24 then
            local score = 0
            for dx = -32, 32 do for dy = -20, 20 do
                local k = kind[(x + dx) * 1000 + y + dy]
                if k == 'bad' then score = score - 3
                elseif k == 'trunk' and (dx / 19) ^ 2 + (dy / 12) ^ 2 > 1 then score = score + 2 end
            end end
            if score > best then best, bx, by = score, x, y end
        end
    end end
    print('surface site', bx, by, best)
    return bx, by
end

local function surface()
    local z = S.z
    -- a clearing in the forest; the trees around it stay
    for y = -11, 11 do for x = -19, 19 do
        if (x / 19) ^ 2 + (y / 11.5) ^ 2 <= 1 then
            at(x, y, z, 'GrassLightFloor1')
            for up = 1, 12 do
                if dfhack.maps.getTileType(S.cx + x, S.cy + y, z + up) then at(x, y, z + up, 'OpenSpace') end
            end
        end
    end end
    -- house with a doorway and two windows
    fill(-13, -5, -7, -1, z, 'StoneWall'); fill(-12, -6, -6, -2, z)
    at(-9, -1, z); at(-13, -4, z, 'StoneFortification'); at(-5, -4, z, 'StoneFortification')
    light('wall_n', -9, -6, z)
    -- tower, four levels high, for a long shadow
    for up = 0, 3 do fill(4, 6, -7, -5, z + up, 'StoneWall') end
    -- free-standing walls and a ring of pillars around a torch
    fill(11, 11, -6, 1, z, 'StoneWall'); fill(-16, -10, 5, 5, z, 'StoneWall')
    for _, p in ipairs({{0, 2}, {0, 8}, {-3, 5}, {3, 5}}) do at(p[1], p[2], z, 'StoneWall') end
    light('stand', 0, 5, z)
    light('stand', 9, -2, z); light('stand', -13, 7, z); light('wall_n', -8, 0, z)
    at(-2, -3, z, 'Campfire')
    for y = 2, 8 do for x = 7, 15 do
        if ((x - 11) / 4.5) ^ 2 + ((y - 5) / 3.5) ^ 2 <= 1 then
            at(x, y, z, 'StoneFloor1', WATER, math.abs(x - 11) < 2 and 7 or 4)
        end
    end end
    for _, b in ipairs(df.global.world.map.map_blocks) do
        if b.map_pos.z == z then
            for x = 0, 15 do for y = 0, 15 do b.temperature_1[x][y] = 10040 end end
        end
    end
end

-- six rooms, three across and two down
local function rooms(z, build)
    fill(-27, 27, -17, 17, z, 'StoneWall')
    for i = 0, 5 do
        local x, y = (i % 3 - 1) * 17, i < 3 and -8 or 8
        fill(x - 7, x + 7, y - 6, y + 6, z)
        build[i + 1](x, y)
    end
end
local function pillars(x, y, z)
    for _, p in ipairs({{0, -3}, {0, 3}, {-3, 0}, {3, 0}}) do at(x + p[1], y + p[2], z, 'StoneWall') end
end

local function lab()
    local z = S.lab
    rooms(z, {
        function(x, y) pillars(x, y, z); light('stand', x, y, z) end,
        function(x, y) pillars(x, y, z); at(x, y, z, nil, MAGMA, 7) end,
        function(x, y) pillars(x, y, z); at(x, y, z, 'Campfire') end,
        function(x, y) light('stand', x, y, z) end,
        function(x, y) fill(x - 2, x + 2, y - 1, y + 1, z, nil, MAGMA, 7) end,
        function(x, y)
            fill(x - 2, x + 2, y - 1, y + 1, z, nil, MAGMA, 7)
            light('stand', x - 6, y - 4, z); light('stand', x + 6, y + 4, z)
        end,
    })
end

local function water()
    local z = S.water
    rooms(z, {
        function(x, y)
            fill(x - 4, x + 4, y - 3, y + 3, z, nil, WATER, 6)
            light('stand', x - 6, y, z); light('stand', x + 6, y, z)
        end,
        function(x, y) fill(x - 4, x + 4, y - 3, y + 3, z, nil, WATER, 3) end,
        function(x, y)
            fill(x - 6, x - 2, y - 4, y + 4, z, nil, WATER, 6)
            fill(x + 3, x + 5, y - 4, y + 4, z, nil, MAGMA, 7)
        end,
        function(x, y)   -- magma behind fortifications
            fill(x + 1, x + 1, y - 6, y + 6, z, 'StoneFortification')
            fill(x + 4, x + 6, y - 5, y + 5, z, nil, MAGMA, 7)
        end,
        function(x, y)
            for dx = -4, 4, 4 do for dy = -3, 3, 6 do at(x + dx, y + dy, z, 'StoneWall') end end
            light('chandelier', x, y, z)
        end,
        function(x, y)   -- a maze lit by one torch
            fill(x - 4, x - 4, y - 6, y + 2, z, 'StoneWall')
            fill(x, x, y - 2, y + 6, z, 'StoneWall')
            fill(x + 4, x + 4, y - 6, y + 2, z, 'StoneWall')
            light('wall_w', x - 7, y, z)
        end,
    })
end

local function cavern()
    local z = S.cave
    local blobs = {{-16, -3, 9}, {-4, 2, 8}, {9, -2, 10}, {19, 4, 6}, {-20, 6, 5}}
    for y = -16, 16 do for x = -28, 28 do
        local open = false
        for _, b in ipairs(blobs) do
            local dx, dy = x - b[1], (y - b[2]) * 1.4
            if math.sqrt(dx * dx + dy * dy) + math.sin(x * 1.7 + y * 2.3) < b[3] then open = true end
        end
        local river = math.floor(2.5 * math.sin(x / 5) + 0.5)
        if open and math.abs(y - river - 2) <= 1 and x > -14 then at(x, y, z, nil, MAGMA, 7)
        elseif open and (x + 17) ^ 2 + (y + 3) ^ 2 < 18 then at(x, y, z, nil, WATER, 6)
        else at(x, y, z, not open and 'StoneWall' or nil) end
    end end
    for _, p in ipairs({{-8, 3}, {-5, -2}, {5, -4}, {11, -3}, {14, 0}}) do at(p[1], p[2], z, 'StoneWall') end
    at(-10, -2, z, 'Campfire'); at(18, 5, z, 'Campfire')
end

local function reveal(z)
    local x, y = S.cx, S.cy
    if z == S.z then x, y = S.sx, S.sy end
    dfhack.gui.revealInDwarfmodeMap(xyz2pos(x, y, z), true)
    df.global.gps.force_full_display_count = 1
end

local function setup()
    local u = df.global.world.units.active[0]
    S.cx, S.cy, S.z = u.pos.x, u.pos.y, u.pos.z
    S.lab, S.water, S.fort, S.cave = S.z - 7, S.z - 11, S.z - 15, S.z - 19
    S.year_tick = df.global.cur_year_tick
    df.global.pause_state = true
    S.sx, S.sy = find_site()
    local hx, hy = S.cx, S.cy
    S.cx, S.cy = S.sx, S.sy; surface(); S.cx, S.cy = hx, hy
    lab(); water(); cavern()
    reveal(S.fort + 7)
    dfhack.run_script('dflight-fortreal')
    local spots = {{-4, 3}, {3, 1}, {-9, 1}, {8, 9}, {-15, 8}, {2, -8}, {14, 6}}
    for i, p in ipairs(spots) do
        local unit = df.global.world.units.active[i - 1]
        if unit then dfhack.units.teleport(unit, xyz2pos(S.sx + p[1], S.sy + p[2], S.z)) end
    end
    df.global.world.reindex_pathfinding = true
    reveal(S.z)
end

local Caption = defclass(Caption, gui.ZScreen)
Caption.ATTRS{focus_path = 'dflight-demo', initial_pause = false, force_pause = false,
              pass_pause = true, pass_movement_keys = true, pass_mouse_clicks = true}
function Caption:init()
    self.label = widgets.Label{frame = {t = 0, l = 0}, text = ' '}
    local window = widgets.Window{frame = {w = 90, h = 5, b = 5}, frame_title = 'dflight tour'}
    window:addviews{self.label}
    self:addviews{window}
end

local function caption(text)
    if not (S.screen and S.screen:isActive()) then S.screen = Caption{}:show() end
    S.screen.label:setText(text); S.screen:updateLayout()
end

local function cmd(...) dfhack.run_command_silent('dflight', ...) end

local function wind(east)
    local u = df.global.world.units.active[0]
    local region = dfhack.maps.getRegionBiome(dfhack.maps.getTileBiomeRgn(xyz2pos(S.sx, S.sy, S.z)))
    local w = region.wind
    w.east_1, w.east_2, w.west_1, w.west_2 = east, east, not east, not east
end

local function doors(closed)
    for _, b in ipairs(df.global.world.buildings.other.DOOR) do
        if b.z == S.fort then b.door_flags.closed = closed end
    end
end

local function play(only)
    S.run = S.run + 1
    local run, steps = S.run, {}
    -- enter() runs once; update(t) gets the progress from 0 to 1
    local function step(name, seconds, text, enter, update)
        if not only or only == name then
            steps[#steps + 1] = {seconds = seconds, text = text, enter = enter, update = update}
        end
    end
    local function sky(weather, time, season)
        return function()
            reveal(S.z)
            df.global.cur_year_tick = season or S.year_tick
            cmd('weather', weather); cmd('time', time)
        end
    end
    step('surface', 16, 'A whole day: sun shadows of trees, walls and the tower turn', sky('clear', '0.4'),
         function(t) cmd('time', ('%.4f'):format((0.4 + t) % 1)) end)
    step('surface', 5, 'Drifting cloud shadows', sky('cloudy', '0.5'))
    step('surface', 5, 'Rain with the wind blowing east', function() sky('rain', '0.45')(); wind(true) end)
    step('surface', 5, 'Rain with the wind blowing west', function() sky('rain', '0.45')(); wind(false) end)
    step('surface', 6, 'Snow', sky('snow', '0.6'))
    step('surface', 6, 'Morning fog, thinning near torches', sky('fog', '0.27'))
    step('surface', 6, 'Night: torches, campfire, lit windows, pond', sky('clear', '0.0'))
    step('surface', 7, 'Summer night: fireflies', sky('clear', '0.0', 151200))
    local function under(z)
        return function() df.global.cur_year_tick = S.year_tick; cmd('weather', 'clear'); cmd('time', '0.0'); reveal(z) end
    end
    step('lab', 13, 'Top: four pillars with torch / magma / campfire.  Bottom: torch / magma / both',
         under(S.lab))
    step('water', 13, 'Top: lit water / dark water / water by magma.  Bottom: slits / chandelier / maze',
         under(S.water))
    local closed
    step('fort', 12, 'Fort: doors opening and closing', under(S.fort), function(t)
        local now = math.floor(t * 8) % 2 == 1
        if now ~= closed then closed = now; doors(now); df.global.gps.force_full_display_count = 1 end
    end)
    step('fort', 7, 'A dwarf walking the lit hallway', function() under(S.fort)(); doors(false) end, function(t)
        local u = df.global.world.units.active[0]
        dfhack.units.teleport(u, xyz2pos(S.cx - 16 + math.floor(t * 32), S.cy, S.fort))
    end)
    step('grove', 12, 'Mushroom grove: every glowing colour, with magma and torches', function()
        under(S.z)()
        local map = df.global.world.map
        dfhack.gui.revealInDwarfmodeMap(xyz2pos(map.x_count // 2, map.y_count // 2, S.z - 17), true)
        df.global.gps.force_full_display_count = 1
    end)
    step('cave', 8, 'Cavern: magma river, lake, campfires and rock pillars', under(S.cave))

    local n, started = 0, nil
    local function tick()
        if S.run ~= run or not dfhack.isMapLoaded() then return end
        local s = steps[n]
        if not s or dfhack.getTickCount() - started >= s.seconds * 1000 then
            n = n % #steps + 1
            s, started = steps[n], dfhack.getTickCount()
            s.enter(); caption(s.text)
        elseif s.update then
            s.update(math.min((dfhack.getTickCount() - started) / (s.seconds * 1000), 1))
        end
        dfhack.timeout(2, 'frames', tick)
    end
    tick()
end

if arg == 'setup' then setup()
elseif arg == 'stop' then
    S.run = S.run + 1
    if S.screen and S.screen:isActive() then S.screen:dismiss() end
elseif arg == 'start' then play()
else play(arg) end
print('demo ' .. arg)
