"""Compare packaged content with the plugin and a clean generator run."""
from pathlib import Path
import re
import sys

from PIL import Image


def check_art(shipped, fresh):
    def names(root):
        return {p.relative_to(root) for p in root.rglob('*') if p.is_file()}

    mismatch = names(shipped) ^ names(fresh)
    if mismatch:
        raise ValueError(f'Files missing from package or generator in {shipped}: {mismatch}')
    for name in names(shipped):
        if name.suffix == '.png':
            with Image.open(shipped / name) as a, Image.open(fresh / name) as b:
                if a.size != b.size or a.convert('RGBA').tobytes() != b.convert('RGBA').tobytes():
                    raise ValueError(f'Generated pixels differ from {name}')
        elif (shipped / name).read_text() != (fresh / name).read_text():
            raise ValueError(f'Generated raw differs from {name}')


def check_codes(package):
    header = (Path(__file__).resolve().parents[1] / 'src/fixtures.h').read_text()
    codes = sorted(re.findall(r'\{\s*"(DFL_[A-Z_]+)"', header))
    icons = sorted(p.stem for p in (package / 'plugin/data/icons').glob('*.png'))
    if len(codes) != 9 or sorted(codes + ['DFL_LIGHTING']) != icons:
        raise ValueError(f'Plugin codes {codes} disagree with icons {icons}')
    for name, token in [('building', 'BUILDING_WORKSHOP'), ('entity', 'PERMITTED_BUILDING')]:
        raw = (package / f'objects/{name}_dfl.txt').read_text()
        if sorted(re.findall(r'\[' + token + r':([^\]]+)\]', raw)) != codes:
            raise ValueError(f'{token} disagrees with plugin fixtures')
    buildings = (package / 'objects/building_dfl.txt').read_text()
    extras = {'DFL_COPPER_TORCH': 'COPPER', 'DFL_IRON_TORCH': 'IRON',
              'DFL_IRON_CHANDELIER': 'IRON'}
    for entry in buildings.split('[BUILDING_WORKSHOP:')[1:]:
        code = entry.split(']', 1)[0]
        hanging = code.endswith('_CHANDELIER')
        expected = ['1:WOOD:NONE:NONE:NONE' if hanging else
                    '1:TOOL:ITEM_TOOL_DFL_TORCH:NONE:NONE']
        required = ['log' if hanging else 'torch']
        if code in extras:
            expected.append('1:BAR:NONE:INORGANIC:' + extras[code])
            required.append(extras[code].lower() + ' bar')
        tip = re.search(r'\[TOOLTIP:([^\]]+)\]', entry)
        if re.findall(r'\[BUILD_ITEM:([^\]]+)\]', entry) != expected:
            raise ValueError(f'Bad recipe for {code}')
        if not tip or any(item not in tip[1].lower() for item in required):
            raise ValueError(f'Missing tooltip ingredient for {code}')
    with Image.open(package / 'plugin/data/chandelier.png') as atlas:
        wheel = atlas.crop((0, 0, 64, 64))
        diamond = atlas.crop((64, 0, 128, 64))
        if atlas.size != (128, 64) or wheel.tobytes() == diamond.tobytes():
            raise ValueError('Expected distinct brass and iron chandelier frames')
    graphics = (package / 'graphics/graphics_dfl.txt').read_text()
    if sorted(re.findall(r':WORKSHOP_CUSTOM:([^:]+):', graphics)) != sorted(codes * 4):
        raise ValueError('Expected four graphics entries per fixture')


if __name__ == '__main__':
    package, generated = map(Path, sys.argv[1:])
    check_codes(package)
    for folder in ('objects', 'graphics'):
        check_art(package / folder, generated / 'mod' / folder)
    check_art(package / 'plugin/data', generated / 'data')
    print('Packaged fixture codes, permissions, generated raws and pixels match')
