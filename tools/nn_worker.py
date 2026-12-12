"""One battle per child process. The only stdout record is a versioned proposal."""
import json
import math
from pathlib import Path
import sys
import time

from nn_candidate import SCHEMA, LIMIT, advance_native, binding
from nn_routes import (decisions, fingerprint, load, policy, require, restore, runtime, same, translate_step)
from nn_state import check_boundary, prepare


def apotheosis(rt, root, state, seed, start, pilot):
    net = policy(pilot)
    prefix = load(pilot / f'trace{seed}.json')['trace'][:start]
    shadow = restore(seed, prefix, state, net)
    relics = {x['id'] for x in state['player']['relics']}
    b = root.clone()
    actions, elapsed = [], 0
    check_boundary(rt, b, state)
    for n, ((kind, _, commands, state), ms) in enumerate(decisions(shadow, net), 1):
        elapsed += ms
        final = state['room']['is_battle_over']
        try:
            translate_step(rt, b, kind, commands, state, actions, relics, final)
            if not final and b.input_state == rt.sts.InputState.PLAYER_NORMAL:
                check_boundary(rt, b, state)
        except Exception as exc:
            raise ValueError(f'decision {n}: {exc}') from exc
        require(len(actions) <= LIMIT, 'action limit')
    return actions, n, elapsed, b.state_digest()


def greedy(rt, root, path):
    # Native encoder and scorer share the searcher's exact edge ordering.
    rt.native.nn_load(str(path / 'overlay/nn/scorer-v2.bin'))
    b = root.clone()
    actions, elapsed = [], 0
    while b.outcome == rt.sts.Outcome.UNDECIDED:
        require(len(actions) < LIMIT, 'action limit')
        bits, _, _, _ = rt.native.nn_candidates(b)
        start = time.perf_counter()
        scores = rt.native.nn_logits(b, bits)
        elapsed += (time.perf_counter()-start)*1000
        require(bits and len(scores) == len(bits) and all(map(math.isfinite, scores)), 'bad scores')
        action = bits[max(range(len(bits)), key=scores.__getitem__)]
        advance_native(rt, b, action)
        actions.append(action)
    return actions, len(actions), elapsed, b.state_digest()


def run(pilot, path, key, model):
    seed, start = map(int, key.split('-'))
    require(key == f'{seed}-{start}' and seed >= 0 and start >= 0, 'bad opening key')
    state = load(pilot / f'open{key}.json')
    rt = runtime(path)
    _, root, game = prepare(rt, state, seed)
    reply = dict(schema=SCHEMA, model=model, root=binding(root, game))
    try:
        if model == 'pi3c10':
            actions, calls, ms, final = apotheosis(rt, root, state, seed, start, pilot)
        else:
            require(model == 'scorer-v2', 'unknown model')
            actions, calls, ms, final = greedy(rt, root, path)
        b, frames = root.clone(), []
        states = [advance_native(rt, b, bits, frames) for bits in actions]
        same('worker replay', b.state_digest(), final)
        reply.update(actions=actions, calls=calls, inference_ms=ms, states=states, frames=fingerprint(frames))
    except Exception as exc:
        reply.update(error=f'{type(exc).__name__}: {exc}'[:240])
    return reply


if __name__ == '__main__':
    print(json.dumps(run(Path(sys.argv[1]), Path(sys.argv[2]), *sys.argv[3:]), allow_nan=False))
