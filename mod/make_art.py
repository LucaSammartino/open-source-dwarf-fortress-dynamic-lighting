"""Generates the raw files, sprites and build-menu icons for DF Lighting Fixtures.

Original art, defined entirely in this file. Needs Pillow.
Usage: python make_art.py [preview.png]
"""
from functools import partial
import math
import os
import sys

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
TORCH_ITEM = 'ITEM_TOOL_DFL_TORCH'
TORCH_REACTION = 'DFL_MAKE_TORCHES'

PAL = {
    # flame
    'r': (216, 58, 16), 'o': (255, 132, 16), 'y': (255, 214, 40), 'w': (255, 252, 210),
    # Verdigris, ice-blue enamel and hammered copper
    'v': (5, 112, 91), 'm': (20, 224, 139), 'a': (165, 255, 193),
    'u': (44, 64, 208), 't': (38, 156, 255), 's': (130, 235, 255),
    'x': (126, 52, 38), 'X': (213, 102, 53), 'P': (255, 178, 97),
    # Green and blue enamel in the wall torch stems
    'j': (15, 193, 119), 'J': (7, 76, 59),
    'i': (48, 129, 235), 'n': (25, 49, 117),
    # Scarlet flame and red enamel on polished tin
    'R': (187, 4, 39), 'F': (255, 24, 42), 'h': (255, 115, 122),
    'T': (229, 237, 248), 'e': (193, 31, 52), 'd': (92, 15, 38),
    # wood
    'D': (74, 44, 22), 'W': (130, 82, 40), 'L': (176, 120, 62),
    # iron
    'k': (46, 46, 56), 'I': (104, 106, 120), 'H': (178, 182, 196),
    # brass
    'b': (130, 92, 24), 'B': (206, 160, 48), 'G': (255, 228, 120),
    # wax
    'c': (236, 228, 200), 'C': (190, 176, 146),
    # stone, ash and lantern glass
    'K': (84, 80, 74), 'M': (132, 126, 118), 'S': (178, 172, 160),
    'A': (58, 46, 38),
    'g': (158, 186, 198), 'z': (212, 232, 240),
}
OUTLINE = (22, 14, 12)
FLAME_KEYS = set('rowyvmautsRFh')

BIG_FLAME = [
    "....r.....",
    "....rr....",
    "...ror....",
    "...roor.r.",
    ".r.royor..",
    "..rooyor..",
    ".rooyyoor.",
    ".royywyor.",
    ".royywyor.",
    "..roywor..",
    "...rrrr...",
]
SMALL_FLAME = [
    "...r..",
    "..rr..",
    "..ror.",
    ".royor",
    ".roywr",
    "royywr",
    "royyor",
    ".rrrr.",
]
TINY_FLAME = [
    "..o..",
    "..oo.",
    ".oyo.",
    "oywyo",
    "oywyo",
    ".oyo.",
]


def put(px, x, y, rows):
    for dy, row in enumerate(rows):
        for dx, ch in enumerate(row):
            if ch != '.':
                px[(x + dx, y + dy)] = ch


def rect(px, x0, y0, x1, y1, ch):
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            px[(x, y)] = ch


def standing_torch():
    px = {}
    # foot: three iron legs on a hub
    put(px, 9, 26, [
        ".....HIk......",
        "....HIkIk.....",
        "..HIk.Ik.Ik...",
        ".HIk..Ik..Ik..",
        "kkk...kk...kkk",
    ])
    put(px, 14, 15, ["LWD"] * 11)
    # iron basket
    put(px, 11, 12, ['GGBBBBBBb', '.bBIBIBb.', '..GBBBb..'])
    put(px, 14, 21, ['GBb', 'bBb'])
    put(px, 11, 1, BIG_FLAME)
    return px


