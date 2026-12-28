-- Run from the repository root with Lua 5.3+. Fake gui/widgets/dfhack, no disk writes.

-- Small JSON encoder/decoder for the test harness (objects, strings, numbers, booleans).
local function json_encode(v)
    local t = type(v)
    if t == 'boolean' or t == 'number' then return tostring(v) end
    if t == 'string' then return ('%q'):format(v) end
    assert(t == 'table', 'unsupported json type: ' .. t)
    local keys = {}
    for k in pairs(v) do table.insert(keys, k) end
    table.sort(keys)
    local parts = {}
    for _, k in ipairs(keys) do
        table.insert(parts, ('%q:%s'):format(k, json_encode(v[k])))
    end
    return '{' .. table.concat(parts, ',') .. '}'
end

local function json_decode(s)
    local i = 1
    local function skip() i = s:match('^%s*()', i) end
    local parse
    local function parse_string()
        i = i + 1
        local out = {}
        while i <= #s do
            local c = s:sub(i, i)
            if c == '"' then i = i + 1 return table.concat(out) end
            if c == '\\' then
                local n = s:sub(i + 1, i + 1)
                if n == '' then error('unterminated escape') end
                local map = {n='\n', r='\r', t='\t', ['"']='"', ['\\']='\\', ['/']='/'}
                table.insert(out, map[n] or n)
                i = i + 2
            else
                table.insert(out, c)
                i = i + 1
            end
        end
        error('unterminated string')
    end
    local function parse_object()
        i = i + 1
        skip()
        local obj = {}
        if s:sub(i, i) == '}' then i = i + 1 return obj end
        while true do
            skip()
            if s:sub(i, i) ~= '"' then error('expected string key') end
            local k = parse_string()
            skip()
            if s:sub(i, i) ~= ':' then error('expected :') end
            i = i + 1
            obj[k] = parse()
            skip()
            local c = s:sub(i, i)
            if c == '}' then i = i + 1 return obj end
            if c ~= ',' then error('expected , or }') end
            i = i + 1
        end
    end
    parse = function()
        skip()
        local c = s:sub(i, i)
        if c == '{' then return parse_object() end
        if c == '"' then return parse_string() end
        if s:sub(i, i + 3) == 'true' then i = i + 4 return true end
        if s:sub(i, i + 4) == 'false' then i = i + 5 return false end
        if s:sub(i, i + 3) == 'null' then i = i + 4 return nil end
        local num, next_i = s:match('^(%-?%d+%.?%d*)()', i)
        if num then i = next_i return tonumber(num) end
        error('invalid json at ' .. i)
    end
    local val = parse()
    skip()
    if i <= #s then error('trailing json') end
    return val
end

local CONFIG = 'dfhack-config'
local PRESET_FILE = CONFIG .. '/dflight-preset.json'

local function default_plugin()
    return {
        enabled=true, ambient=25, bounce=50, night=38, fungi='on', shadows='on',
        time='auto', weather='auto', daynight='on', daylength=7, visitors='off',
        dwarves='off', burnout=0, rain='auto', clouds='on', fog='auto', fireflies='on', water='on',
        glow='on', moon='on',
    }
end

local function format_status(p)
    return table.concat({
        ('dflight is %s, ambient %d%%, test pattern off, glow %s (auto, active d3d9), bounce %d%%')
            :format(p.enabled and 'on' or 'off', p.ambient, p.glow, p.bounce),
        ('night %d%%, cavern glow %s, sun shadows %s'):format(p.night, p.fungi, p.shadows),
        ('moon phases %s, night now %d%%, moon phase 15/27'):format(p.moon, p.night),
        ('time %s, weather %s'):format(tostring(p.time), p.weather),
        ('day/night %s, cycle %g game days, visitors %s, dwarves %s, burnout %d game days (0 off)')
            :format(p.daynight, p.daylength, p.visitors, p.dwarves, p.burnout),
        ('rain/snow %s, clouds %s, fog %s, fireflies %s, water %s')
            :format(p.rain, p.clouds, p.fog, p.fireflies, p.water),
    }, '\n') .. '\n'
