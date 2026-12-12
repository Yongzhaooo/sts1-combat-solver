# One native combat engine with pi3c10 (NN-5)

Offline only. Production does not import these tools. The default is disabled.
When enabled, the full native planner runs first and keeps its primary plan.
A separate candidate is replayed and reported without changing the budget,
branch recommendation, potion policy or game commands.

## Ownership and protocol

* The caller configures the runtime and supplies an imported Ironclad A20
  opening, game view and public run context. The fixture driver uses
  [prepare](nn_state.py) and [run_context](nn_direct.py). The latter selects
  run metadata, relics, bottled hand slots and counters. The direct provider
  needs neither the fixture key nor a runtime path to reload the battle.
* `nn_direct.Encoder` follows a clone of BattleContext. It reads hand,
  grouped piles, enemies, powers, selections, potions and relic counters.
  Only native actions execute. The adapter tracks played cards, previous
  enemy moves and HP changes. It groups unobserved draw cards by sorted
  public features. It does not send native instance ids, draw order, seeds,
  private digests, legal bit encodings or raw snapshots to the network.
* Each prompt to [nn_infer.py](nn_infer.py) contains eight tables and allowed
  policy indices. The NumPy worker runs the original exported transformer
  and replies with one index and inference milliseconds. A watchdog kills
  the child on timeout (10 s default per conversation). Crash, bad output,
  illegal index, unsupported state or failed replay discard the proposal.
  This is process isolation for trusted local artifacts. There is no OS
  security sandbox. Each enabled request waits for the optional rollout.
* Normal actions use hand/potion slot and visible enemy row. Untargeted
  actions use the canonical native zero target. Identical grid groups use
  the first equivalent index. Elixir picks are accumulated until confirm and
  mapped to an enumerated native subset. The parent rechecks the native
  action, decision-frame hash and state digests, then replays for resources.
  Only a complete victory can be verified. Reported HP precedes healing.
* The separate scorer-v2 experiment still uses [nn_worker.py](nn_worker.py)
  and nn_candidates/nn_logits. The two models have different input formats.
  The old Shadow-based NN-3 experiment remains available for historical
  comparisons only. No direct candidate uses it as a fallback.

## Scope and fidelity

Pinned to the pi3c10 final export at Apotheosis 088aebba and schema 2.0.
The local upstream tree supplies python/sts_bridge/net.py, the export under
models/pi3c10 and static ids.lock, cards.rs and potions.rs from
crates/sts-generated/src. [nn_vocab.py](nn_vocab.py) reads these as text.
No Rust build, sts_env import, saved action prefix or second simulation is
required. Use a Python 3.11 interpreter with NumPy for the policy worker.

This is an approximate observation encoder for the frozen fights. The local
network receives empty map, paths and bags tables. Unavailable counters,
precise attack previews, historical card modifications, power order/flags,
intent details and some relic effects can differ. The adapter estimates HP
loss from observed deltas and does not see all internal plays. It rejects
unsupported selections and visibility rules. It is not calibrated for
arbitrary saves, all monsters, mid-fight attachment or other characters.
A native victory demonstrates legality under the imported rules, without
proving policy equivalence, resource optimality or run win rate.

## Checks

Set `$py`, `$pilot` and `$runtime` as in [NN-3](nn_routes.md). Use a built
tree with CombatPlanner, SearchRuntime and RequestStats and fresh output paths.
The pilot driver reads paired opening keys from complex.json and their
open<seed>-<start>.json captures. The policy worker never reads those files.

```powershell
& $py -B tools/test_nn_routes.py
& $py -B tools/test_nn_candidate.py
& $py -B tools/check_nn_fallback.py $runtime
& $py -B tools/check_nn_direct.py $pilot $runtime
$env:STS_ELITE_DEEP_GATE = 'elite_deep_gate_work.json'
& $py -B tools/check_nn_candidate.py $pilot $runtime paired.jsonl --model pi3c10
```

Pairs run the complete planner twice with one worker and a nominal 8000
budget, preserving room scaling and refinements. The work-based gate avoids
timing-dependent deep calls. Parallel cancellation can change work counts.
A candidate rejection is recorded separately from a changed native result.
The historical cohort is 20 paired openings out of 37 recorded fights.

Optional fidelity audit in separate processes. Only creation of the reference
files needs the original simulator and historical traces described in NN-3.

```powershell
& $py -B tools/nn_reference.py $pilot reference
& $py -B tools/check_nn_encoding.py $pilot $runtime reference fidelity.jsonl
```

The audit follows historical commands while legal, counting exact masks,
native action mappings, greedy choices and table mismatches. The with_map
column supplies the three missing run tables from the reference for a
counterfactual comparison only. Never use these files for rollout.
