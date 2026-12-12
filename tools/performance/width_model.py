"""Apply width-specific cycle shares to matched baseline calls, or summarize key replay."""
import argparse
from collections import Counter
import json
import math
from pathlib import Path
from statistics import median

from width_report import GROUPS, PARTS, require, validate


def replay(data):
    pairs = data['rounds']
    require(len(pairs) == 6 and data['loops'] == 24 and
            all(type(v) in (float, int) and math.isfinite(v) and v > 0 for p in pairs for v in p)
            and all(len(p) == 2 for p in pairs), 'invalid replay')
    n = data['keys']
    require(all(type(data[k]) is int for k in ('keys','calls','bytes')) and
            0 < n <= data['calls'] and (data['calls']+256)//257 <= n <= data['calls']//257 + 32
            and data['bytes'] >= n, 'invalid sampled key count')
    a, b = zip(*pairs)
    wins = sum(x > y for x,y in pairs)
    return median(a), median(b), wins, wins >= 4 and median(b) <= .95*median(a)


def fraction(counts, parts):
    total = sum(counts['w2048',k] for k in PARTS)
    return sum(counts['w2048',k] for k in parts)/total if total else 0.


def estimate(row, bins, parts):
    from request_path import path, waves
    graph = waves(row)
    before = path(graph)
    seen = Counter()
    for wave in graph:
        for chain in wave:
            for i, call in enumerate(chain):
                index = call['index']
                costs = bins[index,seen[index]]
                seen[index] += 1
                wide = sum(s['wall_s'] for s in call['stages']
                           if s['stage'] == 'beam' and s['width'] == 2048)
                chain[i] = dict(call, wall_s=call['wall_s']-wide*fraction(costs,parts))
    return before-path(graph)


def model(control, probe):
    from request_path import load
    original = load(control)
    require(all(r['stats'].get('mode', 'ref') == 'ref' for r in original), 'use control stage times')
    rows = load(probe, control)
    data = validate(rows, False)
    by_id = {}
    for row in rows:
        seen = Counter()
        bins = by_id[row['id']] = {}
        for i,c in enumerate(row['stats']['calls']):
            index = c['index']
            bins[index,seen[index]] = data[row['id'],i]
            seen[index] += 1
    wait = sum(r['wall_s'] for r in original)
    print('hypothetical free work at width 2048, seconds saved, factor')
    for kind, parts in dict(GROUPS, sort=('sort',), hash_store=('hash','store'),
                            state_dedup=GROUPS['state']+GROUPS['dedup']).items():
        saved = sum(estimate(r, by_id[r['id']], parts) for r in original)
        print(kind, f'{saved:.4f} {wait/(wait-saved):.4f}x')
    for row in original:
        stages = [s for c in row['stats']['calls'] for s in c['stages']
                  if s['stage'] == 'beam' and s['width'] == 2048]
        seconds = sum(s['wall_s'] for s in stages)
        if seconds:
            n = sum(s['transitions'] for s in stages)
            print(row['id'], n, f'{seconds:.4f} worker-s, {n/seconds:.0f} transitions/worker-s')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_mutually_exclusive_group(required=True)
    modes.add_argument('--cycles', type=Path, nargs=2, metavar=('CONTROL', 'PROBE'))
    modes.add_argument('--replay', type=Path)
    args = parser.parse_args()
    if args.cycles:
        model(*args.cycles)
    else:
        record = json.loads(args.replay.read_text(encoding='utf8'))
        a,b,wins,passed = replay(record)
        print(record['keys'], 'keys,', record['bytes'], 'bytes, median seconds', a, b)
        print('median factor', a/b, 'faster', wins, '/6, meets local target', passed)
