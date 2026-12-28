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

local NOT_LOADED = 'The dflight plugin is not loaded. Restart the game, or type\n' ..
    '"load dflight" in DFHack. Check the DFHack console for errors.'

local SWITCHES = {'daynight', 'moon', 'shadows', 'clouds', 'fireflies', 'water',
                  'fungi', 'visitors'}

-- What "Reset to defaults" restores; as in src/settings.h, plus no overrides.
local DEFAULTS = {
    {'enabled', true}, {'daynight', true}, {'daylength', 7}, {'time', 'auto'},
    {'weather', 'auto'}, {'shadows', true}, {'rain', 'auto'}, {'clouds', true},
    {'fog', 'auto'}, {'fireflies', true}, {'water', true}, {'fungi', true},
    {'visitors', false}, {'burnout', 0}, {'night', 38}, {'moon', true}, {'ambient', 25},
    {'bounce', 50},
}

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
    local daynight, cycle, visitors, burnout =
        out:match('day/night (%a+), cycle (%S+) game days, visitors (%a+), burnout (%d+)')
    local rain, clouds, fog, fireflies, water = out:match(
        'rain/snow (%a+), clouds (%a+), fog (%a+), fireflies (%a+), water (%a+)')
    if not (enabled and bounce and night and moon and time and daynight and rain) then return end
    return {
        enabled=enabled == 'on',
        daynight=daynight, moon=moon, shadows=shadows, rain=rain, clouds=clouds, fog=fog,
        fireflies=fireflies, water=water, fungi=fungi, visitors=visitors,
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
    frame={w=71, h=34},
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
end

-- Runs the commands, then shows the plugin's values again.
function DflightWindow:apply(commands)
    local failed = {}
    for _, command in ipairs(commands) do
        local out, status = dfhack.run_command_silent(table.unpack(command))
        if status ~= 0 then
            table.insert(failed, table.concat(command, ' ') .. '\n' .. out)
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
end

function DflightWindow:reset()
    self.pending = nil
    -- read again: the console may have changed something since the last load
    local state, commands = read_state(), {}
    for _, default in ipairs(state and DEFAULTS or {}) do
        local name, value = table.unpack(default)
        local current = state[name]
        -- a switch reported as "unavailable" is on
        if type(value) == 'boolean' and type(current) == 'string' then current = current ~= 'off' end
        if current ~= value then table.insert(commands, command_for(name, value)) end
    end
    self:apply(commands)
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
