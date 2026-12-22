#!/usr/bin/env python3
"""Bench v2 report: per run and phase (idle, walk), where the frame goes and what limits it.

    tools/vita_bench_report.py runtime.jsonl [--walk-start 30] [--settle 10] [--markdown out.md]
                               [--actors] [--painter] [--json rows.json]

Built on vita_run_report.py: a run is one boot; steady windows are its 30-frame profile reports with
the player present, --settle seconds after the player first appeared, and no shader stage compiled
in the window (compiles are counted apart). Bench v2 runs stand still, then follow a scripted walk:
"idle" is [settle, walk start), "walk" is [walk start, end). The walk starts at the input script's
first step-1 receipt (input_script_step = 1); without one, --walk-start seconds after the player.
A script that goes on to other places ("warp") gives one idle and one walk row per place, named by
what the script asked for: there the walk starts at the first step after Link has appeared. A place
ends at the next warp, or when Link's walk takes him to another one through a loading zone; a place
without a row is named under the table, with the reason.

Verdict per phase, from per-frame means (ms):
- main thread = game execute + painter, minus the wait for the GX worker when the frame overlap is on
  (its settle sits inside execute; with the overlap off the wait is the frame-end drain, outside both)
  and minus the game's frame limiter sleeping inside the painter (JFWDisplay::beginRender, pacing);
- GX worker = FIFO processing; GPU = busy time (only with --vita-gxm-gpu-timing=on).
The limit is the largest of the three; if even that one is under 75 % of the frame time, the frame is
lost to synchronisation or pacing rather than to one thread's work. Shader compiles in play are
reported per run (they are excluded from the steady windows). Nothing is estimated.
"""
import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import vita_run_report as rr  # noqa: E402

TICK_PARTS = {'prof_tick_execute_inclusive_us': 'actors_execute', 'prof_tick_draw_inclusive_us': 'actors_draw',
              'prof_tick_shadow_collect_us': 'shadow_collect', 'prof_tick_particle3d_us': 'particles',
              'prof_tick_demo_us': 'cutscene'}
BUSY_SHARE = 0.75


def overlap_on(switch_text):
    """frame_overlap_requested receipt text -> whether the next tick ran during the last frame's drawing."""
    return switch_text in ('on', 'default on (play profile)')


def main_work(costs, overlap):
    """Main thread work per frame (ms): execute + painter, less the settle wait inside execute (overlap)
    and the frame limiter's sleep inside the painter (builds before the painter profile lack it)."""
    work = costs.get('exec_ms', 0.0) + costs.get('painter_ms', 0.0) - costs.get('painter_sleep_ms', 0.0)
    return max(0.0, work - (costs.get('gx_wait_ms', 0.0) if overlap else 0.0))


def verdict(costs, fps, overlap=False):
    """(limit, busiest ms, frame ms) from a phase's per-frame costs and FPS."""
    if not fps:
        return 'no frames', 0.0, 0.0
    frame = 1000.0 / fps
    parts = {'main thread': main_work(costs, overlap), 'GX worker': costs.get('fifo_ms', 0.0)}
    if costs.get('gpu_busy_ms') is not None:
        parts['GPU'] = costs['gpu_busy_ms']
    name, busiest = max(parts.items(), key=lambda kv: kv[1])
    if busiest < BUSY_SHARE * frame:
        return f'sync/pacing (busiest: {name})', busiest, frame
    return name, busiest, frame


def tick_parts(boot, t0, t1):
    """Mean per-frame update parts (ms) over the profile windows whose report time is in [t0, t1)."""
    sums, windows, current = {}, 0, None
    for _, r in boot['records']:
        name, ms = r.get('event'), r.get('ms', 0)
        if name == 'prof_frame_samples':
            current = t0 <= ms < t1
            windows += bool(current)
        elif current and name in TICK_PARTS and isinstance(r.get('value'), (int, float)):
            sums[TICK_PARTS[name]] = sums.get(TICK_PARTS[name], 0) + r['value']
    return {k: round(v / windows / 1000.0, 2) for k, v in sums.items()} if windows else {}


