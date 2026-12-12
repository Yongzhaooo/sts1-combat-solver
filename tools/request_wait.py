"""Account for elapsed time in frozen requests without adding concurrent workers."""
import argparse
from collections import Counter
import json
import math
from pathlib import Path
from statistics import median

from check_search_work import compare, fields, require, signature
from request_path import end, load, path, seconds, timeline, waves, TARGET

PHASES = ['导入战斗状态', '核对游戏与模拟状态', '搜索战斗路线', '生成路线与推荐']
EVENTS = ('reduce_plan', 'reduce_blocks', 'drop_potions', 'recommend')
RESULT = 'fixture_sha256 tiers_sha256 overrides budget workers selected_sims interrupted result'
ENV = 'native_sha256 python platform cpus'
ECHO = 'defect-f33-automaton-echo-rebound-0'


def partition(row):
    """Select by native duration per wave. Separately subdivide time outside all calls."""
    timeline(row)
    graph = waves(row)
    stats = row['stats']
    phases = stats['phases']
    require([p['phase'] for p in phases] == PHASES, 'unexpected phases')
    times = [seconds(p['start_s']) for p in phases]
    wall = stats['wall_s']
    require(times == sorted(times) and times[-1] <= wall, 'phase order')
    begin, check, search, finish = times
    calls = [(c['start_s'],end(c)) for c in stats['calls']]
    require(all(search <= a < b <= finish for a,b in calls), 'call outside search')
    first, last = min(a for a,b in calls), max(b for a,b in calls)
    events = []
    for e in stats.get('wait_events', []):
        a,b = seconds(e['start_s']), seconds(e['end_s'])
        name = e['name']
        require(name in EVENTS and search <= a <= b <= wall and
                (b <= finish or (name == 'recommend' and a >= finish)), 'invalid event')
        events.append((a,b,name))
    if 'wait_events' in stats:
        counts = Counter(name for a,b,name in events)
        require(counts['reduce_plan'] == counts['reduce_blocks'] ==
                len({c['index'] for c in stats['calls']}) and
                sum(a >= finish for a,b,name in events) == 1, 'incomplete events')

    cost = Counter(outer=row['wall_s']-wall, prepare=begin, ingest=check-begin, check=search-check)
    # Use all interval boundaries. Work hidden by any native call is never added twice.
    cuts = {search,finish,wall}
    for a,b in calls:
        cuts.update((a,b))
    for a,b,_ in events:
        cuts.update((a,b))
    points = sorted(cuts)
    busy = 0.
    for a,b in zip(points,points[1:]):
        if any(x <= a and b <= y for x,y in calls):
            busy += b-a
            continue
        active = [name for x,y,name in events if x <= a and b <= y]
        if active:
            key = active[0] if len(active) == 1 else 'concurrent_python'
        elif a >= finish:
            key = 'reply'
        elif b <= first:
            key = 'launch'
        elif a >= last:
            key = 'drain'
        else:
            key = 'between'
        cost[key] += b-a

    winners = []
    for wave in graph:
        chain = max(wave, key=lambda chain: sum(c['wall_s'] for c in chain))
        winners.append(chain[0]['index'])
        for c in chain:
            for stage in c['stages']:
                name = stage['stage']
                require(name in ('mcts','beam','cycle','shorten'), 'unknown stage')
                if name == 'beam':
                    name += str(stage['width'])
                cost[name] += stage['wall_s']
            cost['native_rest'] += c['wall_s']-sum(s['wall_s'] for s in c['stages'])
    cost['stagger'] = busy-path(graph)
    require(min(cost.values()) >= -1e-8 and
            math.isclose(sum(cost.values()), row['wall_s'], abs_tol=1e-8, rel_tol=0), 'wait balance')
    return cost, winners


