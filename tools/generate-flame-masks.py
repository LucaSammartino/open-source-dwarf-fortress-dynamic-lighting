from pathlib import Path
import sys
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'mod'))
import make_art as a
# Exact authored flame coordinates; wall masks come from wood art before enamel substitution.
masks=[]
for code,_,paint,_,bar in a.FIXTURES:
 if paint is None: masks.append([]);continue
 if 'WALL' in code:
  side=code[-1]; paint={'N':a.wall_torch_n,'S':a.wall_torch_s,'W':a.wall_torch_w,'E':lambda:a.mirror(a.wall_torch_w())}[side]
 masks.append(sorted(y*32+x for (x,y),ch in paint().items() if ch in a.FLAME_KEYS))
text='#pragma once\n// Exact flame coordinates from mod/make_art.py; no palette inference.\n#include <array>\nnamespace flames {\ninline constexpr std::array<unsigned char,1024> MASKS[] = {\n'
for mask in masks:
 text+='{'+','.join('1' if i in mask else '0' for i in range(1024))+'},\n'
text+='};\n}\n'
(ROOT/'src/game/flame_masks.h').write_text(text)
