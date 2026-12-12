# Optional combat route provider (NN-4)

This is a headless experiment. Production does not import these tools. The
planner owns the primary plan. A second complete route is useful for
comparison even when it spends different resources. It has no authority
to change the recommendation or to send game commands.

## Boundaries

* `nn_state.prepare` constructs the game view, configures SearchRuntime,
  and imports a battle from a frozen Ironclad opening. Each worker repeats
  this import independently. A private hash binds the game view and native
  root digest to the route protocol. It includes hidden information.
* `nn_state.observation` creates a `native-decision-v1` frame before each
  native action. Player fields are HP, maximum, block, energy, strength,
  dexterity and gold. Hand rows give card id, upgrades, turn cost and free
  flag in slot order. Piles give draw/discard/exhaust counts. Live enemies
  give slot, id, HP, maximum, block, move, strength, weak, vulnerable and
  targetable. Other fields give character, one-based turn, potion slots,
  selection task, Discovery choices and ordered legal action bits. There
  is no RNG, seed, private digest or draw order in this frame. Limit use to
  the paired fixtures with visible intents. This is a verification projection,
  insufficient to reconstruct a battle.
* `nn_worker` supports two distinct adapters. The native scorer uses
  nn_candidates and nn_logits on the cloned battle. Its search edges may
  be a subset of legal actions. The Apotheosis export still requires its
  own observation and mask. Restore only the prefix before the fight and
  translate the resulting commands at each decision. Keep the NN-3 strict
  checks and compare turn, gold, free flags, live monster identities, max HP,
  moves and selected combat powers at normal decisions. At pending selections
  check RNG, mapped tasks and Discovery choices when applicable. The shared
  frame checks both native replays. It does not establish complete equivalence
  of the two engines, all powers, hidden state or mid-selection UI.
* `nn_candidate.plan_with_candidate` first calls the full plan_imported
  path. It returns the original plan and a separate disabled, cancelled,
  rejected or verified result. Omitting model launches no worker. Each enabled
  request waits for one child (10 s default process timeout) after planning,
  so this synchronous measurement adds latency. Native planning errors
  propagate. Worker failures discard the whole proposal. Use trusted local
  code, weights and captures. Process isolation protects against worker
  crashes and hangs and provides no security sandbox for hostile code.
* A successful `native-route-v1` response carries model id, root binding,
  native action bits, per-action state digests, the ordered frame hash,
  inference count and time. Replies over 64 KiB or 600 actions are rejected.
  The parent checks legal membership before decoding and executing on a
  clone. It checks every digest, the frame hash and victory, then replays
  again for resources. HP is before victory healing. Compare HP, maximum,
  gold, bottles and uses separately. A verified victory does not establish
  potion policy compliance or a superior run-level outcome.

## Run

Use the local assets and interpreter from [NN-3](nn_routes.md), and a built
runtime with CombatPlanner, SearchRuntime and RequestStats. The shared
runtime is a separate dependency of the pilot branch. Run from the checkout
containing these tools with fresh output paths. Example PowerShell commands
below assume `$py`, `$pilot` and `$runtime` point to the interpreter, local
pilot directory and runtime directory. Use a fresh shell for the default gate.

```powershell
& $py -B tools/test_nn_routes.py
& $py -B tools/test_nn_candidate.py
& $py -B tools/check_nn_fallback.py $runtime
$env:STS_ELITE_DEEP_GATE = 'elite_deep_gate_work.json'
& $py -B tools/check_nn_candidate.py $pilot $runtime paired.jsonl --model pi3c10
& $py -B tools/check_nn_candidate.py $pilot $runtime native.jsonl --model scorer-v2 --key 1-76
```

Each pair runs the full planner twice with one worker and a nominal 8000
budget. Room scaling and refinements still apply. Use the repository's
work-based elite gate for repeatable comparisons. The desktop gate can
change call counts with wall time. Parallel branches may be cancelled at
different points when an earlier branch finishes. Record those experiments
separately. The check stops on the first changed workload, branch replay or
recommendation. Candidate rejection alone is an expected outcome. Inspect
provider.status and reason in every output row. The CLI requires the
NN-3 fixture set even in disabled mode. Its 20 paired openings exclude 17
historical unpaired fights. These records do not measure win rate or speedup.
