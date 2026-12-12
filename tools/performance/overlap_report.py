"""Validate sampled ordinary beam actions and separate repeat sources."""
import argparse
from collections import Counter
import json
from pathlib import Path

from cycle_report import number, observations, require

FIELDS = ('all', 'blocked', 'sampled', 'unknown', 'fresh', 'budget', 'width', 'local',
          'budget_other', 'width_other', 'local_other')
REPEATS = ('budget', 'width', 'local')


def validate(obs, key, budget, ordinal, records, transitions, stages=None):
    require(set(obs) == {'widths', 'macros', 'ordinal', 'budget', 'bytes', 'records'} and
            all(number(obs[k]) for k in obs if k != 'widths'), key + ': schema')
    require(obs['ordinal'] == ordinal and obs['budget'] == budget, key + ': call order or budget')
    require(obs['bytes'] <= 96*1024*1024 and obs['records'] <= 60000 and
            bool(obs['bytes']) == bool(obs['records']), key + ': record limit')
    widths = {}
    for w, values in obs['widths'].items():
        require(w in ('-128', '8', '32', '128', '512', '2048') and
                len(values) == len(FIELDS) and all(map(number, values)), key + ': width counters')
        c = Counter(dict(zip(FIELDS, values)))
        require(c['blocked'] + c['sampled'] <= c['all'] and
                (int(w) > 8 or c['blocked'] == c['all']), key + ': scope')
        require(c['fresh'] + c['unknown'] + sum(c[k] for k in REPEATS) == c['sampled'] and
                all(c[k+'_other'] <= c[k] for k in REPEATS), key + ': partition')
        widths[int(w)] = c
    total = sum(widths.values(), Counter())
    require(total['all'] + obs['macros'] == transitions, key + ': transitions')
    require(total['fresh'] + records == obs['records'] and total['budget'] <= records,
            key + ': branch history')
    if stages is not None:
        expected = Counter()
        for s in stages:
            if s['stage'] in ('cycle', 'shorten', 'beam'):
                w = -s['width'] if s['stage'] == 'shorten' else s['width']
                expected[w] += s['transitions']
        # Macros occur inside a pass. Their action counter is per call.
        require(number(transitions) and sum(expected.values()) == transitions and
                all(v['all'] <= expected[w] for w, v in widths.items()), key + ': stage totals')
    return total, widths


def summarize(rows, fixed=False, full=False):
    # Verify complete input, call status and build identity before emitting any result.
    if full:
        from same_report import corpus
        corpus(rows)
        rows = [r for r in rows if 'result' in r]
        fixed = True
    else:
        list(observations(rows, fixed, ('overlap',)))
    totals, widths, groups = Counter(), {}, {}
    peak = 0
    for row in rows:
        key = row['path' if fixed else 'id']
        history, counts = {}, Counter()
        if fixed:
            calls = [dict(index=0, budget=row['budget'], experiment=row['stats'],
                          transitions=row['result']['plan']['loop_beam_transitions'])]
        else:
            calls = row['stats']['calls']
        for call in calls:
            index, obs = call['index'], call['experiment']
            n, records = history.get(index, (0, 0))
            c, parts = validate(obs, f'{key}/{index}/{n+1}', call['budget'], n+1,
                                records, call['transitions'], None if fixed else call['stages'])
            history[index] = n+1, obs['records']
            c['macros'] = obs['macros']
            counts.update(c)
            for w, part in parts.items():
                widths.setdefault(w, Counter()).update(part)
            peak = max(peak, obs['bytes'])
        totals.update(counts)
        groups.setdefault(row['hero'] if full else key, Counter()).update(counts)
    require(totals['fresh'] > 0, 'no usable samples')
    return totals, groups, widths, peak


def show(key, c):
    valid = c['sampled'] - c['unknown']
    hits = sum(c[k] for k in REPEATS)
    other = sum(c[k+'_other'] for k in REPEATS)
    print(key, *(c[k] for k in FIELDS), valid, hits, other,
          f'{hits/valid:.3%}' if valid else '-')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('file', type=Path)
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--fixed', action='store_true')
    group.add_argument('--corpus', action='store_true', help='511 rows verified against the control')
    args = parser.parse_args()
    with args.file.open(encoding='utf8') as stream:
        total, groups, widths, peak = summarize(list(map(json.loads, stream)), args.fixed, args.corpus)
    print('group', *FIELDS, 'valid repeats other repeats/valid')
    for key, counts in groups.items():
        show(key, counts)
    for w in sorted(widths):
        show(w, widths[w])
    show('total', total)
    print('macros', total['macros'], 'max payload bytes at branch call end', peak)