def repeated(rows, reference, profile):
    """Verify both sweeps in recorded order before dropping repeat suffixes for P5-A."""
    require(len(rows) == 2*len(reference) and reference, 'need two complete sweeps')
    result = [[],[]]
    for i,r in enumerate(rows):
        repeat, position = divmod(i,len(reference))
        base = reference[position]
        key = base['id']
        require(key.endswith('-0') and r['id'] == key[:-1]+str(repeat), 'request order or repeat')
        compare(fields(base,RESULT+' '+ENV), fields(r,RESULT+' '+ENV), key)
        require(r.get('matches',True) is True and seconds(r['wall_s']) > 0, 'invalid run')
        seconds(r['cpu_s'])
        if profile:
            compare(signature(base), signature(r), key)
            require('mode' not in r['stats'] and 'wait_events' not in r['stats'], 'unexpected probes')
            normalized = dict(r, id=key, stats=dict(r['stats'],id=key))
            partition(normalized)
        else:
            require(r['stats'] is None, 'expected stats off')
            normalized = dict(r,id=key)
        result[repeat].append(normalized)
    return result


def report(label, rows):
    times = [r['wall_s'] for r in rows]
    print(label, 'n',len(rows),'total, median, p95/max, first in order, cpu',
          *(f'{v:.6f}' for v in (sum(times),median(times),max(times),times[0],sum(r['cpu_s'] for r in rows))))
    if rows[0]['stats'] is None:
        return
    total = Counter()
    for r in rows:
        cost, winners = partition(r)
        total.update(cost)
        if r['id'] == ECHO:
            print('Echo/Rebound path', winners, *(f'{k}={v:.6f}' for k,v in cost.items()))
            if 'wait_events' in r['stats']:
                _,parallel,pair = waves(r)
                start = max(end(chain[-1]) for chain in parallel)
                stop = pair[0][0]['start_s']
                print('Echo/Rebound gap before pair', f'{stop-start:.6f}')
                for e in r['stats']['wait_events']:
                    elapsed = min(stop,e['end_s'])-max(start,e['start_s'])
                    if elapsed > 0:
                        print('  intersecting interval', e['name'], f'{elapsed:.6f}')
    native = sum(path(waves(r)) for r in rows)
    residual = sum(times)-native
    print('seconds', *(f'{k}={v:.6f}' for k,v in total.items()))
    print('path, residual, native100, required factor', f'{native:.6f}', f'{residual:.6f}',
          f'{residual+native/100:.6f}',
          f'{native/(TARGET-residual):.2f}' if residual<TARGET else 'unreachable')


def read(file):
    return list(map(json.loads,file.read_text(encoding='utf8').splitlines()))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('control', type=Path)
    parser.add_argument('--plain', type=Path, required=True)
    parser.add_argument('--stats', type=Path, required=True)
    parser.add_argument('--trace', type=Path)
    args = parser.parse_args()
    checked = {r['id']:r for r in load(args.control)}
    control = [checked[r['id']] for r in read(args.control)]
    require(all(r['stats'].get('mode','ref') == 'ref' for r in control), 'need reference build')
    plain, stats = read(args.plain), read(args.stats)
    require(len({r['revision'] for r in plain+stats}) == 1, 'mixed revisions')
    batches = [('control',control)]
    for label,rows,profile in [('plain',plain,False),('stats',stats,True)]:
        for i,batch in enumerate(repeated(rows,control,profile)):
            batches.append((label+str(i),batch))
    if args.trace:
        trace = load(args.trace,args.control)
        require([r['id'] for r in read(args.trace)] == [r['id'] for r in control],
                'trace request order')
        for r in trace:
            compare(fields(checked[r['id']],ENV),fields(r,ENV),r['id'])
            require(r['stats']['mode'] == 'ref' and 'wait_events' in r['stats'], 'missing ref trace')
            partition(r)
        by_id = {r['id']:r for r in trace}
        batches.append(('trace',[by_id[r['id']] for r in control]))
    for label,batch in batches:
        report(label,batch)


if __name__ == '__main__':
    main()
