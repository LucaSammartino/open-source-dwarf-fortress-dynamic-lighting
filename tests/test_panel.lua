-- Run from the repository root with Lua 5.3+. Exercise the embedded module.
local f = assert(io.open('src/game/panel.h'))
local source = assert(f:read('a'):match('R"lua%((.-)%)lua"'))
f:close()

local function yes() return true end
local building = {id=101, jobs={}}
local sheet = {active_sub_tab=0}
local tiles, cover, small
local function light_panel(id, op, ...)
    if id ~= 101 then return end
    if op == 'cover' then cover = {...} return end
    return {stock={}}
end
df = {global={game={main_interface={view_sheets=sheet}}}}
dfhack = {
    open_plugin=function(p) p.isEnabled=yes p.lightPanel=light_panel end,
    getTickCount=function() return 0 end,
    gui={getSelectedBuilding=function() return building end},
    screen={
        inGraphicsMode=yes,
        readTile=function(x,y) return tiles[x..','..y] end,
    },
}
package.loaded.gui = {}
package.loaded['plugins.overlay'] = {OverlayWidget={
    render=function() small=true end,
}}
function defclass(_,super) return {super=super, ATTRS=function() end} end
assert(load(source))()
local widget = package.preload['plugins.dflight']().OVERLAY_WIDGETS.light
function widget:onRenderBody() end

local function render(w,h,missing)
    tiles, cover, small = {}, nil, false
    local x,b = w-98,h-4
    local function tile(i,j,t)
        if missing ~= i..','..j then tiles[i..','..j] = t end
    end
    tile(x,4,{tile=200})
    tile(x+60,4,{tile=202})
    tile(x,b,{tile=328})
    tile(x+60,b,{tile=330})
    tile(x+3,8,{ch=84})
    tile(x+36,12,{ch=65})
    local dc = {width=w,height=h,x1=0,x2=w-1,y2=h-1}
    function dc:viewport(l,t,width,height)
        return {x1=l,y1=t,x2=l+width-1,y2=t+height-1,clear=function() end}
    end
    widget:render(dc)
end

render(182,68)
assert(not small and table.concat(cover,',') == '85,8,143,63,126,5,129,7')
render(128,48)
assert(not small and table.concat(cover,',') == '31,8,89,43,72,5,75,7')
for _,missing in ipairs{'30,4','90,4','30,44','90,44','33,8','66,12'} do
    render(128,48,missing)
    assert(small and not cover, missing)
end
render(128,47)
assert(small and not cover)
building.jobs = {1}
render(128,48)
assert(not small and not cover)
building.jobs,building.id = {},104
render(128,48)
assert(not small and not cover)
print('Light panel layout tests passed')
