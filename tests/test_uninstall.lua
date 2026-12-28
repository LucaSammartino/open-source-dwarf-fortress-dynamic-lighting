-- Run from the repository root with Lua 5.3+. No real installation or disk writes.
local hack, config = 'hack', 'dfhack-config'
local source = 'mods/light'
local dll = hack .. '/plugins/dflight.plug.dll'
local dll_removed = dll .. '.removed'
local source_file = hack .. '/data/dflight/source.txt'
local marker = config .. '/dflight-removed.txt'
local sprite = hack .. '/data/dflight/chandelier.png'
local window_script = hack .. '/scripts/gui/dflight.lua'
local self_script = hack .. '/scripts/dflight-uninstall.lua'
local conf = config .. '/dflight.conf'
local conf_tmp = config .. '/dflight.conf.tmp'
local preset = config .. '/dflight-preset.json'
local overlay_json = config .. '/overlay.json'
local save_file = 'data/save/region1/world.sav'

local ICONS = {'LIGHTING', 'STAND_TORCH', 'COPPER_TORCH', 'IRON_TORCH', 'TIN_TORCH',
               'CHANDELIER', 'IRON_CHANDELIER'}
for _, prefix in ipairs{'', 'COPPER_', 'IRON_', 'TIN_'} do
    for _, side in ipairs{'N', 'S', 'E', 'W'} do
        table.insert(ICONS, prefix .. 'WALL_TORCH_' .. side)
    end
end

