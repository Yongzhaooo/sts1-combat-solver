"""Offline only. Run in a fresh process, not in the live solver or a thread pool."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import statistics
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from nn_combat_pilot import audit, replay, require


def timing(samples):
    data = sorted(samples)
    return dict(total_ms=sum(data)/1e6, median_ms=statistics.median(data)/1e6,
                p95_ms=data[math.ceil(0.95 * len(data))-1]/1e6, max_ms=data[-1]/1e6)


def evaluate(samples):
    require(len(samples) > 0, "empty benchmark")
    a, b = [timing([row[i] for row in samples]) for i in (0, 1)]
    return dict(reference=a, candidate=b, reduction=1-b['total_ms']/a['total_ms'],
                meets_latency_gate=(b['total_ms'] <= 0.9*a['total_ms'] and b['p95_ms'] <= a['p95_ms']))


def check_kernel(np, base, fast):
    x = np.random.default_rng(42).uniform(-12, 12, 1_000_000).astype('f')
    edges = np.array([-100, -12, -8, -1, -0., 0., 1, 8, 12, 100, 1e-20, -1e-20], dtype='f')
    for batch in (edges, x.reshape(1000, 1000)):
        before = batch.copy()
        y = fast(batch)
        require(np.array_equal(y, base(batch)) and y.dtype == batch.dtype, "GELU drift")
        require(np.array_equal(batch, before), "mutated input")
    for bad in (x[:3], x[::2], x[:4].astype('d')):
        try:
            fast(bad)
        except (ValueError, TypeError):
            continue
        raise ValueError("unexpected kernel input accepted")


def run(root, build):
    os.environ["OPENBLAS_NUM_THREADS"] = "1"
    sys.path[:0] = [str(build), str(root / "deps"), str(root / "upstream/python")]
    import numpy as np
    from sts_bridge import net
    require(np._core._multiarray_umath.__cpu_features__.get('AVX2'), "requires AVX2")
    import nn_gelu_avx2 as ext
    require(Path(ext.__file__).resolve().parent == build, "wrong extension directory")
    _, groups = audit(root)
    original = net.gelu
    reference = net.Net.greedy
    check_kernel(np, original, ext.gelu)
    records = []
    fights = []
    for seed, rows in groups.items():
        for row in sorted(rows, key=lambda r: r["start"]):
            fights.append((seed, row['floor'], row['end'] - row['start']))
    kernels = (original, ext.gelu)

    def paired(model, obs, mask):
        # Each observation is held fixed for ABBA or BAAB. Only the activation differs.
        if not records:
            for fn in kernels:
                net.gelu = fn
                reference(model, obs, mask)
        order = (0, 1, 1, 0) if len(records) % 2 == 0 else (1, 0, 0, 1)
        times = [[], []]
        outputs = []
        for index in order:
            net.gelu = kernels[index]
            t = time.perf_counter_ns()
            action = reference(model, obs, mask)
            times[index].append(time.perf_counter_ns()-t)
            outputs.append(action)
        net.gelu = original
        require(len(set(outputs)) == 1, f"action divergence at row {len(records)}: {outputs}")
        records.append(times)
        return outputs[0]

    # Reuse the frozen trace validator. Its wrapper timings include four calls and
    # are deliberately suppressed; only the individual calls above are measured.
    from contextlib import redirect_stdout
    from io import StringIO
    try:
        net.Net.greedy = paired
        with redirect_stdout(StringIO()):
            replay(root, groups)
    finally:
        net.gelu = original
        net.Net.greedy = reference
    require(len(records) == sum(n for _, _, n in fights), "incomplete trace")
    cursor = 0
    by_fight = []
    for seed, floor, count in fights:
        batch = records[cursor:cursor+count]
        by_fight.append(dict(seed=seed, floor=floor, count=count,
                             totals_ms=[sum(sum(x[i]) for x in batch)/2e6 for i in (0, 1)]))
        cursor += count
    samples = [(a[j], b[j]) for a, b in records for j in (0, 1)]
    digest = hashlib.sha256(Path(ext.__file__).read_bytes()).hexdigest()
    return dict(decisions=len(records), calls_per_variant=len(samples), numpy=np.__version__,
                python=sys.version.split()[0], extension_sha256=digest, fights=by_fight,
                repeats=[evaluate(samples[j::2]) for j in (0, 1)], **evaluate(samples))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pilot", type=Path)
    parser.add_argument("build", type=Path)
    args = parser.parse_args()
    print(json.dumps(run(args.pilot.resolve(), args.build.resolve()), indent=2))
