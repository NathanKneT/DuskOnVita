#!/usr/bin/env python3
"""The game's minimap sources as the Vita build compiles them, for tests/map_key_test.cpp.

Copies three files from external/dusklight and applies, in order, the parts of
patches/dusklight/*.patch that touch them.
"""
import argparse
import re
import shutil
import subprocess
from pathlib import Path

FILES = ['src/d/d_map.cpp', 'src/d/d_map_path.cpp', 'src/d/d_map_path_dmap.cpp']


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output-dir', type=Path, required=True)
    out = parser.parse_args().output_dir
    repo = Path(__file__).resolve().parents[1]
    for name in FILES:
        (out / name).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(repo / 'external/dusklight' / name, out / name)
    applied = []
    for patch in sorted((repo / 'patches/dusklight').glob('*.patch')):
        parts = re.split(r'(?m)^(?=--- (?:a/|/dev/null))', patch.read_bytes().decode())
        keep = [p for p in parts if any(re.match(r'--- \S+[^\n]*\n\+\+\+ b/' + re.escape(name) + r'\s', p) for name in FILES)]
        if keep:
            subprocess.run(['patch', '-s', '-p1', '-F0', '-d', str(out)], input=''.join(keep).encode(), check=True)
            applied.append(patch.name[:4])
    # The switch's marks and the map-data count, or the test would only compare full passes.
    source = (out / FILES[1]).read_text() + (out / FILES[2]).read_text()
    assert 'twv_vita_map_cache_mark' in source and 'twv_vita_map_data' in source
    print('map_key_test_fixture: patches ' + ' '.join(applied))


if __name__ == '__main__':
    main()