def copper_torch():
    # Flared bowl on a verdigris-inlaid stem and stepped copper plinth.
    px = {}
    put(px, 13, 15, ['PXXXx', '.PXx.', '.PHx.', '.PXx.', 'PXHXx',
                     '.PXx.', '.PXx.', '.PXx.', 'PXXXx'])
    put(px, 9, 24, ['...PPPPXXx...', '..PXXXXXXxx..', '..XxXxXxXxx..',
                    '.PPPPPPXXXXx.', 'PXXXXXXXXXXxx', 'xxxxxxxxxxxxx'])
    put(px, 9, 12, ['PXXXXXXXXXXXx', '.XPXHXHXHPXx.', '..XxXXXXXxx..', '....PXXXx....'])
    put(px, 10, 1, ['.......m...', '......am...', '..v..mam...', '..m..mam.v.',
                    '..vmmaam.m.', '.vmaawammv.', '.mmaawwamm.', 'vmaawwwaamv',
                    'vmawwwaaamv', '.vmaaaaamv.', '..vmmmmmvv.'])
    return px


def iron_torch():
    # Twin swept prongs and a cold, split flame.
    px = {}
    put(px, 14, 15, ['HIk'] * 11)
    put(px, 8, 8, ['H.............H', 'HI...........Ik', 'HI...........Ik',
                   '.HI.........Ik.', '.HIIIIIIIIIIIk.', '..kIHIkIkIHIk..',
                   '...kIkIkIkIk...', '....kIIIIIk....', '.....HHIIk.....'])
    put(px, 11, 18, ['....H....', '...HIk...', '..HIHIk..', '...HIk...', '....k....'])
    put(px, 9, 25, ['.H...HIk...H.', '.Ik.HHIIk.Ik.', '..HHIIkIIIk..',
                    '.HIkk...kIIk.', 'HIk.......IIk'])
    put(px, 10, 1, ['....t......', '....st.....', '..u.tst...t', '.tt.tstu.t.',
                    '.tsttssttt.', '.utsswsstu.', '.ttsswwstt.', 'utsswwwsstu',
                    'utsswwwsstu', '.utsswsstu.', '..utttttu..'])
    return px


def tin_torch():
    # A fluted silver cup, enamel stem and wide, scalloped foot.
    px = {}
    put(px, 13, 16, ['THHIk', '.Ted.', '.Ted.', 'THeIk', 'Heeed',
                     'HeTed', 'Heeed', '.Ted.', '.Ted.', '.TIk.'])
    put(px, 8, 26, ['....TTHHHIk....', '..TTIIeeeHIIk..',
                    '.THHeddddeHHIk.', 'TTHHHHHHHHIIIIk', 'kkkkkkkkkkkkkkk'])
    put(px, 8, 12, ['TTHHHHHHHHIIIIk', '.HeeTeeTeeTeed.', '..HeeTeTeTeed..',
                    '...TTHHHHIIk...', '.....Heeed.....'])
    put(px, 10, 1, ['.....F.....', '....FF.....', '....FhF..F.', '.F.RFhF..F.',
                    '.FRFFhFFFF.', '.FFhhhhFFFR', 'RFhhwwhhFFR', 'RFhwwwwhhFR',
                    'RFhhwwwhhFR', '.RFhhhhhFR.', '..RFFFFFR..'])
    return px


def campfire(lit=True):
    # Ring of cobble stones with crossed logs and a warm fire, seen from above.
    px = {}
    # Charred ash pit inside the ring.
    for y in range(8, 25):
        for x in range(6, 26):
            if ((x - 15.5) / 9.2) ** 2 + ((y - 16.5) / 7.8) ** 2 <= 1.0:
                px[(x, y)] = 'A'
    # Eight rounded cobble stones around the perimeter.
    put(px, 12, 5, ['..SSSS..', '.SSMMMK.', '.SMMMKK.', '..KKKK..'])
    put(px, 6, 7, ['..SSS.', '.SMMMK', 'SMMMKK', 'SMMKK.', '.KKK..'])
    put(px, 20, 7, ['.SSS..', 'SMMMK.', 'SMMMKK', '.MMKKK', '..KKK.'])
    put(px, 3, 13, ['.SSS.', 'SMMMK', 'SMMMK', 'SMMKK', 'SMKK.', '.KK..'])
    put(px, 24, 13, ['.SSS.', 'SMMMK', 'SMMMK', 'SMMKK', '.MKKK', '..KK.'])
    put(px, 6, 20, ['.SSS..', 'SMMMK.', 'SMMMKK', '.SMKKK', '..KKK.'])
    put(px, 20, 20, ['..SSS.', '.SMMMK', 'SMMMKK', 'MMKKK.', '.KKK..'])
    put(px, 12, 23, ['..SSSS..', '.SMMMMK.', '.SMMMKK.', '..KKKK..'])
    # Crossed logs resting across the fire pit.
    for i in range(13):
        x1, y1 = 9 + i, 11 + (i * 10) // 12
        px[(x1, y1 - 1)] = 'L'
        px[(x1, y1)] = 'W'
        px[(x1, y1 + 1)] = 'D'
        x2, y2 = 22 - i, 11 + (i * 10) // 12
        px[(x2, y2 - 1)] = 'L'
        px[(x2, y2)] = 'W'
        px[(x2, y2 + 1)] = 'D'
    if lit:
        # Central campfire flame with stray sparks.
        put(px, 10, 7, [
            '.....r......',
            '....rr...r..',
            '..r.ror.....',
            '...roor.r...',
            '..rooyoor...',
            '.rroyyyoor..',
            '.royywwyor..',
            '.roywwwwyor.',
            '.royywwyor..',
            '..rooyyoor..',
            '...rooor....',
            '....rrr.....',
        ])
    return px


