-- Copies the dflight plugin out of the Workshop mod into DFHack and loads it.
-- DFHack only loads plugins from its own hack/plugins folder.
--@ module = true

local MOD_ID = 'df_lighting_fixtures'
local ROOTS = {'../../workshop/content/975370/', 'mods/'}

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

-- The newest copy of the mod that is still subscribed or in mods/. The copy in
-- data/installed_mods does not count: it stays after the player unsubscribes.
local function find_source()
    local best, best_version
    -- The base dir holds the player's files. On Linux it can be under
    -- ~/.local/share, away from the game folder that Steam's paths start from.
    local bases = {dfhack.filesystem.getBaseDir()}
    local game = tostring(dfhack.getDFPath()) .. '/'
    if game ~= bases[1] then table.insert(bases, game) end
    for _, home in ipairs(bases) do
        for _, root in ipairs(ROOTS) do
            for _, f in ipairs(dfhack.filesystem.listdir_recursive(home .. root, 0) or {}) do
                local info = f.isdir and read(f.path .. '/info.txt')
                if info and info:find('[ID:' .. MOD_ID .. ']', 1, true) and
                        dfhack.filesystem.isfile(f.path .. '/plugin/manifest.txt') then
                    local version = tonumber(info:match('%[NUMERIC_VERSION:(%d+)')) or 0
                    if not best or version > best_version then best, best_version = f.path, version end
                end
            end
        end
    end
    return best
end

local function install()
    local platform = dfhack.getOSType()
    local binary
    if platform == 'windows' then
        binary = {'win64/dflight.plug.dll', 'plugins/dflight.plug.dll'}
    elseif platform == 'linux' then
        binary = {'linux64/dflight.plug.so', 'plugins/dflight.plug.so'}
    else
        dfhack.printerr('dflight: this mod supports only Windows and Linux.')
        return
    end
    local source = find_source()
    if not source then return end

    local fs = dfhack.filesystem

    local built_for = (read(source .. '/plugin/manifest.txt') or ''):match('^dfhack=([^\r\n]+)%s*$')
    if built_for ~= dfhack.getDFHackVersion() then
        dfhack.printerr(('dflight: not installed. This version of the mod is for DFHack %s and you have %s. ' ..
            'Check the Workshop for an update.'):format(built_for or 'unknown', dfhack.getDFHackVersion()))
        return
    end

    local hack = tostring(dfhack.getHackPath()) .. '/'
    local files = {binary,
                   {'data/chandelier.png', 'data/dflight/chandelier.png'},
                   -- A world with this mod active only sees the scripts of the mod
                   -- version it was made with, so gui/dflight goes into DFHack too.
                   {'../scripts_modinstalled/gui/dflight.lua', 'scripts/gui/dflight.lua'},
                   {'dflight-uninstall.lua', 'scripts/dflight-uninstall.lua'}}
    local icons = {'LIGHTING', 'STAND_TORCH', 'COPPER_TORCH', 'IRON_TORCH', 'TIN_TORCH',
                   'CHANDELIER', 'IRON_CHANDELIER', 'CAMPFIRE', 'LANTERN'}
    for _, prefix in ipairs{'', 'COPPER_', 'IRON_', 'TIN_'} do
        for _, side in ipairs{'N', 'S', 'E', 'W'} do
            table.insert(icons, prefix..'WALL_TORCH_'..side)
        end
    end
    for _, fixture in ipairs(icons) do
        local name = 'DFL_' .. fixture .. '.png'
        table.insert(files, {'data/icons/' .. name, 'data/dflight/icons/' .. name})
    end

    local changes = {}
    local updating = false
    local function queue(path, data)
        if read(path) == data then return end
        if path == hack .. binary[2] then updating = fs.isfile(path) end
        table.insert(changes, {path=path, data=data, old=fs.exists(path),
                               stage=path..'.dflight-new', backup=path..'.dflight-old'})
    end
    for _, f in ipairs(files) do
        local data = read(source .. '/plugin/' .. f[1])
        if not data or #data == 0 then
            if f == binary and platform == 'linux' then
                dfhack.printerr('dflight: this package has no usable Linux plugin (plugin/' .. f[1] .. ').')
                return
            end
            dfhack.printerr('dflight: missing or empty plugin/' .. f[1])
            return
        end
        queue(hack .. f[2], data)
    end
    -- Commit the unsubscribe marker last, including for a moved subscription.
    queue(hack .. 'data/dflight/source.txt', source .. '\n')

    local function command(action)
        local message, status = dfhack.run_command_silent(action, 'dflight')
        if status == 0 then return true end
        dfhack.printerr('dflight: '..action..' failed. '..message)
        return false
    end
    local removed_dll = platform == 'windows' and (hack .. 'plugins/dflight.plug.dll.removed')
    if #changes == 0 then
        if removed_dll and fs.exists(removed_dll) then os.remove(removed_dll) end
        command('load')
        return
    end

    fs.mkdir_recursive(hack .. 'data/dflight/icons')
    fs.mkdir_recursive(hack .. 'scripts/gui')
    local function discard_stages()
        for _, c in ipairs(changes) do
            if c.staged then os.remove(c.stage) end
        end
    end
    -- Never truncate live files. Stage and verify everything before unload.
    for _, c in ipairs(changes) do
        if fs.exists(c.backup) or fs.exists(c.stage) then
            discard_stages()
            dfhack.printerr('dflight: previous update interrupted. Check .dflight-old and .dflight-new files beside '..c.path)
            return
        end
        c.staged = true
        if not write(c.stage, c.data) then
            discard_stages()
            dfhack.printerr('dflight: could not stage '..c.path..'. Check free space and permissions.')
            return
        end
    end

    if updating and not command('unload') then
        discard_stages()
        return
    end

    local function rollback(path)
        local restored = true
        for i = #changes, 1, -1 do
            local c = changes[i]
            if c.installed and not os.remove(c.path) then restored = false end
            if c.saved and not os.rename(c.backup, c.path) then restored = false end
        end
        discard_stages()
        dfhack.printerr('dflight: could not replace '..path..'. Restart the game to retry.')
        if not restored then
            dfhack.printerr('dflight: rollback incomplete. Check .dflight-old backups before restarting.')
        elseif updating then
            command('load')
        end
    end

    -- DFHack's help index leaves every script it has read open until Lua
    -- collects the handle, and Windows will not rename an open file.
    collectgarbage()
    collectgarbage()

    for _, c in ipairs(changes) do
        if c.old then
            -- Windows locks can permit rename but prohibit writing. On Linux
            -- the directory permissions govern replacement of a read-only file.
            if platform == 'windows' then
                local probe = io.open(c.path, 'r+b')
                if not probe or not probe:close() then return rollback(c.path) end
            end
            if not os.rename(c.path, c.backup) then return rollback(c.path) end
            c.saved = true
        end
        if not os.rename(c.stage, c.path) then return rollback(c.path) end
        c.staged = false
        c.installed = true
    end
    for _, c in ipairs(changes) do
        if c.saved and not os.remove(c.backup) then
            dfhack.printerr('dflight: could not remove backup '..c.backup)
        end
    end
    if removed_dll and fs.exists(removed_dll) then os.remove(removed_dll) end
    if command('load') then print('dflight: installed from the mod. Type "gui/dflight" for settings.') end
end

install()
