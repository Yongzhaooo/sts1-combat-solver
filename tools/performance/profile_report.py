"""Report exclusive worker-cycle estimates from run_requests.py p5."""
import argparse
from collections import Counter
import json
from pathlib import Path
from limits import check, speed


def summarize(rows, expected):
    phases, activities = Counter(), Counter()
    ids = set()
    samples = calls = tail = 0
    configurations = set()
    for row in rows:
        stats = row['stats']
        configurations.add((row['native_sha256'], row['tiers_sha256'], row['budget'],
                            row['workers'], tuple(row['overrides']), stats['width']))
        if (row['id'] in ids or row.get('matches') is not True or row['interrupted']
                or stats['mode'] != 'p5' or stats['capped_calls'] or stats['incomplete_calls']):
            raise ValueError(f"Mixed, duplicate or invalid observation {row['id']}")
        ids.add(row['id'])
        for call in stats['calls']:
            calls += 1
            obs = call['experiment']
            tail += obs['tail']
            samples += obs['samples']
            assert sum(pair[0] for pair in obs['bins'].values()) == obs['samples']
            for key, (count, cycles) in obs['bins'].items():
                assert count > 0 and cycles > 0
                phase, activity = key.split('.')
                phases[phase] += cycles
                activities[activity] += cycles
    if len(ids) != expected or len(configurations) != 1:
        raise ValueError('Incomplete or mixed benchmark')
    total = sum(phases.values())
    if not total or total != sum(activities.values()):
        raise ValueError('No usable cycle samples')
    print(f'{len(ids)} requests, {calls} calls, {samples} samples, tail / assigned {tail/total:.3%}')
    for name, counter in [('phase', phases), ('activity', activities)]:
        print(f'{name:14} cycles %   local 2x   local 10x   limit')
        for key, cycles in counter.most_common():
            f = cycles / total
            print(f'{key:14} {f:8.2%} {speed(f,2):10.3f} {speed(f,10):10.3f} {speed(f):8.3f}')


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('Enable assertions')
    check()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('file', type=Path)
    parser.add_argument('--expected', type=int, default=10)
    args = parser.parse_args()
    with args.file.open(encoding='utf8') as stream:
        summarize(map(json.loads, stream), args.expected)
