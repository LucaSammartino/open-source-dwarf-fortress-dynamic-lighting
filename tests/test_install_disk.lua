-- Invoked only by test_package.ps1 in its private staging directory.
-- Exercise Lua's actual Windows open/close/rename semantics, mocking DFHack.
local source = 'dist/workshop/df_lighting'
local target = 'fake-target'
local mode = assert(arg[1])
local function read(path)
    local f = io.open(path, 'rb')
    if not f then return nil end
    local data = f:read('*a')
    f:close()
    return data
end
assert(read(target..'/test-only') == 'dummy')
local function exists(path) return read(path) ~= nil end
local calls, errors = {}, {}
dfhack = {
    getOSType=function() return 'windows' end,
    getDFHackVersion=function() return '53.18-r1' end,
    getHackPath=function() return target end,
    getConfigPath=function() return target end,
    run_command_silent=function(action, name)
        assert(name == 'dflight')
        table.insert(calls, action)
        return '', 0
    end,
    printerr=function(message) table.insert(errors, message) end,
    filesystem={
        exists=exists, isfile=exists, mkdir_recursive=function() end,
        mtime=function() return 1700000000 end,
        getBaseDir=function() return '' end,
        listdir_recursive=function(path)
            if path == 'mods/' then return {{isdir=true,path=source}} end
        end,
    },
}
dofile(source..'/scripts_modinstalled/dflight-install.lua')
local dll = read(target..'/plugins/dflight.plug.dll')
local marker = read(target..'/data/dflight/source.txt')
local sprite = read(target..'/data/dflight/chandelier.png')
if mode == 'locked' then
    assert(#errors > 0 and dll == 'old' and marker == 'previous' and sprite == 'old')
else
    assert(#errors == 0 and dll == read(source..'/plugin/win64/dflight.plug.dll'))
    assert(marker == source..'\n' and sprite == read(source..'/plugin/data/chandelier.png'))
    assert(read(target..'/scripts/dflight-uninstall.lua') == assert(read(source..'/plugin/dflight-uninstall.lua')))
    local icons = {'LIGHTING', 'STAND_TORCH', 'COPPER_TORCH', 'IRON_TORCH', 'TIN_TORCH',
                   'CHANDELIER', 'IRON_CHANDELIER', 'CAMPFIRE', 'LANTERN'}
    for _, prefix in ipairs{'', 'COPPER_', 'IRON_', 'TIN_'} do
        for _, side in ipairs{'N', 'S', 'E', 'W'} do
            table.insert(icons, prefix..'WALL_TORCH_'..side)
        end
    end
    for _, name in ipairs(icons) do
        local file = '/icons/DFL_'..name..'.png'
        assert(read(target..'/data/dflight'..file) == assert(read(source..'/plugin/data'..file)))
    end
end
assert(table.concat(calls, ',') == (mode == 'repeat' and 'load' or 'unload,load'))
print('Disk installer '..mode..' passed')