ACTPROF_COUNTS = ('frames', 'frames_0tick', 'frames_1tick', 'frames_2tick', 'ticks_final', 'ticks_nonfinal',
                  'tick_final_exec_us', 'tick_final_draw_us', 'tick_nonfinal_exec_us', 'tick_nonfinal_draw_us',
                  'present_us', 'actor_frames', 'actor_ticks', 'actor_exec_us', 'actor_draw_us',
                  'nonactor_draw_self_us', 'handler_exec_us', 'handler_draw_us', 'drew', 'culled_frustum',
                  'culled_far', 'skipped', 'j3d_frames', 'j3d_ticks', 'j3d_exec_us', 'j3d_draw_final_us',
                  'j3d_draw_final_ticks', 'j3d_draw_nonfinal_us', 'j3d_draw_nonfinal_ticks', 'painter_frames',
                  'painter_us', 'painter_j3d_us', 'painter_j3d_calls', 'reads',
                  # Hidden steps (ticks another tick follows before the paint), actor frames only.
                  'actor_hidden_ticks', 'handler_draw_hidden_us', 'actor_draw_hidden_us',
                  'nonactor_draw_self_hidden_us')
J3D_PARTS = ('calc', 'material', 'diff', 'entry', 'view')


def hidden_split(total, types, top=6):
    """The draw handler in hidden steps (actor frames), ms per hidden tick; None without any."""
    ht = total['actor_hidden_ticks']
    if not ht:
        return None
    shown = max(1, total['actor_ticks'] - ht)
    ms = lambda v, n: round(v / n / 1000.0, 3)
    ranked = sorted(types.items(), key=lambda kv: -kv[1]['dh'])[:top]
    return {'ticks': ht, 'handler_ms': ms(total['handler_draw_hidden_us'], ht),
            'inside_ms': ms(total['actor_draw_hidden_us'], ht),
            'nonactor_ms': ms(total['nonactor_draw_self_hidden_us'], ht),
            'shown_handler_ms': ms(total['handler_draw_us'] - total['handler_draw_hidden_us'], shown),
            'shown_inside_ms': ms(total['actor_draw_us'] - total['actor_draw_hidden_us'], shown),
            'types': [{'name': n, 'ms': ms(t['dh'], ht)} for (n, _), t in ranked if t['dh']]}
DIST_BINS = ('<1000', '1000-3000', '3000-6000', '>=6000')


def _fields(text):
    return dict(kv.split('=', 1) for kv in text.split(';') if '=' in kv)


def _ints(text):
    return [int(v) for v in text.split(',')]


