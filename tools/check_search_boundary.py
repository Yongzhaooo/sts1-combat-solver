"""Check the shared search API, stage decisions and portable runtime file boundary."""
from pathlib import Path
import json
import sys
import threading
from types import SimpleNamespace
from unittest.mock import patch

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'overlay'))
import solver_search as core
import combat_runtime
from runtime_files import PYTHON_FILES, SEARCH_FILES, PLANNER_FILES, SEARCH_SETTINGS

assert not {'backend', 'auto_policy', 'diagnostics'} & sys.modules.keys()
assert len(PYTHON_FILES) == len(set(PYTHON_FILES))
assert all((root / name).is_file() for name in PYTHON_FILES)
assert {'solver_search.py', 'plan_reduction.py', 'recovery.py', 'combat_runtime.py', 'deep_gate.py'} == set(SEARCH_FILES)
assert set(SEARCH_SETTINGS) == {'headless_tiers.json', 'elite_deep_gate.json', 'nn/scorer-v2.bin'}

from combat_planner import CombatPlanner
assert not {'backend', 'diagnostics', 'steam.live_search', 'sim_patch.parity.adapter'} & sys.modules.keys()
assert set(PLANNER_FILES) == {'combat_planner.py', 'auto_policy.py'}
from backend import Advisor, view_from_state, worker_version
assert issubclass(Advisor, CombatPlanner)
assert Advisor.finalize_plan is core.finalize_plan
watched = {Path(row[0]).name for row in worker_version()}
assert set(SEARCH_FILES + PLANNER_FILES) <= watched

# Rejecting the next snapshot must also invalidate the previous plan and branch menu.
advisor = Advisor()
state = json.loads((root / 'overlay/test/live-root.json').read_text(encoding='utf-8'))
view = view_from_state(state)
for owner, method in ((advisor.native_search, 'configure'), (advisor.search.comparator, 'import_battle')):
    advisor.solve(view, 2000)
    assert advisor.plan and advisor.branches and advisor.search.actions
    with patch.object(owner, method, side_effect=ValueError('bad snapshot')):
        try:
            advisor.solve(view, 2000)
        except ValueError as exc:
            assert str(exc) == 'bad snapshot'
        else:
            raise AssertionError('invalid snapshot was accepted')
    assert advisor.plan is None and not advisor.branches and not advisor.branch_info and not advisor.search.actions
    for op, message in [('choose', '所选药水路线不可用'), ('advance', '没有可继续执行的路线')]:
        try:
            advisor.handle(dict(op=op, state=state, branch='no-potion'))
        except ValueError as exc:
            assert message in str(exc), exc
        else:
            raise AssertionError(f'{op} reused a stale route')

# Compare the two callers on identical imported roots without changing their RNG profiles.
from check_step_replay import gaps, step_view


def replay(planner, branch):
    battle = planner.root.clone()
    for bits in planner.branches[branch]['actions']:
        yield battle.state_digest(), [a.bits for a in planner.sts.get_legal_actions(battle)]
        planner.native_search.execute(battle, bits & 0xffffffff)
    yield battle.state_digest()


runtime = combat_runtime.SearchRuntime(advisor.native_search.native)
planner = CombatPlanner(advisor.sts, runtime, advisor.max_workers)
for fixture in (None, 'THE_SILENT/upstream-concentrate-seed103', 'DEFECT/defect-a0-00-b1',
                'WATCHER/watcher-FearNoEvil-idle-enemy'):
    sample = step_view(gaps.read_case(root / 'fixtures/native' / (fixture + '.json.gz')), 0) if fixture else view
    advisor.solve(sample, 2000)
    assert not sample['game'].get('solver_card_pools')
    planner.configure(sample['game'], advisor.sts.card_id_from_name)
    planner.plan_imported(advisor.root, {'game': sample['game']}, 2000)
    assert planner.selected_branch == advisor.selected_branch and planner.branches.keys() == advisor.branches.keys()
    for branch, expected in advisor.branches.items():
        for key in ('actions', 'outcome', 'hp', 'post_hp', 'max_hp', 'value', 'simulations', 'potion_uses'):
            assert planner.branches[branch][key] == expected[key], (fixture, branch, key)
        assert list(replay(planner, branch)) == list(replay(advisor, branch)), fixture


game = dict(current_hp=80, max_hp=80, relics=[])
win = dict(outcome=1, hp=80, post_hp=80, max_hp=80, value=100,
           turns=1, relics_held=True, actions=[])
loss = dict(win, hp=70, post_hp=70, value=90)

