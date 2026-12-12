"""Pair complete headless planner calls, preserving native workload and every branch."""
import argparse
import json
from pathlib import Path

from nn_candidate import MODELS, binding, plan_with_candidate
from nn_routes import load, replay, require, runtime, same
from nn_state import prepare


def openings(pilot):
    # Independent of trace files, prefix replay, and historical policy outputs.
    seen = set()
    for row in load(pilot/'complex.json'):
        if row['status'] == 'paired':
            key = f"{row['seed']}-{row['start']}"
            require(key not in seen, f'duplicate opening {key}')
            seen.add(key)
            state = load(pilot/f'open{key}.json')
            same('opening', (state['run']['floor'], state['player']['hp'], [m['id'] for m in state['monsters']]),
                 (row['floor'], row['hp'], row['enemies']))
            yield key, row, state


def witness(rt, planner, root):
    from auto_policy import recommend
    calls = []
    for c in planner.stats.calls:
        require(not c['overflow'] and not c['memory_capped'], 'incomplete search')
        keys = ('branch index slots budget kill_thieves generated simulations transitions '
                'rounds actions outcome hp value loop_beam_used fast_ready shortened_from smoke_prefixes r11_work').split()
        row = {k: c[k] for k in keys}
        row['stages'] = [(x['stage'], x['width'], x['transitions']) for x in c['stages']]
        calls.append(row)
    require(calls and not planner.searching, 'unfinished planning')
    # Preserve retry order within each branch, ignore scheduling across branches.
    calls.sort(key=lambda c: (c['index'], c['slots']))
    branches = {}
    for name, plan in planner.branches.items():
        route = replay(rt, root, [int(x) & 0xffffffff for x in plan['actions']])
        same('branch outcome', (route['outcome'], route['hp']), (plan['outcome'], plan['hp']))
        branches[name] = dict(route, post_hp=plan['post_hp'], value=plan['value'])
    return dict(calls=calls, branches=branches, selected=planner.selected_branch, info=planner.branch_info,
                recommended=recommend(planner.root_game, planner.branch_info)['branch'])


def paired(rt, key, row, state, options):
    planner, root, game = prepare(rt, state, row['seed'])
    token = binding(root, game)
    planner.plan_imported(root, {'game': game}, 8000)
    reference = witness(rt, planner, root)
    same('control root', binding(root, game), token)
    planner, root, game = prepare(rt, state, row['seed'])
    same('paired opening', binding(root, game), token)
    primary, result = plan_with_candidate(planner, rt, root, game, 8000, key=key, run=state['run'], **options)
    require(primary is planner.plan is planner.branches[planner.selected_branch], 'replaced native plan')
    same('paired root', binding(root, game), token)
    actual = witness(rt, planner, root)
    for field in reference:
        require(reference[field] == actual[field], f'{key}: native {field} changed')
    import combat_runtime
    gate = combat_runtime._ELITE_DEEP_GATE
    mode = 'off' if gate is None else 'time' if gate.work is None else 'work'
    return dict(key=key, opening=token, budget=8000, workers=planner.max_workers, gate=mode,
                native=actual, provider=result)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('pilot', type=Path)
    parser.add_argument('runtime', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--model', choices=MODELS)
    parser.add_argument('--timeout', type=float, default=10)
    parser.add_argument('--key')
    args = parser.parse_args()
    require(__debug__, 'run without -O')
    opts = dict(pilot=args.pilot.resolve(), runtime=args.runtime.resolve(),
                model=args.model, timeout=args.timeout)
    rt = runtime(opts['runtime'])
    inputs = [x for x in openings(opts['pilot']) if not args.key or x[0] == args.key]
    require(inputs, 'no matching openings')
    with args.out.open('x', encoding='utf8') as out:
        for key, row, state in inputs:
            record = paired(rt, key, row, state, opts)
            print(json.dumps(record, allow_nan=False), file=out, flush=True)
            result = record['provider']
            print(key, len(record['native']['calls']), result.get('reason', result['status']), flush=True)
