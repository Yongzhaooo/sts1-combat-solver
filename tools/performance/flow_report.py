"""Summarize one verified flow log. Counts are events, not elapsed time."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path


def require(ok, message):
    if not ok:
        raise ValueError(message)


def aggregate(rows, fixed):
    groups = defaultdict(Counter)
    peaks = Counter()
    seen = set()
    heroes = Counter()
    calls = 0
    for row in rows:
        key = row['path' if fixed else 'id']
        require(key not in seen, f'{key}: duplicate')
        seen.add(key)
        if fixed:
            heroes[row['hero']] += 1
            plan = row['result']['plan']
            require(row['budget'] == 1000 and not plan['memory_capped'], key)
            pairs = [(row['stats'], plan['loop_beam_transitions'])]
        else:
            s = row['stats']
            require(row['matches'] and s['mode'] == 'flow' and s['width'] == 2048 and
                    not (s['interrupted'] or s['capped_calls'] or s['incomplete_calls']), key)
            pairs = [(call['experiment'], call['transitions']) for call in s['calls']]
            require(pairs and len(pairs) == s['call_count'], key)
        for counts, expected in pairs:
            calls += 1
            require('outside' in counts, key)
            beam = 0
            for label, values in counts.items():
                require(len(values) == 9 and all(type(x) is int and x >= 0 for x in values), key)
                actions, cards, monsters, peak, *hist = values
                require(sum(peak > n for n in (0, 1, 4, 8, 16)) ==
                        max((i+1 for i, n in enumerate(hist) if n), default=0), f'{key}: peak')
                site, _, kind = label.partition('.')
                require((label == 'outside' and actions == 0) or
                        (site in ('beam', 'tree', 'random', 'other') and actions > 0
                         and kind in ('card', 'potion', 'single', 'multi', 'end')), f'{key}: {label}')
                if site == 'beam':
                    beam += actions
                buckets = ['total', site]
                if kind:
                    buckets.append(kind)
                if fixed:
                    buckets.append(row['hero'])
                for name in buckets:
                    groups[name].update(actions=actions, cards=cards, monsters=monsters)
                    groups[name].update(dict(enumerate(hist)))
                    peaks[name] = max(peaks[name], peak)
            require(beam == expected, f'{key}: beam {beam} vs native {expected}')
    if fixed:
        require(heroes == Counter(IRONCLAD=2, THE_SILENT=2, DEFECT=2, WATCHER=2), 'need eight roots')
    else:
        require(len(seen) == 10, 'need ten requests')
    print(len(seen), 'inputs,', calls, 'native calls')
    print('group actions card_items monster_turns callbacks peak depth_1 depth_2_4 depth_5_8 depth_9_16 depth_17_plus')
    for name, values in groups.items():
        hist = [values[i] for i in range(5)]
        print(name, values['actions'], values['cards'], values['monsters'], sum(hist), peaks[name], *hist)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--fixed', action='store_true', help='verify.py eight roots instead of ten requests')
    args = parser.parse_args()
    with args.log.open(encoding='utf8') as stream:
        aggregate(map(json.loads, stream), args.fixed)