end

local function make_harness(initial)
    local plugin = default_plugin()
    for k, v in pairs(initial or {}) do plugin[k] = v end
    local disk, commands, messages, prompts = {}, {}, {}, {}
    local faults = {}

    local function run_command(...)
        local args = {...}
        if #args == 1 and args[1] == 'dflight' then
            if faults.unloaded then return 'not loaded', 1 end
            return format_status(plugin), 0
        end
        table.insert(commands, table.concat(args, ' '))
        if faults.fail_cmd and faults.fail_cmd(args) then
            return 'simulated failure', 1
        end
        if args[1] == 'enable' and args[2] == 'dflight' then
            plugin.enabled = true
            return '', 0
        elseif args[1] == 'disable' and args[2] == 'dflight' then
            plugin.enabled = false
            return '', 0
        elseif args[1] == 'dflight' then
            local k, v = args[2], args[3]
            if k == 'night' or k == 'ambient' or k == 'bounce' or k == 'burnout' or k == 'daylength' then
                plugin[k] = assert(tonumber(v))
            elseif k == 'time' then
                plugin.time = v == 'auto' and 'auto' or assert(tonumber(v))
            elseif k == 'weather' or k == 'rain' or k == 'fog' or k == 'daynight' or
                   k == 'shadows' or k == 'clouds' or k == 'fireflies' or k == 'water' or
                   k == 'fungi' or k == 'visitors' or k == 'dwarves' or k == 'moon' then
                plugin[k] = v
            else
                error('unexpected dflight setting: ' .. tostring(k))
            end
            return '', 0
        end
        error('unexpected command: ' .. table.concat(args, ' '))
    end

    local function open_window()
        local function make_class(super)
            local cls = {super=super, _attrs={}}
            cls.__index = cls
            function cls.ATTRS(t)
                for k, v in pairs(t) do cls._attrs[k] = v end
            end
            setmetatable(cls, {
                __index = super,
                __call = function(c, args)
                    local inst = setmetatable({subviews={}}, c)
                    local chain = {}
                    local cur = c
                    while cur do table.insert(chain, 1, cur); cur = cur.super end
                    for _, b in ipairs(chain) do
                        for k, v in pairs(b._attrs or {}) do inst[k] = v end
                    end
                    for k, v in pairs(args or {}) do inst[k] = v end
                    if c.init then c.init(inst, args or {}) end
                    return inst
                end,
            })
            return cls
        end

        local Base = make_class(nil)
        function Base:addviews(list)
            for _, v in ipairs(list) do
                v.parent_view = self
                table.insert(self.subviews, v)
                if v.view_id then self.subviews[v.view_id] = v end
            end
        end
        function Base:show() self.shown = true; return self end
        function Base:dismiss() self.dismissed = true; if self.onDismiss then self:onDismiss() end end
        function Base:raise() self.raised = true end

        local CycleHotkeyLabel = make_class(Base)
        function CycleHotkeyLabel:setOption(val) self.value = val end
        function CycleHotkeyLabel:getOptionValue() return self.value end

        local HotkeyLabel = make_class(Base)
        function HotkeyLabel:setLabel(lbl) self.label = lbl end

        local fake_widgets = {
            Window = make_class(Base),
            CycleHotkeyLabel = CycleHotkeyLabel,
            Slider = make_class(Base),
            Label = make_class(Base),
            HotkeyLabel = HotkeyLabel,
        }
        local fake_gui = {ZScreen = make_class(Base)}
        local fake_dialogs = {
            showMessage = function(title, text, color)
                table.insert(messages, {title=title, text=text, color=color})
            end,
            showYesNoPrompt = function(title, text, color, on_yes)
                table.insert(prompts, {title=title, text=text, color=color, on_yes=on_yes})
            end,
        }
        local fake_json = {encode=json_encode, decode=json_decode}

        local env
        env = setmetatable({
            COLOR_GREEN = 2, COLOR_GREY = 8, COLOR_WHITE = 15, COLOR_LIGHTRED = 12,
            defclass = function(existing, super) return existing or make_class(super) end,
            require = function(mod)
                if mod == 'gui' then return fake_gui end
                if mod == 'gui.widgets' then return fake_widgets end
                if mod == 'gui.dialogs' then return fake_dialogs end
                if mod == 'json' then return fake_json end
                return require(mod)
            end,
            dfhack = {
                getConfigPath = function() return CONFIG end,
                run_command_silent = run_command,
                world = {isAdventureMode = function() return false end},
                screen = {getMousePos = function() return 0, 0 end},
            },
            os = {
                remove = function(path)
                    if disk[path] == nil then return nil end
                    disk[path] = nil
                    return true
                end,
            },
            io = {
                open = function(path, mode)
                    if mode == 'wb' or mode == 'w' then
                        if faults.open_fail then return nil end
                        return {
                            write = function(_, data)
                                if faults.write_fail then return nil end
                                disk[path] = data
                                return true
                            end,
                            close = function()
                                return not faults.close_fail
                            end,
                        }
                    end
                    if disk[path] == nil then return nil end
                    return {
                        read = function() return disk[path] end,
                        close = function() return true end,
                    }
                end,
            },
        }, {__index=_G})

        local chunk = assert(loadfile('workshop/gui/dflight.lua', 't', env))
        chunk()
        local screen = assert(env.view, 'window was not shown')
        local win = screen.subviews[1]
        local loads = 0
        local orig_load = win.load
        function win:load(state)
            loads = loads + 1
            return orig_load(self, state)
        end
        return win, screen, function() return loads end
    end

    return {
        plugin=plugin, disk=disk, commands=commands, messages=messages,
        prompts=prompts, faults=faults, open_window=open_window,
    }
