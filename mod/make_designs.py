"""Original colour-selected fixture art. No external assets. Run to embed RGBA tiles.

Usage: python make_designs.py [preview.png]
"""
from pathlib import Path
import sys
import make_art as a
from PIL import Image, ImageDraw, ImageFont

COLOURS = (1, 2, 3, 5, 6, 7, 8)

def body(colour):
    p = {}
    put = lambda x,y,rows: a.put(p,x,y,rows)
    rect = lambda x,y,w,h,c: a.rect(p,x,y,x+w-1,y+h-1,c)
    if colour == 1:  # living vine, asymmetric leaves and spreading roots
        put(11,12,['...GBBb...', '..GBBBBb..', '...bBb....'])
        put(12,15,['..LWD..','..LWD..','.HLWD..','HIkWD..','.IkWD..','..LWHI.','..LWDIk','..LWDk.','..LWD..','..LWD..','..LWD..'])
        put(7,17,['.aaH......','HIIH......','..HH......'])
        put(17,21,['..GHH.','.HHIIH','..HH..'])
        rect(11,19,3,1,'H'); rect(17,22,2,1,'H')  # twigs joining the leaves to the stem
        put(9,26,['...HILWD....','..HIkLWDIk..','.HIk.LWD.Ik.','HIk..kkk..Ik'])
    elif colour == 2:  # tapering silver spear / icicle
        put(10,10,['H.........H','HI.......Ik','.HI.....Ik.','..HI...Ik..','...HHHIk...','....HIk....'])
        put(14,16,['THk']*9)
        put(12,23,['..THk..','.THHIk.','THHHIIk','.THHIk.','..THk..','...H...','...k...'])
    elif colour == 3:  # wide heavy brazier, low splayed feet
        put(6,13,['H.................H','HI...............Ik','HIIIIIIIIIIIIIIIIIk','.IIkIkIkIkIkIkIkIk.','..IIIIIIIIIIIIIIk..','...kkkkkkkkkkkkk...'])
        put(10,19,['HIk.......HIk','HIk.......HIk','.HIk.....HIk.','.HIk.....HIk.','..HIk...HIk..','..HIIIIIIIk..','...kkkkkkk...'])
        put(7,26,['.HIIk.........HIIk.','HIIk...........HIIk','kkkk...........kkkk'])
    elif colour == 5:  # solar disk, forked gilt column and rectangular dais
        put(10,12,['..GGBBBBB..','.GBb...BBb.','GBb.....BBb','GBb.....BBb','.GBb...BBb.','..GBBBBBb..','....GBb....'])
        put(12,19,['GBb...GBb']*6)
        rect(12,19,9,1,'B')  # crossbar holding both columns, also without the dais
        put(10,25,['GGBBBBBBBBBb','GBb......BBb','GGBBBBBBBBBb','bbbbbbbbbbbb'])
    elif colour == 6:  # open angular lantern cage and pedestal
        put(9,12,['GHHHHHHHHHHHk','HI.........Ik','HI.........Ik','HI.........Ik','HI.........Ik','HI.........Ik','.HIIIIIIIIIk.','..kkkkkkkkk..'])
        put(14,20,['HIk']*6)
        put(11,26,['GHHHHHHHk','HIIIIIIIk','.kkkkkkk.'])
    elif colour == 7:  # crescent cradle and coiled stem
        put(9,10,['H............','HI...........','HIk..........','.HIk.........','..HIIk.....H.','...HIIIIIIIk.','.....kkkkk...'])
        put(12,17,['..HIIk...','.HI.Ik...','HI..Ik...','HI...Ik..','.HI...Ik.','..HI..Ik.','...HIIk..','...HIk...'])
        put(10,25,['....HIk....','..HHIIIk...','.HIIkkIIIk.','HIIk...kIIk'])
    elif colour == 8:  # fluted marble altar with broad capital and square base
        put(9,12,['TTTTTTTTTTTTTk','THHHHHHHHHHHIk','.kkkkkkkkkkk..'])
        put(12,15,['THHTHIk','THITHIk','THITHIk','THITHIk','THITHIk','THITHIk','THITHIk','THITHIk','THITHIk','THITHIk'])
        put(9,25,['.TTTTTTTTTTTk.','THHHHHHHHHHHIk','TIIIIIIIIIIIIk','kkkkkkkkkkkkkk'])
    return p

def mount(body_px, direction):
    """Wall plate like the amber brackets, with two struts that reach the holder."""
    west = direction in (3, 4)  # east is drawn as west and mirrored afterwards
    anchors = ((3, 19), (3, 26)) if west else ((9, 4), (22, 4)) if direction == 1 else ((9, 28), (22, 28))
    p = {}
    for ax, ay in anchors:
        bx, by = min(body_px, key=lambda q: ((q[0]-ax)**2 + (q[1]-ay)**2, q))
        n = max(abs(bx-ax), abs(by-ay), 1)
        for i in range(n+1):
            x, y = round(ax + (bx-ax)*i/n), round(ay + (by-ay)*i/n)
            p[x, y] = 'H'
            p[(x, y+1) if west else (x+1, y)] = 'I'
    p.update(body_px)
    if west:
        a.rect(p, 0, 11, 2, 28, 'I'); a.rect(p, 0, 11, 0, 28, 'k'); a.rect(p, 2, 11, 2, 28, 'H')
        p[1, 13] = p[1, 26] = 'k'
    elif direction == 1:
        a.rect(p, 8, 0, 23, 2, 'I'); a.rect(p, 8, 0, 23, 0, 'H'); a.rect(p, 8, 3, 23, 3, 'k')
        p[10, 1] = p[21, 1] = 'k'
    else:
        a.rect(p, 8, 29, 23, 30, 'I'); a.rect(p, 8, 29, 23, 29, 'H'); a.rect(p, 8, 31, 23, 31, 'k')
        p[10, 30] = p[21, 30] = 'k'
    return p

