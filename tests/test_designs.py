"""Check authored geometry and reproducibility of the compiled art payload."""
from pathlib import Path
import sys
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'mod'))
import make_designs as d

header = ROOT / 'src/game/torch_designs.h'
before = header.read_bytes()
d.generate()
assert header.read_bytes() == before, 'Regenerate torch_designs.h'
for direction in range(5):
    silhouettes = []
    for colour in d.COLOURS:
        for burning in (False, True):
            assert all(0 <= x < 32 and 0 <= y < 32
                       for x, y in d.pixels(colour, direction, burning))
        image = d.rgba(colour, direction, False)
        silhouettes.append(bytes(bool(a) for a in image.getchannel('A').tobytes()))
    assert len(set(silhouettes)) == 7, 'Unlit designs must differ in shape'
# Every unlit wall version is one piece that reaches its wall.
for direction, on_wall in ((1, lambda x, y: y == 0), (2, lambda x, y: y == 31),
                           (3, lambda x, y: x == 31), (4, lambda x, y: x == 0)):
    for colour in d.COLOURS:
        left = set(d.pixels(colour, direction, False))
        todo = [q for q in left if on_wall(*q)]
        assert todo, (colour, direction, 'no wall plate')
        left -= set(todo)
        while todo:
            x, y = todo.pop()
            near = {(x+i, y+j) for i in (-1, 0, 1) for j in (-1, 0, 1)} & left
            left -= near
            todo += near
        assert not left, (colour, direction, 'floating pixels', sorted(left)[:8])
print('Design geometry, unlit silhouettes and generated payload passed')
