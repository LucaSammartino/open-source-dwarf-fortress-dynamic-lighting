"""Compare packaged content with the plugin and a clean generator run."""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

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


def check_codes(mod_dir, data_dir):
    header = (Path(__file__).resolve().parents[1] / 'src/fixtures.h').read_text()
    # The panel adds colours without adding construction raws or runtime files.
    enum = re.search(r'enum class Colour \{([^}]+)', header)[1]
    expected = dict(Amber=0, Green=1, Blue=2, Red=3, WarmWhite=4, Yellow=5, Cyan=6, Purple=7, White=8)
    assert {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', enum)} == expected
    metals = re.search(r'METALS\[\] = \{([^}]+)', header)[1]
    assert re.findall(r'"([^" ]*)"', metals) == ['', 'COPPER', 'IRON', 'TIN', '', 'GOLD', 'ZINC', 'NICKEL', 'SILVER']
    codes = sorted(re.findall(r'\{\s*"(DFL_[A-Z_]+)"', header))
    icons = sorted(p.stem for p in (data_dir / 'icons').glob('*.png'))
    if len(codes) != 24 or sorted(codes + ['DFL_LIGHTING']) != icons:
        raise ValueError(f'Plugin codes {codes} disagree with icons {icons}')
    for name, token in [('building', 'BUILDING_WORKSHOP'), ('entity', 'PERMITTED_BUILDING')]:
        raw = (mod_dir / f'objects/{name}_dfl.txt').read_text()
        if sorted(re.findall(r'\[' + token + r':([^\]]+)\]', raw)) != codes:
            raise ValueError(f'{token} disagrees with plugin fixtures')
    buildings = (mod_dir / 'objects/building_dfl.txt').read_text()
    extras = {'DFL_IRON_CHANDELIER': 'IRON', 'DFL_LANTERN': 'IRON'}
    walls = {}
    for metal, colour in [('COPPER', 'Green'), ('IRON', 'Blue'), ('TIN', 'Red')]:
        extras[f'DFL_{metal}_TORCH'] = metal
        for side in ('north', 'south', 'east', 'west'):
            code = f'DFL_{metal}_WALL_TORCH_{side[0].upper()}'
            walls[code] = (side, colour)
            extras[code] = metal
    wood = {'DFL_STAND_TORCH', 'DFL_CHANDELIER', 'DFL_CAMPFIRE', *('DFL_WALL_TORCH_' + d for d in 'NSEW')}
    if set(codes) != wood | extras.keys():
        raise ValueError('Missing legacy or coloured fixtures')
    pixels = {}
    for code in icons:
        with Image.open(data_dir / f'icons/{code}.png') as icon:
            data = icon.convert('RGBA').tobytes()
            if icon.size != (32, 32) or not icon.getbbox() or data in pixels.values():
                raise ValueError(f'Invalid or duplicate icon for {code}')
            pixels[code] = data
    for entry in buildings.split('[BUILDING_WORKSHOP:')[1:]:
        code = entry.split(']', 1)[0]
        uses_log = code.endswith('_CHANDELIER') or code == 'DFL_CAMPFIRE'
        expected = ['1:WOOD:NONE:NONE:NONE' if uses_log else
                    '1:TOOL:ITEM_TOOL_DFL_TORCH:NONE:NONE']
        required = ['log' if uses_log else 'torch']
        if code in extras:
            expected.append('1:BAR:NONE:INORGANIC:' + extras[code])
            required.append(extras[code].lower() + ' bar')
        if code in walls:
            side, colour = walls[code]
            required.extend([colour.lower(), 'wall to the ' + side])
            if f'[NAME:{colour} Wall Torch ({side[0].upper()})]' not in entry:
                raise ValueError(f'Wrong wall label for {code}')
        tip = re.search(r'\[TOOLTIP:([^\]]+)\]', entry)
        if re.findall(r'\[BUILD_ITEM:([^\]]+)\]', entry) != expected:
            raise ValueError(f'Bad recipe for {code}')
        if not tip or any(item not in tip[1].lower() for item in required):
            raise ValueError(f'Missing tooltip ingredient for {code}')
    with Image.open(data_dir / 'chandelier.png') as atlas:
        wheel = atlas.crop((0, 0, 64, 64))
        diamond = atlas.crop((64, 0, 128, 64))
        if atlas.size != (128, 64) or wheel.tobytes() == diamond.tobytes():
            raise ValueError('Expected distinct brass and iron chandelier frames')
    graphics = (mod_dir / 'graphics/graphics_dfl.txt').read_text()
    if sorted(re.findall(r':WORKSHOP_CUSTOM:([^:]+):', graphics)) != sorted(codes * 4):
        raise ValueError('Expected four graphics entries per fixture')
    with Image.open(mod_dir / 'graphics/images/dfl_fixtures.png') as sheet:
        for code in codes:
            if code.endswith('_CHANDELIER'):
                continue
            built = re.search(rf'\[TILE_GRAPHICS:DFL_FIXTURES:(\d+):2:WORKSHOP_CUSTOM:{code}:1:0:1\]', graphics)
            if not built:
                raise ValueError(f'Missing built sprite for {code}')
            x = int(built[1]) * 32
            if sheet.crop((x, 64, x + 32, 96)).convert('RGBA').tobytes() != pixels[code]:
                raise ValueError(f'Built sprite and icon disagree for {code}')


if __name__ == '__main__':
    if len(sys.argv) == 1:
        root = Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as tmp:
            fresh = Path(tmp)
            (fresh / 'mod').mkdir()
            shutil.copy2(root / 'mod/make_art.py', fresh / 'mod/make_art.py')
            subprocess.run([sys.executable, '-B', str(fresh / 'mod/make_art.py')], check=True)
            check_codes(root / 'mod', root / 'data')
            for folder in ('objects', 'graphics'):
                check_art(root / 'mod' / folder, fresh / 'mod' / folder)
            check_art(root / 'data', fresh / 'data')
    else:
        package, generated = map(Path, sys.argv[1:])
        check_codes(package, package / 'plugin/data')
        for folder in ('objects', 'graphics'):
            check_art(package / folder, generated / 'mod' / folder)
        check_art(package / 'plugin/data', generated / 'data')
    print('Packaged fixture codes, permissions, generated raws and pixels match')
