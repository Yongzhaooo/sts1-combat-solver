"""Compare two --stats benchmark logs without loading a solver or a model."""
import argparse
import json
from pathlib import Path


def require(condition, where):
    if not condition:
        raise ValueError(where)


def fields(row, names):
    return {name: row[name] for name in names.split()}


def signature(row):
    """Preserve call order within a native index, ignoring interleaving across indices."""
    stats = row['stats']
    require(stats and stats['version'] == 1 and stats['op'] == 'solve'
            and stats['status'] == 'ready', 'need ready v1 solve records')
    require(not (row['interrupted'] or stats['interrupted'] or stats['incomplete_calls']
                 or stats['capped_calls']) and row.get('matches', True) is True, 'invalid run')
    for key in ('id', 'budget', 'workers', 'selected_sims'):
        require(row[key] == stats[key], 'stats.' + key)
    result = row['result']
    require(stats['selected'] == result['selected'] and stats['recommended'] == result['recommendation'],
            'inconsistent branch selection')
    require(result['selected'] in result['branches'] and
            (result['recommendation'] is None or result['recommendation'] in result['branches']),
            'missing branch witness')
    for plan in result['branches'].values():
        fields(plan, 'actions states outcome hp gold potions revival post_hp max_hp value')
    fields(result, 'command loss')
    calls = stats['calls']
    require(calls and len(calls) == stats['call_count'], 'call_count')
    groups = {}
    for i, call in enumerate(calls):
        require(not (call['overflow'] or call['memory_capped'] or 'error' in call), f'calls[{i}] invalid')
        item = fields(call, 'branch slots budget kill_thieves generated simulations transitions rounds '
                            'actions outcome hp value loop_beam_used fast_ready shortened_from smoke_prefixes r11_work')
        stages = [fields(s, 'stage width transitions') for s in call['stages']]
        require(sum(s['transitions'] for s in stages) == call['transitions'], f'calls[{i}] stage totals')
        item['stages'] = stages
        groups.setdefault(call['index'], []).append(item)
    for key in ('simulations', 'transitions'):
        require(sum(c[key] for c in calls) == stats[key], 'stats.' + key)
    out = fields(row, 'fixture_sha256 tiers_sha256 overrides budget workers')
    out.update(native=groups, selected_sims=row['selected_sims'], result=result)
    return out


def compare(left, right, path):
    if type(left) is not type(right):
        raise ValueError(path + ' type')
    if isinstance(left, dict):
        require(left.keys() == right.keys(), f'{path} keys {left.keys() ^ right.keys()}')
        for key in left:
            compare(left[key], right[key], f'{path}.{key}')
    elif isinstance(left, list):
        require(len(left) == len(right), f'{path} count {len(left)} vs {len(right)}')
        for i, (a, b) in enumerate(zip(left, right)):
            compare(a, b, f'{path}[{i}]')
    elif left != right:
        raise ValueError(path + ' differs')


def read(path, expected):
    rows = {}
    with path.open(encoding='utf8') as stream:
        for number, line in enumerate(stream, 1):
            try:
                row = json.loads(line)
                key = row['id']
                require(key not in rows, f'duplicate id {key}')
                rows[key] = signature(row)
            except (KeyError, TypeError, ValueError) as error:
                raise ValueError(f'{path}:{number} {error}') from error
    require(len(rows) == expected > 0, f'{path} expected {expected} requests, got {len(rows)}')
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('--expected', type=int, default=10)
    args = parser.parse_args()
    try:
        ref = read(args.reference, args.expected)
        compare(ref, read(args.candidate, args.expected), 'request')
    except ValueError as error:
        raise SystemExit(str(error)) from error
    calls = [c for r in ref.values() for group in r['native'].values() for c in group]
    print(len(ref), 'requests,', len(calls), 'calls,', sum(c['simulations'] for c in calls),
          'simulations,', sum(c['transitions'] for c in calls), 'transitions matched')


if __name__ == '__main__':
    main()
