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
    f:close()
    return ok and true or false
end

-- The newest copy of the mod that is still subscribed or in mods/. The copy in
-- data/installed_mods does not count: it stays after the player unsubscribes.
local function find_source()
    local best, best_version
    for _, root in ipairs(ROOTS) do
        local base = dfhack.filesystem.getBaseDir() .. root
        for _, f in ipairs(dfhack.filesystem.listdir_recursive(base, 0) or {}) do
            local info = f.isdir and read(f.path .. '/info.txt')
            if info and info:find('[ID:' .. MOD_ID .. ']', 1, true) and
                    dfhack.filesystem.isfile(f.path .. '/plugin/manifest.txt') then
                local version = tonumber(info:match('%[NUMERIC_VERSION:(%d+)')) or 0
                if not best or version > best_version then best, best_version = f.path, version end
            end
        end
    end
    return best
end

local function install()
    if dfhack.getOSType() ~= 'windows' then
        dfhack.printerr('dflight: this mod only has a Windows plugin.')
        return
    end
    local source = find_source()
    if not source then return end

    local built_for = (read(source .. '/plugin/manifest.txt') or ''):match('dfhack=([^\r\n]+)')
    if built_for ~= dfhack.getDFHackVersion() then
        dfhack.printerr(('dflight: not installed. This version of the mod is for DFHack %s and you have %s. ' ..
            'Check the Workshop for an update.'):format(built_for, dfhack.getDFHackVersion()))
        return
    end

    local hack = tostring(dfhack.getHackPath()) .. '/'
    local files = {{'win64/dflight.plug.dll', 'plugins/dflight.plug.dll'},
                   {'data/chandelier.png', 'data/dflight/chandelier.png'}}
    for _, f in ipairs(dfhack.filesystem.listdir_recursive(source .. '/plugin/data/icons', 0) or {}) do
        local name = f.path:match('([^/\\]+)$')
        table.insert(files, {'data/icons/' .. name, 'data/dflight/icons/' .. name})
    end

    local changed = {}
    for _, f in ipairs(files) do
        local data = read(source .. '/plugin/' .. f[1])
        if not data then
            dfhack.printerr('dflight: the mod is missing plugin/' .. f[1])
            return
        end
        if data ~= read(hack .. f[2]) then table.insert(changed, {hack .. f[2], data}) end
    end

    dfhack.filesystem.mkdir_recursive(hack .. 'data/dflight/icons')
    -- the plugin reads this and stays off once the folder is gone (unsubscribed)
    write(hack .. 'data/dflight/source.txt', source .. '\n')

    if #changed > 0 then
        -- Windows locks a loaded DLL
        if dfhack.filesystem.isfile(hack .. 'plugins/dflight.plug.dll') then
            dfhack.run_command_silent('unload', 'dflight')
        end
        for _, c in ipairs(changed) do
            if not write(c[1], c[2]) then
                dfhack.printerr('dflight: could not write ' .. c[1] .. '. Restart the game to finish updating.')
            end
        end
    end
    dfhack.run_command_silent('load', 'dflight')
    if #changed > 0 then print('dflight: installed from the mod. Type "dflight" for settings.') end
end

install()
