#!/usr/bin/env python3
"""tools/vita_bench_report.py on made-up receipts: a run of one place, then a tour of two."""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'tools'))
import vita_bench_report as report  # noqa: E402


class Log:
    def __init__(self):
        self.lines, self.ms, self.stage, self.player, self.ticks = [], 0, '', 0, 0

    def put(self, event, value):
        key = 'text' if isinstance(value, str) else 'value'
        self.lines.append(json.dumps({'ms': self.ms, 'event': event, key: value}))

    def probe(self):
        self.put('stage_name', self.stage)
        self.put('player_exists', self.player)

    def play(self, seconds, frame_us):
        """Windows of 30 frames at one speed, a probe before each."""
        for _ in range(int(seconds * 1e6 / frame_us / 30)):
            self.ms += frame_us * 30 // 1000
            self.probe()
            for event, value in (('gfx_shader_stage_compile_calls', 5), ('prof_frame_samples', 30),
                                 ('prof_interval_samples', 30), ('prof_frame_interval_us', frame_us),
                                 ('gfx_shader_stage_compile_calls', 5)):
                self.put(event, value)


def boot(log, label):
    log.ms = 0
    log.put('boot', 1)
    log.put('sequence_label', label)
    log.stage, log.player = '', 0
    log.ms = 9000
    log.put('input_script_step', 0)
    log.probe()
    log.stage, log.player = 'F_SP103', 1


log = Log()
boot(log, 'one')
log.play(30, 50000)
log.put('input_script_step', 1)
log.play(20, 40000)
boot(log, 'tour')
log.play(30, 50000)
log.put('input_script_step', 1)
log.play(20, 40000)
log.put('input_script_step', 2)
log.put('input_script_warp', 'F_SP109,0,59,-1')
log.put('input_script_step', 3)
log.play(2, 40000)   # the old place until the load
log.stage, log.player = 'F_SP109', 0
log.play(6, 100000)  # the load: no row counts it
log.player = 1
log.play(30, 25000)
log.put('input_script_step', 4)
log.play(20, 20000)
rows = [(r['label'], r['scene'], r['phase'], r['fps']) for r in report.bench(log.lines, 10.0, 30.0)]
scenes = {r[1] for r in rows}
assert len(rows) == 6 and len(scenes) == 2, rows
assert [r[0] for r in rows] == ['one'] * 2 + ['tour'] * 4, rows
assert [r[2] for r in rows] == ['idle', 'walk'] * 3, rows
assert [round(r[3]) for r in rows] == [20, 25, 20, 25, 40, 50], rows
assert rows[2][1] == rows[3][1] == rows[0][1] != rows[4][1] == rows[5][1], rows
print('bench_report_test: a run of one place and a tour of two, idle and walk apart, loads left out')