def check_brew_schedule(cancel=False):
    calls = []
    opening = threading.Barrier(4, timeout=5)
    bottles = [dict(id=name, can_use=True) for name in ('EntropicBrew', 'Fire Potion')]
    sample = dict(game, act=1, potions=bottles, combat_state=dict(monsters=[]))

    def plan(root, budget, slots, credit, index, kill, generated, *args):
        calls.append((index, tuple(slots), budget, generated))
        if budget == 8000 and index < opening.parties:
            opening.wait()
        if cancel and not slots and budget == core.DEEP_BUDGET:
            candidate.interrupt.set()
            raise RuntimeError('cancelled')
        return loss

    candidate = CombatPlanner(advisor.sts, SimpleNamespace(plan=plan, cancel=lambda: None), 4)
    with patch.object(core, 'finalize_plan', side_effect=lambda root, plan: plan), \
            patch.object(candidate, 'branch_summary', return_value=dict(id='no-potion', available=True, won=True, loss=10)):
        candidate.plan_imported(advisor.root, {'game': sample}, 8000)
    assert candidate.plan['hp'] == loss['hp'] and not candidate.searching
    if cancel:
        assert all(row['id'] != 'potion-0+1' for row in candidate.branch_info)
    else:
        assert sorted(calls) == [(index, slots, budget, 0 in slots)
                                 for index, slots in enumerate(((), (0,), (1,), (0, 1)))
                                 for budget in (8000, core.DEEP_BUDGET)]
        assert [row['id'] for row in candidate.branch_info] == ['no-potion', 'potion-0', 'potion-1', 'potion-0+1']


check_brew_schedule()
check_brew_schedule(cancel=True)


def check_pair_schedule(workers, clean_refinement):
    calls = []
    rendezvous = threading.Barrier(4, timeout=5)
    bottles = [dict(id=name, can_use=True) for name in ('Fire Potion', 'Strength Potion')]
    sample = dict(game, act=1, potions=bottles, combat_state=dict(monsters=[]))
    costly = dict(loss, hp=50, post_hp=50)

    def plan(root, budget, slots, credit, index, kill, generated, *args):
        calls.append((index, tuple(slots), budget))
        if workers == 4 and ((budget == core.DEEP_BUDGET and len(slots) < 2)
                             or (budget == 8000 and len(slots) == 2)):
            rendezvous.wait()
        if clean_refinement and not slots and budget == core.DEEP_BUDGET:
            return win
        return costly

    candidate = CombatPlanner(advisor.sts, SimpleNamespace(plan=plan, cancel=lambda: None), workers)
    with patch.object(core, 'finalize_plan', side_effect=lambda root, plan: plan):
        candidate.plan_imported(advisor.root, {'game': sample}, 8000)
    assert not candidate.searching
    assert len(set(calls)) == len(calls)
    assert any(len(slots) == 2 for _, slots, _ in calls) == (workers == 4 or not clean_refinement)
    rows = [row['id'] for row in candidate.branch_info]
    assert rows == (['no-potion'] if clean_refinement else ['no-potion', 'potion-0', 'potion-1', 'potion-0+1'])


for workers in (3, 4):
    check_pair_schedule(workers, True)
    check_pair_schedule(workers, False)


def run(plans, *, budget=8000, initial=None, stopped=False, context=None):
    calls = []
    interrupt = threading.Event()
    if stopped:
        interrupt.set()
    def plan(*args):
        calls.append(args[1])
        value = plans[len(calls)-1]
        if isinstance(value, Exception):
            interrupt.set()
            raise value
        return value
    # Isolate stage decisions; check_plan_reduction exercises real native replay.
    with patch.object(core, 'finalize_plan', side_effect=lambda root, plan: plan) as final:
        result = core.search_plan(SimpleNamespace(plan=plan), object(), budget,
                                  [], 0, 0, False, False, game=context or game,
                                  interrupt=interrupt, initial_plan=initial)
        assert final.call_count == 1
    return result, calls

assert run([win]) == (win, [8000])
assert run([loss, win]) == (win, [8000, 128000])
assert run([loss, dict(loss, value=80)]) == (loss, [8000, 128000])
long_loss = dict(loss, actions=[1, 2, 3])
short_loss = dict(loss, actions=[1])
assert run([long_loss, short_loss]) == (short_loss, [8000, 128000])
assert run([short_loss, long_loss]) == (short_loss, [8000, 128000])
assert run([long_loss, dict(short_loss, value=89)]) == (long_loss, [8000, 128000])
fast_context = dict(game, solver_auto_context={'boss_fast_finish': True})
fast_long = dict(long_loss, relics_held=False)
fast_short = dict(short_loss, relics_held=False)
assert run([fast_long, fast_short, fast_long], context=fast_context) == (fast_short, [2000, 8000, 128000])
assert run([], initial=win) == (win, [])
assert run([loss], stopped=True) == (loss, [8000])
assert run([loss, RuntimeError('cancelled')]) == (loss, [8000, 128000])
assert run([loss], budget=2000) == (loss, [2000])
fast, calls = run([win], context=dict(game, solver_auto_context={'boss_fast_finish': True}))
assert fast['boss_fast_finish'] and calls == [2000]
print('PASS: search imports without Mod services, stage choices, cancellation, single finalization and runtime coverage')
