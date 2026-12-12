"""Native-only smoke test, including a no-history run and real worker failures."""
from copy import deepcopy
from pathlib import Path
import sys
from unittest.mock import patch

from nn_candidate import candidate
from nn_direct import Encoder, run_context
from nn_routes import load, require, runtime, same
from nn_state import prepare
from nn_vocab import Vocabulary


def check(pilot, path):
    rt = runtime(path)
    vocab = Vocabulary(rt, pilot/'upstream')
    state = load(pilot/'open1-76.json')
    _, root, game = prepare(rt, state, 1)
    before = root.state_digest()
    context = run_context(game, state['run'])
    data, actions = Encoder(rt, vocab, context, root).encode(root)
    same('public tables', set(data), {'scalars', 'hand_dmg', 'cards', 'cards_b', 'monsters',
                                      'relics', 'powers', 'potions'})
    changed = deepcopy(state)
    changed['player']['draw'].reverse()
    _, alternate, _ = prepare(rt, changed, 1)
    require(alternate.state_digest() != before, 'ineffective hidden-order control')
    same('private draw', (data, actions), Encoder(rt, vocab, context, alternate).encode(alternate))

    def attempt(timeout=10):
        # No fixture key, trace, native runtime path or engine episode supplied.
        result = candidate(rt, root, game, model='pi3c10', context=context, pilot=pilot, timeout=timeout)
        same('original battle', root.state_digest(), before)
        return result

    for code, timeout, match in [
            ('import os; os._exit(17)', 5, None),
            ('import time; time.sleep(30)', .15, 'timeout'),
            ('print("bad")', 5, None),
            ('print("[255, 0]")', 5, 'invalid model action'),
            ('print("[true, 0]")', 5, 'invalid model action'),
            ('print("[0, NaN]")', 5, 'invalid model time'),
            ('print("x"*300)', 5, 'invalid worker output'),
            ('import sys; sys.stdin.readline(); print("[0, 0]", flush=True)', 5, None)]:
        if code.startswith('print'):
            code = 'import sys; sys.stdin.readline(); ' + code
        with patch('nn_direct.infer_command', return_value=[sys.executable, '-B', '-c', code]):
            result = attempt(timeout)
            require(result['status'] == 'rejected' and 'route' not in result, str(result))
            require(not match or match in result['reason'], str(result))
    result = attempt()
    require(result['status'] == 'verified' and result['calls'] > 1, str(result))
    for mod in ('sts_env', 'sts_bridge.shadow', 'sts_bridge.net'):
        require(mod not in sys.modules, f'{mod} imported by planner')
    print('PASS: public input, hidden-order invariance, eight process faults, native victory')


if __name__ == '__main__':
    require(__debug__, 'run without -O')
    check(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