end

local function key_count(t)
    local n = 0
    for _ in pairs(t) do n = n + 1 end
    return n
end

-- 1. Layout, window height, button placement, unique hotkeys
do
    local h = make_harness()
    local win = h.open_window()
    assert(win.frame.h <= 45, 'window height must fit 1280x720 (~45 rows): ' .. win.frame.h)
    local bright = assert(win.subviews.preset_bright)
    local perf = assert(win.subviews.preset_performance)
    assert(bright.label == 'Bright preset' and perf.label == 'Performance preset')
    assert(bright.frame.t > win.subviews.enabled.frame.t and bright.frame.t < win.subviews.daynight.frame.t)
    assert(perf.frame.t > win.subviews.enabled.frame.t and perf.frame.t < win.subviews.daynight.frame.t)
    local seen_keys = {}
    for _, v in ipairs(win.subviews) do
        assert(v.frame.t < win.frame.h - 4, 'widget overflows window height: ' .. tostring(v.view_id))
        if v.key then
            assert(not seen_keys[v.key], 'duplicate hotkey: ' .. v.key)
            seen_keys[v.key] = true
        end
    end
end

-- 2. Bright preset on, manual edit while on, and back
do
    local h = make_harness{night=30, ambient=20, bounce=40, clouds='on'}
    local win = h.open_window()
    win.subviews.preset_bright.on_activate()
    assert(h.plugin.night == 80 and h.plugin.ambient == 60 and h.plugin.bounce == 75)
    assert(win.subviews.preset_bright.label:find('on', 1, true))
    assert(not win.subviews.preset_performance.label:find('on', 1, true))
    local saved = json_decode(assert(h.disk[PRESET_FILE]))
    assert(saved.preset == 'bright' and key_count(saved.saved) == 3)
    assert(saved.saved.night == 30 and saved.saved.ambient == 20 and saved.saved.bounce == 40)

    -- Manual tweak while preset is on is allowed; back still restores saved values.
    win.subviews.night.on_change(95)
    win.subviews.clouds.on_change(false)
    assert(h.plugin.night == 95 and h.plugin.clouds == 'off')
    assert(win.subviews.preset_bright.label:find('on', 1, true))

    win.subviews.preset_bright.on_activate()
    assert(h.plugin.night == 30 and h.plugin.ambient == 20 and h.plugin.bounce == 40)
    assert(h.plugin.clouds == 'off', 'untouched setting must stay as edited')
    assert(h.disk[PRESET_FILE] == nil, 'preset file must be removed on back')
    assert(win.subviews.preset_bright.label == 'Bright preset')
