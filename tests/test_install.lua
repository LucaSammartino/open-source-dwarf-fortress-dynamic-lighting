-- Run from the repository root with Lua 5.3+. No real installation or disk writes.
local source, hack = 'mods/light', 'hack'
local plugin = source..'/plugin/'
local dll_removed = hack..'/plugins/dflight.plug.dll.removed'
local marker = hack..'/data/dflight/source.txt'
local sprite = hack..'/data/dflight/chandelier.png'
local uninstaller = hack..'/scripts/dflight-uninstall.lua'

local function check(platform, fault, opts)
    opts = opts or {}
    local linux = platform == 'linux'
    local dll = hack..'/plugins/dflight.plug.'..(linux and 'so' or 'dll')
    local disk, commands, errors, prints, writes = {}, {}, {}, {}, 0
    disk[source..'/info.txt'] = '[ID:df_lighting_fixtures][NUMERIC_VERSION:4]'
    disk[plugin..'manifest.txt'] = fault == 'version' and 'dfhack=other' or 'dfhack=53.18-r1\r\n'
    disk[plugin..'win64/dflight.plug.dll'] = 'new dll'
    if linux and fault ~= 'no_linux' then disk[plugin..'linux64/dflight.plug.so'] = 'new so' end
    disk[plugin..'data/chandelier.png'] = 'new sprite'
    disk[plugin..'../scripts_modinstalled/gui/dflight.lua'] = 'new window'
    disk[plugin..'dflight-uninstall.lua'] = 'new uninstaller'
    local icons = {'LIGHTING', 'STAND_TORCH', 'COPPER_TORCH', 'IRON_TORCH', 'TIN_TORCH',
                   'CHANDELIER', 'IRON_CHANDELIER', 'CAMPFIRE', 'LANTERN'}
    for _, prefix in ipairs{'', 'COPPER_', 'IRON_', 'TIN_'} do
        for _, side in ipairs{'N', 'S', 'E', 'W'} do
            table.insert(icons, prefix..'WALL_TORCH_'..side)
        end
    end
    for _, name in ipairs(icons) do
        disk[plugin..'data/icons/DFL_'..name..'.png'] = name
    end
    if fault == 'missing' then disk[plugin..'data/icons/DFL_STAND_TORCH.png'] = nil end
    if fault ~= 'fresh' then
        disk[dll], disk[marker], disk[sprite] = '0.4', 'old\n', 'old'
        disk[uninstaller] = 'old uninstaller'
    end
    if opts.leftover_dll then disk[dll_removed] = 'old locked dll' end
    local function exists(path) return disk[path] ~= nil end
    -- DFHack's help index holds an installed script open until Lua collects it.
    local window, held = hack..'/scripts/gui/dflight.lua', fault ~= 'fresh'
    if held then disk[window] = 'old window' end
    local fs = {
        getBaseDir=function() return '' end, exists=exists, isfile=exists,
        mkdir_recursive=function() end,
        listdir_recursive=function(path)
            if fault ~= 'removed' and path == (fault == 'gamedir' and './mods/' or 'mods/') then return {{isdir=true, path=source}} end
        end,
    }
    local env = setmetatable({
        dfhack={
            filesystem=fs, getOSType=function() return platform end, getDFPath=function() return '.' end,
            getDFHackVersion=function() return '53.18-r1' end, getHackPath=function() return hack end,
            printerr=function(msg) table.insert(errors, msg) end,
            run_command_silent=function(cmd, name)
                assert(name == 'dflight')
                table.insert(commands, cmd)
                return '', cmd == fault and 1 or 0
            end,
        },
        print=function(msg) table.insert(prints, msg) end,
        collectgarbage=function() held = false end,
        os={
            remove=function(path) disk[path]=nil return true end,
            rename=function(a,b)
                if not exists(a) or (not linux and (exists(b) or (held and (a == window or a == uninstaller)))) then return nil end
                if fault == 'rename' and b == marker and a:match('new$') then return nil end
                disk[b], disk[a] = disk[a], nil
                return true
            end,
        },
        io={open=function(path,mode)
            if mode ~= 'wb' and not exists(path) then return nil end
            if mode == 'r+b' and fault == 'locked' and path == dll then return nil end
            return {
                read=function() return disk[path] end,
                write=function(_,data)
                    assert(path:match('%.dflight%-new$'))
                    disk[path], writes = data, writes+1
                    return true
                end,
                close=function() return not (mode == 'wb' and fault == 'close') end,
            }
        end},
    }, {__index=_G})
    local run = assert(loadfile('workshop/dflight-install.lua','t',env))
    run()
    for path in pairs(disk) do assert(not path:match('%.dflight%-'), path) end
    if fault == 'no_linux' then assert(errors[1]:find('Linux plugin')) end
    local calls = table.concat(commands, ',')
    if fault == 'fresh' or fault == 'update' or fault == 'load' or fault == 'gamedir' or (linux and fault == 'locked') then
        assert(disk[dll]==(linux and 'new so' or 'new dll') and disk[marker]==source..'\n' and disk[sprite]=='new sprite')
        assert(disk[window]=='new window' and disk[uninstaller]=='new uninstaller')
        if not linux then
            assert(disk[dll_removed] == nil, 'leftover .removed DLL should be cleaned up')
        elseif opts.leftover_dll then
            assert(disk[dll_removed] == 'old locked dll', 'Linux installer must not touch Windows .removed DLL')
        end
        assert(calls == (fault=='fresh' and 'load' or 'unload,load'))
        assert(#prints == (fault=='load' and 0 or 1))
        if fault == 'load' then assert(#errors > 0) return end
        local prev = writes
        if opts.leftover_dll then disk[dll_removed] = 'another leftover' end
        run()
        assert(writes==prev and #prints==1 and #errors==0)
        if fault == 'update' then
            disk[uninstaller] = 'old uninstaller'
            commands = {}
            run()
            assert(table.concat(commands, ',') == 'load')
            assert(disk[uninstaller] == 'new uninstaller' and #errors == 0)
        end
        if not linux then
            assert(disk[dll_removed] == nil, 'leftover .removed DLL should be cleaned up on repeat')
        elseif opts.leftover_dll then
            assert(disk[dll_removed] == 'another leftover', 'Linux repeat must not touch Windows .removed DLL')
        end
    else
        assert(#prints==0 and disk[dll]=='0.4' and disk[marker]=='old\n' and disk[sprite]=='old')
        assert(disk[uninstaller] == 'old uninstaller')
        for path in pairs(disk) do assert(not path:find('hack/data/dflight/icons/')) end
        if fault=='locked' or fault=='rename' then assert(calls=='unload,load')
        elseif fault=='unload' then assert(calls=='unload')
        else assert(calls=='' and (fault=='close' or writes==0)) end
        assert((#errors==0) == (fault=='removed'))
    end
end
for _, fault in ipairs{'fresh','update','removed','version','missing','close','unload','locked','rename','load','gamedir'} do
    check('windows', fault)
    check('linux', fault)
end
check('linux', 'no_linux')
check('darwin', 'unsupported')
check('windows', 'fresh', {leftover_dll=true})
check('windows', 'update', {leftover_dll=true})
check('linux', 'fresh', {leftover_dll=true})
print('Workshop installer tests passed')
