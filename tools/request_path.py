"""Offline P5 waiting-time model for the ten frozen benchmark_requests fixtures."""
import argparse
from collections import Counter, defaultdict
import hashlib
import json
import math
from pathlib import Path
from statistics import median

from check_search_work import compare, read, require, signature

ROOT = Path(__file__).resolve().parents[1]
TARGET = 136.8553216 / 100
# Verified planning shapes, not a scheduler for arbitrary live sessions.
# Effective first budget, single-potion slots, delayed pair.
MULTI = {
    'defect-f16-thunder-strike-cracked-core-0': (8000, (0, 1), False),
    'defect-f18-shelled-parasite-echo-genetic-0': (8000, (0, 1), False),
    'defect-f33-automaton-echo-rebound-0': (2000, (0, 1), True),
    'defect-f8-lagavulin-boot-lightning-0': (8000, (1,), False),
}
SINGLE = {
    'live-root-0': 800, 'creative-ai-root-0': 4000, 'machine-learning-root-0': 800,
    'steam-barrier-root-0': 800, 'defect-f12-slimes-0': 800,
    'defect-f33-automaton-stasis-return-order-0': 500,
}


def seconds(value):
    require(type(value) in (int, float) and math.isfinite(value) and value >= 0, 'invalid seconds')
    return value


def end(call):
    return seconds(call['start_s']) + seconds(call['wall_s'])


def timeline(row):
    """Validate intervals independently of the proposed dependency graph."""
    stats = row['stats']
    wall = seconds(stats['wall_s'])
    require(0 < wall <= seconds(row['wall_s']), 'request interval')
    busy = finish = 0.
    totals = defaultdict(list)
    for c in sorted(stats['calls'], key=lambda x: x['start_s']):
        stop = end(c)
        require(c['wall_s'] > 0 and stop <= wall, 'call interval')
        require(math.isfinite(c['value']) and type(c['actions']) is int and c['actions'] >= 0, 'invalid plan')
        busy += max(0., stop - max(finish, c['start_s']))
        finish = max(finish, stop)
        previous = 0.
        require(c['stages'], 'missing stages')
        for stage in c['stages']:
            totals[stage['stage']].append(stage)
            start = seconds(stage['offset_s'])
            require(start >= previous, 'overlapping stages')
            previous = start + seconds(stage['wall_s'])
            require(previous <= c['wall_s'], 'stage exceeds call')
    require(math.isclose(busy, stats['native_busy_s'], abs_tol=1e-8), 'native interval union')
    require(totals.keys() == stats['stages'].keys(), 'stage set')
    for name, group in totals.items():
        summary = stats['stages'][name]
        require(summary['count'] == len(group) and
                summary['transitions'] == sum(s['transitions'] for s in group) and
                math.isclose(sum(s['wall_s'] for s in group), summary['worker_s'], abs_tol=1e-8),
                'stage totals')


def waves(row):
    """Sequential waves of parallel branches, each branch a chain of native calls."""
    calls = row['stats']['calls']
    groups = defaultdict(list)
    for c in calls:
        groups[c['index']].append(c)
    first = calls[0]
    require(first['index'] == 0 and first['branch'] == 'no-potion' and not first['slots'], 'opening')
    result = [[[first]]]
    if row['id'] not in MULTI:
        require(len(calls) == 1 and first['budget'] == SINGLE.get(row['id']), 'unknown call layout')
        return result

    budget, slots, pair = MULTI[row['id']]
    patterns = [()] + [(i,) for i in slots] + ([slots] if pair else [])
    require(set(groups) == set(range(len(patterns))), 'branch set')
    for i, bottles in enumerate(patterns):
        chain = groups[i]
        name = 'potion-' + '+'.join(map(str, bottles)) if bottles else 'no-potion'
        require([c['budget'] for c in chain] == [budget, 16*budget], 'refinement budget')
        require(all(c['branch'] == name and tuple(c['slots']) == bottles for c in chain), 'branch identity')
        require(all(chain[0][k] == chain[1][k] for k in ('generated', 'kill_thieves')), 'branch flags')
        require(end(chain[0]) <= chain[1]['start_s'], 'overlapping retries')
    parallel = [groups[0][1:]] + [groups[i+1] for i in range(len(slots))]
    require(len(parallel) <= row['workers'] and
            all(end(first) <= chain[0]['start_s'] for chain in parallel), 'opening dependency')
    result.append(parallel)
    if pair:
        follow = groups[len(slots)+1]
        require(max(end(chain[-1]) for chain in parallel) <= follow[0]['start_s'], 'pair dependency')
        result.append([follow])
    return result


def duration(c, scenario):
    elapsed = c['wall_s']
    if scenario == 'native100':
        return elapsed / 100
    if scenario == 'deep' and c['budget'] in (32000, 128000):
        return 0.
    if scenario == 'beam2048':
        return elapsed - sum(s['wall_s'] for s in c['stages'] if s['stage'] == 'beam' and s['width'] == 2048)
    return elapsed - sum(s['wall_s'] for s in c['stages'] if s['stage'] == scenario)