def actor_profile(boot, t0, t1):
    """Main-thread actor profile windows (runtime/actor_profile.cpp) reported in [t0, t1) ms, summed.

    Per actor frame (one frame in eight): execute and draw time per process profile (top 12 per window,
    so a type outside a window's top 12 is missing from that window), culling and the camera-distance
    histogram of actors that drew. Per J3D frame (another one in eight): J3DModel part time by where it
    ran. Every frame: each tick's execute and draw handler time, final tick vs earlier ticks of the frame.
    Returns None without windows."""
    total = {k: 0 for k in ACTPROF_COUNTS}
    types, dist_n, dist_us = {}, [0] * 4, [0] * 4
    parts = {}
    windows, current, clock_ns = 0, False, None
    for _, r in boot['records']:
        name, ms = r.get('event', ''), r.get('ms', 0)
        if not name.startswith('actprof_'):
            continue
        key = name[len('actprof_'):]
        if key == 'window':
            current = t0 <= ms < t1
            windows += bool(current)
            continue
        if not current:
            continue
        if key in total and isinstance(r.get('value'), (int, float)):
            total[key] += r['value']
        elif key == 'clock_ns':
            clock_ns = r.get('value')
        elif key == 'type' and 'text' in r:
            f = _fields(r['text'])
            t = types.setdefault((f['n'], int(f['p'])), {k: 0 for k in ('ex', 'dw', 'ce', 'cd', 'cf', 'cr', 'cs', 'dh')})
            for k in ('ex', 'dw', 'ce', 'cd', 'cf', 'cr', 'cs', 'dh'):
                t[k] += int(f.get(k, 0))
            t['actor'] = f.get('a') == '1'
        elif key == 'dist' and 'text' in r:
            f = _fields(r['text'])
            dist_n = [a + b for a, b in zip(dist_n, _ints(f['n']))]
            dist_us = [a + b for a, b in zip(dist_us, _ints(f['us']))]
        elif key == 'j3d' and 'text' in r:
            f = _fields(r['text'])
            p = parts.setdefault(f['w'], {'us': [0] * 5, 'n': [0] * 5})
            p['us'] = [a + b for a, b in zip(p['us'], _ints(f['us']))]
            p['n'] = [a + b for a, b in zip(p['n'], _ints(f['n']))]
    if not windows:
        return None

    def per(v, n):
        return round(v / n / 1000.0, 3) if n else None

    def per_tick(v):
        return round(v / total['actor_ticks'], 1) if total['actor_ticks'] else None

    af, jf = total['actor_frames'], total['j3d_frames']
    ranked = sorted(types.items(), key=lambda kv: -(kv[1]['ex'] + kv[1]['dw']))
    out = {
        'windows': windows, 'frames': total['frames'], 'clock_ns': clock_ns,
        'frames_by_ticks': [total['frames_0tick'], total['frames_1tick'], total['frames_2tick']],
        # Every frame: ms per tick.
        'tick_final_exec_ms': per(total['tick_final_exec_us'], total['ticks_final']),
        'tick_final_draw_ms': per(total['tick_final_draw_us'], total['ticks_final']),
        'tick_nonfinal_exec_ms': per(total['tick_nonfinal_exec_us'], total['ticks_nonfinal']),
        'tick_nonfinal_draw_ms': per(total['tick_nonfinal_draw_us'], total['ticks_nonfinal']),
        'present_ms': per(total['present_us'], total['frames']),
        # Actor frames: ms per sampled frame.
        'actor_frames': af, 'actor_ticks': total['actor_ticks'],
        'exec_ms': per(total['actor_exec_us'], af), 'draw_ms': per(total['actor_draw_us'], af),
        'handler_exec_ms': per(total['handler_exec_us'], af), 'handler_draw_ms': per(total['handler_draw_us'], af),
        'nonactor_draw_self_ms': per(total['nonactor_draw_self_us'], af),
        # Hidden steps of actor frames: ms per hidden tick (handler, inside draw methods, non-actor self)
        # and the same per shown tick.
        'hidden': hidden_split(total, types),
        'per_tick': {k: per_tick(total[k]) for k in ('drew', 'culled_frustum', 'culled_far', 'skipped')},
        'types': [{'name': n, 'profile': p, 'actor': t.get('actor', False),
                   'exec_ms': per(t['ex'], af), 'draw_ms': per(t['dw'], af),
                   'executed_per_tick': per_tick(t['ce']), 'drew_per_tick': per_tick(t['cd']),
                   'culled_frustum': t['cf'], 'culled_far': t['cr'], 'skipped': t['cs']}
                  for (n, p), t in ranked],
        'distance': [{'bin': b, 'drew_per_tick': per_tick(n), 'draw_ms': per(us, af)}
                     for b, n, us in zip(DIST_BINS, dist_n, dist_us)],
        # J3D frames: ms per sampled frame by where the part ran.
        'j3d_frames': jf, 'j3d_ticks': total['j3d_ticks'],
        'j3d_exec_ms': per(total['j3d_exec_us'], jf),
        'j3d_draw_final_ms': per(total['j3d_draw_final_us'], total['j3d_draw_final_ticks']),
        'j3d_draw_nonfinal_ms': per(total['j3d_draw_nonfinal_us'], total['j3d_draw_nonfinal_ticks']),
        'j3d_draw_final_ticks': total['j3d_draw_final_ticks'],
        'j3d_draw_nonfinal_ticks': total['j3d_draw_nonfinal_ticks'],
        'j3d': {w: {'ms': dict(zip(J3D_PARTS, (per(u, jf) for u in p['us']))),
                    'calls': dict(zip(J3D_PARTS, (round(c / jf, 1) if jf else None for c in p['n'])))}
                for w, p in parts.items()},
        'painter_ms': per(total['painter_us'], total['painter_frames']),
        'painter_j3d_ms': per(total['painter_j3d_us'], total['painter_frames']),
        'reads_per_frame': round(total['reads'] / (af + jf), 1) if af + jf else None,
    }
    # Draw-phase J3D per tick (the frame's final tick vs earlier ticks), not per frame.
    for w, ticks in (('draw_final', total['j3d_draw_final_ticks']),
                     ('draw_nonfinal', total['j3d_draw_nonfinal_ticks'])):
        if w in parts:
            out['j3d'][w]['ms_per_tick'] = dict(zip(J3D_PARTS, (per(u, ticks) for u in parts[w]['us'])))
    return out


PAINTPROF_COUNTS = ('frames', 'sampled_frames', 'painter_us', 'sleep_us', 'sleep_calls', 'publish_us',
                    'publish_calls', 'finish_us', 'finish_calls', 'static_dl_us', 'static_dl_calls', 'dl_us',
                    'dl_calls', 'reads')
