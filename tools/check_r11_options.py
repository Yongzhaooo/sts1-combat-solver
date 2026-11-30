"""Check the R11 behavior options (overlay/r11_behavior.h): off by default, valid when on, never worse by our guards.

Runs the combat-exam roots at a small budget, where the first search leaves the most for the options to change, with each
option alone and with all of them. For every plan it replays the actions from the root and compares the result.
  python tools/check_r11_options.py [--runtime-root .] [--budget 1100]
"""
import argparse
import json
from pathlib import Path
import sys

OPTIONS = dict(loss_rescue=1, finish=2, plan_repair=4, potion_free=8)


def load_roots(fixtures, sts, live, native):
    for path in sorted(fixtures.glob('*.json')):
        case = json.loads(path.read_text(encoding='utf-8'))
        initial = case['initial']
        root = sts.BattleContext.from_snapshot(initial['snapshot'], int(initial['snapshot']['seed']))
        root.potion_bark_flip = initial['potion_bark_flip']
        live.import_search_state(root, initial['search_state'])
        yield case['id'], root


def run(native, root, mask, budget):
    native.resume()
    native.set_r11(mask)
    plan = dict(native.plan(root, budget, [], 0, 0, False, False, False))
    battle = root.clone()
    for bits in plan['actions']:
        native.execute(battle, bits & 0xffffffff)
    assert int(battle.outcome) == plan['outcome'] and battle.player.cur_hp == plan['hp'], 'plan does not replay'
    return plan, battle


def main():
    repo = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--runtime-root', type=Path, default=repo)
    parser.add_argument('--fixtures', type=Path, default=repo / 'fixtures/combat-exams')
    parser.add_argument('--budget', type=int, default=1100)
    args = parser.parse_args()
    sys.path.insert(0, str(args.runtime_root.resolve() / 'overlay'))
    from backend import Advisor
    advisor = Advisor()
    sts, live, native = advisor.search.sts, advisor.search.native, advisor.native_search
    try:
        native.set_r11(16)
    except ValueError:
        pass
    else:
        raise AssertionError('an undefined option bit was accepted')
    triggered = {}
    for name, root in load_roots(args.fixtures, sts, live, native):
        base, _ = run(native, root, 0, args.budget)
        assert base['r11_events'] == [] and base['r11_work'] == 0, 'options off must leave no trace'
        for option, mask in list(OPTIONS.items()) + [('all', 15)]:
            plan, battle = run(native, root, mask, args.budget)
            if plan['r11_events']:
                triggered.setdefault(option, []).append(name)
            if base['outcome'] == 1:
                assert plan['outcome'] == 1, (name, option, 'a win was lost')
                if option in ('finish', 'plan_repair'):
                    # The guards bind the line the options edit, so compare it where they act: after the first search and
                    # its options, before the loop beam and shortening. Those later stages take a different line as their
                    # seed and may end higher or lower (awakened-one-shrug-body-slam: 8819 against 10331 on MSVC 2022).
                    assert plan['loop_beam_mcts_value'] >= base['loop_beam_mcts_value'] - 1e-9, (
                        name, option, plan['loop_beam_mcts_value'], base['loop_beam_mcts_value'])
            if option == 'potion_free' and plan['r11_events']:
                assert all((bits & 0xffffffff) >> 29 != 1 for bits in plan['actions']), 'card-only line drank a potion'
        print(json.dumps(dict(status='PASS', exam=name, base_hp=base['hp'], budget=args.budget)))
    native.set_r11(0)
    print(json.dumps(dict(status='PASS', triggered=triggered)))


if __name__ == '__main__':
    main()
