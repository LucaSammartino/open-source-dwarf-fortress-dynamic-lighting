-- Cleanly removes the dflight plugin and its installed files from DFHack.
--[====[

dflight-uninstall
=================
Removes the ``dflight`` plugin, its data files, settings, and scripts from
DFHack, and writes ``dfhack-config/scripts/dflight-install.lua`` so the
Workshop installer does not copy them back while the mod is still subscribed.

Saves, Steam Workshop / ``mods/`` folders, and DFHack's own files are not
touched. To also clear light settings from the currently loaded fortress, run
``dflight uninstall lights`` while the plugin is loaded, then save the game.

]====]

local args = {...}
local lights_removed = false
for _, a in ipairs(args) do
    if a == 'lights-removed' then lights_removed = true end
end

local function read(path)
    local f = io.open(path, 'rb')
    if not f then return end
    local data = f:read('*a')
    f:close()
    return data
end

local function write(path, data)
    local f = io.open(path, 'wb')
    if not f then return false end
    local ok = f:write(data)
    local closed = f:close()
    return ok and closed and read(path) == data
end

local OVERRIDE_HEADER = '-- Written by dflight uninstall. Safe to delete after unsubscribing.'

local function make_override(source, mtime)
    return table.concat({
        OVERRIDE_HEADER,
        '--@ module = true',
        ('local source = %q'):format(source),
        ('local recorded_mtime = %d'):format(mtime),
        "local self_path = tostring(dfhack.getConfigPath()) .. '/scripts/dflight-install.lua'",
        "local installer = source .. '/scripts_modinstalled/dflight-install.lua'",
        "local mtime = dfhack.filesystem.mtime(source .. '/info.txt')",
        'if dfhack_flags and dfhack_flags.module then',
        '    if not mtime or mtime == -1 then return end',
        '    if mtime == recorded_mtime then',
        '        print(\'Dynamic Lighting was removed. Type "dflight-install" to turn it back on.\')',
        '        return',
        '    end',
        '    os.remove(self_path)',
        '    dofile(installer)',
        'else',
        '    os.remove(self_path)',
        '    if not mtime or mtime == -1 or not dfhack.filesystem.isfile(installer) then',
        "        dfhack.printerr('dflight: mod files not found. Subscribe again and restart the game.')",
        '        return',
        '    end',
        '    dofile(installer)',
        'end',
        '',
    }, '\n')
end

local function notify(title, message, color, is_err)
    if is_err then
        dfhack.printerr(message)
    else
        print(message)
    end
    pcall(function()
        -- showMessage does not wrap, and these lines are long.
        require('gui.dialogs').showMessage(title, message.wrap and message:wrap(70) or message, color)
    end)
end

local function dir_is_empty(fs, dir)
    if not fs.listdir then return true end
    local entries = fs.listdir(dir)
    if not entries then return false end
    for _, name in ipairs(entries) do
        if name ~= '.' and name ~= '..' then return false end
    end
    return true
end

