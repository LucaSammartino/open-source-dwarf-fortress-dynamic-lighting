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
local body_render = widget.onRenderBody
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

-- Paint every colour at both cover sizes and the small fallback. Check every
-- painted character, button span, spectrum order, cost and missing-stock text.
building.id=101
COLOR_WHITE,COLOR_YELLOW,COLOR_LIGHTGREEN,COLOR_LIGHTCYAN=1,2,3,4
-- Colours are looked up when the embedded module loads; numeric pens do not
-- affect text placement, so the stub accepts nil pens as well.
package.loaded.gui.MEDIUM_FRAME=function() return {h_frame_pen={}} end
function widget:getMousePos() return -1,-1 end
local order={1,4,6,2,7,3,8,9}
local costs={'Free','1 copper bar','1 iron bar','1 tin bar','','1 gold bar','1 zinc bar','1 nickel bar','1 silver bar'}
for _,size in ipairs{{59,56,true},{59,36,true},{52,9,false}} do
 for colour=1,9 do
  for _,stocked in ipairs{false,true} do
   local w,h,full=table.unpack(size)
   local rows={}
   local dc={height=h}
   function dc:seek(x,y) self.x,self.y=x,y return self end
   function dc:string(t)
    assert(self.x>=0 and self.y>=0 and self.y<h and self.x+#t<=w,t)
    rows[self.y]=rows[self.y] or {}
    for i=1,#t do
     assert(not rows[self.y][self.x+i-1], 'overlapping text: '..t)
     rows[self.y][self.x+i-1]=t:sub(i,i)
    end
    self.x=self.x+#t return self
   end
   function dc:fill() return self end
   widget.data={colour=colour,base=2,on=true,intensity=100,size=100}
   widget.stock={} for i=1,9 do widget.stock[i]=stocked end
   widget.cover=full or nil; widget.buttons={}; widget.message='No spare silver'; widget.until_ms=100
   body_render(widget,dc)
   local colours={}
   for _,b in ipairs(widget.buttons) do
    assert(b.x>=0 and b.last<w and b.y<h)
    if b.key=='colour' then colours[#colours+1]=b.value end
   end
   assert(table.concat(colours,',')==table.concat(order,','))
   local text=''
   for _,row in pairs(rows) do for x=0,w-1 do text=text..(row[x] or ' ') end end
   assert(text:find('No spare silver',1,true))
   if full then for _,i in ipairs(order) do assert(text:find(costs[i],1,true)) end end
  end
 end
end
print('Eight-colour painting bounds, costs, status, fallback and button tests passed')
