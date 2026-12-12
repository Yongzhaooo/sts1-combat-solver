"""Report member assignments and audit visits independently, without matching replay counts."""
import argparse
from collections import Counter
from pathlib import Path
import json

from copy_layout import MEMBER_PARTS
from cycle_report import number, observations, require, summarize
from limits import speed

SITES = ('beam', 'restore', 'save')
COUNTS = ('assignments', 'checked', 'draw', 'discard', 'exhaust', 'grows',
          'monsters', 'hand', 'callbacks', 'card_queue')
SIZES = ('state', 'player', 'status_table', 'monsters', 'card_manager', 'card', 'callbacks', 'card_queue')
CATEGORIES = {
    'player': ('hero', 'statuses', 'powers'),
    'piles': ('drawpile', 'discardpile', 'exhaustpile'),
    'queues': ('callbacks', 'cardqueue'),
    'monsters': ('monsters',),
    'rng': ('rng',),
    'hand': ('hand',),
    'misc': ('metadata', 'choice'),
}


def audit(rows, fixed=False):
    sites = {name: Counter() for name in SITES}
    sizes = set()
    calls = 0
    for key, obs in observations(rows, fixed, ('copy_audit',)):
        calls += 1
        require(set(obs) == {*SITES, 'bytes'}, key + ': wrong sites')
        require(len(obs['bytes']) == len(SIZES) and all(number(v) and v for v in obs['bytes']), key)
        sizes.add(tuple(obs['bytes']))
        for name in SITES:
            values = obs[name]
            require(len(values) == len(COUNTS) and all(number(v) for v in values), key + '/' + name)
            c = dict(zip(COUNTS, values))
            n = c['assignments']
            require(c['checked'] == (n+4092)//4093, key + '/' + name + ': digest checks')
            cards = c['draw'] + c['discard'] + c['exhaust']
            require(c['grows'] <= min(3*n, cards) and c['hand'] <= 10*n and c['monsters'] <= 5*n,
                    key + '/' + name + ': impossible count')
            require(n or not any(values), key + ': events without assignments')
            sites[name].update(c)
    require(len(sizes) == 1, 'mixed layouts')
    require(any(site['assignments'] for site in sites.values()), 'no assignments')
    return calls, sites, dict(zip(SIZES, sizes.pop()))


def partition(result):
    costs = result['costs']
    for phase, name in costs:
        if name in MEMBER_PARTS:
            require(phase in ('beam', 'tree') and (name != 'fresh' or phase == 'beam'),
                    'unexpected copy site')
    categories = {category: sum(result['parts'][n] for n in names)
                  for category, names in CATEGORIES.items()}
    assigned = sum(categories.values())
    expected = sum(result['parts'][n] for n in MEMBER_PARTS if n != 'fresh')
    require(assigned == expected and assigned > 0, 'no usable member samples or overlapping categories')
    return assigned, categories


def display(result):
    assigned, groups = partition(result)
    total, costs = result['total'], result['costs']
    print(result['calls'], 'calls,', result['samples'], 'samples, tail / assigned',
          f"{result['tail']/total:.4%}")
    print(f"all state {result['groups']['state']/total:.3%}, tagged assignments {assigned/total:.3%}")
    print('category    % assignments   % total    % beam/all   % tree/all    limit')
    for name, value in sorted(groups.items(), key=lambda x: -x[1]):
        beam = sum(costs['beam', part] for part in CATEGORIES[name])
        tree = sum(costs['tree', part] for part in CATEGORIES[name])
        print(f'{name:12} {value/assigned:12.3%} {value/total:10.3%} {beam/total:12.3%}'
              f' {tree/total:12.3%} {speed(value/total):8.3f}')
    print('detail, % of all assigned cycles')
    for part in (*MEMBER_PARTS, 'pool', 'release', 'copy', 'save', 'restore'):
        print(f"{part:15} {result['parts'][part]/total:.3%}")


def exhaust_detail(rows, is_audit):
    """After validating all rows, show the sensitivity to removing each request."""
    pairs = {}
    for row in rows:
        exhaust = total = 0
        for call in row['stats']['calls']:
            obs = call['experiment']
            if is_audit:
                for site in SITES:
                    counts = dict(zip(COUNTS, obs[site]))
                    exhaust += counts['exhaust']
                    total += counts['draw'] + counts['discard'] + counts['exhaust']
            else:
                exhaust += sum(v[1] for k, v in obs['bins'].items() if k.endswith('.exhaustpile'))
                total += obs['elapsed'] - obs['tail']
        pairs[row['id']] = exhaust, total
    all_exhaust = sum(n for n, _ in pairs.values())
    all_total = sum(t for _, t in pairs.values())
    for key, (n, t) in pairs.items():
        yield key, n, t, n/all_exhaust if all_exhaust else None, (
            (all_exhaust-n)/(all_total-t) if all_total > t else None)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('file', type=Path)
    parser.add_argument('--fixed', action='store_true')
    parser.add_argument('--audit', action='store_true')
    parser.add_argument('--by-request', action='store_true', help='exhaust pile sensitivity')
    args = parser.parse_args()
    if args.fixed and args.by_request:
        parser.error('request breakdown requires full requests')
    with args.file.open(encoding='utf8') as stream:
        rows = list(map(json.loads, stream))
        if args.audit:
            calls, sites, sizes = audit(rows, args.fixed)
            print(calls, 'calls, inline bytes', sizes)
            print('site', *COUNTS)
            for site, counts in sites.items():
                print(site, *(counts[k] for k in COUNTS))
            totals = sum(sites.values(), Counter())
            print('total', *(totals[k] for k in COUNTS))
            n = totals['assignments']
            cards = totals['draw'] + totals['discard'] + totals['exhaust']
            print(f"pile cards per assignment {cards/n:.3f}, "
                  f"insufficient capacity per pile assignment {totals['grows']/(3*n):.4%}")
        else:
            display(summarize(rows, args.fixed, MEMBER_PARTS))
        if args.by_request:
            unit = 'pile cards' if args.audit else 'assigned cycles'
            print(f'id, exhaust, total ({unit}), share of exhaust, exhaust/total without request')
            for key, n, t, share, without in exhaust_detail(rows, args.audit):
                print(key, n, t, '-' if share is None else f'{share:.3%}',
                      '-' if without is None else f'{without:.3%}')
