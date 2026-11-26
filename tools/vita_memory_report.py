#!/usr/bin/env python3
"""The memory receipts of a runtime.jsonl as one table per boot: a row at each area change (what the
area left behind), one once the new area has settled (300 frames later), one at a pool relief (the
pool was full), and the textures let go after an area change.

    tools/vita_memory_report.py runtime.jsonl

Columns: the texture pool (MiB used, the largest free block, free fragments, live textures,
allocation failures), who keeps the pool's textures (Aurora's object cache, content cache, EFB
copies, all of them: textures and MiB), textures without storage (drawn as the missing texture
until they are made again), textures waiting to be made again, and the C heap. The receipts are
described in docs/PERFORMANCE.md, "Receipts"; nothing is estimated: a value the log does not
contain stays empty.
"""
import json
import re
import sys

POOL, HOLDERS, RETRY, SYSTEM, RELEASE = 'texture_pool', 'texture_holders', 'texture_retry', 'memory_system', \
    'texture_release'
COUNTERS = ('gfx_texture_pool_relief', 'gfx_texture_pool_relief_failed', 'gfx_texture_pool_relief_skipped',
            'gfx_texture_allocation_failure',
            'gfx_texture_area_release', 'gxm_texture_alloc_failures', 'gfx_missing_texture_storage_draw')


def fields(text):
    return dict(re.findall(r'(\w+)=([\w/.,>-]+)', text))


def mib(kib):
    return f"{int(kib) / 1024:.1f}" if kib not in (None, '') else ''


def holder(row, name):
    parts = row.get(HOLDERS, {}).get(name, '').split('/')
    return f"{parts[1]}:{mib(parts[2])}" if len(parts) == 4 else ''


def boots(path):
    """Rows per boot: the receipts written under one tag, or a release."""
    boot, area, open_rows = None, 'start', {}
    out = []
    with open(path, encoding='utf-8', errors='replace') as f:
        for line in f:
            try:
                r = json.loads(line)
            except ValueError:
                continue
            event, text = r.get('event'), r.get('text') or ''
            if event == 'boot' or boot is None:
                boot = {'rows': [], 'counters': {}}
                out.append(boot)
                area, open_rows = 'start', {}
            if event == 'area_change':
                area = text.split()[0] if text else '?'
            elif event in (POOL, HOLDERS, RETRY, SYSTEM):
                tag = text.split()[0] if text else '?'
                row = open_rows.setdefault(tag, {'tag': tag, 'area': area})
                row[event] = fields(text)
                if event == SYSTEM:
                    boot['rows'].append(open_rows.pop(tag))
            elif event == RELEASE:
                boot['rows'].append({'tag': 'release', 'area': area, RELEASE: fields(text)})
            elif event in COUNTERS:
                boot['counters'][event] = r.get('value')
    return [b for b in out if b['rows'] or b['counters']]


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    for n, boot in enumerate(boots(sys.argv[1]), 1):
        print(f"boot {n}")
        print(f"{'when':8} {'area':20} {'used':>6} {'largest':>7} {'frags':>5} {'live':>5} {'fails':>5} "
              f"{'object':>10} {'content':>10} {'copies':>10} {'all':>10} {'missing':>7} {'waiting':>7} {'heap':>6}")
        for row in boot['rows']:
            if row['tag'] == 'release':
                r = row[RELEASE]
                used = [mib(v) for v in r.get('used_kib', '->').split('->')]
                largest = [mib(v) for v in r.get('largest_kib', '->').split('->')]
                print(f"{'release':8} {row['area']:20} {used[0]:>6} -> {used[-1]} MiB used, largest free "
                      f"{largest[0]} -> {largest[-1]} MiB, fragments {r.get('fragments', '')}, "
                      f"live {r.get('live', '')}")
                continue
            pool = row.get(POOL, {})
            missing = row.get(HOLDERS, {}).get('all', '').split('/')
            print(f"{row['tag']:8} {row['area']:20} {mib(pool.get('used_kib')):>6} {mib(pool.get('largest_kib')):>7} "
                  f"{pool.get('fragments', ''):>5} {pool.get('live', ''):>5} {pool.get('failures', ''):>5} "
                  f"{holder(row, 'object'):>10} {holder(row, 'content'):>10} {holder(row, 'copy'):>10} "
                  f"{holder(row, 'all'):>10} {missing[3] if len(missing) == 4 else '':>7} "
                  f"{row.get(RETRY, {}).get('waiting', ''):>7} {mib(row.get(SYSTEM, {}).get('heap_kib')):>6}"
                  + (f"  asked {pool.get('request')}: {pool.get('result')}" if 'request' in pool else ''))
        if boot['counters']:
            print('  ' + ', '.join(f"{k} {v}" for k, v in sorted(boot['counters'].items())))
    return 0


if __name__ == '__main__':
    sys.exit(main())