def pixels(colour, direction=0, burning=True):
    p = body(colour)
    # Standing shares full-size silhouettes; wall versions retain the bowl and
    # compress the lower stand into a projecting sconce beside its support plate.
    if direction:
        if direction == 2:  # south: lift flame and bowl as one, foot joins bottom
            p = {(x,y+6):c for (x,y),c in p.items() if y < 25}
        elif direction in (3,4):
            p = {(max(4,x-5),y):c for (x,y),c in p.items() if y < 25}
        else:
            p = {(x,y):c for (x,y),c in p.items() if y < 25}
        p = mount(p, direction)
    if burning:
        # Flame painted last, exact coordinates embedded in each finished tile.
        x,y = (10,1) if direction in (0,1) else (10,7) if direction==2 else (5,1)
        a.put(p,x,y,a.BIG_FLAME)
    if direction==3:p=a.mirror(p) # east is mirror of west
    return p

def rgba(colour,direction,burning):
    p=pixels(colour,direction,burning)
    im=a.render(p)
    if burning:
        # Only the explicit flame coordinates; palette letters in the body are metal.
        x,y=(10,1) if direction in (0,1) else (10,7) if direction==2 else (5,1)
        ramps={1:(24,255,80),2:(40,100,255),3:(255,24,38),5:(255,240,16),6:(12,240,255),7:(215,30,255),8:(245,248,255)}
        for dy,row in enumerate(a.BIG_FLAME):
            for dx,ch in enumerate(row):
                if ch!='.':
                    xx=31-x-dx if direction==3 else x+dx
                    v=max(a.PAL[ch]); im.putpixel((xx,y+dy),tuple(c*v//255 for c in ramps[colour])+(255,))
    return im

def generate():
    target=Path(__file__).resolve().parents[1]/'src/game/torch_designs.h'
    lines=['#pragma once','// Generated by mod/make_designs.py. Original pixel art; RGBA32 words.','#include <cstdint>','namespace flames {','inline constexpr std::uint32_t DESIGNS[7][5][2][1024] = {']
    for c in COLOURS:
        lines.append('{')
        for d in range(5):
            lines.append('{')
            for b in (False,True):
                data=rgba(c,d,b).tobytes()
                lines.append('{'+','.join(hex(int.from_bytes(data[i:i+4],'little')) for i in range(0,len(data),4))+'},')
            lines.append('},')
        lines.append('},')
    lines+=['};', 'inline constexpr std::uint32_t AMBER_FLAMES[][1024] = {']
    # Preserve each material's native flame silhouette, translating only flame
    # palette keys back to amber. Wall coordinates come before enamel mapping.
    ramps = dict(zip('vmautsRFh','royroyroy'))
    for code,_,paint,_,bar in a.FIXTURES:
        if paint is None: p = {}
        elif 'WALL' in code:
            p = {'N':a.wall_torch_n,'S':a.wall_torch_s,
                 'W':a.wall_torch_w,'E':lambda:a.mirror(a.wall_torch_w())}[code[-1]]()
        else: p = paint()
        values = []
        for y in range(32):
            for x in range(32):
                ch=p.get((x,y),'.')
                rgb=a.PAL[ramps.get(ch,ch)] if ch in a.FLAME_KEYS else (0,0,0)
                values.append(int.from_bytes(bytes(rgb+(255 if ch in a.FLAME_KEYS else 0,)), 'little'))
        lines.append('{'+','.join(hex(v) for v in values)+'},')
    lines+=['};','}']
    target.write_text('\n'.join(lines)+'\n')

def preview(path):
    """Sheet of all eight colours: standing lit, standing unlit, wall lit, wall unlit."""
    names = {0:'Amber',1:'Green',2:'Blue',3:'Red',5:'Yellow',6:'Cyan',7:'Purple',8:'White'}
    rows = [('Standing',0,True),('Unlit',0,False),('On a wall',1,True),('Unlit',1,False)]
    size, gap, left, top = 128, 8, 100, 36
    sheet = Image.new('RGB', (left+len(names)*(size+gap), top+len(rows)*(size+gap)), (20,20,20))
    draw = ImageDraw.Draw(sheet)
    font = ImageFont.load_default(18)
    for i,(colour,name) in enumerate(names.items()):
        draw.text((left+i*(size+gap)+size//2, top//2), name, (230,230,230), font, 'mm')
        for j,(_,direction,burning) in enumerate(rows):
            if colour:
                art = rgba(colour,direction,burning)
            else:  # amber keeps the fixture's original drawing
                p = a.wall_torch_n() if direction else a.standing_torch()
                art = a.render(p if burning else {q:c for q,c in p.items() if c not in a.FLAME_KEYS})
            tile = Image.new('RGBA', (32,32), (74,70,66,255))
            tile.alpha_composite(art)
            sheet.paste(tile.convert('RGB').resize((size,size), Image.Resampling.NEAREST),
                        (left+i*(size+gap), top+j*(size+gap)))
    for j,(label,_,_) in enumerate(rows):
        draw.text((left//2, top+j*(size+gap)+size//2), label, (230,230,230), font, 'mm')
    sheet.save(path)

if __name__=='__main__':
    generate()
    if len(sys.argv) > 1: preview(sys.argv[1])
