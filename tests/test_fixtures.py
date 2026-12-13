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
    if len(codes) != 6 or codes != icons:
        raise ValueError(f'Plugin codes {codes} disagree with icons {icons}')
    for name, token in [('building', 'BUILDING_WORKSHOP'), ('entity', 'PERMITTED_BUILDING')]:
        raw = (package / f'objects/{name}_dfl.txt').read_text()
        if sorted(re.findall(r'\[' + token + r':([^\]]+)\]', raw)) != codes:
            raise ValueError(f'{token} disagrees with plugin fixtures')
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
