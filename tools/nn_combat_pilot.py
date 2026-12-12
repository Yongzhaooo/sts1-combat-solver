"""Audit paired A20 combat records and optionally replay the network decisions.

python tools/nn_combat_pilot.py PATH_TO_PILOT [--replay]
The trusted local pilot directory contains complex.json, trace<seed>.json,
deps/ (self-sts-engine 1.5.2), upstream/python and upstream/models/pi3c10
from StS-Apotheosis/Apotheosis 088aebba. Only replay needs these packages
and NumPy. No model files, game captures or native binaries are distributed.

The recorded search side is historical. Replay checks network actions, engine
inputs and HP. It does not run the current checkout's planner. Times exclude
state conversion and engine steps. Keep relaxed-order experiments separate.
"""
import argparse
from collections import defaultdict
import json
import math
import os
from pathlib import Path
import sys
import time


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def load(path):
    return json.loads(path.read_text(encoding="utf-8"))


def audit(root):
    rows = load(root / "complex.json")
    grouped = defaultdict(list)
    seen = set()
    for row in rows:
        key = row["seed"], row["start"]
        require(key not in seen, f"duplicate fight {key}")
        seen.add(key)
        if row["status"] == "excluded":
            require(row.get("error"), f"missing exclusion reason {key}")
            continue
        require(row["status"] == "paired" and not row.get("error"), f"invalid pair {key}")
        for field in ("search_ms", "ms", "search_used", "used", "search_hp", "after"):
            value = row[field]
            require(math.isfinite(value) and value >= 0, f"invalid {field} at {key}")
        grouped[row["seed"]].append(row)
    require(grouped, "no paired fights")
    for seed, fights in grouped.items():
        trace = load(root / f"trace{seed}.json")["trace"]
        last = 0
        for row in sorted(fights, key=lambda r: r["start"]):
            start, end = row["start"], row["end"]
            require(last <= start < end <= len(trace), f"invalid interval {seed}/{start}")
            last = end
            moves = trace[start:end]
            require(moves[0][0] == 1 and all(m[0] in (1, 2, 3, 4) for m in moves),
                    f"noncombat decision {seed}/{start}")
            require(math.isclose(sum(m[2] for m in moves), row["ms"]), "time mismatch")
            require(sum(71 <= m[1] <= 105 for m in moves) == row["used"], "potion mismatch")
    return rows, grouped


def replay(root, grouped):
    os.environ["OPENBLAS_NUM_THREADS"] = "1"
    sys.path[:0] = [str(root / "deps"), str(root / "upstream/python")]
    from sts_bridge.net import Net
    from sts_bridge.shadow import Shadow
    net = Net.load(root / "upstream/models/pi3c10")
    for seed, fights in grouped.items():
        trace = load(root / f"trace{seed}.json")["trace"]
        s = Shadow(seed, 20, net.cfg["env_config"], "none", True, False)
        cursor = 0
        for row in sorted(fights, key=lambda r: r["start"]):
            elapsed = 0
            for i in range(cursor, row["end"]):
                kind, action, _, expected = trace[i]
                where = f"seed {seed} step {i}"
                obs = s.observation()
                require(obs["scalars"][0, net.col["scalars"]["decision_kind"]] == kind,
                        f"wrong decision at {where}")
                require(0 <= action < len(s.mask()) and s.mask()[action], f"illegal at {where}")
                if i == row["start"]:
                    state = s.replica_state()
                    require(state["run"]["floor"] == row["floor"] and
                            state["player"]["hp"] == row["hp"] and
                            [m["id"] for m in state["monsters"]] == row["enemies"],
                            f"opening mismatch at {where}")
                if i >= row["start"]:
                    tic = time.perf_counter_ns()
                    actual = int(net.greedy(obs, s.mask()))
                    elapsed += time.perf_counter_ns() - tic
                    require(actual == action, f"policy mismatch at {where}")
                s.step(action)
                inputs = s.take_inputs()
                require(inputs == expected, f"engine mismatch at {where}")
                for command in inputs:
                    s.replica.act(command)
            cursor = row["end"]
            require(s.replica_state()["player"]["hp"] == row["after"], f"wrong HP at {where}")
            print(json.dumps(dict(seed=seed, floor=row["floor"], start=row["start"],
                                  decisions=cursor-row["start"], replay_ms=elapsed/1e6)), flush=True)


def summarize(rows):
    pairs = [r for r in rows if r["status"] == "paired"]
    result = dict(excluded=len(rows)-len(pairs))
    for label, group in (("all", pairs), ("boss", [r for r in pairs if r["room"].endswith("Boss")])):
        result[label] = dict(
            fights=len(group),
            search_hp_advantage=sum(r["search_hp"]-r["after"] for r in group),
            search_extra_potions=sum(r["search_used"]-r["used"] for r in group),
            policy_faster=sum(r["ms"] < r["search_ms"] for r in group),
            policy_ms=sum(r["ms"] for r in group),
            search_ms=sum(r["search_ms"] for r in group))
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pilot", type=Path)
    parser.add_argument("--replay", action="store_true")
    args = parser.parse_args()
    root = args.pilot.resolve()
    records, groups = audit(root)
    if args.replay:
        replay(root, groups)
    print(json.dumps(summarize(records)))
