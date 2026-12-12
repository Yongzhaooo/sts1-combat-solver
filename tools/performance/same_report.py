"""Check the conditional assignment audit before reporting nonempty skip rates."""
import argparse
from collections import Counter
import json
from pathlib import Path

from copy_report import SITES
from cycle_report import number, observations, require

FIELDS = ('exhaust', 'powers', 'bombs')
COUNTS = ('visits', 'nonempty', 'length', 'identical', 'equal', 'elements', 'skipped')


def corpus(rows):
    """Only for the 511-row log already checked against the upstream control by verify.py."""
    seen, groups, blocked = set(), {}, Counter()
    for row in rows:
        key, hero = row['path'], row['hero']
        require(key not in seen and row['budget'] == 250, key + ': duplicate or wrong budget')
        seen.add(key)
        if 'error' in row:
            require(row['error'] and 'result' not in row and 'stats' not in row, key + ': rejection')
            blocked[hero] += 1
        else:
            require(not row['result']['plan']['memory_capped'], key + ': capped')
            groups.setdefault(hero, []).append((key, row['stats']))
    require(blocked == Counter(DEFECT=155, WATCHER=2) and
            {h: len(g) for h, g in groups.items()} == dict(IRONCLAD=7, DEFECT=61, THE_SILENT=22, WATCHER=264),
            'unexpected corpus coverage')
    return groups


def audit(entries):
    sites = {(site, field): Counter() for site in SITES for field in FIELDS}
    calls = 0
    for key, obs in entries:
        calls += 1
        require(set(obs) == set(SITES), key + ': sites')
        for site in SITES:
            where = key + '/' + site
            require(len(obs[site]) == len(FIELDS), where + ': fields')
            visits = set()
            for field, row in zip(FIELDS, obs[site]):
                path = where + '/' + field
                require(len(row) == len(COUNTS) and all(map(number, row)), path + ': counters')
                n, live, length, hits, equal, elements, skipped = row
                visits.add(n)
                require(hits <= equal <= length <= live <= n, path + ': equality')
                require(skipped >= hits and elements-skipped >= live-hits and
                        bool(hits) == bool(skipped) and
                        (hits < live or elements == skipped), path + ': elements')
                sites[site, field].update(dict(zip(COUNTS, row)))
            require(len(visits) == 1, where + ': assignment counts disagree')
    require(any(c['nonempty'] for c in sites.values()), 'no nonempty lists')
    return calls, sites


def rate(n, d):
    return f'{n/d:.3%}' if d else '-'


def display(calls, sites):
    print(calls, 'calls')
    print('site field', *COUNTS, 'identical/nonempty equal/nonempty skipped/elements')
    for field in FIELDS:
        total = sum((sites[s, field] for s in SITES), Counter())
        for site in (*SITES, 'total'):
            c = total if site == 'total' else sites[site, field]
            print(site, field, *(c[k] for k in COUNTS),
                  rate(c['identical'], c['nonempty']), rate(c['equal'], c['nonempty']),
                  rate(c['skipped'], c['elements']))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('file', type=Path)
    kind = parser.add_mutually_exclusive_group()
    kind.add_argument('--fixed', action='store_true')
    kind.add_argument('--corpus', action='store_true', help='verified 511-row log, by character')
    args = parser.parse_args()
    with args.file.open(encoding='utf8') as stream:
        rows = map(json.loads, stream)
        if args.corpus:
            for hero, entries in corpus(rows).items():
                print(hero)
                display(*audit(entries))
        else:
            display(*audit(observations(rows, args.fixed, ('same_audit',))))