# Painter sections (runtime/painter_profile_stats.hpp names) by subsystem, for the report's groups.
PAINTER_GROUPS = (
    ('sky', ('sky_opa', 'sky_xlu')),
    ('BG lists', ('bg_opa', 'bg_opa_dark', 'middle_opa', 'bg_xlu', 'bg_xlu_dark')),
    ('object lists', ('opa', 'opa_dark', 'opa_packet', 'xlu', 'xlu_dark')),
    ('other J3D lists', ('opa_invisible', 'xlu_invisible', 'zxlu', 'filter', 'ind_screen', 'xlu_2dscreen',
                         'opa_3dlast')),
    ('shadows', ('image_shadow', 'shadow')),
    ('particles 3D', ('pa_fog_pri0_b', 'pa_normal_pri0_b', 'pa_fog_pri0_a', 'pa_normal_pri0_a', 'pa_fog_pri4',
                      'pa_projection', 'pa_fog_pri1', 'pa_normal', 'pa_fog_pri2', 'pa_fog', 'pa_fog_pri3', 'pa_p1',
                      'pa_darkworld', 'pa_screen')),
    ('particles 2D', ('pa_2dgame', 'pa_2dback', 'pa_2dmenu_back', 'pa_2dfore', 'pa_2dmenu_fore')),
    ('2D lists', ('copy2d', '2d_opa', '2d_opa_top', '2d_xlu')),
    ('light, GX init, wipe', ('set_light', 'j3d_init', 'calc_wipe')),
    ('other (render begin/end, motion blur, depth, captures, bloom, fade, item 3D, GX calls; limiter sleep apart)',
     ('other',)),
)


def painter_profile(boot, t0, t1):
    """Painter profile windows (runtime/painter_profile.cpp) reported in [t0, t1) ms, summed; ms per
    sampled frame (one painted frame in four). Sections are the outermost wrapped painter calls,
    'other' the painter time outside them; the frame limiter's sleep is inside 'other' (JFWDisplay::
    beginRender is a virtual call) and is reported apart.
    JPA resources and 2D draw classes are each window's top 16 (a key outside a window's top 16 is
    missing from that window; the totals cover every key). Returns None without windows."""
    total = {k: 0 for k in PAINTPROF_COUNTS}
    parts, jpa, d2, hud = {}, {}, {}, {}
    jpa_total, d2_total = {'us': 0, 'c': 0, 'p': 0}, {'us': 0, 'c': 0}
    windows, current = 0, False
    for _, r in boot['records']:
        name, ms = r.get('event', ''), r.get('ms', 0)
        if not name.startswith('paintprof_'):
            continue
        key = name[len('paintprof_'):]
        if key == 'window':
            current = t0 <= ms < t1
            windows += bool(current)
            continue
        if not current:
            continue
        if key in total and isinstance(r.get('value'), (int, float)):
            total[key] += r['value']
        elif 'text' in r and key in ('part', 'jpa', '2d', 'jpa_total', '2d_total', 'hud'):
            f = _fields(r['text'])
            if key == 'part':
                p = parts.setdefault(f['n'], {'us': 0, 'c': 0})
            elif key == 'jpa':
                p = jpa.setdefault(int(f['id']), {'us': 0, 'c': 0, 'p': 0})
            elif key == '2d':
                p = d2.setdefault(f['n'], {'us': 0, 'c': 0})
            elif key == 'hud':
                p = hud.setdefault(f['n'], {'us': 0, 'c': 0})
            else:
                p = jpa_total if key == 'jpa_total' else d2_total
            for k in p:
                p[k] += int(f.get(k, 0))
    if not windows:
        return None
    n = total['sampled_frames']

    def per(v):
        return round(v / n / 1000.0, 3) if n else None

    def count(v):
        return round(v / n, 1) if n else None

    sections = {k: {'ms': per(v['us']), 'calls': count(v['c'])} for k, v in
                sorted(parts.items(), key=lambda kv: -kv[1]['us'])}
    groups = []
    for label, names in PAINTER_GROUPS:
        us = sum(parts.get(k, {}).get('us', 0) for k in names)
        if names == ('other',):
            us = max(0, us - total['sleep_us'])
        groups.append({'group': label, 'ms': per(us)})
    groups.append({'group': 'frame limiter sleep (pacing, not work)', 'ms': per(total['sleep_us'])})
    groups.sort(key=lambda g: -(g['ms'] or 0))
    return {
        'windows': windows, 'frames': total['frames'], 'sampled_frames': n,
        'painter_ms': per(total['painter_us']), 'sleep_ms': per(total['sleep_us']),
        'sleep_calls': count(total['sleep_calls']), 'groups': groups, 'sections': sections,
        # FIFO hand-over to the GX worker inside the sections (publish: display lists, draw done;
        # finish_draw: every GXEnd), each a worker wake.
        'publish_ms': per(total['publish_us'] + total['finish_us']),
        'publish_calls': count(total['publish_calls'] + total['finish_calls']),
        # Display list calls (static: J3D by reference; plain: copied), their publish included.
        'static_dl_ms': per(total['static_dl_us']), 'static_dl_calls': count(total['static_dl_calls']),
        'dl_ms': per(total['dl_us']), 'dl_calls': count(total['dl_calls']),
        'jpa_ms': per(jpa_total['us']), 'jpa_draws': count(jpa_total['c']), 'jpa_particles': count(jpa_total['p']),
        'jpa': [{'id': k, 'ms': per(v['us']), 'draws': count(v['c']), 'particles': count(v['p'])}
                for k, v in sorted(jpa.items(), key=lambda kv: -kv[1]['us'])],
        'd2_ms': per(d2_total['us']), 'd2_draws': count(d2_total['c']),
        'd2': [{'class': k, 'ms': per(v['us']), 'draws': count(v['c'])}
               for k, v in sorted(d2.items(), key=lambda kv: -kv[1]['us'])],
        # patches/dusklight/0043: the HUD's parts (hud:...) and the panes under its meter screen
        # (d1: / d2: and the pane tag, with their subtrees; nested in the parts above).
        'hud': [{'part': k, 'ms': per(v['us']), 'calls': count(v['c'])}
                for k, v in sorted(hud.items(), key=lambda kv: -kv[1]['us'])],
        'reads_per_frame': count(total['reads']),
    }