def lantern(lit=True):
    # Small iron and glass lantern on a sturdy post.
    px = {}
    put(px, 14, 1, ['.HI.', 'H..k', '.Ik.'])
    put(px, 9, 4, [
        '....HIIIIk....',
        '..HHIIIIIIkk..',
        '.HIIIIIIIIIIk.',
        'HIIIIIIIIIIIIk',
    ])
    put(px, 10, 8, [
        'HIzzggggggIk',
        'HIzgggggggIk',
        'HIzgggggggIk',
        'HIggggggggIk',
        'HIggggggggIk',
        'HIggggggggIk',
        'HIggggggggIk',
        'HIggggggggIk',
        'HIggGBBbggIk',
        'HIIIIIIIIIIk',
        '.HIIIIIIIIk.',
    ])
    if lit:
        put(px, 13, 9, [
            '..rr..',
            '.roor.',
            'royyor',
            'oywwyo',
            'oywwyo',
            'rooyor',
            '.rrrr.',
        ])
    put(px, 14, 19, ['HIIk', 'HLWD', 'HLWD', 'HLWD', 'HLWD', 'HLWD', 'HIIk'])
    put(px, 10, 26, [
        '...HIIIIk...',
        '..HHIIIIkk..',
        '.HIIIIIIIIk.',
        'HIIIIIIIIIIk',
        'kkkkkkkkkkkk',
    ])
    return px


def lighting_badge():
    # Hanging lantern framed by rays. Readable against the dark Build panel.
    px = {}
    put(px, 12, 1, ['..BBBB..', '.G....b.', '.B....b.', '..BBBB..'])
    for i in range(5):
        rect(px, 13-i*2, 5+i, 18+i*2, 5+i, 'G' if i == 4 else 'B')
    for x in (7, 22):
        rect(px, x, 10, x+1, 24, 'B')
        rect(px, x, 10, x, 24, 'G')
    put(px, 11, 12, BIG_FLAME)
    rect(px, 6, 24, 25, 25, 'G')
    rect(px, 8, 26, 23, 27, 'B')
    rect(px, 12, 28, 19, 29, 'b')
    for x in (1, 27):
        for y in (11, 17, 23):
            rect(px, x, y, x+3, y, 'y')
    return px


