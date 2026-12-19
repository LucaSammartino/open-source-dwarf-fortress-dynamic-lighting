// The overlay loader requires plugins.dflight. Supply the Lua module from
// the DLL, including on upgrades through an old Workshop installer.
#pragma once

// Published only for a full panel, on the core thread, for one render.
struct LightCover {
    struct Rect {
        int left, top, right, bottom;
        bool contains(int x, int y) const {
            return left <= x && x <= right && top <= y && y <= bottom;
        }
    };
    int id = -1;
    Rect body{}, links{};
    bool contains(int x, int y) const {
        return id >= 0 && (body.contains(x,y) || links.contains(x,y));
    }
};

constexpr char PANEL_MODULE[] = R"lua(
package.preload['plugins.dflight'] = function()
    local panel = {}
    dfhack.open_plugin(panel, 'dflight')
    local gui = require('gui')
    local overlay = require('plugins.overlay')
    local Light = defclass(nil, overlay.OverlayWidget)
    Light.ATTRS{
        desc='Adjust a torch or chandelier on its building sheet.',
        viewscreens='dwarfmode/ViewSheets/BUILDING/Workshop/Custom',
        default_enabled=true, version=1,
        default_pos={x=-41, y=16},
        frame={w=54, h=11},
        frame_style=gui.MEDIUM_FRAME, frame_background=gui.CLEAR_PEN,
        overlay_onupdate_max_freq_seconds=0,
    }

    local names = {'Amber','Green','Blue','Red','Warm white','Yellow','Cyan','Purple','White'}
    local bars = {'free','copper','iron','tin','','gold','zinc','nickel','silver'}
    local pens = {COLOR_YELLOW,COLOR_LIGHTGREEN,COLOR_LIGHTCYAN,COLOR_LIGHTRED,
                  COLOR_WHITE,COLOR_YELLOW,COLOR_LIGHTCYAN,COLOR_LIGHTMAGENTA,COLOR_WHITE}
    local order = {1,4,6,2,7,3,8,9}
    -- The native sheet is not a widget container. Check its 61-cell frame
    -- and the Tasks and Add labels before covering anything. Border tiles
    -- are neighbours in the native tilesheet; texture IDs vary by load.
    local function sheet(dc)
        if dc.width < 114 or dc.height < 48 or not dfhack.screen.inGraphicsMode() then return end
        local x, bottom = dc.x2-97, dc.y2-3
        local function read(x,y)
            return dfhack.screen.readTile(x,y) or {}
        end
        local nw = read(x,4).tile
        if not nw or read(x+60,4).tile ~= nw+2 or
                read(x,bottom).tile ~= nw+128 or read(x+60,bottom).tile ~= nw+130 or
                read(x+3,8).ch ~= string.byte('T') or read(x+36,12).ch ~= string.byte('A') then
            return
        end
        return dc:viewport(x+1-dc.x1,8,59,bottom-8)
    end

    local sliders = {
        [2]={key='intensity', label='Intensity', min=10, steps=14},
        [3]={key='size', label='Size', min=40, steps=16},
    }

    -- Never retain DF objects. A click must still belong to the same
    -- workshop that was drawn, and stock is checked again by the plugin.
    local function selected()
        if not panel.isEnabled() then return end
        local v = df.global.game.main_interface.view_sheets
        if v.active_sub_tab ~= 0 or v.entering_building_job_filter then return end
        local b = dfhack.gui.getSelectedBuilding(true)
        if not b or #b.jobs > 0 then return end
        return b.id
    end

    function Light:render(dc)
        local id = selected()
        if id ~= self.id then
            self.drag, self.stock, self.message = nil, nil, nil
        end
        self.id, self.data, self.cover = id, nil, nil
        if not id then return end
        local now = dfhack.getTickCount()
        local refresh = not self.stock or now >= self.refresh
        self.data = panel.lightPanel(id, refresh and 'stock' or 'read')
        if not self.data then return end
        if refresh then
            self.stock, self.refresh = self.data.stock, now + 500
        end
        self.cover = sheet(dc)
        self.buttons = {}
        if self.cover then
            local body = self.cover
            -- Stockpile links occupy four cells immediately left of the quill.
            local links = dc:viewport(body.x1-dc.x1+41,5,4,3)
            links:clear()
            body:clear()
            self:onRenderBody(body)
            panel.lightPanel(id,'cover',body.x1,body.y1,body.x2,body.y2,
                             links.x1,links.y1,links.x2,links.y2)
        else
            Light.super.render(self, dc)
        end
    end

    local function needs(d, i)
        return i >= 2 and i <= 9 and i ~= 5 and i ~= d.colour
    end

    local function reset_label(d)
        if needs(d,d.base) then return '[ Reset: 1 '..bars[d.base]..' bar ]' end
        return '[ Reset ]'
    end

    function Light:onRenderBody(dc)
        local d = self.data
        local full = self.cover
        local mx,my = self:getMousePos(dc)
        -- Register precisely the spans we paint, including the longer paid Reset.
        local function button(x,y,label,pen,key,value)
            local last = x+#label-1
            self.buttons[#self.buttons+1] = {x=x,last=last,y=y,key=key,value=value}
            local hover = my == y and mx >= x and mx <= last
            dc:seek(x,y):string(label, hover and {fg=COLOR_BLACK,bg=COLOR_CYAN} or pen)
        end
        local left, right = full and 3 or 1, full and 56 or 51
        local gap = full and math.min(5,(dc.height-6)//10) or 0
        local top = gap
        local function rule(y)
            dc:fill(left,y,right-1,y,gui.MEDIUM_FRAME().h_frame_pen)
        end
        if full then rule(0) end
        dc:seek(left,top):string('Light',COLOR_WHITE)
        button(left+7,top,d.on and '[ On  ]' or '[ Off ]',
               d.on and COLOR_LIGHTGREEN or COLOR_LIGHTRED,'toggle')
        if full then
            dc:seek(left+17,top):string(names[d.colour] or 'Warm white',pens[d.colour] or COLOR_WHITE)
        end
        local reset = reset_label(d)
        button(right-#reset,top,reset,COLOR_LIGHTCYAN,'reset')
        for row,s in pairs(sliders) do
            local y = full and (row*gap+1) or row
            local pos = math.floor((d[s.key]-s.min)*32/(10*s.steps)+0.5)
            dc:seek(left,y):string(s.label,COLOR_WHITE)
            local x = left+11
            dc:seek(x,y):string(('='):rep(pos),COLOR_CYAN):string('|',COLOR_WHITE)
              :string(('-'):rep(32-pos),COLOR_DARKGREY)
            self.buttons[#self.buttons+1] = {x=x,last=x+32,y=y,slider=s}
            dc:seek(right-4,y):string(('%3d%%'):format(d[s.key]),COLOR_YELLOW)
            if full then
                dc:seek(x,y+1):string(s.min..'%',COLOR_GREY)
                dc:seek(x+29,y+1):string((s.min+10*s.steps)..'%',COLOR_GREY)
            end
        end
        local heading = 4*gap+3
        if full then
            rule(heading-2)
            dc:seek(left,heading):string('Colour / cost / status',COLOR_WHITE)
        end
        for row,i in ipairs(order) do
            local current = d.colour == i
            local cost = i == 1 and 'Free' or '1 '..bars[i]..' bar'
            local missing = needs(d,i) and not self.stock[i]
            local mark = current and '* ' or '  '
            -- Column-major spectrum: read down the left, then the right.
            local col, line = (row-1)//4, (row-1)%4
            local x = left+26*col
            local y = full and heading+2+line*math.max(2,gap) or 4+line
            local label = ('%s%-6s %s'):format(mark,names[i],
                full and cost or current and 'Current' or missing and 'No spare '..bars[i] or cost)
            button(x,y,label,missing and COLOR_GREY or pens[i],'colour',i)
            if full then
                dc:seek(x+2,y+1):string(current and 'Current' or missing and 'No spare '..bars[i] or 'Available',
                                       COLOR_GREY)
            end
        end
        local msg = self.message and dfhack.getTickCount() < self.until_ms and self.message
        local footer = full and heading+4*math.max(2,gap)+3 or 8
        if full then rule(footer-2) end
        dc:seek(left,footer):string(msg or 'Costs 1 bar. Amber is free. No refunds.',
                                    msg and COLOR_YELLOW or COLOR_GREY)
    end

    function Light:change(key,value)
        local d = panel.lightPanel(self.id,key,value)
        if key == 'colour' or key == 'reset' then self.stock = nil end
        self.message = nil
        if not d then return end
        self.data = d
        if d.error then
            self.message, self.until_ms = d.error, dfhack.getTickCount()+3500
        end
    end

    function Light:slide(x)
        local s = self.drag.slider
        local value = s.min + 10*((math.max(0,math.min(32,x-self.drag.x))*s.steps+16)//32)
        if value ~= self.data[s.key] then self:change(s.key,value) end
    end

    function Light:overlay_onupdate()
        if not self.drag then return end
        local x = dfhack.screen.getMousePos()
        if not x or selected() ~= self.id or df.global.enabler.mouse_lbut_down == 0 then
            self.drag = nil
            return
        end
        self:slide(x-(self.cover or self.frame_body).x1)
    end

    function Light:onInput(keys)
        if not keys._MOUSE_L or not self.data or not self.id or self.id ~= selected() then return false end
        local x,y = self:getMousePos(self.cover)
        if not x then return false end
        self.drag = nil
        for _,b in ipairs(self.buttons) do
            if y == b.y and x >= b.x and x <= b.last then
                if b.slider then
                    self.drag = b
                    self:slide(x)
                elseif b.key ~= 'colour' or b.value ~= self.data.colour then
                    self:change(b.key,b.value)
                end
                break
            end
        end
        return true
    end

    panel.OVERLAY_WIDGETS = {light=Light}
    return panel
end
)lua";
