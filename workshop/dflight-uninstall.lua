-- Cleanly removes the dflight plugin and its installed files from DFHack.
--[====[

dflight-uninstall
=================
Removes the ``dflight`` plugin, its data files, settings, and scripts from
DFHack, and writes ``dfhack-config/dflight-removed.txt`` so the Workshop
installer does not copy them back while the mod is still subscribed.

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

local function parse_marker(data)
    if not data then return end
    local src, mt
    for line in data:gmatch('[^\r\n]+') do
        local k, v = line:match('^([^=]+)=(.*)$')
        if k == 'source' then src = v
        elseif k == 'mtime' then mt = tonumber(v) end
    end
    return src, mt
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
    local removed_marker = config .. 'dflight-removed.txt'

    -- 1. Write the removal marker first. Stop and change nothing if that fails.
    local source, mtime
    local source_data = read(source_file)
    if source_data then
        source = source_data:match('^([^\r\n]+)')
        if source and fs.mtime then
            local t = fs.mtime(source .. '/info.txt')
            if type(t) == 'number' and t >= 0 then mtime = t end
        end
    else
        -- Preserve a previously recorded source/mtime on a repeated run.
        local prev_source, prev_mtime = parse_marker(read(removed_marker))
        if prev_source and prev_source ~= '' then
            source, mtime = prev_source, prev_mtime
        end
    end

    local marker_data = ('source=%s\nmtime=%s\n'):format(
        source or '', mtime and tostring(mtime) or '')
    if not write(removed_marker, marker_data) then
        notify('dflight uninstall',
            'dflight uninstall failed: could not write ' .. removed_marker .. '.\n' ..
            'Nothing was changed. Check folder permissions and try again.',
            COLOR_LIGHTRED, true)
        return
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

    -- 3. Remove the DLL first, or rename it out of DFHack's way if Windows locks it.
    local dll = hack .. 'plugins/dflight.plug.dll'
    local dll_removed = dll .. '.removed'
    local removed, failed = {}, {}
    local dll_renamed = false

    if fs.exists(dll) then
        if os.remove(dll) then
            table.insert(removed, dll)
        else
            if fs.exists(dll_removed) then os.remove(dll_removed) end
            if os.rename(dll, dll_removed) then
                dll_renamed = true
            else
                notify('dflight uninstall',
                    'dflight uninstall stopped: could not remove or rename ' .. dll .. '.\n' ..
                    'Nothing else was deleted. The marker ' .. removed_marker .. ' was kept ' ..
                    'so the mod will not reinstall on next start.\n\n' ..
                    'Next step: close the game, delete ' .. dll .. ' by hand, and unsubscribe ' ..
                    'from the mod (or run dflight-uninstall after restarting).',
                    COLOR_LIGHTRED, true)
                return
            end
        end
    elseif fs.exists(dll_removed) then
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

    remove_leftovers(dll)
    remove_managed(hack .. 'data/dflight/chandelier.png')

    local icons = {'LIGHTING', 'STAND_TORCH', 'COPPER_TORCH', 'IRON_TORCH', 'TIN_TORCH',
                   'CHANDELIER', 'IRON_CHANDELIER'}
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
    table.insert(lines, '- ' .. removed_marker .. ' (stops the mod from reinstalling while you are still subscribed).')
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
        table.insert(lines, 'Next step: save the game if you want the cleared light records to stick, then quit the game and unsubscribe before loading a fort again (worlds that use the mod carry an older copy of the installer that would copy the files back while you are still subscribed).')
    else
        table.insert(lines, 'Next step: quit the game and unsubscribe before loading a fort again (worlds that use the mod carry an older copy of the installer that would copy the files back while you are still subscribed).')
    end

    notify('dflight uninstall', table.concat(lines, '\n'),
        (#failed > 0 or unload_error) and COLOR_YELLOW or COLOR_WHITE, false)
end

uninstall()