end

-- 3. Performance preset on/back, untouched settings, rain/fog 'auto' & 'unavailable'
do
    local h = make_harness{
        enabled=true, daynight='on', glow='on', night=42, ambient=31, bounce=55,
        shadows='unavailable', clouds='on', fog='auto', fireflies='on',
        water='unavailable', rain='auto', fungi='on', visitors='on',
    }
    local win = h.open_window()
    win.subviews.preset_performance.on_activate()
    assert(h.plugin.bounce == 0 and h.plugin.shadows == 'off' and h.plugin.clouds == 'off')
    assert(h.plugin.fog == 'off' and h.plugin.fireflies == 'off' and h.plugin.water == 'off' and h.plugin.rain == 'off')
    assert(h.plugin.enabled == true and h.plugin.daynight == 'on' and h.plugin.glow == 'on')
    assert(h.plugin.night == 42 and h.plugin.ambient == 31 and h.plugin.fungi == 'on' and h.plugin.visitors == 'on')
    for _, cmd in ipairs(h.commands) do
        assert(not cmd:find('enable') and not cmd:find('disable') and not cmd:find('daynight') and not cmd:find('glow'), cmd)
    end
    local saved = json_decode(assert(h.disk[PRESET_FILE]))
    assert(saved.preset == 'performance' and key_count(saved.saved) == 7)
    assert(saved.saved.bounce == 55 and saved.saved.shadows == true and saved.saved.clouds == true)
    assert(saved.saved.fog == 'auto' and saved.saved.fireflies == true and saved.saved.water == true and saved.saved.rain == 'auto')
    assert(win.subviews.preset_performance.label:find('on', 1, true))

    win.subviews.preset_performance.on_activate()
    assert(h.plugin.bounce == 55 and h.plugin.shadows == 'on' and h.plugin.clouds == 'on')
    assert(h.plugin.fog == 'auto' and h.plugin.fireflies == 'on' and h.plugin.water == 'on' and h.plugin.rain == 'auto')
    assert(h.disk[PRESET_FILE] == nil)
    assert(win.subviews.preset_performance.label == 'Performance preset')
end

-- 3b. rain/fog 'on', 'off', and 'unavailable' round-trip
do
    local h = make_harness{rain='unavailable', fog='on'}
    local win = h.open_window()
    win.subviews.preset_performance.on_activate()
    local saved = json_decode(assert(h.disk[PRESET_FILE]))
    assert(saved.saved.rain == 'on' and saved.saved.fog == 'on')
    win.subviews.preset_performance.on_activate()
    assert(h.plugin.rain == 'on' and h.plugin.fog == 'on')

    h.plugin.rain, h.plugin.fog = 'off', 'unavailable'
    win.subviews.preset_performance.on_activate()
    saved = json_decode(assert(h.disk[PRESET_FILE]))
    assert(saved.saved.rain == 'off' and saved.saved.fog == 'on')
    win.subviews.preset_performance.on_activate()
    assert(h.plugin.rain == 'off' and h.plugin.fog == 'on')
end