def painter_markdown(rows, top=10):
    """Per run and phase: the painter split by subsystem, its largest sections, JPA resources and 2D classes."""
    out = []
    for r in rows:
        p = r.get('painter')
        if not p:
            continue
        out.append(f"### {run_name(r)} {r['phase']}: painter {fmt(p['painter_ms'])} ms per sampled frame "
                   f"({p['sampled_frames']} of {p['frames']} frames, {p['windows']} windows)")
        out.append('| Group | ms |')
        out.append('|---|---:|')
        for g in p['groups']:
            if g['ms']:
                out.append(f"| {g['group']} | {fmt(g['ms'])} |")
        out.append('- largest sections: ' + ', '.join(
            f"{k} {fmt(v['ms'])} ({fmt(v['calls'])} calls)" for k, v in list(p['sections'].items())[:top]))
        out.append(f"- JPA: {fmt(p['jpa_ms'])} ms, {fmt(p['jpa_draws'])} emitter draws, {fmt(p['jpa_particles'])} "
                   "particles; top: " + ', '.join(f"{j['id']} {fmt(j['ms'])} ({fmt(j['draws'])}/{fmt(j['particles'])})"
                                                    for j in p['jpa'][:top]))
        out.append(f"- 2D entries: {fmt(p['d2_ms'])} ms, {fmt(p['d2_draws'])} draws; top: " + ', '.join(
            f"{d['class']} {fmt(d['ms'])} ({fmt(d['draws'])})" for d in p['d2'][:top]))
        if p.get('hud'):
            out.append('- HUD parts: ' + ', '.join(f"{h['part']} {fmt(h['ms'])} ({fmt(h['calls'])})"
                                                  for h in p['hud'][:16]))
        out.append(f"- FIFO hand-over to the GX worker (inside the sections): {fmt(p['publish_ms'])} ms, "
                   f"{fmt(p['publish_calls'])} calls; display lists by reference {fmt(p['static_dl_ms'])} ms "
                   f"({fmt(p['static_dl_calls'])}), copied {fmt(p['dl_ms'])} ms ({fmt(p['dl_calls'])})")
        out.append(f"- probe clock reads per sampled frame {fmt(p['reads_per_frame'])}")
        out.append('')
    return '\n'.join(out) + ('\n' if out else '')


def phase(boot, settle, start_s, end_s):
    """vita_run_report's summary of the windows between start_s and end_s after the player appears."""
    first = rr.summarize(boot, settle)[0].get('player_first_ms')
    if first is None:
        return None, None
    end_ms = first + end_s * 1000 if end_s is not None else None
    records = [(n, r) for n, r in boot['records'] if end_ms is None or r.get('ms', 0) < end_ms]
    results = [r for r in rr.summarize({'first_line': boot['first_line'], 'records': records}, start_s)
               if r.get('windows')]
    if not results:
        return None, first
    return max(results, key=lambda r: r['windows']), first


