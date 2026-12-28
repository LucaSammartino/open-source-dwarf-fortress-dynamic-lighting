-- Settings window for the dflight lighting plugin.
--[====[

gui/dflight
===========
Change the dynamic lighting settings in a window. It runs the same commands as
``dflight``, so changes are saved the same way.

]====]

local gui = require('gui')
local widgets = require('gui.widgets')
local dialogs = require('gui.dialogs')
local json = require('json')

local NOT_LOADED = 'The dflight plugin is not loaded. Restart the game, or type\n' ..
    '"load dflight" in DFHack. Check the DFHack console for errors.'

local SWITCHES = {'daynight', 'moon', 'shadows', 'clouds', 'fireflies', 'water',
                  'fungi', 'visitors', 'dwarves'}

-- What "Reset to defaults" restores; as in src/settings.h, plus no overrides.
local DEFAULTS = {
    {'enabled', true}, {'daynight', true}, {'daylength', 7}, {'time', 'auto'},
    {'weather', 'auto'}, {'shadows', true}, {'rain', 'auto'}, {'clouds', true},
    {'fog', 'auto'}, {'fireflies', true}, {'water', true}, {'fungi', true},
    {'visitors', false}, {'dwarves', false}, {'burnout', 0}, {'night', 38}, {'moon', true}, {'ambient', 25},
    {'bounce', 50},
}

local PRESETS = {
    {
        id='bright', key='H', label='Bright preset',
        values={{'night', 80}, {'ambient', 60}, {'bounce', 75}},
    },
    {
        id='performance', key='P', label='Performance preset',
        values={
            {'bounce', 0}, {'shadows', false}, {'clouds', false},
            {'fog', 'off'}, {'fireflies', false}, {'water', false},
            {'rain', 'off'},
        },
    },
}
local PRESET_BY_ID = {}
for _, p in ipairs(PRESETS) do PRESET_BY_ID[p.id] = p end

-- A switch reported as "unavailable" counts as on.
local function normalized(value, target)
    if type(target) == 'boolean' then return value ~= 'off' and value ~= false end
    if value == 'unavailable' then return 'on' end
    return value
end

local function preset_path()
    return dfhack.getConfigPath() .. '/dflight-preset.json'
end

local function valid_saved(preset, saved)
    if type(saved) ~= 'table' then return false end
    for _, entry in ipairs(preset.values) do
        local name, target = table.unpack(entry)
        local v = saved[name]
        if type(target) == 'boolean' then
            if type(v) ~= 'boolean' then return false end
        elseif type(target) == 'number' then
            if type(v) ~= 'number' or v ~= v then return false end
        elseif v ~= 'auto' and v ~= 'on' and v ~= 'off' then
            return false
        end
    end
    return true
end

local function read_preset()
    local f = io.open(preset_path(), 'rb')
    if not f then return nil end
    local raw = f:read('*a')
    f:close()
    if not raw or raw == '' then return nil end
    local ok, data = pcall(json.decode, raw)
    if not ok or type(data) ~= 'table' then return nil end
    local preset = PRESET_BY_ID[data.preset]
    if not preset or not valid_saved(preset, data.saved) then return nil end
    return {preset=data.preset, saved=data.saved}
end

local function write_preset(id, saved)
    local ok, encoded = pcall(json.encode, {preset=id, saved=saved})
    if not ok or type(encoded) ~= 'string' then return false end
    local f = io.open(preset_path(), 'wb')
    if not f then return false end
    local wrote = f:write(encoded)
    local closed = f:close()
    return not not (wrote and closed)
end

local function command_for(name, value)
    if name == 'enabled' then return {value and 'enable' or 'disable', 'dflight'} end
    if type(value) == 'boolean' then value = value and 'on' or 'off' end
    return {'dflight', name, tostring(value)}
end

-- The plugin reports the adventure mode cycle (1), not the configured length,
-- so that one is read from the saved settings.
local function saved_daylength()
    local f = io.open(dfhack.getConfigPath() .. '/dflight.conf')
    if not f then return 7 end
    local days = tonumber(('\n' .. f:read('*a')):match('\ndaylength (%S+)'))
    f:close()
    return days or 7
end

