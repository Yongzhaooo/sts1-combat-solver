"""Exclusive worker-cycle report for breakdown and breakdown_k1, never a wall-time ratio."""
import argparse
from collections import Counter
import json
from pathlib import Path

from cycle_tags import GROUPS, PARTS, PHASES
from limits import speed


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def number(n):
    return type(n) is int and n >= 0


def parse_call(obs, key, parts=PARTS, phases=PHASES):
    bins = Counter()
    count = 0
    for tag, pair in obs['bins'].items():
        phase, _, part = tag.partition('.')
        require(phase in phases and part in parts, f'{key}: unknown tag {tag}')
        hits, cost = pair
        require(number(hits) and number(cost) and hits and cost, f'{key}: invalid bin {tag}')
        count += hits
        bins[phase, part] += cost
    require(all(number(obs[k]) for k in ('samples', 'tail', 'elapsed')), f'{key}: invalid totals')
    require(count == obs['samples'], f'{key}: sample count')
    require(sum(bins.values()) + obs['tail'] == obs['elapsed'], f'{key}: cycle balance')
    return bins


def observations(rows, fixed, modes):
    ids, builds = set(), set()
    heroes = Counter()
    for row in rows:
        key = row['path' if fixed else 'id']
        require(key not in ids, f'duplicate {key}')
        ids.add(key)
        stats = row['stats']
        if fixed:
            heroes[row['hero']] += 1
            require(row['budget'] == 1000 and not row['result']['plan']['memory_capped'], key)
            entries = [stats]
        else:
            require(stats['mode'] in modes and stats['width'] == 2048 and
                    row['matches'] is True and stats['version'] == 1 and stats['status'] == 'ready' and
                    stats['op'] == 'solve' and stats['id'] == key and
                    not (row['interrupted'] or stats['interrupted'] or stats['capped_calls']
                         or stats['incomplete_calls']) and row['budget'] == stats['budget'] == 8000 and
                    row['workers'] == stats['workers'] == 4, f'{key}: invalid request')
            builds.add((stats['mode'], row['native_sha256'], row['tiers_sha256'], tuple(row['overrides'])))
            require(stats['calls'] and len(stats['calls']) == stats['call_count'], f'{key}: missing calls')
            entries = []
            for call in stats['calls']:
                require(not (call['overflow'] or call['memory_capped'] or 'error' in call), key)
                entries.append(call['experiment'])
        for i, obs in enumerate(entries):
            yield f'{key}/{i}', obs
    if fixed:
        require(heroes == Counter(IRONCLAD=2, THE_SILENT=2, DEFECT=2, WATCHER=2), 'need eight roots')
    else:
        require(len(ids) == 10 and len(builds) == 1, 'need ten requests with the same configuration')


def summarize(rows, fixed=False, member_parts=()):
    costs = Counter()
    samples = elapsed = tail = calls = 0
    modes = ('copy_members',) if member_parts else ('breakdown', 'breakdown_k1')
    for key, obs in observations(rows, fixed, modes):
        costs.update(parse_call(obs, key, PARTS + member_parts))
        samples += obs['samples']
        elapsed += obs['elapsed']
        tail += obs['tail']
        calls += 1
    parts = Counter()
    for (_, part), value in costs.items():
        parts[part] += value
    groups = {k: sum(parts[p] for p in names) for k, names in GROUPS.items()}
    groups['state'] += sum(parts[p] for p in member_parts)
    total = sum(costs.values())
    require(total > 0 and sum(groups.values()) == total == elapsed-tail, 'empty or overlapping groups')
    return dict(costs=costs, parts=parts, groups=groups, total=total, calls=calls, samples=samples, tail=tail)


def report(summary):
    total = summary['total']
    groups = summary['groups']
    outside = total - groups['execution']
    print(summary['calls'], 'calls,', summary['samples'], 'samples, tail / assigned',
          f"{summary['tail']/total:.4%}")
    print('group           overall   outside   local 2x   local 10x   limit')
    for name, value in groups.items():
        fraction = value/total
        share = f'{value/outside:.2%}' if outside and name != 'execution' else '-'
        print(f'{name:14} {fraction:8.3%} {share:>9} {speed(fraction,2):10.3f}'
              f' {speed(fraction,10):11.3f} {speed(fraction):8.3f}')
    print('stage by activity, % of all assigned cycles')
    print('activity       overall', *(f'{p:>9}' for p in PHASES))
    for name, value in summary['parts'].most_common():
        print(f'{name:14} {value/total:7.3%}',
              *(f"{summary['costs'][p,name]/total:9.3%}" for p in PHASES))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('file', type=Path)
    parser.add_argument('--fixed', action='store_true', help='eight roots verified by verify.py')
    args = parser.parse_args()
    with args.file.open(encoding='utf8') as stream:
        report(summarize(map(json.loads, stream), args.fixed))
