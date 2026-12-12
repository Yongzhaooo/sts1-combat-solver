"""Exercise opt-in accounting across the real tier wrapper, raw plans, and request failures."""
import json
from pathlib import Path
import sys
import tempfile
from contextlib import redirect_stderr
from io import StringIO
from concurrent.futures import ThreadPoolExecutor

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'overlay'))
from backend import Advisor
from request_stats import RequestStats, summarize


def snapshot():
    return json.loads((root / 'overlay/test/live-root.json').read_text(encoding='utf-8'))


a = Advisor()
raw = a.native_search
plain = a.handle(dict(op='solve', state=snapshot(), budget=8000))
actions = list(a.plan['actions'])
assert a.stats is None
with tempfile.TemporaryDirectory() as folder:
    path = Path(folder) / 'stats.jsonl'
    stats = RequestStats(a, path)
    reply = a.handle(dict(id=1, op='solve', state=snapshot(), budget=8000))
    assert list(a.plan['actions']) == actions
    for key in ('outcome', 'command', 'route', 'branch', 'simulations', 'auto_recommendation'):
        assert reply[key] == plain[key], key
    assert set(reply) == set(plain)
    row = stats.last
    assert row['call_count'] == 1 and row['simulations'] == reply['simulations']
    assert row['calls'][0]['budget'] == 800 and row['budget'] == 8000
    assert row['first_win_s'] is not None and 0 < row['native_busy_s'] <= row['wall_s']
    assert row['stages']['mcts']['count'] == 1
    # No residual calls/HP for a rejected request, or a request selecting an existing line.
    try:
        a.handle(dict(id=2, op='solve', state={}))
    except ValueError:
        pass
    else:
        raise AssertionError('invalid request accepted')
    assert stats.last['status'] == 'error' and stats.last['calls'] == []
    a.handle(dict(id=3, op='choose', branch='no-potion', state=snapshot()))
    assert stats.last['call_count'] == 0 and stats.last['simulations'] == 0
    assert [json.loads(s)['id'] for s in path.read_text(encoding='utf-8').splitlines()] == [1, 2, 3]
    # Writing telemetry to a directory must not break the actual request.
    stats.path = Path(folder)
    errors = StringIO()
    with redirect_stderr(errors):
        assert a.handle(dict(id=4, op='solve', state=snapshot()))['command'] == plain['command']
    assert 'statistics unavailable' in errors.getvalue()
    stats.path = None

# The facade is below the tier divisor. Exercise two simultaneous native calls
# on independent indices, including an unselected result. No pre-recorded timings.
raw.resume()
a.searching = [(0, 'a', 'a'), (1, 'b', 'b')]
def both(request):
    with ThreadPoolExecutor(max_workers=2) as pool:
        futures = [pool.submit(raw.plan_unscaled, a.root, 2000, [], 0, i) for i in range(2)]
        results = [f.result() for f in futures]
    return dict(status='ready', simulations=results[0]['simulations'], expected=sum(x['simulations'] for x in results))


reply = stats.handle(dict(op='solve'), both)
assert stats.last['simulations'] == reply['expected'] > reply['simulations']
assert {c['branch'] for c in stats.last['calls']} == {'a', 'b'}
assert not stats.last['incomplete_calls']
assert stats.last['native_busy_s'] <= stats.last['native_worker_s'] + 1e-8
# Exact overlapping/nested intervals. Counting 9 seconds of worker time as elapsed must fail.
intervals = [dict(start_s=t, wall_s=w, cpu_s=0, stages=[], overflow=False)
             for t, w in [(4, 3), (1, 4), (2, 1), (8, 1)]]
assert summarize(intervals)['native_busy_s'] == 7 and summarize(intervals)['native_worker_s'] == 9


# A fast-boss fixture exercises both rescue and shortening. Their counters must
# partition the actual work, even though both passes use the same native pool.
fixture = root / 'fixtures/player-replays/defect-f33-automaton-stasis-return-order.json'
game = json.loads(fixture.read_text(encoding='utf-8'))['root']
a.handle(dict(op='solve', state=game, budget=8000))
row = stats.last
assert row['transitions'] == sum(c['transitions'] for c in row['calls']) > 0
assert row['incomplete_calls'] == 0 and row['stages']['shorten']['transitions'] > 0
assert row['stages']['beam']['transitions'] > 0


def fail(request):
    a.interrupt.set()
    raw.plan_unscaled(a.root, 2000, [], -1, 0)


try:
    stats.handle(dict(op='solve'), fail)
except ValueError as exc:
    assert 'potion/recovery' in str(exc)
else:
    raise AssertionError('native exception lost')
assert stats.last['interrupted'] and stats.last['incomplete_calls'] == 1
a.interrupt.clear()
assert a.handle(dict(op='solve', state=snapshot()))['status'] == 'ready'
assert stats.last['call_count'] == 1 and stats.last['incomplete_calls'] == 0
print('PASS: request isolation, tiered work, parallel totals, output parity and failure handling')