def path(graph, scenario=None):
    # Re-select the slowest branch in each wave after changing costs.
    def cost(chain):
        if scenario == 'keep' and chain[-1]['budget'] in (32000, 128000):
            first = chain[0] if len(chain) == 2 else graph[0][0][0]
            if refinement(first, chain[-1]) == 'keep':
                return sum(c['wall_s'] for c in chain[:-1])
        return sum(duration(c, scenario) for c in chain)
    return sum(max(map(cost, wave)) for wave in graph)


def refinement(a, b):
    # Same tie breaker as solver_search.better_plan. This is before route reduction.
    if b['value'] > a['value']:
        return 'higher'
    if b['value'] == a['value'] and b['actions'] < a['actions']:
        return 'shorter'
    return 'keep'


def load(log, reference=None):
    if reference is not None:
        require(not log.samefile(reference), 'need independent logs')
    files = [ROOT/'overlay/test/live-root.json', *(ROOT/'overlay/test/recorded').rglob('*-root.json'),
             *(ROOT/'fixtures/player-replays').glob('*.json')]
    hashes = {p.stem+'-0': hashlib.sha256(p.read_bytes()).hexdigest() for p in files}
    tiers = hashlib.sha256((ROOT/'overlay/headless_tiers.json').read_bytes()).hexdigest()
    require(len(files) == 10 and hashes.keys() == MULTI.keys() | SINGLE.keys(), 'fixture set changed')
    with log.open(encoding='utf8') as stream:
        rows = list(map(json.loads, stream))
    require(len(rows) == 10 and {r['id'] for r in rows} == hashes.keys(), 'missing or duplicate request')
    configs = set()
    expected = read(reference, 10) if reference else None
    for r in rows:
        key = r['id']
        actual = signature(r)
        if expected is not None:
            compare(expected[key], actual, key)
        else:
            require(r.get('matches') is True, key + ': need a verified log or --compare')
        require(r['fixture_sha256'] == hashes[key] and r['tiers_sha256'] == tiers and
                r['workers'] == 4 and r['budget'] == 8000, key + ': wrong inputs')
        s = r['stats']
        configs.add((r['native_sha256'], r['revision'], r['python'], r['platform'],
                     tuple(r['overrides']), s.get('mode'), s.get('width')))
        require(s.get('width', 2048) == 2048, key + ': wrong width')
        try:
            timeline(r)
            waves(r)
        except ValueError as exc:
            raise ValueError(f'{key}: {exc}') from exc
    require(len(configs) == 1, 'mixed builds or settings')
    return sorted(rows, key=lambda r: -r['wall_s'])


def report(rows):
    times = [r['wall_s'] for r in rows]
    total = sum(times)
    graphs = [waves(r) for r in rows]
    base = sum(path(g) for g in graphs)
    residual = total - base
    print(f'10 requests, wait {total:.6f}s, median {median(times):.6f}s, p95/max {max(times):.6f}s, '
          f'top three {sum(times[:3])/total:.3%}')
    print(f'path {base:.6f}s, residual {residual:.6f}s, frozen target {TARGET:.9f}s')
    print('native factor needed at fixed residual:',
          f'{base/(TARGET-residual):.2f}x' if residual < TARGET else 'unreachable')
    print('hypothetical only: scenario, remaining seconds, factor vs this log')
    for scenario in ('beam2048', 'beam', 'mcts', 'deep', 'keep', 'native100'):
        wait = residual + sum(path(g, scenario) for g in graphs)
        print(scenario, f'{wait:.6f}', f'{total/wait:.3f}x' if wait > 0 else 'unbounded')
    counts, worker = Counter(), Counter()
    for row, graph in zip(rows, graphs):
        print(row['id'], f"{row['wall_s']:.6f}s", 'recommendation', row['result']['recommendation'])
        first = graph[0][0][0]
        print('  opening', f"{first['wall_s']:.6f}s")
        if len(graph) > 1:
            print('  hypothetical seconds saved', *(f'{s}={path(graph)-path(graph,s):.4f}'
                  for s in ('beam2048', 'beam', 'mcts', 'deep', 'keep')))
        for wave in graph[1:]:
            for chain in wave:
                a, b = (first, chain[0]) if len(chain) == 1 else chain
                outcome = refinement(a, b)
                counts[outcome] += 1
                worker[outcome] += b['wall_s']
                print(' ', b['branch'], 'chain', f"{sum(c['wall_s'] for c in chain):.6f}s",
                      'refine', f"{b['wall_s']:.6f}s", outcome,
                      'hp', a['hp'], b['hp'], 'actions', a['actions'], b['actions'])
    for kind in ('higher', 'shorter', 'keep'):
        print(kind, counts[kind], 'refinements,', f'{worker[kind]:.6f} worker-s')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--compare', type=Path, help='independent reference with native call statistics')
    args = parser.parse_args()
    report(load(args.log, args.compare))
