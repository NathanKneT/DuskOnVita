#!/usr/bin/env python3
"""loading_lookups_fixture.py OUT PATCHED: what tests/loading_lookups_test.cpp needs of the pinned sources (the game's table
of actor names, Aurora's search of a path on the disc) and of the patched ones (JKRArchive's look for a mod's file)."""
import re,subprocess,sys
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
GAME=ROOT/'external/dusklight';AURORA=GAME/'extern/aurora'

def pristine(repo,name):return subprocess.check_output(['git','-C',str(repo),'show','HEAD:'+name],text=True)
def function(source,signature):
    start=source.index(signature);return source[start:source.index('\n}',start)+3]

stage=pristine(GAME,'src/d/d_stage.cpp')
table=stage[stage.index('static dStage_objectNameInf l_objectName[] = {'):]
names=re.findall(r'OBJNAME\("([^"]*)"',table[:table.index('\n};')])
if len(names)<900:raise SystemExit('The table of actor names has changed; look at it again')
dvd=pristine(AURORA,'lib/dolphin/dvd/dvd.cpp');fst=pristine(AURORA,'lib/dolphin/dvd/fst.cpp')
out=Path(sys.argv[1])
(out/'loading_names.inc').write_text('\n'.join('{"%s",%d},'%(n,i) for i,n in enumerate(names))+'\n')
(out/'loading_paths.inc').write_text(
    'namespace impl {\n'+function(fst,'bool nameEqualsIgnoreCase(const std::string_view lhs')+'\n}\n'+
    function(dvd,'FstIndex findInDir(').replace('nameEqualsIgnoreCase(s_fstEntries[i].name, name, nameLen)',
                                                'impl::nameEqualsIgnoreCase(s_fstEntries[i].name, std::string_view(name, nameLen))')+'\n'+
    function(dvd,'s32 DVDConvertPathToEntrynum('))
# JKRArchive::getOverlayPath as the game has it, and as the build compiles it, each with its own fields.
signature='bool JKRArchive::getOverlayPath(';source='libs/JSystem/src/JKernel/JKRArchivePri.cpp'
patched=Path(sys.argv[2]);header=(patched/'libs/JSystem/include/JSystem/JKernel/JKRArchive.h').read_text()
fields=header[header.index('    mutable std::string mArcOverlaysPath;'):header.index('    bool buildArcOverlaysPath() const;')]
if 'mArcOverlaysAsked' not in fields:raise SystemExit('The fields of patches/dusklight/0105 have moved; look at it again')
for name,text in (('was',pristine(GAME,source)),('now',(patched/source).read_text())):
    (out/('loading_overlay_%s.inc'%name)).write_text(function(text,signature))
(out/'loading_overlay_fields.inc').write_text(fields)
print('loading lookups fixture: %d actor names'%len(names))
