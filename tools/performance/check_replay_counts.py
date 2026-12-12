"""Test whether prefix hits account for tree dispatch variation in fixed-root reruns."""
import argparse
from pathlib import Path

from turn_report import KINDS, records, require


def check(paths):
    runs = [records(p, 'replay', True) for p in paths]
    reference = runs[0]
    for run in runs:
        require(run.keys() == reference.keys(), 'different roots')
    for key, row in reference.items():
        traces = []
        physical = []
        skipped = []
        for run in runs:
            require(run[key][:-1] == row[:-1], key + ': different input or result')
            stats = run[key][-1][0][0][1]
            saved = stats['_skipped']
            require(saved.keys() == set(KINDS), key + ': missing type')
            actual = [stats.get('tree.'+k, [0])[0] for k in KINDS]
            logical = [n + saved[k] for n, k in zip(actual, KINDS)]
            other = {k: v for k, v in stats.items() if k.startswith(('beam.', 'random.', 'other.'))}
            traces.append((stats['_hash'], logical, other))
            physical.append(sum(actual))
            skipped.append(sum(saved.values()))
        require(all(trace == traces[0] for trace in traces), key + ': logical trace differs')
        print(key, 'executed', physical, 'skipped', skipped, 'total', sum(traces[0][1]))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('logs', type=Path, nargs='+')
    args = parser.parse_args()
    paths = [p.resolve() for p in args.logs]
    if len(paths) < 2 or len(set(paths)) != len(paths):
        parser.error('need independent runs in distinct files')
    check(paths)
