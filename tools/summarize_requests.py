"""Summarize local STS_SOLVER_STATS or benchmark_requests.py --stats JSONL, offline."""
import argparse
from collections import Counter
import json
import math
from pathlib import Path
from statistics import median, mean


def report(rows):
    valid = []
    rejected = Counter()
    widths = Counter()
    stages = Counter()
    transitions = Counter()
    for record in rows:
        row = record.get('stats', record)
        if not row or row.get('version') != 1:
            raise ValueError('Expected request stats v1. For a benchmark, enable --stats.')
        if row['op'] != 'solve':
            rejected['other_op'] += 1
        elif row['status'] != 'ready':
            rejected['error'] += 1
        elif row['interrupted'] or row['incomplete_calls'] or row['capped_calls']:
            rejected['interrupted/incomplete/capped'] += 1
        elif record.get('matches') is False:
            rejected['mismatch'] += 1
        else:
            valid.append(row)
    if not valid:
        raise ValueError(f'No complete solves: {dict(rejected)}')
    elapsed = sorted(r['wall_s'] for r in valid)
    worker = sum(r['native_worker_s'] for r in valid)
    calls = [c for r in valid for c in r['calls']]
    for call in calls:
        for s in call['stages']:
            stages[s['stage']] += s['wall_s']
            if s['stage'] == 'beam':
                widths[s['width']] += s['wall_s']
                transitions[s['width']] += s['transitions']
    print(f"Complete solves {len(valid)}, excluded {dict(rejected)}")
    print(f"Wait (s) total {sum(elapsed):.3f}, mean {mean(elapsed):.3f}, median {median(elapsed):.3f}, "
          f"p95 {elapsed[math.ceil(len(elapsed)*.95)-1]:.3f}, max {elapsed[-1]:.3f}")
    print(f"Process CPU {sum(r['cpu_s'] for r in valid):.3f}s, "
          f"peak accounted {max(r['accounted_peak_bytes'] for r in valid)/2**20:.1f} MiB")
    print(f"Native calls {len(calls)}, busy {sum(r['native_busy_s'] for r in valid):.3f}s, "
          f"worker sum {worker:.3f}s")
    print(f"Simulations {sum(r['simulations'] for r in valid):,}, "
          f"beam transitions including cycle/shorten {sum(r['transitions'] for r in valid):,}")
    for stage, seconds in stages.most_common():
        print(f"{stage:16} {seconds:8.3f} worker-s  {100*seconds/worker if worker else 0:5.1f}%")
    for width in sorted(widths):
        print(f"beam width {width:5} {widths[width]:8.3f} worker-s  {transitions[width]:12,} transitions")
    print('wait_s  cpu_s  calls  simulations  transitions  request')
    for r in sorted(valid, key=lambda r: -r['wall_s']):
        print(f"{r['wall_s']:6.3f} {r['cpu_s']:6.3f} {r['call_count']:6} {r['simulations']:12,} "
              f"{r['transitions']:12,}  {r['id']}")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    with parser.parse_args().log.open(encoding='utf-8') as stream:
        report(json.loads(line) for line in stream if line.strip())
