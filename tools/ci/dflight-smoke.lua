-- Advance one menu per RPC, following DFHack ci/test.lua with the sole CI save.
local gui = require('gui')
local scr = dfhack.gui.getCurViewscreen()
local action = ...
if dfhack.gui.matchFocusString('dwarfmode/Default', scr) then
    dfhack.gui.resetDwarfmodeView(true)
    print('Dreamfort ready')
elseif action == 'title' and dfhack.gui.matchFocusString('title/Default', scr) then
    print('Title ready')
elseif action == 'load' and df.viewscreen_titlest:is_instance(scr) then
    assert(#scr.savegame_header == 1 and #scr.savegame_header_world == 1
        and scr.savegame_header[0].fort_name:find('Dream'), 'Expected only Dreamfort')
    local w, h = dfhack.screen.getWindowSize()
    local gps = df.global.gps
    gps.mouse_x = w // 2
    gps.mouse_y = h < 60 and 25 or h // 2 + 3
    gps.precise_mouse_x = gps.mouse_x * gps.tile_pixel_x
    gps.precise_mouse_y = gps.mouse_y * gps.tile_pixel_y
    gui.simulateInput(scr, '_MOUSE_L')
elseif not dfhack.gui.matchFocusString('loadgame', scr) then
    scr:feed_key(df.interface_key.LEAVESCREEN)
end