-- 4. Switching presets (both directions) remembers pre-preset settings and reloads once
do
    local h = make_harness{
        night=30, ambient=20, bounce=40, shadows='on', clouds='off',
        fog='auto', fireflies='on', water='on', rain='auto',
    }
    local win, _, load_count = h.open_window()

    -- Bright -> Performance -> back
    win.subviews.preset_bright.on_activate()
    local before = load_count()
    win.subviews.preset_performance.on_activate()
    assert(load_count() == before + 1, 'switching presets must reload the window once')
    assert(h.plugin.night == 30 and h.plugin.ambient == 20)
    assert(h.plugin.bounce == 0 and h.plugin.shadows == 'off' and h.plugin.clouds == 'off')
    assert(h.plugin.fog == 'off' and h.plugin.fireflies == 'off' and h.plugin.water == 'off' and h.plugin.rain == 'off')
    assert(win.subviews.preset_bright.label == 'Bright preset')
    assert(win.subviews.preset_performance.label:find('on', 1, true))
    local saved = json_decode(assert(h.disk[PRESET_FILE]))
    assert(saved.preset == 'performance' and key_count(saved.saved) == 7)
    assert(saved.saved.bounce == 40 and saved.saved.clouds == false and saved.saved.fog == 'auto' and saved.saved.rain == 'auto')
    assert(saved.saved.night == nil and saved.saved.ambient == nil)

    win.subviews.preset_performance.on_activate()
    assert(h.plugin.night == 30 and h.plugin.ambient == 20 and h.plugin.bounce == 40)
    assert(h.plugin.shadows == 'on' and h.plugin.clouds == 'off' and h.plugin.fog == 'auto')
    assert(h.plugin.fireflies == 'on' and h.plugin.water == 'on' and h.plugin.rain == 'auto')
    assert(h.disk[PRESET_FILE] == nil)

    -- Performance -> Bright -> back
    win.subviews.preset_performance.on_activate()
    before = load_count()
    win.subviews.preset_bright.on_activate()
    assert(load_count() == before + 1, 'switching presets must reload the window once')
    assert(h.plugin.night == 80 and h.plugin.ambient == 60 and h.plugin.bounce == 75)
    assert(h.plugin.shadows == 'on' and h.plugin.clouds == 'off' and h.plugin.fog == 'auto')
    assert(h.plugin.fireflies == 'on' and h.plugin.water == 'on' and h.plugin.rain == 'auto')
    saved = json_decode(assert(h.disk[PRESET_FILE]))
    assert(saved.preset == 'bright' and key_count(saved.saved) == 3)
    assert(saved.saved.night == 30 and saved.saved.ambient == 20 and saved.saved.bounce == 40)

    win.subviews.preset_bright.on_activate()
    assert(h.plugin.night == 30 and h.plugin.ambient == 20 and h.plugin.bounce == 40)
    assert(h.disk[PRESET_FILE] == nil)
end

-- 5. Persistence across a new window (reopen / restart)
do
    local h = make_harness{night=22, ambient=15, bounce=35}
    local win1, screen1 = h.open_window()
    win1.subviews.preset_bright.on_activate()
    screen1:dismiss()

    local win2 = h.open_window()
    assert(win2.subviews.preset_bright.label:find('on', 1, true))
    assert(win2.subviews.preset_performance.label == 'Performance preset')
    win2.subviews.preset_bright.on_activate()
    assert(h.plugin.night == 22 and h.plugin.ambient == 15 and h.plugin.bounce == 35)
    assert(h.disk[PRESET_FILE] == nil)
    assert(win2.subviews.preset_bright.label == 'Bright preset')
end

