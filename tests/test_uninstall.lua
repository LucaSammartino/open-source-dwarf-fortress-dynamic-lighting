-- Run from the repository root with Lua 5.3+. No real installation or disk writes.
local hack, config = 'hack', 'dfhack-config'
local default_source = 'mods/light'
local dll = hack .. '/plugins/dflight.plug.dll'
local dll_removed = dll .. '.removed'
local so = hack .. '/plugins/dflight.plug.so'
local so_removed = so .. '.removed'
local source_file = hack .. '/data/dflight/source.txt'
local override_dir = config .. '/scripts'
local override = override_dir .. '/dflight-install.lua'
local sprite = hack .. '/data/dflight/chandelier.png'
local window_script = hack .. '/scripts/gui/dflight.lua'
local self_script = hack .. '/scripts/dflight-uninstall.lua'
local conf = config .. '/dflight.conf'
local conf_tmp = config .. '/dflight.conf.tmp'
local preset = config .. '/dflight-preset.json'
local overlay_json = config .. '/overlay.json'
local save_file = 'data/save/region1/world.sav'

local ICONS = {'LIGHTING', 'STAND_TORCH', 'COPPER_TORCH', 'IRON_TORCH', 'TIN_TORCH',
               'CHANDELIER', 'IRON_CHANDELIER', 'CAMPFIRE', 'LANTERN'}
for _, prefix in ipairs{'', 'COPPER_', 'IRON_', 'TIN_'} do
    for _, side in ipairs{'N', 'S', 'E', 'W'} do
        table.insert(ICONS, prefix .. 'WALL_TORCH_' .. side)
    end
end