-- Current values from the plugin's status report, or nil if it is not loaded.
local function read_state()
    local out, status = dfhack.run_command_silent('dflight')
    if status ~= 0 then return end
    local enabled, ambient = out:match('dflight is (%a+), ambient (%d+)%%')
    local bounce = out:match('bounce (%d+)%%')
    local night, fungi, shadows = out:match('night (%d+)%%, cavern glow (%a+), sun shadows (%a+)')
    local moon = out:match('moon phases (%a+)')
    local time, weather = out:match('\ntime ([^,]+), weather (%a+)')
    local daynight, cycle, visitors, dwarves, burnout =
        out:match('day/night (%a+), cycle (%S+) game days, visitors (%a+), dwarves (%a+), burnout (%d+)')
    local rain, clouds, fog, fireflies, water = out:match(
        'rain/snow (%a+), clouds (%a+), fog (%a+), fireflies (%a+), water (%a+)')
    if not (enabled and bounce and night and moon and time and daynight and rain) then return end
    return {
        enabled=enabled == 'on',
        daynight=daynight, moon=moon, shadows=shadows, rain=rain, clouds=clouds, fog=fog,
        fireflies=fireflies, water=water, fungi=fungi, visitors=visitors, dwarves=dwarves,
        ambient=tonumber(ambient), night=tonumber(night), bounce=tonumber(bounce),
        burnout=tonumber(burnout),
        daylength=dfhack.world.isAdventureMode() and saved_daylength() or tonumber(cycle),
        weather=weather,
        time=tonumber(time) or 'auto',
    }
end

-- Choices for a number: the presets plus the current value if it is not one.
local function number_options(presets, current, label)
    local values, found = {}, false
    for _, v in ipairs(presets) do
        table.insert(values, v)
        found = found or v == current
    end
    if not found then
        table.insert(values, current)
        table.sort(values)
    end
    local options = {}
    for _, v in ipairs(values) do
        table.insert(options, {label=label(v), value=v})
    end
    return options
end

-- Index of the preset closest to value, for the slider position.
local function nearest(presets, value)
    local best = 1
    for i, v in ipairs(presets) do
        if math.abs(v - value) < math.abs(presets[best] - value) then best = i end
    end
    return best
end

local function percent(v) return v .. '%' end

local PERCENTS = {}
for v = 0, 100, 5 do table.insert(PERCENTS, v) end

local NUMBERS = {
    night={presets=PERCENTS, label=percent},
    ambient={presets=PERCENTS, label=percent},
    bounce={presets=PERCENTS, label=percent},
    burnout={presets={0, 1, 3, 7, 14, 28, 56}, label=function(v)
        if v == 0 then return 'Off' end
        return ('%d game day%s'):format(v, v == 1 and '' or 's')
    end},
    daylength={presets={1, 3, 7, 14, 28, 35, 70}, label=function(v)
        -- 1200 ticks per game day at 100 ticks per second
        return ('%g day%s (~%.1f min)'):format(v, v == 1 and '' or 's', v * 1200 / 100 / 60)
    end},
    time={presets={0, 0.25, 0.5, 0.75}, label=function(v)
        local names = {[0]='Midnight', [0.25]='Dawn', [0.5]='Noon', [0.75]='Dusk'}
        return names[v] or ('%g'):format(v)
    end},
}

DflightWindow = defclass(DflightWindow, widgets.Window)
DflightWindow.ATTRS{
    frame_title='Dynamic lighting',
    frame={w=71, h=39},
}