local function uninstall()
    local fs = dfhack.filesystem
    local hack = tostring(dfhack.getHackPath()) .. '/'
    local config = tostring(dfhack.getConfigPath()) .. '/'
    local source_file = hack .. 'data/dflight/source.txt'
    local override_dir = config .. 'scripts'
    local override = override_dir .. '/dflight-install.lua'

    -- 1. Write the installer override first when the mod source is known.
    -- Stop and change nothing if a foreign file is there or writing fails.
    local source
    local source_data = read(source_file)
    if source_data then
        source = source_data:match('^([^\r\n]+)')
    end

    local override_present = false
    if source then
        if fs.exists(override) then
            local existing = read(override)
            if not existing or existing:match('^([^\r\n]*)') ~= OVERRIDE_HEADER then
                notify('dflight uninstall',
                    'dflight uninstall stopped: ' .. override ..
                    ' already exists and was not written by dflight uninstall.\n' ..
                    'Nothing was changed. Move or delete that file, then run dflight uninstall again.',
                    COLOR_LIGHTRED, true)
                return
            end
        end
        local mtime = -1
        if fs.mtime then
            local t = fs.mtime(source .. '/info.txt')
            -- On Linux the file clock counts from the year 2174, so times are
            -- negative. Only -1 means the file is missing.
            if type(t) == 'number' and t ~= -1 then mtime = math.floor(t) end
        end
        fs.mkdir_recursive(override_dir)
        if not write(override, make_override(source, mtime)) then
            notify('dflight uninstall',
                'dflight uninstall failed: could not write ' .. override .. '.\n' ..
                'Nothing was changed. Check folder permissions and try again.',
                COLOR_LIGHTRED, true)
            return
        end
        override_present = true
    elseif fs.exists(override) then
        local existing = read(override)
        if existing and existing:match('^([^\r\n]*)') == OVERRIDE_HEADER then
            override_present = true
        end
    end

    -- 2. Unload the plugin if it is loaded.
    local unloaded, unload_error = false, nil
    local _, loaded_status = dfhack.run_command_silent('dflight')
    if loaded_status == 0 then
        local out, status = dfhack.run_command_silent('unload', 'dflight')
        if status == 0 then
            unloaded = true
        else
            unload_error = out and out:gsub('%s+$', '') or 'unknown error'
        end
    end

    -- 3. Remove the plugin binary first (on Windows, rename it out of DFHack's way if locked).
    local platform = dfhack.getOSType and dfhack.getOSType() or 'windows'
    local is_linux = platform == 'linux'
    local plugin = hack .. 'plugins/dflight.plug.' .. (is_linux and 'so' or 'dll')
    local dll_removed = not is_linux and (plugin .. '.removed') or nil
    local removed, failed = {}, {}
    local dll_renamed = false

    if fs.exists(plugin) then
        if os.remove(plugin) then
            table.insert(removed, plugin)
        elseif not is_linux then
            if fs.exists(dll_removed) then os.remove(dll_removed) end
            if os.rename(plugin, dll_removed) then
                dll_renamed = true
            else
                local kept = override_present
                    and (' The override ' .. override .. ' was kept so the mod will not reinstall on next start.')
                    or ''
                notify('dflight uninstall',
                    'dflight uninstall stopped: could not remove or rename ' .. plugin .. '.\n' ..
                    'Nothing else was deleted.' .. kept .. '\n\n' ..
                    'Next step: close the game, delete ' .. plugin .. ' by hand, and unsubscribe ' ..
                    'from the mod (or run dflight-uninstall after restarting).',
                    COLOR_LIGHTRED, true)
                return
            end
        else
            local kept = override_present
                and (' The override ' .. override .. ' was kept so the mod will not reinstall on next start.')
                or ''
            notify('dflight uninstall',
                'dflight uninstall stopped: could not remove ' .. plugin .. '.\n' ..
                'Nothing else was deleted.' .. kept .. '\n\n' ..
                'Next step: close the game, delete ' .. plugin .. ' by hand, and unsubscribe ' ..
                'from the mod (or run dflight-uninstall after restarting).',
                COLOR_LIGHTRED, true)
            return
        end
    elseif dll_removed and fs.exists(dll_removed) then
        if os.remove(dll_removed) then
            table.insert(removed, dll_removed)
        else
            dll_renamed = true
        end
    end

    -- 4. Delete only our explicit list of files and staging leftovers.
    local function remove_if_exists(path)
        if not fs.exists(path) then return end
        if os.remove(path) then
            table.insert(removed, path)
        else
            table.insert(failed, path)
        end
    end

    local function remove_leftovers(path)
        remove_if_exists(path .. '.dflight-new')
        remove_if_exists(path .. '.dflight-old')
    end

    local function remove_managed(path)
        remove_if_exists(path)
        remove_leftovers(path)
    end

    remove_leftovers(plugin)
    remove_managed(hack .. 'data/dflight/chandelier.png')

    local icons = {'LIGHTING', 'STAND_TORCH', 'COPPER_TORCH', 'IRON_TORCH', 'TIN_TORCH',
                   'CHANDELIER', 'IRON_CHANDELIER', 'CAMPFIRE', 'LANTERN'}
    for _, prefix in ipairs{'', 'COPPER_', 'IRON_', 'TIN_'} do
        for _, side in ipairs{'N', 'S', 'E', 'W'} do
            table.insert(icons, prefix .. 'WALL_TORCH_' .. side)
        end
    end
    for _, fixture in ipairs(icons) do
        remove_managed(hack .. 'data/dflight/icons/DFL_' .. fixture .. '.png')
    end

    remove_managed(source_file)
    remove_if_exists(config .. 'dflight.conf')
    remove_if_exists(config .. 'dflight.conf.tmp')
    remove_if_exists(config .. 'dflight-preset.json')

    for _, dir in ipairs{hack .. 'data/dflight/icons', hack .. 'data/dflight'} do
        if fs.isdir(dir) and dir_is_empty(fs, dir) then
            fs.rmdir(dir)
        end
    end

    -- DFHack's help index keeps scripts open until Lua collects the handles.
    collectgarbage()
    collectgarbage()

    remove_managed(hack .. 'scripts/gui/dflight.lua')
    local self_script = hack .. 'scripts/dflight-uninstall.lua'
    remove_leftovers(self_script)
    remove_if_exists(self_script)

    -- 5. Report plainly to both console and a dialog.
    local lines = {}
    if unloaded then
        table.insert(lines, 'Unloaded the dflight plugin.')
    elseif unload_error then
        table.insert(lines, 'Warning: could not unload the running dflight plugin (' .. unload_error .. ').')
    end

    if #removed > 0 then
        table.insert(lines, ('Removed %d dflight file(s) from hack/ and dfhack-config/.'):format(#removed))
    elseif not dll_renamed then
        table.insert(lines, 'No installed dflight files were found (already removed).')
    end

    if lights_removed then
        table.insert(lines, 'Removed saved light records from the loaded fort. Save the game before quitting for that to stick.')
    end

    table.insert(lines, '')
    table.insert(lines, 'Left on disk:')
    if override_present then
        table.insert(lines, '- ' .. override .. ' (stops the mod from reinstalling while you are still subscribed; safe to delete after unsubscribing).')
    end
    if lights_removed then
        table.insert(lines, '- Other saves were not touched.')
    else
        table.insert(lines, '- Light settings inside saves were not touched (they are harmless without the mod).')
    end
    table.insert(lines, '- The mod folders in Steam Workshop, mods/, and data/installed_mods/ were not touched; Steam removes the Workshop copy when you unsubscribe.')
    if dll_renamed then
        table.insert(lines, '- ' .. dll_removed .. ' (Windows held the DLL open; DFHack will not load it, and you can delete it after closing the game).')
    end
    if #failed > 0 then
        table.insert(lines, '- Could not delete (remove by hand after closing the game): ' .. table.concat(failed, ', '))
    end

    table.insert(lines, '')
    if lights_removed then
        table.insert(lines, 'Next step: save the game if you want the cleared light records to stick, then quit the game and unsubscribe.')
    else
        table.insert(lines, 'Next step: quit the game and unsubscribe.')
    end

    notify('dflight uninstall', table.concat(lines, '\n'),
        (#failed > 0 or unload_error) and COLOR_YELLOW or COLOR_WHITE, false)
end

uninstall()