def handheld_torch():
    px = {}
    for row in range(13):
        put(px, 16 - row // 2, 13 + row, ["LWD"])
    put(px, 15, 9, [
        "LccWD",
        "LCcWD",
        "LCCWD",
        ".bBD.",
        ".LWD.",
    ])
    put(px, 15, 2, SMALL_FLAME)
    return px


def wall_torch_n():
    px = {}
    # plate flush with the top edge, flame in front of it, shaft hanging down
    rect(px, 8, 0, 23, 2, 'I')
    rect(px, 8, 0, 23, 0, 'H')
    rect(px, 8, 3, 23, 3, 'k')
    px[(10, 1)] = px[(21, 1)] = 'k'
    put(px, 11, 2, [row[::-1] for row in BIG_FLAME])
    put(px, 12, 13, ['GGBBBBb', '.bBBBb.'])
    put(px, 14, 15, ["LWD", "LWD", "LWD", "HIk", "LWD", "LWD", ".D."])
    return px


def wall_torch_s():
    px = {}
    # plate flush with the bottom edge, torch standing up from it
    rect(px, 8, 29, 23, 30, 'I')
    rect(px, 8, 29, 23, 29, 'H')
    rect(px, 8, 31, 23, 31, 'k')
    px[(10, 30)] = px[(21, 30)] = 'k'
    put(px, 11, 10, BIG_FLAME)
    put(px, 9, 29, ['GBb.......GBb'])
    put(px, 12, 21, [
        "HIIIIIk",
        ".IkkkI.",
    ])
    put(px, 14, 23, ["LWD", "LWD", "LWD", "HIk", "LWD", "LWD"])
    return px


def wall_torch_w():
    px = {}
    # plate on the left edge, two iron straps holding an upright torch close to it
    rect(px, 0, 11, 2, 28, 'I')
    rect(px, 0, 11, 0, 28, 'k')
    rect(px, 2, 11, 2, 28, 'H')
    px[(1, 13)] = px[(1, 26)] = 'k'
    # arm and diagonal brace, then the shaft on top of them
    rect(px, 3, 19, 7, 19, 'H')
    rect(px, 3, 20, 7, 20, 'I')
    for i in range(4):
        px[(3 + i, 26 - i)] = 'I'
        px[(4 + i, 26 - i)] = 'k'
    put(px, 8, 15, ["LWD"] * 11 + [".D."])
    rect(px, 8, 19, 10, 20, 'I')
    rect(px, 8, 19, 10, 19, 'H')
    put(px, 6, 13, [
        "HIIIIIk",
        ".IkkkI.",
    ])
    put(px, 5, 2, BIG_FLAME)
    put(px, 3, 19, ['GBBBb', 'bBBbb'])
    return px


def mirror(px):
    return {(31 - x, y): ch for (x, y), ch in px.items()}


CHANDELIER_SIZE = 64  # drawn over 2x2 tiles, centred on its tile
RING = 22             # radius of the wheel, in pixels
CANDLES = 6


def chandelier(iron=False):
    """A wheel chandelier seen from above: chains, candles and flames. Mostly
    see-through, so that whatever stands underneath stays visible."""
    img = Image.new('RGBA', (CHANDELIER_SIZE, CHANDELIER_SIZE), (0, 0, 0, 0))
    draw = ImageDraw.Draw(img)  # replaces pixels, no blending
    c = CHANDELIER_SIZE // 2

    def circle(r, colour, alpha, width):
        draw.ellipse((c - r, c - r, c + r - 1, c + r - 1), outline=colour + (alpha,),
                     width=width)

    def at(angle, r):
        a = math.radians(angle)
        return int(round(c + r * math.cos(a))), int(round(c + r * math.sin(a)))

    if iron:
        # A forged diamond with four suspended lights and gilt corner studs.
        for r, colour, width in [(26, 'k', 6), (25, 'I', 4), (24, 'H', 1), (19, 'b', 1)]:
            draw.polygon([at(a, r) for a in range(0, 360, 90)],
                         outline=PAL[colour] + (225,), width=width)
        for a in range(45, 360, 90):
            draw.line([at(a, 4), at(a, 16)], fill=PAL['I'] + (210,), width=2)
            x, y = at(a, 16)
            draw.ellipse((x-2, y-2, x+2, y+2), fill=PAL['G'], outline=PAL['b'])
    else:
        # wheel: dark rim, brass band with a highlight, and thin spokes
        circle(RING + 3, OUTLINE, 150, 1)
        circle(RING + 2, PAL['b'], 190, 2)
        circle(RING, PAL['B'], 190, 2)
        circle(RING - 2, OUTLINE, 120, 1)
        for i in range(CANDLES):
            angle = 30 + i * 360 / CANDLES
            draw.line([at(angle, 6), at(angle, RING - 3)], fill=PAL['b'] + (140,), width=1)
        # chains up to the ceiling: alternating links meeting at a hook
        for angle in (0, 120, 240):
            draw.line([at(angle, 5), at(angle, RING - 2)], fill=OUTLINE + (150,), width=3)
            for r in range(7, RING - 2, 3):
                x, y = at(angle, r)
                draw.rectangle((x - 1, y - 1, x, y), fill=PAL['H' if r % 2 else 'I'] + (220,))
    circle(6, PAL['k'], 210, 2)
    circle(3, PAL['H'], 220, 1)
    # candles on the rim: drip pan, wax, and a flame leaning up the screen
    count = 4 if iron else CANDLES
    for i in range(count):
        x, y = at(i * 360 / count, RING)
        if not iron:
            sx, sy = at((i + 0.5) * 360 / count, RING)
            draw.ellipse((sx-2, sy-2, sx+2, sy+2), fill=PAL['G'], outline=PAL['b'])
        draw.ellipse((x - 4, y - 3, x + 3, y + 4), fill=PAL['B'] + (215,),
                     outline=OUTLINE + (170,))
        draw.rectangle((x - 2, y - 1, x + 1, y + 2), fill=PAL['c'] + (235,))
        for dy, row in enumerate(TINY_FLAME):
            for dx, ch in enumerate(row):
                if ch != '.':
                    img.putpixel((x - 3 + dx, y - 6 + dy), PAL[ch] + (240,))
    return img


def floor_shadow(unbuilt=False):
    """All the building itself shows: the plugin draws the chandelier above."""
    img = Image.new('RGBA', (32, 32), (0, 0, 0, 0))
    draw = ImageDraw.Draw(img)
    k = 2 if unbuilt else 1
    draw.ellipse((6, 6, 25, 25), outline=(0, 0, 0, 55 // k), width=3)
    draw.ellipse((13, 13, 18, 18), fill=(0, 0, 0, 40 // k))
    return img


# Keep the exact mounting points of the wooden brackets. Colour the flame,
# shaft, bowl and fasteners. Enamel stays visible on unlit construction sites.
WALL_PALETTES = {
    'COPPER': dict(zip('royLWDGBbHIk', 'vmaPjJPXxPXx')),
    'IRON': dict(zip('royLWDGBb', 'utsHinHIk')),
    'TIN': dict(zip('royLWDGBbHIk', 'RFhTedTedTHk')),
}


def wall_art(painter, bar):
    palette = WALL_PALETTES[bar]
    return {pos: palette.get(ch, ch) for pos, ch in painter().items()}


def wall_set(colour, bar=None):
    prefix = bar + '_' if bar else ''
    extra = f' and one {bar.lower()} bar' if bar else ''
    for side, painter in [('north', wall_torch_n), ('south', wall_torch_s),
                          ('east', lambda: mirror(wall_torch_w())), ('west', wall_torch_w)]:
        letter = side[0].upper()
        yield (f'DFL_{prefix}WALL_TORCH_{letter}', f'{colour} Wall Torch ({letter})',
               partial(wall_art, painter, bar) if bar else painter,
               f'{colour} light. Place beside a wall to the {side}. '
               f'Needs one torch from a carpenter{extra}.',
               bar)


# Append new definitions after the nine legacy fixtures. Material filters are
# separate BUILD_ITEMs so the game's picker checks both parts of each recipe.
FIXTURES = [
    # code, name, painter (None for an overhead light), tooltip, extra bar
    ('DFL_STAND_TORCH', 'Amber Wood Torch', standing_torch,
     'Amber light. Needs one torch from a carpenter.', None),
    *wall_set('Amber'),
    ('DFL_CHANDELIER', 'Chandelier', None,
     'A wheel of six candles. Needs one log.', None),
    ('DFL_COPPER_TORCH', 'Green Copper Torch', copper_torch,
     'Green light. Needs one torch from a carpenter and one copper bar.', 'COPPER'),
    ('DFL_IRON_TORCH', 'Blue Iron Torch', iron_torch,
     'Blue light. Needs one torch from a carpenter and one iron bar.', 'IRON'),
    ('DFL_IRON_CHANDELIER', 'Iron Chandelier', None,
     'Four candles in a diamond frame. Needs one log and one iron bar.', 'IRON'),
    ('DFL_TIN_TORCH', 'Red Tin Torch', tin_torch,
     'Red light. Needs one torch from a carpenter and one tin bar.', 'TIN'),
    *wall_set('Green', 'COPPER'),
    *wall_set('Blue', 'IRON'),
    *wall_set('Red', 'TIN'),
    ('DFL_CAMPFIRE', 'Campfire', campfire,
     'Wide, warm flickering firelight. Needs one log.', None),
    ('DFL_LANTERN', 'Lantern', lantern,
     'Steady amber light. Needs one torch from a carpenter and one iron bar.', 'IRON'),
]


def render(px, unbuilt=False):
    if unbuilt:
        px = {p: c for p, c in px.items() if c not in FLAME_KEYS}
    img = Image.new('RGBA', (32, 32), (0, 0, 0, 0))

    def alpha(base):
        return base // 2 if unbuilt else base

    for (x, y), ch in px.items():
        for nx, ny in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)):
            # flames get no dark outline, so they stay bright
            if (nx, ny) not in px and 0 <= nx < 32 and 0 <= ny < 32 and ch not in FLAME_KEYS:
                img.putpixel((nx, ny), OUTLINE + (alpha(235),))
    for (x, y), ch in px.items():
        img.putpixel((x, y), PAL[ch] + (alpha(255),))
    return img


def write(rel, lines):
    with open(os.path.join(HERE, rel), 'w', encoding='ascii', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')


def main():
    sprites_dir = os.path.join(HERE, 'graphics', 'images')
    icons_dir = os.path.join(HERE, '..', 'data', 'icons')
    os.makedirs(sprites_dir, exist_ok=True)
    os.makedirs(icons_dir, exist_ok=True)
    os.makedirs(os.path.join(HERE, 'objects'), exist_ok=True)

    # Page layout: one column per fixture.
    # Row 0: empty (the overhang tile above a 1x1 workshop), row 1: unbuilt, row 2: built.
    # The last column holds the handheld torch item in row 0.
    torch_column = len(FIXTURES)
    page = Image.new('RGBA', (32 * (torch_column + 1), 96), (0, 0, 0, 0))
    render(lighting_badge()).save(os.path.join(icons_dir, 'DFL_LIGHTING.png'))
    atlas = Image.new('RGBA', (128, 64))
    built = []
    for i, (code, _, paint, _, bar) in enumerate(FIXTURES):
        if paint is None:
            unbuilt, sprite = floor_shadow(unbuilt=True), floor_shadow()
            sprite_art = chandelier(iron=bool(bar))
            atlas.paste(sprite_art, (64 if bar else 0, 0))
            icon = sprite_art.resize((32, 32), Image.Resampling.LANCZOS)
        else:
            pixels = paint()
            unbuilt_px = paint(False) if paint in (campfire, lantern) else pixels
            unbuilt, sprite = render(unbuilt_px, unbuilt=True), render(pixels)
            icon = sprite
        page.paste(unbuilt, (32 * i, 32))
        page.paste(sprite, (32 * i, 64))
        icon.save(os.path.join(icons_dir, code + '.png'))
        built.append(icon)
    atlas.save(os.path.join(HERE, '..', 'data', 'chandelier.png'))
    page.paste(render(handheld_torch()), (32 * torch_column, 0))
    page.save(os.path.join(sprites_dir, 'dfl_fixtures.png'))

    write('graphics/tile_page_dfl.txt', [
        'tile_page_dfl', '', '[OBJECT:TILE_PAGE]', '',
        '[TILE_PAGE:DFL_FIXTURES]',
        '\t[FILE:images/dfl_fixtures.png]',
        '\t[TILE_DIM:32:32]',
        '\t[PAGE_DIM_PIXELS:%d:96]' % page.width,
    ])

    gfx = ['graphics_dfl', '', '[OBJECT:GRAPHICS]']
    raws = ['building_dfl', '', '[OBJECT:BUILDING]']
    for i, (code, name, paint, tip, bar) in enumerate(FIXTURES):
        gfx.append('')
        for stage, row in ((0, 1), (1, 2)):
            for dy, y in ((0, 0), (1, row)):
                gfx.append('[TILE_GRAPHICS:DFL_FIXTURES:%d:%d:WORKSHOP_CUSTOM:%s:%d:0:%d]'
                           % (i, y, code, stage, dy))
        glyph = "'Y'" if paint is None else '15' if code == 'DFL_CAMPFIRE' else '19' if 'WALL' not in code else "'!'"
        raws += [
            '',
            '[BUILDING_WORKSHOP:%s]' % code,
            '\t[NAME:%s]' % name,
            '\t[NAME_COLOR:6:0:1]',
            '\t[DIM:1:1]',
            '\t[WORK_LOCATION:1:1]',
            '\t[BUILD_LABOR:CARPENTER]',
            '\t[BLOCK:1:0]',
            '\t[TILE:0:1:%s]' % glyph,
            '\t[COLOR:0:1:6:0:0]',
            '\t[TILE:1:1:%s]' % glyph,
            '\t[COLOR:1:1:6:0:1]',
        ]
        if paint is None or code == 'DFL_CAMPFIRE':
            raws.append('\t[BUILD_ITEM:1:WOOD:NONE:NONE:NONE]')
        else:
            raws.append(f'\t[BUILD_ITEM:1:TOOL:{TORCH_ITEM}:NONE:NONE]')
        if bar:
            raws.append(f'\t[BUILD_ITEM:1:BAR:NONE:INORGANIC:{bar}]')
        raws.append('\t[TOOLTIP:%s]' % tip)
    gfx += [
        '',
        f'[TOOL_GRAPHICS:DFL_FIXTURES:{torch_column}:0:{TORCH_ITEM}]',
        f'\t[TOOL_GRAPHICS_WOOD:ALL:DFL_FIXTURES:{torch_column}:0]',
    ]
    write('graphics/graphics_dfl.txt', gfx)
    write('objects/building_dfl.txt', raws)

    write('objects/item_tool_dfl.txt', [
        'item_tool_dfl', '', '[OBJECT:ITEM]', '',
        f'[ITEM_TOOL:{TORCH_ITEM}]',
        '\t[NAME:torch:torches]',
        '\t[VALUE:5]',
        '\t[WOOD_MAT]',
        '\t[NO_DEFAULT_JOB]',
        '\t[TILE:19]',
        '\t[SIZE:1000]',
        '\t[MATERIAL_SIZE:1]',
    ])

    write('objects/reaction_dfl.txt', [
        'reaction_dfl', '', '[OBJECT:REACTION]', '',
        f'[REACTION:{TORCH_REACTION}]',
        '\t[NAME:make torches]',
        '\t[BUILDING:CARPENTER:NONE]',
        '\t[REAGENT:log:1:WOOD:NONE:NONE:NONE]',
        '\t\t[ANY_PLANT_MATERIAL]',
        f'\t[PRODUCT:100:2:TOOL:{TORCH_ITEM}:GET_MATERIAL_FROM_REAGENT:log:NONE]',
        '\t[SKILL:CARPENTRY]',
    ])

    # Add the torch, its reaction and the buildings to the dwarf civilization.
    write('objects/entity_dfl.txt', [
        'entity_dfl', '', '[OBJECT:ENTITY]', '', '[SELECT_ENTITY:MOUNTAIN]',
        f'\t[TOOL:{TORCH_ITEM}]',
        f'\t[PERMITTED_REACTION:{TORCH_REACTION}]',
    ] + ['\t[PERMITTED_BUILDING:%s]' % f[0] for f in FIXTURES])

    # info.txt belongs to the Workshop release, never to generated art.
    if len(sys.argv) > 1:
        # Upscaled sheet on a stone-floor-like checker, plus a 1x and 2x row.
        def floor(w, h):
            im = Image.new('RGBA', (w, h))
            for y in range(h):
                for x in range(w):
                    v = 88 + ((x * 7 + y * 13) % 5) * 6 + (30 if (x // 8 + y // 8) % 2 else 0)
                    im.putpixel((x, y), (v, v - 6, v - 12, 255))
            return im
        n = len(built)
        cols = max(3, (8 + n * 72 + 263) // 264)
        base = ((n + cols - 1) // cols) * 264
        sheet = Image.new('RGBA', (cols * 264, base + 116), (20, 20, 20, 255))
        for i, s in enumerate(built):
            t = floor(32, 32)
            t.alpha_composite(s)
            at = ((i % cols) * 264 + 4, (i // cols) * 264 + 4)
            sheet.paste(t.resize((256, 256), Image.NEAREST), at)
            sheet.paste(t, (8 + i * 40, base + 4))
            sheet.paste(t.resize((64, 64), Image.NEAREST), (8 + i * 72, base + 44))
        sheet.save(sys.argv[1])


if __name__ == '__main__':
    main()