local function make_state(opts)
    opts = opts or {}
    local platform = opts.platform or 'windows'
    local is_linux = platform == 'linux'
    local plugin_bin = is_linux and so or dll
    local source = opts.source or default_source
    local disk = {}
    local dirs = {
        [hack .. '/data/dflight'] = true,
        [hack .. '/data/dflight/icons'] = true,
    }
    disk[source .. '/info.txt'] = '[ID:df_lighting_fixtures][NUMERIC_VERSION:4]'
    disk[source .. '/scripts_modinstalled/dflight-install.lua'] = '-- real installer'
    disk[overlay_json] = '{"overlay":true}'
    disk[save_file] = 'save data'

    if not opts.empty_install then
        disk[plugin_bin] = is_linux and 'so bytes' or 'dll bytes'
        disk[plugin_bin .. '.dflight-new'] = is_linux and 'staged so' or 'staged dll'
        disk[plugin_bin .. '.dflight-old'] = is_linux and 'old so' or 'old dll'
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
    if opts.existing_override then
        dirs[override_dir] = true
        disk[override] = opts.existing_override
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
        mkdir_recursive = function(dir)
            dirs[dir] = true
            table.insert(events, 'mkdir:' .. dir)
            return true
        end,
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
            getOSType = function() return platform end,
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
                if path == plugin_bin and (opts.dll_remove_fail or opts.dll_both_fail or opts.plugin_remove_fail) then
                    return nil
                end
                if (path == window_script or path == self_script) and scripts_held then return nil end
                table.insert(events, 'remove:' .. path)
                disk[path] = nil
                return true
            end,
            rename = function(a, b)
                if not disk[a] or disk[b] then return nil end
                if a == plugin_bin and opts.dll_both_fail then return nil end
                table.insert(events, 'rename:' .. a .. '->' .. b)
                disk[b], disk[a] = disk[a], nil
                return true
            end,
        },
        io = {
            open = function(path, mode)
                if mode == 'wb' then
                    if path == override and opts.override_open_fail then return nil end
                    if path == override and not dirs[override_dir] then return nil end
                    return {
                        write = function(_, data)
                            table.insert(events, 'write:' .. path)
                            disk[path] = data
                            return true
                        end,
                        close = function()
                            return not (path == override and opts.override_close_fail)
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

local function run_override(script_code, opts)
    opts = opts or {}
    local source = opts.source or default_source
    local disk = {[override] = script_code}
    if not opts.source_gone then
        disk[source .. '/info.txt'] = '[ID:df_lighting_fixtures]'
        disk[source .. '/scripts_modinstalled/dflight-install.lua'] = '-- installer'
    end
    local prints, errors, dofiles = {}, {}, {}
    local env = setmetatable({
        dfhack_flags = opts.flags,
        dfhack = {
            getConfigPath = function() return config end,
            printerr = function(msg) table.insert(errors, msg) end,
            filesystem = {
                isfile = function(path) return disk[path] ~= nil end,
                mtime = function(path)
                    if path == source .. '/info.txt' and disk[path] then
                        return opts.mtime or 1700000123
                    end
                    return -1
                end,
            },
        },
        print = function(msg) table.insert(prints, msg) end,
        os = {
            remove = function(path)
                if not disk[path] then return nil end
                disk[path] = nil
                return true
            end,
        },
        dofile = function(path) table.insert(dofiles, path) end,
    }, {__index = _G})
    local chunk = assert(load(script_code, '@override', 't', env))
    chunk()
    return {disk = disk, prints = prints, errors = errors, dofiles = dofiles}
end

-- 1. Clean removal
local generated_override
do
    local s = make_state()
    s.run()
    assert(not s.is_loaded(), 'plugin should be unloaded')
    assert(s.events[1] == 'mkdir:' .. override_dir, 'scripts folder must be created first')
    assert(s.events[2] == 'write:' .. override, 'override must be written before unload')
    assert(s.events[3] == 'unload', 'plugin must be unloaded after override is written')
    assert(s.events[4] == 'remove:' .. dll, 'DLL must be removed first')
    generated_override = s.disk[override]
    assert(generated_override, 'override script must be written')
    assert(generated_override:match('^%-%- [^\n]*dflight uninstall'), 'must have our header line')
    assert(generated_override:find('--@ module = true', 1, true), 'must be a module')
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
    assert(s.disk[default_source .. '/info.txt'] ~= nil, 'mod folder must survive')
    assert(s.disk[save_file] == 'save data', 'saves must survive')
    assert(#s.errors == 0 and #s.printed == 1 and #s.dialogs == 1)
    assert(s.printed[1]:find('dflight-install.lua', 1, true))
    assert(s.printed[1]:find('quit the game and unsubscribe.', 1, true))
    assert(not s.printed[1]:find('before loading a fort again', 1, true))
    assert(s.dialogs[1].text == s.printed[1])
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
    assert(s.disk[override] ~= nil)
    assert(#s.errors == 0 and #s.printed == 1 and #s.dialogs == 1)
    assert(s.printed[1]:find('dflight.plug.dll.removed', 1, true))
end

-- 4. Both DLL delete and rename fail: stop, delete nothing else, keep override
do
    local s = make_state{dll_both_fail = true}
    s.run()
    assert(s.disk[override] ~= nil, 'override must be kept')
    assert(s.disk[dll] == 'dll bytes')
    assert(s.disk[sprite] == 'chandelier')
    assert(s.disk[source_file] == default_source .. '\n')
    assert(s.disk[window_script] == 'gui script')
    assert(s.disk[self_script] == 'uninstall script')
    assert(s.disk[conf] == 'enabled 1\n' and s.disk[preset] == '{"preset":"warm"}')
    assert(s.dirs[hack .. '/data/dflight/icons'] and s.dirs[hack .. '/data/dflight'])
    assert(#s.errors == 1 and #s.dialogs == 1)
    assert(s.errors[1]:find('close the game', 1, true))
end

-- 5. Override cannot be written (open failure and close failure): stop and change nothing
for _, mode in ipairs{'open', 'close'} do
    local s = make_state{
        override_open_fail = mode == 'open',
        override_close_fail = mode == 'close',
    }
    s.run()
    assert(s.is_loaded(), 'must not unload when override write fails')
    assert(s.disk[dll] == 'dll bytes' and s.disk[sprite] == 'chandelier')
    assert(s.disk[conf] == 'enabled 1\n' and s.disk[self_script] == 'uninstall script')
    assert(#s.errors == 1 and #s.dialogs == 1)
    for _, e in ipairs(s.events) do
        assert(e ~= 'unload' and not e:match('^remove:') and not e:match('^rename:'))
    end
end

-- 6. Existing override not written by us: do not overwrite, stop and change nothing
do
    local foreign = '-- my custom dflight-install wrapper\nprint("mine")\n'
    local s = make_state{existing_override = foreign}
    s.run()
    assert(s.is_loaded(), 'must not unload when foreign override exists')
    assert(s.disk[override] == foreign, 'foreign override must not be modified')
    assert(s.disk[dll] == 'dll bytes' and s.disk[sprite] == 'chandelier')
    assert(s.disk[source_file] == default_source .. '\n')
    assert(s.disk[conf] == 'enabled 1\n' and s.disk[self_script] == 'uninstall script')
    assert(#s.errors == 1 and #s.dialogs == 1)
    assert(s.errors[1]:find('not written by dflight uninstall', 1, true))
    assert(#s.events == 0, 'no filesystem or plugin changes allowed')
end

-- 7. Repeated run (no source.txt): writes nothing, keeps existing override, does not unload
do
    local s = make_state{unrelated = true}
    s.run()
    local saved_override = assert(s.disk[override])
    local before_events = #s.events
    s.run()
    assert(s.disk[override] == saved_override, 'repeated run must keep existing override')
    assert(s.disk[hack .. '/data/dflight/my-notes.txt'] == 'keep me')
    assert(s.disk[overlay_json] == '{"overlay":true}')
    assert(#s.errors == 0 and #s.printed == 2 and #s.dialogs == 2)
    assert(s.printed[2]:find('already removed', 1, true))
    assert(s.printed[2]:find('dflight-install.lua', 1, true))
    for i = before_events + 1, #s.events do
        assert(s.events[i] ~= 'unload' and s.events[i] ~= 'write:' .. override)
    end
end

-- 8. Manual build (no source.txt): writes no override; dialog failure skipped; lights-removed works
do
    local s = make_state{dialog_fail = true, manual_build = true}
    s.run('lights-removed')
    assert(s.disk[override] == nil, 'manual build must not create override')
    assert(s.disk[dll] == nil and s.disk[self_script] == nil)
    assert(#s.errors == 0 and #s.printed == 1 and #s.dialogs == 0)
    assert(s.printed[1]:find('Save the game', 1, true))
    assert(s.printed[1]:find('quit the game and unsubscribe.', 1, true))
    assert(not s.printed[1]:find('dflight-install.lua', 1, true))
end

-- 9. Generated override behaviour (all four cases + special characters in source path)
-- 9a. Startup (module = true), matching mtime -> print one line, keep override, do not install
do
    local r = run_override(generated_override, {flags = {module = true}, mtime = 1700000123})
    assert(#r.prints == 1 and r.prints[1]:find('Dynamic Lighting', 1, true) and
           r.prints[1]:find('dflight-install', 1, true))
    assert(#r.errors == 0 and #r.dofiles == 0)
    assert(r.disk[override] == generated_override, 'override must stay when mtime matches')
end

-- 9a2. Linux file times are negative; the removal must still stick after a restart.
do
    local when = -4695000000000000000
    local s = make_state{platform = 'linux', mtime = when}
    s.run()
    local r = run_override(assert(s.disk[override]), {flags = {module = true}, mtime = when})
    assert(#r.errors == 0 and #r.dofiles == 0 and #r.prints == 1)
end

-- 9b. Startup (module = true), source missing (unsubscribed; mtime == -1) -> do nothing
do
    local r = run_override(generated_override, {flags = {module = true}, source_gone = true})
    assert(#r.prints == 0 and #r.errors == 0 and #r.dofiles == 0)
    assert(r.disk[override] == generated_override)
end

-- 9c. Startup (module = true), different mtime (updated/resubscribed) -> remove override & dofile
do
    local r = run_override(generated_override, {flags = {module = true}, mtime = 1700000999})
    assert(#r.prints == 0 and #r.errors == 0)
    assert(r.disk[override] == nil, 'override must remove itself on update/resubscribe')
    assert(#r.dofiles == 1 and r.dofiles[1] == default_source .. '/scripts_modinstalled/dflight-install.lua')
end

-- 9d. Run by hand (module false / nil): remove override & dofile when present; advise resubscribe when gone
for _, flags in ipairs{{module = false}, {}} do
    local r = run_override(generated_override, {flags = flags, mtime = 1700000123})
    assert(#r.errors == 0 and r.disk[override] == nil)
    assert(#r.dofiles == 1 and r.dofiles[1] == default_source .. '/scripts_modinstalled/dflight-install.lua')
end
do
    local r = run_override(generated_override, {flags = nil, mtime = 1700000123})
    assert(#r.errors == 0 and r.disk[override] == nil)
    assert(#r.dofiles == 1 and r.dofiles[1] == default_source .. '/scripts_modinstalled/dflight-install.lua')
end
for _, flags in ipairs{{module = false}, {}} do
    local r = run_override(generated_override, {flags = flags, source_gone = true})
    assert(r.disk[override] == nil and #r.dofiles == 0)
    assert(#r.errors == 1 and r.errors[1]:find('Subscribe', 1, true) and r.errors[1]:find('restart', 1, true))
end
do
    local r = run_override(generated_override, {flags = nil, source_gone = true})
    assert(r.disk[override] == nil and #r.dofiles == 0)
    assert(#r.errors == 1 and r.errors[1]:find('Subscribe', 1, true) and r.errors[1]:find('restart', 1, true))
end

-- 9e. Source path with backslashes and quotes is quoted safely with %q
do
    local tricky = [[C:\Steam Library\mods\"dflight"]]
    local s = make_state{source = tricky}
    s.run()
    local r = run_override(assert(s.disk[override]), {source = tricky, flags = {module = true}, mtime = 1700000999})
    assert(r.disk[override] == nil)
    assert(#r.dofiles == 1 and r.dofiles[1] == tricky .. '/scripts_modinstalled/dflight-install.lua')
end

-- 10. Linux clean removal: removes .so and its leftovers, says nothing about DLLs or Windows
local function assert_no_windows_wording(text)
    local lower = text:lower()
    assert(not lower:find('dll', 1, true), 'unexpected DLL mention on Linux: ' .. text)
    assert(not lower:find('windows', 1, true), 'unexpected Windows mention on Linux: ' .. text)
end

do
    local linux_source = '/home/user/.local/share/Bay 12 Games/Dwarf Fortress/mods/df_lighting'
    local s = make_state{platform = 'linux', source = linux_source}
    s.disk[dll] = 'unrelated dll'
    s.disk[dll_removed] = 'unrelated removed dll'
    s.run()
    assert(not s.is_loaded(), 'Linux plugin should be unloaded')
    assert(s.events[1] == 'mkdir:' .. override_dir)
    assert(s.events[2] == 'write:' .. override)
    assert(s.events[3] == 'unload')
    assert(s.events[4] == 'remove:' .. so, 'Linux .so must be removed first')
    assert(s.disk[so] == nil and s.disk[so_removed] == nil)
    assert(s.disk[sprite] == nil and s.disk[source_file] == nil)
    assert(s.disk[window_script] == nil and s.disk[self_script] == nil)
    assert(s.disk[conf] == nil and s.disk[conf_tmp] == nil and s.disk[preset] == nil)
    for _, name in ipairs(ICONS) do
        assert(s.disk[hack .. '/data/dflight/icons/DFL_' .. name .. '.png'] == nil)
    end
    for path in pairs(s.disk) do
        assert(not path:match('%.dflight%-'), 'Linux leftover remained: ' .. path)
    end
    assert(not s.dirs[hack .. '/data/dflight/icons'] and not s.dirs[hack .. '/data/dflight'])
    assert(s.disk[dll] == 'unrelated dll' and s.disk[dll_removed] == 'unrelated removed dll',
        'Linux uninstall must not touch Windows DLL files')
    assert(s.disk[overlay_json] == '{"overlay":true}' and s.disk[save_file] == 'save data')
    assert(#s.errors == 0 and #s.printed == 1 and #s.dialogs == 1)
    assert_no_windows_wording(s.printed[1])
    assert_no_windows_wording(s.dialogs[1].text)
    for _, e in ipairs(s.events) do
        assert(not e:match('^rename:'), 'Linux uninstall must not rename files: ' .. e)
    end
    local last_remove
    for _, e in ipairs(s.events) do
        if e:sub(1, 7) == 'remove:' then last_remove = e end
    end
    assert(last_remove == 'remove:' .. self_script, 'self script must be deleted last on Linux')

    -- Generated override works with Linux source path
    local r = run_override(assert(s.disk[override]), {source = linux_source, flags = {module = true}, mtime = 1700000999})
    assert(r.disk[override] == nil)
    assert(#r.dofiles == 1 and r.dofiles[1] == linux_source .. '/scripts_modinstalled/dflight-install.lua')
end

-- 11. Linux .so remove fails: do not rename to .removed, delete nothing else, no DLL/Windows text
do
    local s = make_state{platform = 'linux', plugin_remove_fail = true}
    s.run()
    assert(s.disk[override] ~= nil, 'override must be kept on Linux .so failure')
    assert(s.disk[so] == 'so bytes' and s.disk[so_removed] == nil)
    assert(s.disk[sprite] == 'chandelier' and s.disk[source_file] == default_source .. '\n')
    assert(s.disk[window_script] == 'gui script' and s.disk[self_script] == 'uninstall script')
    assert(s.disk[conf] == 'enabled 1\n' and s.disk[preset] == '{"preset":"warm"}')
    assert(s.dirs[hack .. '/data/dflight/icons'] and s.dirs[hack .. '/data/dflight'])
    for _, e in ipairs(s.events) do
        assert(not e:match('^rename:'), 'Linux failure must not attempt rename: ' .. e)
    end
    assert(#s.errors == 1 and #s.dialogs == 1)
    assert(s.errors[1]:find(so, 1, true))
    assert(not s.errors[1]:lower():find('rename', 1, true), 'Linux error must not mention rename')
    assert_no_windows_wording(s.errors[1])
    assert_no_windows_wording(s.dialogs[1].text)
end

-- 12. Linux manual build (no source.txt) with lights-removed + repeated run
do
    local s = make_state{platform = 'linux', manual_build = true}
    s.run('lights-removed')
    assert(s.disk[override] == nil and s.disk[so] == nil and s.disk[self_script] == nil)
    assert(#s.errors == 0 and #s.printed == 1 and #s.dialogs == 1)
    assert(s.printed[1]:find('Save the game', 1, true))
    assert_no_windows_wording(s.printed[1])

    local before_events = #s.events
    s.run()
    assert(#s.errors == 0 and #s.printed == 2)
    assert(s.printed[2]:find('already removed', 1, true))
    assert_no_windows_wording(s.printed[2])
    for i = before_events + 1, #s.events do
        assert(s.events[i] ~= 'unload')
    end
end

print('Uninstaller tests passed')
