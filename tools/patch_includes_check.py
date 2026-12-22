#!/usr/bin/env python3
"""patch_includes_check.py: a file of the game that a patch makes include a header of the port ("runtime/...") needs
platform/vita among its include folders, one property per file in cmake/. The tests of this folder give it to every
file, so only the Vita build would notice."""
import re,sys
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
GAME=ROOT/'external/dusklight'
FOLDER='INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita"'

given=set()
for file in (ROOT/'cmake').glob('*.cmake'):
    for block in re.findall(r'set_property\(SOURCE(.*?)\n?\)',file.read_text(),re.S):
        if FOLDER in block:given|=set(re.findall(r'\$\{DUSK_ROOT\}/([^"\s]+)',block))
needed={}
for patch in sorted((ROOT/'patches/dusklight').glob('*.patch')):
    path=''
    for line in patch.read_text().split('\n'):
        if line.startswith('+++ '):path=line[4:].split('\t')[0].strip().removeprefix('b/')
        elif re.match(r'\+\s*#include "runtime/',line):needed.setdefault(path,patch.name)
missing=[]
for path,patch in needed.items():
    files=[path]
    if not path.endswith('.cpp'): # an included file: whoever includes it
        name=re.compile(r'#include "[^"]*\b'+re.escape(Path(path).name)+'"')
        files=[str(f.relative_to(GAME)) for d in ('src','libs') for f in (GAME/d).rglob('*.cpp') if name.search(f.read_text(errors='replace'))]
    missing+=['%s (%s)'%(f,patch) for f in files if f not in given]
if missing:sys.exit('platform/vita is missing among the include folders of: '+', '.join(missing))
print('patch includes: %d game files read a header of the port, all have its folder'%len(needed))
