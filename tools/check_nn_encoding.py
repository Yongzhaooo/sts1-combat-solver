"""Compare public inputs at the same decisions. Reference data is test-only."""
import argparse
from collections import Counter
import json
from pathlib import Path

from check_nn_candidate import openings
from nn_direct import Encoder, run_context
from nn_infer import load_direct, tensors
from nn_routes import decode, require, runtime
from nn_state import prepare
from nn_vocab import Vocabulary


def measure(rt, seed, state, gold, net, vocab):
    import numpy as np
    _, root, game = prepare(rt, state, seed)
    b = root.clone()
    enc = Encoder(rt, vocab, run_context(game, state['run']), root)
    counts, differences = Counter(), Counter()
    stop = None
    for i, (choice, inputs) in enumerate(zip(gold['actions'], gold['commands'], strict=True)):
        cmds = [x for x in inputs.split('|') if x != 'confirm' and not x.startswith('opt ')]
        try:
            first = decode(rt, b, cmds[0])
        except ValueError as exc:
            stop = dict(decision=i+1, error=str(exc))
            break
        data, actions = enc.encode(b)
        obs, mask = tensors(net, data, actions)
        counts['compared'] += 1
        counts['mask'] += int(np.array_equal(mask, gold['mask'][i]))
        counts['mapped'] += int(actions.get(int(choice)) == first)
        counts['greedy'] += int(net.greedy(obs, mask) == choice)
        for key, value in obs.items():
            if not np.array_equal(value[0], gold[key][i]):
                differences[key] += 1
        # Counterfactual only. Never pass reference inputs to the actual rollout.
        restored = dict(obs, **{k: gold[k][i:i+1] for k in ('map', 'paths', 'bags')})
        counts['with_map'] += int(net.greedy(restored, mask) == choice)
        for cmd in cmds:
            enc.step(b, decode(rt, b, cmd))
    return dict(total=len(gold['actions']), **counts, differing=differences, stop=stop)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('pilot', 'runtime', 'reference', 'out'):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    require(__debug__, 'run without -O')
    rt = runtime(args.runtime.resolve())
    net = load_direct(args.pilot.resolve())
    vocab = Vocabulary(rt, args.pilot/'upstream')
    import numpy as np
    with args.out.open('x', encoding='utf8') as out:
        for key, row, state in openings(args.pilot):
            with np.load(args.reference / f'{key}.npz', allow_pickle=False) as archive:
                record = measure(rt, row['seed'], state, dict(archive), net, vocab)
            print(json.dumps(dict(key=key, **record)), file=out, flush=True)
            print(key, record['compared'], record['greedy'], record['stop'], flush=True)
