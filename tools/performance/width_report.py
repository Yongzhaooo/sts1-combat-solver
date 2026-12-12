"""Exclusive cycles per pass and separate counts of executed sibling actions."""
import argparse
from collections import Counter
import json
from pathlib import Path

from cycle_report import number, observations, parse_call, require
from cycle_tags import GROUPS, PARTS

LABELS = {-128: 'shorten', 8: 'cycle', 32: 'w32', 128: 'w128', 512: 'w512', 2048: 'w2048'}
PHASES = ('plan', 'tree', 'random', *LABELS.values())
REASONS = ('pass', 'decision', 'callbacks', 'capacity', 'cards')
FIELDS = ('parents', 'all', 'macros', *REASONS, 'eligible', 'callbacks_any', 'cards_any',
          'siblings4', 'siblings8', 'plays', 'runs2', 'runs4', 'runs8')


def passes(call):
    expected = Counter()
    for s in call['stages']:
        if s['stage'] in ('beam', 'shorten', 'cycle'):
            width = -s['width'] if s['stage'] == 'shorten' else s['width']
            require(width in LABELS and (s['stage'] == 'cycle') == (width == 8), 'unexpected pass')
            expected[width] += s['transitions']
    require(sum(expected.values()) == call['transitions'], 'stage total')
    return expected


def check_cases(obs, key, expected=None):
    result = {}
    for w, values in obs.items():
        require(w in {str(i) for i in LABELS} and len(values) == len(FIELDS)
                and all(map(number, values)), key + ': bad width record')
        c = Counter(dict(zip(FIELDS, values)))
        n, parents = c['all'], c['parents']
        require(parents <= n and bool(n) == bool(parents) and
                sum(c[k] for k in REASONS) + c['eligible'] == n and
                c['pass'] == (n if int(w) <= 8 else 0), key + ': partition')
        for f in ('callbacks', 'cards'):
            require(c[f] <= c[f+'_any'] <= n, key + ': queue')
        require(c['siblings8'] <= c['siblings4'] <= n and
                c['runs8'] <= c['runs4'] <= c['runs2'] <= c['plays'] <= n and
                c['runs8'] <= c['siblings8'] and c['runs4'] <= c['siblings4'], key + ': batch')
        for k in ('siblings4', 'siblings8', 'runs2', 'runs4', 'runs8'):
            require(c[k] % int(k[-1]) == 0, key + ': incomplete batch')
        for size in (4, 8):
            require(n-c['siblings'+str(size)] <= (size-1)*parents, key + ': missing siblings')
        result[int(w)] = c
    if expected is not None:
        require(result.keys() == expected.keys() and
                all(c['all'] + c['macros'] == expected[w] for w,c in result.items()),
                key + ': pass transitions')
    return result


def validate(rows, counting, fixed=False):
    mode = 'width_cases' if counting else 'width_cost'
    list(observations(rows, fixed, (mode,)))
    data = {}
    for row in rows:
        key = row['path' if fixed else 'id']
        calls = [dict(experiment=row['stats'])] if fixed else row['stats']['calls']
        for i, call in enumerate(calls):
            tag = f'{key}/{i}'
            obs = call['experiment']
            expected = None if fixed else passes(call)
            if counting:
                part = check_cases(obs, tag, expected)
                if fixed:
                    require(sum(c['all']+c['macros'] for c in part.values()) ==
                            row['result']['plan']['loop_beam_transitions'], tag + ': fixed transitions')
            else:
                part = parse_call(obs, tag, phases=PHASES)
                if not fixed:
                    allowed = {'tree','random','plan'} | {LABELS[w] for w in expected}
                    require(all(p in allowed for p,_ in part), tag + ': sample outside pass')
                    require(not expected[2048] or any(p == 'w2048' for p,_ in part),
                            tag + ': missing wide samples')
            data[key, i] = part
    return data


