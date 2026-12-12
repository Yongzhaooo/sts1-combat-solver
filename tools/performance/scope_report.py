"""Locate paired Echo/Rebound elapsed deltas. Requires the P5-D architecture tools on PYTHONPATH."""
import argparse
from collections import Counter
from pathlib import Path
from statistics import median

from check_search_work import compare, fields, require, signature
from paired_stream import check_build
from request_wait import ECHO, ENV, load, partition, read

STAGES = ('mcts','beam32','beam128','beam512','shorten','native_rest')


def check_scope(row, scope):
    stats = row['stats']
    require(stats['mode'] == 'scope_key' and stats['key_scope'] == scope and
            stats['width'] == 2048 and 'wait_events' in stats, 'invalid scope log')
    passes = 0
    for c in stats['calls']:
        observed = c['experiment']
        stages = [s for s in c['stages'] if s['stage'] in ('beam','shorten','cycle')]
        require(all(s['width'] != 2048 for s in stages), 'unexpected width 2048')
        n = len(stages)
        passes += n
        compare(dict(scalar_passes=n if scope == 'wide' else 0,
                     fused_passes=n if scope == 'all' else 0), observed, 'pass counters')
    require(passes, 'no beam passes')
    return passes


def detail(row):
    cost,winners = partition(row)
    require(winners == [0,1,3], 'critical branch changed')
    x = Counter({k:cost[k] for k in STAGES})
    x['outside'] = row['wall_s']-sum(x.values())
    x['wall'] = row['wall_s']
    x['cpu'] = row['cpu_s']
    return x


def summarize(pairs):
    print('paired changes in seconds, second treatment minus first')
    for i,(a,b) in enumerate(pairs,1):
        print(i, *(f'{k}={b[k]-a[k]:+.6f}' for k in a))
    for k in pairs[0][0]:
        a,b = ([side[k] for side in series] for series in zip(*pairs))
        print(k, 'medians', f'{median(a):.6f}', f'{median(b):.6f}',
              'slower pairs',sum(y>x for x,y in zip(a,b)), '/',len(a))


def prior(control, folder):
    hashes,config,pairs = {},None,[]
    for i in range(1,5):
        pair = []
        for mode in ('k1','stream_fast'):
            rows = load(folder/f'{i}-{mode}.jsonl',control)
            config = check_build(rows,mode,hashes,config)
            pair.append(detail(next(r for r in rows if r['id'] == ECHO)))
        pairs.append(pair)
    return pairs


def scoped(reference, folder):
    settings = None
    pairs = []
    for i in (1,2):
        pair = []
        for scope in ('wide','all'):
            rows = read(folder/f'{i}-{scope}.jsonl')
            require(len(rows) == 1 and rows[0]['id'] == ECHO and rows[0]['matches'] is True,
                    'need matched echo request')
            r = rows[0]
            compare(signature(reference),signature(r),ECHO)
            current = fields(r,ENV+' revision')
            if settings is None:
                settings = current
            compare(settings,current,'mixed builds')
            require(r['native_sha256'] and r['native_sha256'] != reference['native_sha256'], 'need scope binary')
            n = check_scope(r,scope)
            pair.append(detail(r))
            print(i, scope, n, 'passes')
        pairs.append(pair)
    return pairs


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('control',type=Path)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--prior',type=Path)
    mode.add_argument('--scoped',type=Path)
    args = parser.parse_args()
    ref = next(r for r in load(args.control) if r['id'] == ECHO)
    summarize(prior(args.control,args.prior) if args.prior else scoped(ref,args.scoped))
