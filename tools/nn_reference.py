"""Offline reference only. Never put this module or its outputs on the inference path."""
import sys
from pathlib import Path

from nn_routes import cases, load, policy, restore, advance


def export(pilot, output):
    net = policy(pilot)
    import numpy as np
    output.mkdir(exist_ok=False)
    for key, row, state in cases(pilot):
        trace = load(pilot / f"trace{row['seed']}.json")['trace']
        s = restore(row['seed'], trace[:row['start']], state, net)
        frames, moves, commands = [], [], []
        for _, action, _, expected in trace[row['start']:row['end']]:
            obs = s.observation()
            frames.append({k: obs[k].copy() for k in net.cfg['model']['tables']})
            moves.append(action)
            commands.append('|'.join(expected))
            frames[-1]['mask'] = np.asarray(s.mask()).reshape(1, -1).copy()
            if advance(s, action) != expected:
                raise ValueError(key)
        np.savez_compressed(output / key, actions=moves, commands=commands,
                            **{k: np.concatenate([f[k] for f in frames]) for k in frames[0]})


if __name__ == '__main__':
    export(Path(sys.argv[1]), Path(sys.argv[2]))