def validate_corpus(rows, counting):
    from same_report import corpus
    corpus(rows)
    data = {}
    for row in rows:
        if 'error' in row:
            continue
        key, obs = row['path'], row['stats']
        if counting:
            part = check_cases(obs, key)
            require(sum(c['all']+c['macros'] for c in part.values()) ==
                    row['result']['plan']['loop_beam_transitions'], key + ': corpus transitions')
            if 2048 in part:
                print(key, 'w2048', part[2048]['all'])
        else:
            part = parse_call(obs, key, phases=PHASES)
        data[key, 0] = part
    return data


def check_previous(rows, previous, data):
    """Compare P5-B exclusions per index and occurrence, ignoring worker interleaving."""
    from overlap_report import summarize
    summarize(previous)
    old = {r['id']:r for r in previous}
    for r in rows:
        key = r['id']
        other = old[key]
        require(all(r[f] == other[f] for f in ('fixture_sha256','tiers_sha256','overrides','result')),
                key + ': changed inputs or output')
        pending = {}
        for call in other['stats']['calls']:
            pending.setdefault(call['index'], []).append(call)
        for i, call in enumerate(r['stats']['calls']):
            require(pending.get(call['index']), key + ': extra call')
            prior = pending[call['index']].pop(0)
            require(all(call[f] == prior[f] for f in ('budget','slots','branch','transitions')),
                    key + ': changed call')
            obs = prior['experiment']
            current = data[key, i]
            require(set(map(str, current)) == set(obs['widths']) and
                    sum(c['macros'] for c in current.values()) == obs['macros'], key + ': incomplete widths')
            for w, c in current.items():
                require(obs['widths'][str(w)][:2] == [c['all'], c['all']-c['eligible']],
                        f'{key}/{i}/{w}: changed exclusions')
        require(not any(pending.values()), key + ': missing call')


def display(data, counting):
    if counting:
        print('width', *FIELDS)
        for w in LABELS:
            counts = sum((part[w] for part in data.values() if w in part), Counter())
            if counts:
                print(w, *(counts[k] for k in FIELDS))
        return
    costs = sum(data.values(), Counter())
    total = sum(costs.values())
    require(total > 0, 'no cycles')
    print('phase  %total', *GROUPS, '(within phase)')
    for p in PHASES:
        n = sum(costs[p,k] for k in PARTS)
        if n:
            print(p, f'{n/total:.3%}', *(f'{sum(costs[p,k] for k in parts)/n:.3%}'
                                       for parts in GROUPS.values()))
    wide = sum(costs['w2048',k] for k in PARTS)
    if wide:
        print('within w2048', *(f'{k}={costs["w2048",k]/wide:.3%}' for k in PARTS if costs['w2048',k]))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('file', type=Path)
    parser.add_argument('--cases', action='store_true')
    roots = parser.add_mutually_exclusive_group()
    roots.add_argument('--fixed', action='store_true')
    roots.add_argument('--corpus', action='store_true')
    parser.add_argument('--previous', type=Path, help='P5-B overlap request log')
    parser.add_argument('--request', help='show one request after validating the full set')
    args = parser.parse_args()
    if args.previous and (args.fixed or args.corpus or not args.cases):
        parser.error('use --previous with full --cases only')
    rows = list(map(json.loads, args.file.read_text(encoding='utf8').splitlines()))
    data = (validate_corpus(rows, args.cases) if args.corpus else
            validate(rows, args.cases, args.fixed))
    if args.previous:
        check_previous(rows, list(map(json.loads, args.previous.read_text(encoding='utf8').splitlines())), data)
        print('matched P5-B exclusions')
    if args.request:
        data = {k:v for k,v in data.items() if k[0] == args.request}
        require(data, 'unknown request')
    if not args.cases:
        print(len(data), 'calls,', sum(sum(v.values()) for v in data.values()), 'assigned cycles')
    display(data, args.cases)