def walk_start_s(boot, player_first_ms, default, place=0):
    """Seconds after the player appears at which the input script's walk began: the first
    input_script_step receipt with value 1 (bench scripts hold still in step 0), else the default.
    In a later place of a tour, the first step after the player appeared there."""
    if player_first_ms is None:
        return default
    for _, r in boot['records']:
        if r.get('event') != 'input_script_step':
            continue
        if r.get('ms', 0) >= player_first_ms if place else r.get('value') == 1:
            return max(0.0, (r.get('ms', 0) - player_first_ms) / 1000.0)
    return default


def split_tour(boot):
    """(places, never reached) of a run whose input script goes on to other places ("warp"); without a
    warp the run is one place, as it is. A place begins at the first probe that shows Link on the stage
    and in the room asked for. It ends at the next warp that was reached, or at the first probe that
    shows him elsewhere (a walk through a loading zone). Each is a boot with the receipts from before
    the first player (label, switches), then its own, and: "asked" (the warp's text, or "start"),
    "left_for" (where he walked to, if he did) and "before" (the shader counters at its beginning)."""
    records = boot['records']
    warps = [(i, r['text']) for i, (_, r) in enumerate(records) if r.get('event') == 'input_script_warp']
    if not warps:
        return [boot], []
    probes, start, stage, room = [], 0, '', None  # (first receipt, (stage, room), Link is there)
    for i, (_, r) in enumerate(records):
        event = r.get('event')
        if event == 'stage_name':
            start, stage, room = i, r['text'], None
        elif event == 'stage_room':
            room = r.get('value')
        elif event == 'player_exists':
            probes.append((start, (stage, room), bool(r.get('value'))))

    def begins(after, until, wanted):
        """The first probe of the place asked for at `after`. The same place again begins after its load,
        when a probe saw the load."""
        there = [p for p in probes if after <= p[0] < until]
        here = next((p for p in reversed(probes) if p[0] < after), None)  # where it was asked
        same = here and wanted and here[1][0] == wanted[0] and here[1][1] in (None, wanted[1])
        load = next((n for n, p in enumerate(there) if not p[2]), 0) if same else 0
        for part in (there[load:], there):
            for p in part:
                if p[2] and (wanted is None or p[1][0] == wanted[0] and p[1][1] in (None, wanted[1])):
                    return p
        return None

    asked, missed = [], []
    for n, (i, text) in enumerate(warps):
        until = warps[n + 1][0] if n + 1 < len(warps) else len(records)
        name, number = text.split(',')[:2]
        first = begins(i, until, (name, int(number)))
        if first:
            asked.append((i, text, first))
        else:
            missed.append((records[i][1].get('ms', 0), text))
    first = begins(0, asked[0][0] if asked else len(records), None)
    if first:
        asked.insert(0, (0, 'start', first))
    head = next((p[0] for p in probes if p[2]), len(records))
    places = []
    for n, (_, text, (begin, where, _)) in enumerate(asked):
        end = asked[n + 1][0] if n + 1 < len(asked) else len(records)
        away = next((p for p in probes if begin < p[0] < end and p[2] and p[1] != where), None)
        before = {}
        for _, r in records[:begin]:
            if r.get('event') in ('gfx_shader_play_slow_compiles', 'gfx_shader_play_compile_max_us'):
                before[r['event']] = r.get('value')
        places.append({**boot, 'records': records[:head] + records[begin:away[0] if away else end], 'asked': text,
                       'left_for': f'{away[1][0]},{away[1][1]}' if away else None, 'before': before})
    return places, missed


def bench(lines, settle, walk_start, notes=None):
    """One row per phase; notes: a list that gets a line for each place of a tour that has none, or that
    Link left by himself."""
    rows, notes = [], [] if notes is None else notes
    for run in rr.split_boots(lines):
        places, missed = split_tour(run)
        for place in places:
            rows += place_rows(place, settle, walk_start, notes)
        for ms, text in missed:
            notes.append(f'{text}: asked at {ms / 1000:.0f} s, never reached')
    return rows