local function make_state(opts)
    opts = opts or {}
    local disk = {}
    local dirs = {
        [hack .. '/data/dflight'] = true,
        [hack .. '/data/dflight/icons'] = true,
    }
    disk[source .. '/info.txt'] = '[ID:df_lighting_fixtures][NUMERIC_VERSION:4]'
    disk[overlay_json] = '{"overlay":true}'
    disk[save_file] = 'save data'

    if not opts.empty_install then
        disk[dll] = 'dll bytes'
        disk[dll .. '.dflight-new'] = 'staged dll'
        disk[dll .. '.dflight-old'] = 'old dll'
        disk[sprite] = 'chandelier'
        disk[sprite .. '.dflight-new'] = 'staged chandelier'
        for _, name in ipairs(ICONS) do
            disk[hack .. '/data/dflight/icons/DFL_' .. name .. '.png'] = name
        end
        disk[hack .. '/data/dflight/icons/DFL_LIGHTING.png.dflight-old'] = 'old icon'
        if not opts.manual_build then
            disk[source_file] = source .. '\n'
        end
        disk[window_script] = 'gui script'
        disk[window_script .. '.dflight-new'] = 'staged gui'
        disk[self_script] = 'uninstall script'
        disk[self_script .. '.dflight-old'] = 'old uninstall'
        disk[conf] = 'enabled 1\n'
        disk[conf_tmp] = 'tmp'
        disk[preset] = '{"preset":"warm"}'
    end
    if opts.unrelated then
        disk[hack .. '/data/dflight/my-notes.txt'] = 'keep me'
    end

    local events, printed, errors, dialogs = {}, {}, {}, {}
    local loaded = opts.loaded ~= false
    local gc_count = 0
    local scripts_held = true

    local function exists(path) return disk[path] ~= nil or dirs[path] == true end
    local function isdir(path) return dirs[path] == true end
    local function listdir(dir)
        if not dirs[dir] then return nil end
        local prefix = dir .. '/'
        local out, seen = {}, {}
        for path in pairs(disk) do
            if path:sub(1, #prefix) == prefix then
                local name = path:sub(#prefix + 1):match('^([^/]+)')
                if name and not seen[name] then
                    seen[name] = true
                    table.insert(out, name)
                end
            end
        end
        for path in pairs(dirs) do
            if path:sub(1, #prefix) == prefix then
                local name = path:sub(#prefix + 1):match('^([^/]+)')
                if name and not seen[name] then
                    seen[name] = true
                    table.insert(out, name)
                end
            end
        end
        return out
    end

    local fs = {
        exists = exists,
        isfile = function(path) return disk[path] ~= nil end,
        isdir = isdir,
        listdir = listdir,
        mtime = function(path)
            if path == source .. '/info.txt' and disk[path] then
                return opts.mtime or 1700000123
            end
            return -1
        end,
        rmdir = function(dir)
            if not dirs[dir] then return false end
            local entries = listdir(dir)
            if #entries > 0 then return false end
            dirs[dir] = nil
            table.insert(events, 'rmdir:' .. dir)
            return true
        end,
    }

    local env = setmetatable({
        COLOR_WHITE = 15, COLOR_LIGHTRED = 12, COLOR_YELLOW = 14,
        dfhack = {
            filesystem = fs,
            getHackPath = function() return hack end,
            getConfigPath = function() return config end,
            printerr = function(msg) table.insert(errors, msg) end,
            run_command_silent = function(cmd, name)
                if cmd == 'dflight' then
                    return loaded and 'dflight is on' or 'unknown', loaded and 0 or 1
                elseif cmd == 'unload' and name == 'dflight' then
                    table.insert(events, 'unload')
                    if opts.unload_fail then return 'unload blocked', 1 end
                    if not loaded then return 'not loaded', 1 end
                    loaded = false
                    return '', 0
                end
                error('unexpected command: ' .. tostring(cmd))
            end,
        },
        print = function(msg) table.insert(printed, msg) end,
        collectgarbage = function()
            gc_count = gc_count + 1
            if gc_count >= 2 then scripts_held = false end
        end,
        require = function(mod)
            if mod == 'gui.dialogs' then
                if opts.dialog_fail then error('no gui') end
                return {
                    showMessage = function(title, text, color)
                        table.insert(dialogs, {title = title, text = text, color = color})
                    end,
                }
            end
            return require(mod)
        end,
        os = {
            remove = function(path)
                if not disk[path] then return nil end
                if path == dll and (opts.dll_remove_fail or opts.dll_both_fail) then return nil end
                if (path == window_script or path == self_script) and scripts_held then return nil end
                table.insert(events, 'remove:' .. path)
                disk[path] = nil
                return true
            end,
            rename = function(a, b)
                if not disk[a] or disk[b] then return nil end
                if a == dll and opts.dll_both_fail then return nil end
                table.insert(events, 'rename:' .. a .. '->' .. b)
                disk[b], disk[a] = disk[a], nil
                return true
            end,
        },
        io = {
            open = function(path, mode)
                if mode == 'wb' then
                    if path == marker and opts.marker_open_fail then return nil end
                    return {
                        write = function(_, data)
                            table.insert(events, 'write:' .. path)
                            disk[path] = data
                            return true
                        end,
                        close = function()
                            return not (path == marker and opts.marker_close_fail)
                        end,
                    }
                end
                if not disk[path] then return nil end
                return {
                    read = function() return disk[path] end,
                    close = function() return true end,
                }
            end,
        },
    }, {__index = _G})

    local function run(...)
        local chunk = assert(loadfile('workshop/dflight-uninstall.lua', 't', env))
        chunk(...)
    end

    return {
        disk = disk, dirs = dirs, events = events, printed = printed,
        errors = errors, dialogs = dialogs, run = run,
        is_loaded = function() return loaded end,
    }
end

-- 1. Clean removal
do
    local s = make_state()
    s.run()
    assert(not s.is_loaded(), 'plugin should be unloaded')
    assert(s.events[1] == 'write:' .. marker, 'marker must be written first')
    assert(s.events[2] == 'unload', 'plugin must be unloaded second')
    assert(s.events[3] == 'remove:' .. dll, 'DLL must be removed first')
    assert(s.disk[marker] == 'source=mods/light\nmtime=1700000123\n')
    assert(s.disk[dll] == nil and s.disk[sprite] == nil and s.disk[source_file] == nil)
    assert(s.disk[window_script] == nil and s.disk[self_script] == nil)
    assert(s.disk[conf] == nil and s.disk[conf_tmp] == nil and s.disk[preset] == nil)
    for _, name in ipairs(ICONS) do
        assert(s.disk[hack .. '/data/dflight/icons/DFL_' .. name .. '.png'] == nil)
    end
    for path in pairs(s.disk) do
        assert(not path:match('%.dflight%-'), 'leftover remained: ' .. path)
    end
    assert(not s.dirs[hack .. '/data/dflight/icons'], 'empty icons dir should be removed')
    assert(not s.dirs[hack .. '/data/dflight'], 'empty data/dflight dir should be removed')
    assert(s.disk[overlay_json] == '{"overlay":true}', 'overlay.json must survive')
    assert(s.disk[source .. '/info.txt'] ~= nil, 'mod folder must survive')
    assert(s.disk[save_file] == 'save data', 'saves must survive')
    assert(#s.errors == 0 and #s.printed == 1 and #s.dialogs == 1)
    assert(s.printed[1]:find('dflight-removed.txt', 1, true))
    assert(s.printed[1]:find('unsubscribe', 1, true))
    assert(s.dialogs[1].text == s.printed[1])
    -- Script itself must be deleted last among removed files.
    local last_remove
    for _, e in ipairs(s.events) do
        if e:sub(1, 7) == 'remove:' then last_remove = e end
    end
    assert(last_remove == 'remove:' .. self_script, 'self script must be deleted last')
end

-- 2. Only our files deleted: unrelated file in data/dflight survives
do
    local s = make_state{unrelated = true}
    s.run()
    assert(s.disk[hack .. '/data/dflight/my-notes.txt'] == 'keep me')
    assert(s.dirs[hack .. '/data/dflight'], 'non-empty data/dflight must not be removed')
    assert(not s.dirs[hack .. '/data/dflight/icons'], 'empty icons dir should still be removed')
    assert(s.disk[sprite] == nil and s.disk[source_file] == nil and s.disk[dll] == nil)
end

-- 3. DLL delete fails, then rename succeeds
do
    local s = make_state{dll_remove_fail = true}
    s.run()
    assert(s.disk[dll] == nil)
    assert(s.disk[dll_removed] == 'dll bytes', 'DLL should be renamed to .removed')
    assert(s.disk[sprite] == nil and s.disk[window_script] == nil and s.disk[self_script] == nil)
    assert(s.disk[marker] == 'source=mods/light\nmtime=1700000123\n')
    assert(#s.errors == 0 and #s.printed == 1 and #s.dialogs == 1)
    assert(s.printed[1]:find('dflight.plug.dll.removed', 1, true))
end

-- 4. Both DLL delete and rename fail: stop, delete nothing else, keep marker
do
    local s = make_state{dll_both_fail = true}
    s.run()
    assert(s.disk[marker] == 'source=mods/light\nmtime=1700000123\n', 'marker must be kept')
    assert(s.disk[dll] == 'dll bytes')
    assert(s.disk[sprite] == 'chandelier')
    assert(s.disk[source_file] == source .. '\n')
    assert(s.disk[window_script] == 'gui script')
    assert(s.disk[self_script] == 'uninstall script')
    assert(s.disk[conf] == 'enabled 1\n' and s.disk[preset] == '{"preset":"warm"}')
    assert(s.dirs[hack .. '/data/dflight/icons'] and s.dirs[hack .. '/data/dflight'])
    assert(#s.errors == 1 and #s.dialogs == 1)
    assert(s.errors[1]:find('close the game', 1, true))
end

-- 5. Marker cannot be written (open failure and close failure): stop and change nothing
for _, mode in ipairs{'open', 'close'} do
    local s = make_state{
        marker_open_fail = mode == 'open',
        marker_close_fail = mode == 'close',
    }
    s.run()
    assert(s.is_loaded(), 'must not unload when marker write fails')
    assert(s.disk[dll] == 'dll bytes' and s.disk[sprite] == 'chandelier')
    assert(s.disk[conf] == 'enabled 1\n' and s.disk[self_script] == 'uninstall script')
    assert(#s.errors == 1 and #s.dialogs == 1)
    for _, e in ipairs(s.events) do
        assert(e ~= 'unload' and not e:match('^remove:') and not e:match('^rename:'))
    end
end

-- 6. Repeated run: preserves marker source/mtime, does not unload, leaves unrelated files
do
    local s = make_state{unrelated = true}
    s.run()
    local before_events = #s.events
    s.run()
    assert(s.disk[marker] == 'source=mods/light\nmtime=1700000123\n',
        'repeated run must preserve source and mtime in marker')
    assert(s.disk[hack .. '/data/dflight/my-notes.txt'] == 'keep me')
    assert(s.disk[overlay_json] == '{"overlay":true}')
    assert(#s.errors == 0 and #s.printed == 2 and #s.dialogs == 2)
    assert(s.printed[2]:find('already removed', 1, true))
    for i = before_events + 1, #s.events do
        assert(s.events[i] ~= 'unload', 'must not unload when not loaded')
    end
end

-- 7. Dialog failure is skipped safely, lights-removed message works, manual build works
do
    local s = make_state{dialog_fail = true, manual_build = true}
    s.run('lights-removed')
    assert(s.disk[marker] == 'source=\nmtime=\n')
    assert(s.disk[dll] == nil and s.disk[self_script] == nil)
    assert(#s.errors == 0 and #s.printed == 1 and #s.dialogs == 0)
    assert(s.printed[1]:find('Save the game', 1, true))
end

print('Uninstaller tests passed')
