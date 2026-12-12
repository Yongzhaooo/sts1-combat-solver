"""Compare the optional CPU kernel with the exported policy's combat actions."""
import argparse
import json
import os
from pathlib import Path
import sys

from benchmark import check_kernel, require


def verify(root, build):
    os.environ["OPENBLAS_NUM_THREADS"] = "1"
    sys.path[:0] = [str(build), str(root / "upstream/python")]
    import numpy as np
    from sts_bridge import net
    require(np._core._multiarray_umath.__cpu_features__.get("AVX2"), "requires AVX2")
    import nn_gelu_avx2 as ext
    require(Path(ext.__file__).resolve().parent == build, "wrong extension directory")
    model = root / "upstream/models/pi3c10"
    policy = net.Net.load(model)
    with np.load(model / "parity.npz", allow_pickle=False) as data:
        ids = np.flatnonzero(data["kind"] == policy.enum["decision_kind"]["COMBAT_TURN"])
        require(len(ids) > 0, "empty combat selection")
        obs = {key[4:]: data[key][ids] for key in data.files if key.startswith("obs.")}
        logits = data["logits"][ids]
        tie = float(json.loads(str(data["meta"])).get("tie", net.TIE))
    original = net.gelu
    check_kernel(np, original, ext.gelu)
    disagreements = []
    try:
        for i, source in enumerate(ids):
            row = {key: table[i] for key, table in obs.items()}
            mask = row["mask"]
            expected = net.greedy_action(logits[i], tie)
            net.gelu = ext.gelu
            actual = policy.greedy(row, mask)
            require(mask[actual], f"illegal prediction at {source}")
            if actual != expected:
                net.gelu = original
                baseline = policy.greedy(row, mask)
                disagreements.append(dict(row=int(source), reference=expected,
                                          candidate=actual, baseline=baseline))
    finally:
        net.gelu = original
    print(json.dumps(dict(combat_turns=len(ids), matches=len(ids)-len(disagreements),
                          mismatches=disagreements)))
    return not disagreements


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pilot", type=Path)
    parser.add_argument("build", type=Path)
    args = parser.parse_args()
    sys.exit(0 if verify(args.pilot.resolve(), args.build.resolve()) else 1)
