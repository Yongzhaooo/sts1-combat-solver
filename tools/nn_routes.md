# NN-3 offline candidate routes

Question: can the exported Ironclad policy supply a complete, legal route for
the existing combat engine while leaving the normal search work intact?

## Reproduction

Run in fresh processes with assertions enabled. Use a trusted Windows Python
3.11 environment with NumPy and the local pilot files described in
[nn_combat_pilot.py](nn_combat_pilot.py). Additionally supply the original
`open<seed>-<start>.json` replica snapshots for the paired fights. The installed
Apotheosis dependencies and model are external. This uses the original NumPy
policy without the optional AVX2 experiment. The solver runtime must be a
separate built tree containing the shared planner and RequestStats from
`perf/architecture` (tested with the d6b3994 integration build).

Set $pilot, $runtime and $infer to those paths. Run in the NN checkout.
Use new output names each time. Finish both processes successfully before
reading results. An interrupted process can leave partial JSONL files.

```powershell
python -B tools/test_nn_routes.py
& $infer -B tools/nn_routes.py $pilot $runtime "$pilot/control.jsonl"
& $infer -B tools/nn_routes.py $pilot $runtime "$pilot/paired.jsonl" --control "$pilot/control.jsonl"
```

## What is paired

* The control imports the frozen first playable decision and performs one
  unscaled native search per combat with budget 8000, all occupied potion
  slots allowed, zero recovery credit and the same raw flags as the prior
  pilot. The engine can execute multiple rounds. This is a raw search
  comparison, separate from the UI's potion selection and full request path.
* The second process restores only the pre-combat prefix and checks the
  opening fingerprint. The policy independently generates all decisions
  from engine observations. Only then are the actions and resulting inputs
  compared with the recorded trace. The search can see imported hidden
  draw order and RNG state. The policy does not receive those extra inputs.
* Native replay on a clone checks legality, hand costs, ordered card IDs
  and upgrades, player HP, energy and block, living enemy HP and block,
  potion IDs and seven RNG streams at normal decision boundaries. Picker
  boundaries have narrower checks. Auto-ends are explicit native steps.
  Reward options after victory are outside the combat plan. A second
  native replay verifies the final digest. This adapter covers the frozen
  pilot only, including a narrow Ironclad victory-healing projection.
  It does not certify every power, target identity, card instance or relic.
* A mapping failure records the first rejected step and leaves no candidate.
  The full native search runs even for that case. A broken trace, incomplete
  search, changed root, changed work record or changed search result fails
  the experiment. Model startup failures are fatal to this offline tool.
  No model code runs in production.
* Compare `policy_hp` with `search_hp` only on rows with `candidate`. Both
  include victory healing. Inner route HP is before victory healing.
  `spent` records potion actions as native ID and target. `at` is zero-based.
  `work` contains per-call statistics, not a fabricated v1 Advisor request.
  `inference_ms` excludes replay and conversion. Never interpret these
  numbers as a combined planner speedup.

## Frozen sample

Of 37 historical encounters, 17 were excluded before this trial. All 20
remaining openings reproduced 807 network decisions. 19 candidate routes
won and replayed (769 native actions). Seed 1 floor 51, decision 30, had
different Strike costs after Discovery. This candidate stayed rejected.
Across the 19 accepted cases the network finished with more HP in five,
the same in four and less in ten. Its routes used 13 potions versus 21.
These results do not measure win rate or support unconditional replacement.
No candidate is installed as an initial plan or used to skip native search.
