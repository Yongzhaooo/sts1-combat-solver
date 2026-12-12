"""Optional offline route provider. No model imports or search configuration in the caller."""
import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from nn_state import observation
from nn_routes import fingerprint, replay, require, same

SCHEMA = 'native-route-v1'
LIMIT = 600
MODELS = ('pi3c10', 'scorer-v2')


def binding(root, game):
    # Private verifier key, never an observation. Include room and potion permissions.
    return fingerprint([SCHEMA, str(root.state_digest()), game])


def advance_native(rt, battle, bits, frames=None):
    # Never construct a native action from unchecked worker data.
    require(type(bits) is int and 0 <= bits <= 0xffffffff, 'bad action encoding')
    require(battle.outcome == rt.sts.Outcome.UNDECIDED, 'action after terminal')
    frame = observation(rt, battle)
    require(bits in frame['legal'] and rt.sts.SearchAction.from_bits(bits).is_valid(battle),
            'illegal action')
    if frames is not None:
        frames.append(fingerprint(frame))
    rt.native.execute(battle, bits)
    return str(battle.state_digest())


def validate(rt, root, token, model, reply):
    require(type(reply) is dict and reply.get('schema') == SCHEMA, 'bad schema')
    require(reply.get('model') == model and reply.get('root') == token, 'stale route')
    if 'error' in reply:
        return dict(status='rejected', reason=str(reply['error'])[:240])
    require(set(reply) == {'schema', 'model', 'root', 'actions', 'states', 'frames', 'calls', 'inference_ms'},
            'unexpected route fields')
    actions, states = reply['actions'], reply['states']
    require(type(actions) is list and type(states) is list and 0 < len(actions) == len(states) <= LIMIT,
            'bad route length')
    require(type(reply['calls']) is int and 0 < reply['calls'] <= LIMIT, 'bad call count')
    ms = reply['inference_ms']
    require(type(ms) in (int, float) and math.isfinite(ms) and ms >= 0, 'bad model time')
    b, frames = root.clone(), []
    for i, (bits, expected) in enumerate(zip(actions, states)):
        require(advance_native(rt, b, bits, frames) == expected, f'state drift at action {i+1}')
    require(b.outcome == rt.sts.Outcome.PLAYER_VICTORY, 'incomplete or losing route')
    require(reply['frames'] == fingerprint(frames), 'decision frame drift')
    result = replay(rt, root, actions)
    same('terminal replay', result['final'], states[-1])
    same('route replay', result['states'], fingerprint(states))
    return dict(status='verified', route=result, frames=reply['frames'], calls=reply['calls'], inference_ms=ms)


def isolated(command, timeout):
    require(math.isfinite(timeout) and timeout > 0, 'bad timeout')
    # Files avoid pipe backpressure and unbounded communicate() allocations.
    with tempfile.TemporaryFile() as output:
        proc = subprocess.run(command, stdin=subprocess.DEVNULL, stdout=output,
                              stderr=subprocess.DEVNULL, timeout=timeout, check=False)
        require(proc.returncode == 0, f'worker exit {proc.returncode}')
        output.seek(0)
        data = output.read(65537)
        require(len(data) <= 65536, 'oversized route')
        return json.loads(data.decode('utf-8'))


def candidate(rt, root, game, *, model=None, pilot=None, runtime=None, key=None, timeout=10, context=None, run=None):
    if model is None:
        return dict(status='disabled')
    start = time.perf_counter()
    try:
        require(model in MODELS, 'unsupported model')
        require(root.player.character == 'IRONCLAD' and game['ascension_level'] == 20,
                'unsupported character or ascension')
        require(root.input_state == rt.sts.InputState.PLAYER_NORMAL and root.turn == 0,
                'unsupported opening')
        token = binding(root, game)
        if model == 'pi3c10':
            from nn_direct import propose, run_context
            if context is None:
                require(run is not None, 'missing public run context')
                context = run_context(game, run)
            reply = propose(rt, root, context, pilot, timeout, token)
        else:
            worker = Path(__file__).with_name('nn_worker.py')
            reply = isolated([sys.executable, '-B', str(worker), str(pilot), str(runtime), key, model], timeout)
        result = validate(rt, root, token, model, reply)
    except subprocess.TimeoutExpired:
        result = dict(status='rejected', reason='timeout')
    except Exception as exc:
        # No handler for planner failures. Only this optional provider may fail closed.
        result = dict(status='rejected', reason=f'{type(exc).__name__}: {str(exc)[:240]}')
    return dict(result, model=model, elapsed_ms=(time.perf_counter()-start)*1000)


def plan_with_candidate(planner, rt, root, game, budget, **options):
    """Caller configures the planner once. Keep the returned native plan by identity."""
    planner.plan_imported(root, {'game': game}, budget)
    primary = planner.plan
    if planner.interrupt.is_set():
        return primary, dict(status='cancelled')
    return primary, candidate(rt, root, game, **options)
