#!/usr/bin/env python3
"""tools/vita_bench_report.py on made-up receipts, in the order the console writes them (runtime/scene_probe.cpp):
a run of one place, then a tour with the cases of the console's own tours."""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'tools'))
import vita_bench_report as report  # noqa: E402


class Log:
    def __init__(self):
        self.lines, self.ms, self.where, self.player = [], 0, ('', 0), 0
        self.compiles, self.worst = 0, 0

    def put(self, event, value):
        key = 'text' if isinstance(value, str) else 'value'
        self.lines.append(json.dumps({'ms': self.ms, 'event': event, key: value}))

    def boot(self, label):
        self.ms, self.where, self.player, self.compiles, self.worst = 0, ('', 0), 0, 0, 0
        self.put('boot', 1)
        self.put('sequence_label', label)
        self.ms = 9000
        self.put('input_script_step', 0)
        self.probe()

    def probe(self):
        self.put('runtime_frames', self.ms // 30)
        self.put('stage_name', self.where[0])
        self.put('stage_room', self.where[1])
        self.put('stage_point', 0)
        self.put('stage_layer', -1)
        self.put('player_exists', self.player)
        if self.player:
            self.put('player_state', f'pos=0,0,0 rot=0,0,0 room={self.where[1]}')

    def play(self, seconds, frame_us, player=1):
        """Windows of 30 frames at one speed, a probe before each."""
        self.player = player
        for _ in range(int(seconds * 1e6 / frame_us / 30)):
            self.ms += frame_us * 30 // 1000
            self.probe()
            for event, value in (('gfx_shader_stage_compile_calls', 5), ('prof_frame_samples', 30),
                                 ('prof_interval_samples', 30), ('prof_frame_interval_us', frame_us),
                                 ('gfx_shader_stage_compile_calls', 5), ('gfx_shader_play_slow_compiles', self.compiles),
                                 ('gfx_shader_play_compile_max_us', self.worst)):
                self.put(event, value)

    def step(self, number):
        self.ms += 5  # after the last window's report
        self.put('input_script_step', number)

    def warp(self, text, load=True):
        self.put('input_script_warp', text)
        self.play(1, 40000)  # the old place until the load
        self.where = (text.split(',')[0], int(text.split(',')[1]))
        if load:
            self.play(6, 100000, 0)  # the load: no row counts it


def rows_of(log):
    notes = []
    rows = report.bench(log.lines, 10.0, 30.0, notes)
    report.markdown(rows, notes)
    return [(r['label'], r['place'], r['phase'], round(r['fps'])) for r in rows], notes, rows


# One place: Link stands still, then walks from the script's first step.
log = Log()
log.boot('one')
log.where = ('F_SP103', 0)
log.play(30, 50000)
log.step(1)
log.play(20, 40000)
rows, notes, _ = rows_of(log)
assert rows == [('one', None, 'idle', 20), ('one', None, 'walk', 25)] and not notes, (rows, notes)

# A tour. Its first warp comes before Link is there, so the start place is never seen.
log = Log()
log.boot('tour')
log.warp('F_SP103,0,23,-1')
log.compiles, log.worst = 7, 900000
log.play(30, 50000)
log.step(2)
log.play(20, 40000)
# The walk of the next place ends in another one, longer than the place itself. Two compiles, none the worst.
log.warp('F_SP104,1,0,-1')
log.play(20, 25000)
log.step(4)
log.compiles = 9
log.play(9, 20000)
log.where = ('F_SP103', 1)
log.play(60, 10000)
# Asked for and never loaded: the place before goes on, here one that nobody asked for.
log.put('input_script_warp', 'D_SB10,0,0,-1')
log.play(20, 10000)
# A load that no probe saw; a compile worse than all the ones before.
log.warp('F_SP121,3,0,-1', load=False)
log.compiles, log.worst = 10, 1500000
log.play(20, 30000)
# The same stage in another room, left at once for the same place again.
log.warp('F_SP121,4,0,-1')
log.play(3, 40000)
log.warp('F_SP121,4,0,-1')
log.step(9)
log.play(30, 33333)
rows, notes, full = rows_of(log)
assert rows == [('tour', 'F_SP103,0,23,-1', 'idle', 20), ('tour', 'F_SP103,0,23,-1', 'walk', 25),
                ('tour', 'F_SP104,1,0,-1', 'idle', 40), ('tour', 'F_SP104,1,0,-1', 'walk', 50),
                ('tour', 'F_SP121,3,0,-1', 'idle', 33), ('tour', 'F_SP121,4,0,-1', 'idle', 30)], rows
assert [n.split(':')[0] for n in notes] == ['tour F_SP104,1,0,-1', 'tour F_SP121,4,0,-1', 'D_SB10,0,0,-1'], notes
assert 'walked to F_SP103,1' in notes[0] and 'no steady window' in notes[1] and 'never reached' in notes[2], notes
assert [(r['compiles'], r['compile_max_ms']) for r in full] == [(7, 900.0)] * 2 + [(2, 0.0)] * 2 + [
    (1, 1500.0), (0, 0.0)], [(r['compiles'], r['compile_max_ms']) for r in full]
# Its rows end with the request, not with the load after it: the seconds of F_SP103 before its warp are at 50 ms.
assert [r['windows'] for r in full][:2] == [13, 16], [r['windows'] for r in full]

# A tour that starts in a place of its own, from a build that did not write the room.
log = Log()
log.boot('start')
log.where = ('F_SP103', 0)
log.play(40, 50000)
log.warp('F_SP109,0,59,-1')
log.play(40, 40000)
log.lines = [line for line in log.lines if '"stage_room"' not in line]
rows, notes, _ = rows_of(log)
assert rows == [('start', 'start', 'idle', 20), ('start', 'start', 'walk', 20),
                ('start', 'F_SP109,0,59,-1', 'idle', 25), ('start', 'F_SP109,0,59,-1', 'walk', 25)] and not notes, (rows, notes)

# No probe saw the load, and Link is away for two seconds later on (a fall): the place still begins where it did.
log = Log()
log.boot('fall')
log.where = ('F_SP103', 0)
log.play(20, 50000)
log.warp('F_SP121,3,0,-1', load=False)
log.play(40, 40000)
log.play(2, 40000, 0)
log.play(15, 20000)
rows, notes, _ = rows_of(log)
assert rows == [('fall', 'start', 'idle', 20), ('fall', 'F_SP121,3,0,-1', 'idle', 25),
                ('fall', 'F_SP121,3,0,-1', 'walk', 40)] and not notes, (rows, notes)
print('bench_report_test: one place, and tours with walks into other places, lost requests and unseen loads')
