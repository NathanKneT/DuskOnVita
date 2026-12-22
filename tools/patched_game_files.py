#!/usr/bin/env python3
"""patched_game_files.py REPO TREE PATH...

For the tests that compile the game's own files. Copies these files and folders of external/dusklight into
TREE, applies what the patches of patches/dusklight, patches/aurora and patches/borealis change in them, in
the build's order (a PATH that only a patch creates is fine), and prints the options such a file is compiled
with: the game's definitions, TREE's folders before the original ones."""
import re
import shutil
import subprocess
import sys
from pathlib import Path

DEFINITIONS = """-DAURORA -DAURORA_ENABLE_GX -DAVOID_UB=1 -DDUSK_BUILDING_GAME=1 -DDUSK_HAS_FUNCHOOK=0
 -DDUSK_HAS_PREPATCH=0 -DMTX_USE_PS=1 -DPARTIAL_DEBUG=1 -DTARGET_PC=1 -DTARGET_VITA=1 -DVERSION=0
 -DWIDESCREEN_SUPPORT=1 -DDEBUG_DEFINED=0 -DNDEBUG_DEFINED=1"""

repo, tree, paths = Path(sys.argv[1]), Path(sys.argv[2]), [p.rstrip('/') for p in sys.argv[3:]]
game = repo / 'external/dusklight'
for path in paths:
    if (game / path).is_dir():
        shutil.copytree(game / path, tree / path, dirs_exist_ok=True)
    elif (game / path).exists():
        (tree / path).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(game / path, tree / path)
for module, folder in (('dusklight', ''), ('aurora', 'extern/aurora/'), ('borealis', 'extern/borealis/')):
    for patch in sorted((repo / 'patches' / module).glob('*.patch')):
        kept = ''
        for part in re.split(r'(?m)^(?=--- (?:a/|/dev/null))', patch.read_text()):
            name = re.match(r'--- \S+[^\n]*\n\+\+\+ b/(\S+)', part)
            file = folder + name.group(1) if name else ''
            if name and any(file == path or file.startswith(path + '/') for path in paths):
                kept += part
        if kept:
            (tree / folder).mkdir(parents=True, exist_ok=True)
            subprocess.run(['patch', '-s', '-p1', '--no-backup-if-mismatch', '-d', str(tree / folder)], input=kept,
                           text=True, check=True)
for path in paths:
    if not (tree / path).exists():
        sys.exit(f'patched_game_files.py: neither the game nor a patch has {path}')

folders = [repo / 'platform/vita', repo / 'tests/fake_game', repo / 'tests/fake_neon', repo / 'tests/fake_aurora']
for base in (tree, game):
    folders += [base / 'include', base / 'libs/JSystem/include', base / 'extern/aurora/include/dolphin',
                base / 'extern/aurora/include', base / 'src']
folders += [game / 'assets/GZ2E01', game / 'sdk/include', game / 'extern', game / 'libs/freeverb/include', game / 'libs']
print('-g -w -fsigned-char -fno-strict-aliasing -ffunction-sections -fdata-sections', *DEFINITIONS.split(),
      *(f'-I {folder}' for folder in folders))
