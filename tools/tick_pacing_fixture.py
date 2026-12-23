#!/usr/bin/env python3
"""tick_pacing_fixture.py OUT PATCHED: the waits of the game's main loop as the build compiles them, for
tests/tick_pacing_test.cpp: the end of the loop (m_Do_main.cpp), JFramework's wait and the painter's use of it."""
import sys
from pathlib import Path

out, patched = Path(sys.argv[1]), Path(sys.argv[2])


def cut(source, first, last):
    """From the line that starts with FIRST up to, not with, LAST."""
    if source.count(first) != 1:
        raise SystemExit(f'{first!r} is there {source.count(first)} times; look at the main loop again')
    start = source.index(first)
    return source[start:source.index(last, start)]


loop = (patched / 'src/m_Do/m_Do_main.cpp').read_text()
(out / 'tick_pacing_loop.inc').write_text(cut(loop, '        static Limiter main_loop_limiter;\n', '        TWV_LOOP_MARK(31);\n'))
display = (patched / 'libs/JSystem/src/JFramework/JFWDisplay.cpp').read_text()
(out / 'tick_pacing_wait.inc').write_text(cut(display, '#if TARGET_PC\nconstexpr auto FRAME_PERIOD', '\nDUSK_GAME_DATA'))
render = cut(display, 'void JFWDisplay::beginRender() {\n', '\n}\n')
(out / 'tick_pacing_painter.inc').write_text(cut(render, '#if TARGET_VITA\n', '    JUTVideo::getManager()->waitRetraceIfNeed();\n'))