def place_rows(boot, settle, walk_start, notes):
    rows = []
    asked, before = boot.get('asked'), boot.get('before', {})
    whole = rr.summarize(boot, settle)[0]
    # A later place counts its own compiles, and its worst one only when it is the worst so far.
    compiles, worst = whole.get('shader_play_slow_compiles'), whole.get('shader_play_compile_max_us') or 0
    if compiles is not None:
        compiles = max(0, compiles - (before.get('gfx_shader_play_slow_compiles') or 0))
    if worst <= (before.get('gfx_shader_play_compile_max_us') or 0):
        worst = 0
    walk = walk_start_s(boot, whole.get('player_first_ms'), walk_start, asked not in (None, 'start'))
    for name, (lo, hi) in (('idle', (settle, walk)), ('walk', (max(settle, walk), None))):
        run, first = phase(boot, lo, lo, hi)
        if run is None:
            continue
        costs = run.get('costs_ms', {})
        overlap = overlap_on((whole.get('switches') or {}).get('frame_overlap'))
        limit, busiest, frame = verdict(costs, run.get('fps'), overlap)
        t0 = first + lo * 1000
        t1 = first + hi * 1000 if hi is not None else float('inf')
        rows.append({
            'label': whole.get('label') or '-', 'place': asked, 'scene': run.get('scene', ''), 'phase': name,
            'fps': run.get('fps'), 'p95_ms': run.get('frame_ms_p95_bin'), 'ticks_per_s': run.get('ticks_per_s'),
            'draws': run.get('draws_per_frame'), 'windows': run.get('windows'),
            'overlap': overlap, 'main_ms': round(main_work(costs, overlap), 2),
            'worker_ms': costs.get('fifo_ms'), 'gpu_ms': costs.get('gpu_busy_ms'),
            'wait_ms': costs.get('gx_wait_ms'), 'frame_ms': round(frame, 2), 'limit': limit,
            # Every frame: the painter, the frame limiter's sleep inside it, and the rest (its work).
            'painter_ms': costs.get('painter_ms'), 'painter_sleep_ms': costs.get('painter_sleep_ms'),
            'painter_work_ms': (round(costs['painter_ms'] - costs.get('painter_sleep_ms', 0.0), 2)
                                if costs.get('painter_ms') is not None else None),
            'tick': tick_parts(boot, t0, t1),
            'worker_parts': {k: v['ms'] for k, v in run.get('decode', {}).get('classes', {}).items()},
            'compiles': compiles, 'compile_max_ms': round(worst / 1000.0, 1),
            'actors': actor_profile(boot, t0, t1),
            'painter': painter_profile(boot, t0, t1),
        })
    if asked:
        name = f"{whole.get('label') or '-'} {asked}"
        if not rows:
            notes.append(f'{name}: reached, but no steady window')
        if boot['left_for']:
            notes.append(f"{name}: Link walked to {boot['left_for']}; what follows is not counted")
    return rows


