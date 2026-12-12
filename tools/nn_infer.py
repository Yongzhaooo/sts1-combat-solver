"""One isolated NumPy policy. Only receives public tensors and model action indices."""
import json
import os
from pathlib import Path
import sys
import time

from nn_combat_pilot import require


def load_direct(pilot):
    os.environ['OPENBLAS_NUM_THREADS'] = '1'
    upstream = pilot / 'upstream'
    sys.path.insert(0, str(upstream/'python'))
    from sts_bridge.net import Net
    net = Net.load(upstream/'models/pi3c10')
    require(net.cfg['schema']['version'] == [2, 0] and not net.draw and
            net.cfg['source']['sha256'] == 'daaf3c9c42d5e97c3b49753f5fbea0332f8d9262d79fe12db8b905d03d3b88fc',
            'unsupported policy export')
    return net


def tensors(net, data, indices):
    import numpy as np
    tables = net.cfg['schema']['tables']
    obs = {}
    for key in net.cfg['model']['tables']:
        schema = tables[key]
        shape = tuple(schema['shape'])
        if key in data:
            array = np.asarray(data[key], dtype=schema['dtype'])
            require(array.shape == shape, f'bad {key} dimensions')
        else:
            require(key in ('options', 'map', 'paths', 'bags', 'orbs'), f'missing {key}')
            array = np.zeros(shape, dtype=schema['dtype'])
        obs[key] = array[None]
    mask = np.zeros(256, dtype=np.uint8)
    mask[list(indices)] = 1
    return obs, mask


def serve(pilot):
    net = load_direct(pilot)
    for line in sys.stdin.buffer:
        data, indices = json.loads(line)
        obs, mask = tensors(net, data, indices)
        start = time.perf_counter()
        action = int(net.greedy(obs, mask))
        ms = (time.perf_counter()-start)*1000
        require('sts_env' not in sys.modules and 'sts_bridge.shadow' not in sys.modules,
                'unexpected second engine')
        print(json.dumps([action, ms], allow_nan=False), flush=True)


if __name__ == '__main__':
    serve(Path(sys.argv[1]))