-- 6. Missing or malformed preset file is treated as no preset
for _, bad in ipairs{
    '',
    '{not json',
    '{"preset":"unknown","saved":{}}',
    '{"preset":"bright","saved":{"night":30}}',
    '{"preset":"performance","saved":{"bounce":50,"shadows":true,"clouds":true,"fog":"bogus","fireflies":true,"water":true,"rain":"auto"}}',
} do
    local h = make_harness()
    h.disk[PRESET_FILE] = bad
    local win = h.open_window()
    assert(win.subviews.preset_bright.label == 'Bright preset')
    assert(win.subviews.preset_performance.label == 'Performance preset')
    assert(#h.messages == 0)
end

-- 7. Write failure: do not apply preset, show a message
for _, mode in ipairs{'open_fail', 'write_fail', 'close_fail'} do
    local h = make_harness{night=30, ambient=20, bounce=40}
    local win = h.open_window()
    h.faults[mode] = true
    win.subviews.preset_bright.on_activate()
    assert(#h.commands == 0, 'must not apply commands on ' .. mode)
    assert(h.plugin.night == 30 and h.plugin.ambient == 20 and h.plugin.bounce == 40)
    assert(#h.messages == 1)
    assert(win.subviews.preset_bright.label == 'Bright preset')
end
-- Write failure on switch keeps the active preset untouched
do
    local h = make_harness{night=30, ambient=20, bounce=40}
    local win = h.open_window()
    win.subviews.preset_bright.on_activate()
    local cmds_before = #h.commands
    h.faults.open_fail = true
    win.subviews.preset_performance.on_activate()
    assert(#h.commands == cmds_before, 'must not apply commands on switch write failure')
    assert(#h.messages == 1)
    assert(win.subviews.preset_bright.label:find('on', 1, true))
    local saved = json_decode(assert(h.disk[PRESET_FILE]))
    assert(saved.preset == 'bright' and saved.saved.night == 30)
end

-- 8. Applying or restoring failure does not lose saved values
do
    -- Failure while applying ON
    local h = make_harness{night=30, ambient=20, bounce=40}
    local win = h.open_window()
    h.faults.fail_cmd = function(args) return args[2] == 'ambient' end
    win.subviews.preset_bright.on_activate()
    assert(#h.messages == 1 and h.disk[PRESET_FILE] ~= nil)
    assert(win.subviews.preset_bright.label:find('on', 1, true))
    h.faults.fail_cmd = nil
    win.subviews.preset_bright.on_activate()
    assert(h.plugin.night == 30 and h.plugin.ambient == 20 and h.plugin.bounce == 40)
    assert(h.disk[PRESET_FILE] == nil)

    -- Failure while restoring BACK
    win.subviews.preset_bright.on_activate()
    h.faults.fail_cmd = function(args) return args[2] == 'bounce' end
    win.subviews.preset_bright.on_activate()
    assert(h.disk[PRESET_FILE] ~= nil, 'must keep saved values when restore fails')
    assert(win.subviews.preset_bright.label:find('on', 1, true))
    h.faults.fail_cmd = nil
    win.subviews.preset_bright.on_activate()
    assert(h.plugin.night == 30 and h.plugin.ambient == 20 and h.plugin.bounce == 40)
    assert(h.disk[PRESET_FILE] == nil)

    -- Failure while restoring old preset during a switch
    win.subviews.preset_bright.on_activate()
    h.faults.fail_cmd = function(args) return args[2] == 'ambient' end
    win.subviews.preset_performance.on_activate()
    assert(h.plugin.shadows == 'on' and h.plugin.rain == 'auto', 'new preset must not apply if restore fails')
    assert(win.subviews.preset_bright.label:find('on', 1, true))
    local saved = json_decode(assert(h.disk[PRESET_FILE]))
    assert(saved.preset == 'bright' and saved.saved.ambient == 20 and saved.saved.bounce == 40)
end

-- 9. Reset to defaults also forgets the preset and deletes the file
do
    local h = make_harness{night=30, ambient=20, bounce=40}
    local win = h.open_window()
    win.subviews.preset_bright.on_activate()
    assert(h.disk[PRESET_FILE] ~= nil)
    win.subviews.reset.on_activate()
    assert(#h.prompts == 1)
    h.prompts[1].on_yes()
    assert(h.plugin.night == 38 and h.plugin.ambient == 25 and h.plugin.bounce == 50)
    assert(h.disk[PRESET_FILE] == nil, 'reset must delete preset file')
    assert(win.subviews.preset_bright.label == 'Bright preset')
    assert(win.subviews.preset_performance.label == 'Performance preset')
end

print('Preset tests passed')