def actor_markdown(rows, top=10):
    """Per run and phase: top actor types, culling, distance and the J3D split (actor_profile)."""
    out = []
    for r in rows:
        a = r.get('actors')
        if not a:
            continue
        out.append(f"### {run_name(r)} {r['phase']} ({a['actor_frames']} actor frames, {a['j3d_frames']} J3D frames, "
                   f"{a['windows']} windows)")
        out.append(f"- ticks per frame (0/1/2+): {a['frames_by_ticks']}; per tick ms: final exec "
                   f"{fmt(a['tick_final_exec_ms'])} draw {fmt(a['tick_final_draw_ms'])}, earlier tick exec "
                   f"{fmt(a['tick_nonfinal_exec_ms'])} draw {fmt(a['tick_nonfinal_draw_ms'])}; presentation pass "
                   f"{fmt(a['present_ms'])} ms/frame")
        out.append(f"- actor frames: execute {fmt(a['exec_ms'])} ms, draw {fmt(a['draw_ms'])} ms "
                   f"(non-actor draw self {fmt(a['nonactor_draw_self_ms'])}); per tick {a['per_tick']}")
        h = a.get('hidden')
        if h:
            out.append(f"- hidden steps ({h['ticks']} sampled): draw handler {fmt(h['handler_ms'])} ms per hidden tick, "
                       f"of which inside draw methods {fmt(h['inside_ms'])} (non-actor self {fmt(h['nonactor_ms'])}); "
                       f"shown tick: handler {fmt(h['shown_handler_ms'])}, inside {fmt(h['shown_inside_ms'])}; largest in "
                       f"a hidden tick: " + ', '.join(f"{t['name']} {fmt(t['ms'])}" for t in h['types']))
        out.append('| Type | profile | exec ms | draw ms | exec/tick | drew/tick | culled frustum | culled far | skipped |')
        out.append('|---|---:|---:|---:|---:|---:|---:|---:|---:|')
        for t in a['types'][:top]:
            out.append(f"| {t['name']} | {t['profile']} | {fmt(t['exec_ms'])} | {fmt(t['draw_ms'])} | "
                       f"{fmt(t['executed_per_tick'])} | {fmt(t['drew_per_tick'])} | {t['culled_frustum']} | "
                       f"{t['culled_far']} | {t['skipped']} |")
        out.append('- distance of actors that drew: ' + ', '.join(
            f"{d['bin']}: {fmt(d['drew_per_tick'])}/tick {fmt(d['draw_ms'])} ms" for d in a['distance']))
        for w, p in sorted(a['j3d'].items()):
            if any(p['calls'].values()):
                out.append(f"- J3D {w} ms/frame: " + ', '.join(f"{k} {fmt(v)}" for k, v in p['ms'].items())
                           + (('; per tick ' + ', '.join(f"{k} {fmt(v)}" for k, v in p['ms_per_tick'].items()))
                              if 'ms_per_tick' in p else ''))
        out.append(f"- J3D frames: draw handler per tick final {fmt(a['j3d_draw_final_ms'])} ms "
                   f"({a['j3d_draw_final_ticks']} ticks), earlier {fmt(a['j3d_draw_nonfinal_ms'])} ms "
                   f"({a['j3d_draw_nonfinal_ticks']} ticks); painter {fmt(a['painter_ms'])} ms of which J3D draw "
                   f"buffers {fmt(a['painter_j3d_ms'])}; probe clock reads/sampled frame {fmt(a['reads_per_frame'])} "
                   f"at {fmt(a['clock_ns'])} ns")
        out.append('')
    return '\n'.join(out) + ('\n' if out else '')


def fmt(v):
    return '-' if v is None else (f'{v:.1f}' if isinstance(v, float) else str(v))


def run_name(row):
    return row['label'] + (f" {row['place']}" if row['place'] else '')


def markdown(rows, notes=()):
    out = ['| Run | Scene | Phase | FPS | p95 ms | ticks/s | draws | main ms | GX worker ms | GPU ms | wait ms | Limit |',
           '|---|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---|']
    for r in rows:
        out.append(f'| {run_name(r)} | ' + ' | '.join(fmt(r[k]) for k in (
            'scene', 'phase', 'fps', 'p95_ms', 'ticks_per_s', 'draws', 'main_ms', 'worker_ms', 'gpu_ms', 'wait_ms',
            'limit')) + ' |')
    out.append('')
    out += [f'- {note}' for note in notes]
    for r in rows:
        top = sorted(r['worker_parts'].items(), key=lambda kv: -kv[1])[:3]
        tick = ', '.join(f'{k} {v}' for k, v in sorted(r['tick'].items(), key=lambda kv: -kv[1])[:3])
        out.append(f"- {run_name(r)} {r['phase']}: GX worker top "
                   + (', '.join(f'{k} {v}' for k, v in top) or '-')
                   + f"; update parts {tick or '-'}; shader compiles in play {fmt(r['compiles'])}"
                   + (f" (worst {r['compile_max_ms']} ms)" if r['compiles'] and r['compile_max_ms'] else ''))
    return '\n'.join(out) + '\n'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('receipt', type=Path)
    ap.add_argument('--settle', type=float, default=10.0)
    ap.add_argument('--walk-start', type=float, default=30.0, help='seconds after the player appears')
    ap.add_argument('--markdown', type=Path)
    ap.add_argument('--actors', action='store_true', help='add the main-thread actor profile per run and phase')
    ap.add_argument('--painter', action='store_true', help='add the painter profile per run and phase')
    ap.add_argument('--json', type=Path, help='write the rows (with the actor and painter profiles) as JSON')
    a = ap.parse_args()
    notes = []
    rows = bench(a.receipt.read_bytes().decode('utf-8', 'replace').splitlines(), a.settle, a.walk_start, notes)
    text = markdown(rows, notes)
    if a.actors:
        text += '\n' + actor_markdown(rows)
    if a.painter:
        text += '\n' + painter_markdown(rows)
    if a.json:
        a.json.write_text(json.dumps(rows, indent=1), encoding='utf-8')
    if a.markdown:
        a.markdown.write_text(text, encoding='utf-8')
    sys.stdout.write(text)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
