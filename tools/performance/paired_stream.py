"""Alternate fresh-process K1 and unsampled SIMD request runs. Requires P5-A on PYTHONPATH."""
import argparse
from collections import defaultdict
import math
from pathlib import Path
from statistics import median
import subprocess
import sys

MODES = ('k1', 'stream_fast')


def gate(pairs):
    if (len(pairs) not in (2, 4) or any(len(p) != 2 for p in pairs) or
            any(type(t) not in (float,int) or not math.isfinite(t) or t <= 0 for p in pairs for t in p)):
        raise ValueError('invalid paired request timings')
    base, trial = zip(*pairs)
    return (sum(b < a for a,b in pairs) > len(pairs)//2 and
            median(trial) <= .99 * median(base))


def check_build(rows, mode, hashes, config):
    """request_path.load already checks the inputs, calls and within-log build identity."""
    r = rows[0]
    digest = r['native_sha256']
    settings = (r['python'], r['platform'], r['revision'], r['overrides'], r['cpus'])
    if (config is not None and settings != config or r['stats']['mode'] != mode or not digest or
            any(row.get('matches') is not True or row['cpus'] != r['cpus'] or
                any(c['experiment'] for c in row['stats']['calls']) for row in rows) or
            hashes.get(mode,digest) != digest or
            any(other != mode and value == digest for other,value in hashes.items())):
        raise ValueError('inconsistent paired build or runtime')
    hashes[mode] = digest
    return settings


def main():
    from request_path import load
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compare', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--report', action='store_true', help='check existing logs without running searches')
    args = parser.parse_args()
    if not args.report:
        args.out.mkdir()
    runner = Path(__file__).with_name('run_requests.py')
    hashes, pairs = {}, []
    elapsed = defaultdict(list)
    logs = set()
    config = None
    for i in range(4):
        totals = {}
        for mode in (MODES if i%2 == 0 else MODES[::-1]):
            path = args.out / f'{i+1}-{mode}.jsonl'
            logs.add(path)
            if not args.report:
                subprocess.run([sys.executable, '-B', str(runner), mode, '--compare', str(args.compare),
                                '--out', str(path)], check=True)
            rows = load(path, args.compare)
            config = check_build(rows, mode, hashes, config)
            for row in rows:
                elapsed[row['id'],mode].append(row['wall_s'])
            times = [row['wall_s'] for row in rows]
            totals[mode] = sum(times)
            peak = max(c['memory_peak'] for row in rows for c in row['stats']['calls'])
            print(i+1, mode, 'total', sum(times), 'median', median(times), 'p95', max(times),
                  'cpu', sum(row['cpu_s'] for row in rows), 'accounted bytes', peak, flush=True)
        pairs.append(tuple(totals[m] for m in MODES))
        if len(pairs) in (2,4):
            print('pairs', pairs, 'gate', gate(pairs), flush=True)
            if not gate(pairs):
                break
    if logs != set(args.out.glob('*.jsonl')):
        raise ValueError('unexpected extra runs')
    a,b = map(median, zip(*pairs))
    print('median total seconds', a, b, 'factor', a/b, 'change', f'{b/a-1:+.3%}')
    for key in sorted({key for key,_ in elapsed}):
        a,b = (median(elapsed[key,m]) for m in MODES)
        print(key, f'{a:.6f} {b:.6f} {b/a-1:+.3%}')


if __name__ == '__main__':
    main()
