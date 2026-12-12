"""Run the real Advisor.handle path on frozen game states. Excludes JVM, transport and startup."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess
import sys
import threading
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'overlay'))
from backend import Advisor
from search_status import soft_deadline, search_timeout


def digest(data):
    return hashlib.sha256(data).hexdigest()


def witness(advisor, reply):
    # Replay every selectable branch outside the timer. Include intermediate RNG/state,
    # since identical terminal HP can hide a different spend or action order.
    branches = {}
    for key, plan in advisor.branches.items():
        state = advisor.root.clone()
        trace = []
        for bits in plan['actions']:
            bits &= 0xffffffff
            assert advisor.search.sts.SearchAction.from_bits(bits).is_valid(state), key
            advisor.native_search.execute(state, bits)
            trace.append(str(state.state_digest()))
        assert (int(state.outcome), state.player.cur_hp) == (plan['outcome'], plan['hp']), key
        branches[key] = dict(actions=plan['actions'], states=digest(json.dumps(trace).encode()),
                             outcome=int(state.outcome), hp=state.player.cur_hp, gold=state.player.gold,
                             potions=list(state.potions), revival=list(advisor.native_search.revival_inventory(state)),
                             post_hp=plan['post_hp'], max_hp=plan['max_hp'], value=plan['value'])
    return dict(branches=branches, selected=reply['branch'], command=reply['command'],
                recommendation=reply['auto_recommendation']['branch'], loss=reply['loss'])


def run(a, request, profile):
    a.interrupt.clear()

    def stop():
        a.interrupt.set()
        a.native_search.cancel()

    timer = threading.Timer(soft_deadline(search_timeout(request['budget'])), stop)
    timer.start()
    try:
        start, cpu = time.perf_counter(), time.process_time()
        reply = a.handle(request)
        wall, used = time.perf_counter() - start, time.process_time() - cpu
    finally:
        timer.cancel()
        timer.join()
    assert reply['status'] == 'ready', reply['status']
    if profile and (not profile.last or profile.last['incomplete_calls']):
        raise RuntimeError(f"Incomplete native measurements for {request['id']}")
    return dict(wall_s=wall, cpu_s=used, interrupted=a.interrupt.is_set(),
                selected_sims=reply['simulations'], result=witness(a, reply),
                stats=profile.last if profile else None)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--stats', action='store_true')
    parser.add_argument('--compare', type=Path)
    parser.add_argument('--workers', type=int, default=4)
    parser.add_argument('--repeat', type=int, default=1)
    parser.add_argument('files', nargs='*', type=Path)
    args = parser.parse_args()
    paths = args.files or [ROOT / 'overlay/test/live-root.json',
                           *sorted((ROOT / 'overlay/test/recorded').rglob('*-root.json')),
                           *sorted((ROOT / 'fixtures/player-replays').glob('*.json'))]
    if args.repeat < 1 or len({p.stem for p in paths}) != len(paths):
        parser.error('need positive repeat count and distinct fixture names')
    control = {}
    if args.compare:
        for line in args.compare.read_text(encoding='utf-8').splitlines():
            row = json.loads(line)
            control[row['id']] = row
    a = Advisor()
    revision = subprocess.run(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True, capture_output=True)
    metadata = dict(revision=revision.stdout.strip() or 'unknown',
                    native_sha256=digest(Path(a.native_search.__file__).read_bytes()),
                    tiers_sha256=digest((ROOT / 'overlay/headless_tiers.json').read_bytes()),
                    python=platform.python_version(), platform=platform.platform(), cpus=os.cpu_count(),
                    workers=args.workers, budget=8000,
                    overrides=sorted(k for k in os.environ if k.startswith('STS_')))
    profile = None
    if args.stats:
        from request_stats import RequestStats
        profile = RequestStats(a)
    failed = []
    with args.out.open('x', encoding='utf-8') as out:
        for i in range(args.repeat):
            for path in paths:
                data = path.read_bytes()
                case = json.loads(data)
                key = f'{path.stem}-{i}'
                request = dict(op='solve', id=key, state=case.get('root', case),
                               budget=8000, search_workers=args.workers)
                row = dict(id=key, fixture_sha256=digest(data), **metadata, **run(a, request, profile))
                if args.compare:
                    old = control.pop(key)
                    row['matches'] = all(old[k] == row[k] for k in
                                         ('fixture_sha256', 'budget', 'workers', 'tiers_sha256', 'overrides',
                                          'result', 'selected_sims', 'interrupted'))
                if row['interrupted'] or not row.get('matches', True):
                    failed.append(key)
                print(json.dumps(row, ensure_ascii=False), file=out, flush=True)
                print(key, round(row['wall_s'], 3), row.get('matches', '-'), flush=True)
    if failed or control:
        raise SystemExit(f'Interrupted or mismatched: {failed}, missing: {list(control)}')


if __name__ == '__main__':
    main()