function DflightWindow:init()
    self.unavailable = {}
    local y = 0
    local function row(id, key, label, options)
        local view = widgets.CycleHotkeyLabel{
            view_id=id,
            frame={t=y, l=0},
            key='CUSTOM_' .. key,
            key_back='CUSTOM_SHIFT_' .. key,
            label=label,
            label_width=18,
            options=options,
            on_change=function(value) self:apply{command_for(id, value)} end,
        }
        self:addviews{view}
        y = y + 1
    end
    local function switch(name, key, label)
        row(name, key, label, {
            {label=function() return self.unavailable[name] and 'On (unavailable)' or 'On' end,
             value=true, pen=COLOR_GREEN},
            {label='Off', value=false},
        })
    end
    local function setting(name, key, label, options)
        row(name, key, label, options or {{label='', value=0}})
    end
    -- All sliders are 67 wide: 60 columns of track between the stops.
    local function slider(name)
        local presets = NUMBERS[name].presets
        local stops = #presets - 1
        self:addviews{widgets.Slider{
            view_id=name .. '_slider',
            frame={t=y, l=0, w=60 // stops * stops + 7},
            num_stops=#presets,
            get_idx_fn=function()
                return nearest(presets, self.subviews[name]:getOptionValue())
            end,
            on_change=function(idx) self:drag(name, presets[idx]) end,
        }}
        y = y + 1
    end
    local function note(text)
        self:addviews{widgets.Label{frame={t=y, l=0}, text=text, text_pen=COLOR_GREY}}
        y = y + 1
    end

    row('enabled', 'L', 'Lighting',
        {{label='On', value=true, pen=COLOR_GREEN}, {label='Off', value=false}})
    y = y + 1
    for _, preset in ipairs(PRESETS) do
        self:addviews{widgets.HotkeyLabel{
            view_id='preset_' .. preset.id,
            frame={t=y, l=0},
            key='CUSTOM_' .. preset.key,
            label=preset.label,
            on_activate=function() self:toggle_preset(preset.id) end,
        }}
        y = y + 1
    end
    note('Click again to restore your own settings.')
    y = y + 1
    switch('daynight', 'D', 'Day/night')
    setting('daylength', 'Y', 'Day length')
    slider('daylength')
    note('Real time at 100 FPS in fortress mode.')
    note('Adventure mode always uses 1 game day.')
    setting('time', 'T', 'Time override')
    switch('shadows', 'S', 'Sun shadows')
    setting('weather', 'E', 'Weather override', {
        {label='Auto', value='auto'}, {label='Clear', value='clear'},
        {label='Cloudy', value='cloudy'}, {label='Rain', value='rain'},
        {label='Snow', value='snow'}, {label='Fog', value='fog'},
    })
    local function weather_setting(name, key, label)
        setting(name, key, label, {
            {label='Auto', value='auto'},
            {label=function() return self.unavailable[name] and 'Unavailable' or 'On' end,
             value='on', pen=COLOR_GREEN},
            {label='Off', value='off'},
        })
    end
    weather_setting('rain', 'R', 'Rain and snow')
    switch('clouds', 'C', 'Clouds')
    weather_setting('fog', 'F', 'Fog')
    switch('fireflies', 'I', 'Fireflies')
    switch('water', 'W', 'Water')
    y = y + 1
    setting('night', 'N', 'Night brightness')
    slider('night')
    switch('moon', 'M', 'Moon phases')
    setting('ambient', 'A', 'Ambient')
    slider('ambient')
    setting('bounce', 'B', 'Bounce light')
    slider('bounce')
    switch('fungi', 'G', 'Cavern glow')
    switch('visitors', 'V', 'Visitor torches')
    switch('dwarves', 'O', 'Dwarf lights')
    setting('burnout', 'U', 'Torch burnout')
    slider('burnout')
    y = y + 1
    self:addviews{widgets.HotkeyLabel{
        view_id='reset',
        frame={t=y, l=0},
        key='CUSTOM_X',
        label='Reset to defaults',
        auto_width=true,
        on_activate=function()
            dialogs.showYesNoPrompt('dflight',
                'Set every setting in this window back to its default?', COLOR_WHITE,
                function() self:reset() end)
        end,
    }}
    y = y + 1
    note('Press the key, click or drag. Shift+key goes back.')
end

-- Shows a number, which need not be one of the presets.
function DflightWindow:show_number(name, value)
    local view, number = self.subviews[name], NUMBERS[name]
    local auto = value == 'auto'
    view.options = number_options(number.presets, auto and 0 or value, number.label)
    if name == 'time' then table.insert(view.options, 1, {label='Auto', value='auto'}) end
    view:setOption(value)
end

-- DFHack's slider raises an error on every frame if the mouse position is lost
-- mid-drag, for example off the game window, so end the drag before it draws.
function DflightWindow:onRenderFrame(dc, rect)
    DflightWindow.super.onRenderFrame(self, dc, rect)
    if dfhack.screen.getMousePos() then return end
    for name in pairs(NUMBERS) do
        local view = self.subviews[name .. '_slider']
        if view then view.is_dragging_target, view.is_dragging_idx = nil, nil end
    end
end

-- A slider was moved. It is applied by commit() when the mouse button is up,
-- so that a drag does not save the settings at every step.
function DflightWindow:drag(name, value)
    self:show_number(name, value)
    self.pending = {name=name, value=value}
end

function DflightWindow:commit()
    local p = self.pending
    if not p or self.subviews[p.name .. '_slider'].is_dragging_target then return end
    self.pending = nil
    if p.value ~= self.state[p.name] then
        self:apply{command_for(p.name, p.value)}
    end
end

function DflightWindow:update_presets()
    local active = self.preset and self.preset.preset
    for _, preset in ipairs(PRESETS) do
        local label = preset.label .. (active == preset.id and ' (on)' or '')
        self.subviews['preset_' .. preset.id]:setLabel(label)
    end
end

-- Shows the given plugin state.
function DflightWindow:load(state)
    self.state = state
    for _, name in ipairs(SWITCHES) do
        self.unavailable[name] = state[name] == 'unavailable'
        self.subviews[name]:setOption(state[name] ~= 'off')
    end
    for name in pairs(NUMBERS) do
        self:show_number(name, state[name])
    end
    self.subviews.enabled:setOption(state.enabled)
    self.subviews.weather:setOption(state.weather)
    for _, name in ipairs{'rain', 'fog'} do
        self.unavailable[name] = state[name] == 'unavailable'
        self.subviews[name]:setOption(self.unavailable[name] and 'on' or state[name])
    end
    self.preset = read_preset()
    self:update_presets()
end

-- Runs the commands, then shows the plugin's values again.
function DflightWindow:apply(commands, restore_count)
    local failed, restore_failed = {}, false
    for i, command in ipairs(commands) do
        if restore_count and i > restore_count and restore_failed then break end
        local out, status = dfhack.run_command_silent(table.unpack(command))
        if status ~= 0 then
            table.insert(failed, table.concat(command, ' ') .. '\n' .. out)
            if restore_count and i <= restore_count then restore_failed = true end
        end
    end
    if #failed > 0 then
        dialogs.showMessage('dflight', 'Failed:\n' .. table.concat(failed, '\n'), COLOR_LIGHTRED)
    end
    local state = read_state()
    if state then
        self:load(state)
    else
        self.parent_view:dismiss()
        dialogs.showMessage('dflight', NOT_LOADED, COLOR_LIGHTRED)
    end
    return #failed == 0 and state ~= nil, restore_failed
end

function DflightWindow:toggle_preset(id)
    self.pending = nil
    local state = read_state()
    if not state then
        self.parent_view:dismiss()
        dialogs.showMessage('dflight', NOT_LOADED, COLOR_LIGHTRED)
        return
    end
    local old = self.preset
    if old and old.preset == id then
        local commands = {}
        for _, entry in ipairs(PRESET_BY_ID[id].values) do
            local name, target = table.unpack(entry)
            local want = old.saved[name]
            if normalized(state[name], target) ~= want then
                table.insert(commands, command_for(name, want))
            end
        end
        if self:apply(commands) then
            os.remove(preset_path())
            self.preset = nil
            self:update_presets()
        end
        return
    end

    local base = {}
    for k, v in pairs(state) do base[k] = v end
    if old then
        for k, v in pairs(old.saved) do base[k] = v end
    end

    local target_preset = PRESET_BY_ID[id]
    local saved, touched = {}, {}
    for _, entry in ipairs(target_preset.values) do
        local name, target = table.unpack(entry)
        saved[name] = normalized(base[name], target)
        touched[name] = true
    end
    if not write_preset(id, saved) then
        dialogs.showMessage('dflight',
            'Could not save your current settings to:\n' .. preset_path() ..
            '\n\nThe preset was not applied.', COLOR_LIGHTRED)
        return
    end

    local commands = {}
    if old then
        for _, entry in ipairs(PRESET_BY_ID[old.preset].values) do
            local name, target = table.unpack(entry)
            if not touched[name] then
                local want = old.saved[name]
                if normalized(state[name], target) ~= want then
                    table.insert(commands, command_for(name, want))
                end
            end
        end
    end
    local restore_count = old and #commands or nil
    for _, entry in ipairs(target_preset.values) do
        local name, target = table.unpack(entry)
        if normalized(state[name], target) ~= target then
            table.insert(commands, command_for(name, target))
        end
    end

    local _, restore_failed = self:apply(commands, restore_count)
    if restore_failed then
        write_preset(old.preset, old.saved)
        self.preset = old
        self:update_presets()
    end
end

function DflightWindow:reset()
    self.pending = nil
    -- read again: the console may have changed something since the last load
    local state, commands = read_state(), {}
    for _, default in ipairs(state and DEFAULTS or {}) do
        local name, value = table.unpack(default)
        if normalized(state[name], value) ~= value then
            table.insert(commands, command_for(name, value))
        end
    end
    if self:apply(commands) then
        os.remove(preset_path())
        self.preset = nil
        self:update_presets()
    end
end

DflightScreen = defclass(DflightScreen, gui.ZScreen)
DflightScreen.ATTRS{focus_path='dflight'}

function DflightScreen:init(args)
    local window = DflightWindow{}
    self:addviews{window}
    window:load(args.state)
end

function DflightScreen:onIdle()
    DflightScreen.super.onIdle(self)
    self.subviews[1]:commit()
end

function DflightScreen:onDismiss()
    view = nil
end

local state = read_state()
if not state then
    dialogs.showMessage('dflight', NOT_LOADED, COLOR_LIGHTRED)
    return
end

if view then
    view.subviews[1]:load(state)
    view:raise()
else
    view = DflightScreen{state=state}:show()
end
