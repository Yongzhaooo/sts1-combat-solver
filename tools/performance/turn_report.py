"""Join matched flow, turns and writes logs. No solver or model imports."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
from limits import speed

KINDS = ('card', 'potion', 'single', 'multi', 'end')
FIELDS = ('actions', 'callbacks', 'front', 'back', 'simple', 'grow', 'card_push', 'draw', 'discard')


def require(ok, where):
    if not ok:
        raise ValueError(where)


def records(path, mode, fixed):
    runs = {}
    binaries = set()
    heroes = Counter()
    with path.open(encoding='utf8') as stream:
        for row in map(json.loads, stream):
            key = row['path' if fixed else 'id']
            require(key not in runs, f'duplicate {key}')
            if fixed:
                plan = row['result']['plan']
                require(row['budget'] == 1000 and not plan['memory_capped'], key)
                heroes[row['hero']] += 1
                runs[key] = (row['hero'], row['sha'], row['result'],
                             {0: [(plan['loop_beam_transitions'], row['stats'])]})
                continue
            stats = row['stats']
            binaries.add(row['native_sha256'])
            require(row['matches'] is True and stats['mode'] == mode and stats['width'] == 2048 and
                    stats['version'] == 1 and stats['status'] == 'ready' and stats['id'] == key
                    and not (stats['interrupted'] or stats['capped_calls'] or stats['incomplete_calls'])
                    and row['budget'] == stats['budget'] == 8000 and row['workers'] == stats['workers'] == 4, key)
            groups = defaultdict(list)
            require(stats['calls'] and len(stats['calls']) == stats['call_count'], key)
            for call in stats['calls']:
                require(not (call['overflow'] or call['memory_capped'] or 'error' in call), key)
                spec = tuple(call[k] for k in ('branch', 'slots', 'budget', 'simulations', 'transitions'))
                groups[call['index']].append((spec, call['experiment']))
            runs[key] = (row['fixture_sha256'], row['tiers_sha256'], row['overrides'], row['result'], groups)
    if fixed:
        require(heroes == Counter(IRONCLAD=2, DEFECT=2, THE_SILENT=2, WATCHER=2), 'need eight roots')
    else:
        require(len(runs) == 10 and len(binaries) == 1, f'{mode}: need one build and ten requests')
    return runs


def join(flow, turns, writes):
    require(flow.keys() == turns.keys() == writes.keys(), 'request keys')
    for key, ref in flow.items():
        a, b = turns[key], writes[key]
        require(ref[:-1] == a[:-1] == b[:-1], f'{key}: input or plan')
        require(ref[-1].keys() == a[-1].keys() == b[-1].keys(), f'{key}: branch indices')
        for index, calls in ref[-1].items():
            t, w = a[-1][index], b[-1][index]
            require(len(calls) == len(t) == len(w), f'{key}: call count')
            for n, (spec, counts) in enumerate(calls):
                where = f'{key}/{index}/{n}'
                require(spec == t[n][0] == w[n][0], where + ': call metadata')
                yield where, counts, t[n][1], w[n][1]


def summarize(calls, diagnostics=False):
    events = defaultdict(Counter)
    cycles = Counter()
    differences = []
    samples = tail = total_calls = 0
    for where, flow, obs, writes in calls:
        total_calls += 1
        require('outside' in flow and flow.keys() == writes.keys(), where + ': action coverage')
        require(obs['bins'].keys() <= flow.keys(), where + ': unknown tag')
        require(obs['tail'] >= 0 and sum(pair[0] for pair in obs['bins'].values()) == obs['samples'],
                where + ': sample count')
        samples += obs['samples']
        tail += obs['tail']
        for tag, values in writes.items():
            site, _, action = tag.partition('.')
            require(tag == 'outside' or (site in ('beam', 'tree', 'random', 'other') and action in KINDS),
                    where + ': invalid tag')
            require(len(values) == len(FIELDS) and all(type(x) is int and x >= 0 for x in values),
                    where + ': writes')
            require(len(flow[tag]) == 9, where + ': flow shape')
            if values[0] != flow[tag][0] or values[1] != sum(flow[tag][4:]):
                delta = (values[0] - flow[tag][0], values[1] - sum(flow[tag][4:]))
                differences.append((where, tag, delta))
                require(diagnostics, f'{where}: {tag} dispatch mismatch {delta}')
            require(max(values[4], values[5]) <= values[2]+values[3], where + ': queue counts')
            row = dict(zip(FIELDS, values))
            if tag in obs['bins']:
                hits, cost = obs['bins'][tag]
                require(hits > 0 and cost > 0, where + ': cycle sample')
            else:
                cost = 0
            for label in ('all', action or 'outside'):
                events[label].update(row)
                cycles[label] += cost
    total = cycles['all']
    require(total > 0 and samples > 0 and tail >= 0, 'empty cycle sample')
    print(total_calls, 'calls,', samples, 'samples, tail / assigned', f'{tail/total:.3%}')
    if differences:
        print('Unpaired data. First difference (actions, callbacks):', differences[0])
        print('Mismatched groups:', dict(Counter(t for _, t, _ in differences)))
    labels = [k for k in (*KINDS, 'outside') if k in events]
    print('turns: group cycle_share local_2x limit')
    for label in labels:
        f = cycles[label]/total
        print(label, f'{f:.3%}', f'{speed(f,2):.3f}', f'{speed(f):.3f}')
    print('writes: group', *FIELDS)
    for label in ['all', *labels]:
        print(label, *(events[label][k] for k in FIELDS))
    if differences:
        raise SystemExit(2)
    return cycles, events


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for mode in ('flow', 'turns', 'writes'):
        parser.add_argument(mode, type=Path)
    parser.add_argument('--fixed', action='store_true')
    parser.add_argument('--diagnostics', action='store_true',
                        help='Show separate measurements on dispatch mismatch, still exit 2')
    args = parser.parse_args()
    logs = [records(getattr(args, m), m, args.fixed) for m in ('flow', 'turns', 'writes')]
    summarize(join(*logs), args.diagnostics)
