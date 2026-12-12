# Combat Solver architecture

[四职业优化索引](performance/README.md) · [模块边界](performance/architecture.md)

Shared planner and card dispatch integrated with f4fdeec on 2026-12-12. Earlier roadmap items below are historical.
Product spec: [Four-character product spec](product.md); released coverage and player-facing behavior remain in the [README](../README.md).

This document describes the target component boundary, including four-character support, and the route to it. The current simulator inventory, with file and line pointers, is in [Multi-character scope](multi-character.md).

## Target structure

The Mod runs inside the game JVM. `overlay/src/sts1solver` owns the panel, game-state capture, legal menu interaction and action execution. `SolverMod` coordinates these operations; `BackendRuntime` locates and launches the platform runtime. The game remains the authority for actual state and action results.

The Mod adapter in `overlay/backend.py` owns the request protocol, snapshot and RNG validation, worker lifecycle, action mapping, execution checks and rendering data. `Advisor` uses the same `CombatPlanner` as an offline consumer. The `input_fingerprint` hook preserves the live comparator's input check and `plan_ready` installs the selected actions. The core imports neither the backend nor the live mapper.

`overlay/combat_runtime.py` configures native rules and search tiers. A consumer owns its budget divisor and Feed threshold. The native `plan` binding stays intact. Native settings and cancellation remain process-wide, so run one active request per worker and drain its branch pool before reconfiguration. A fixed-budget smoke probe calls `plan_unscaled`.

`overlay/combat_planner.py` owns the imported root clone, branches, worker pool, cancellation, progress and selection. The input adapter calls `SearchRuntime.configure(game, resolve_card, interrupt)` before importing its snapshot. Then `CombatPlanner.plan_imported(battle, {'game': game}, budget)` fills `plan`, `branches` and `branch_info`. The caller clears the interrupt before the next request. `overlay/solver_search.py` owns per-branch budgets and stage decisions. `overlay/plan_reduction.py` verifies shortened routes against the native victory and resource guard.

`overlay/native.cpp` also bounds search memory: the MCTS edge arena (read every 1024 simulations) and the beam's pooled `BattleContext` copies (`loop_beam::poolStates`, read on every beam tick) are summed over all running `plan` calls into one accounted total. Above `DEFAULT_MEMORY_BUDGET` (3 GB, `set_memory_budget` overrides it for tests) a call stops through the same interrupt path as `cancel()`, returns its best route so far and sets `memory_capped` in its result; `search_plan` then starts no further stage. The accounting is deterministic for one branch and tracked RSS within about 5% on the heaviest measured root.

The native simulator under `candidates/` and the search extension in `overlay/native.cpp`, `loop_beam.h` and `growth_gate.h` form the common combat engine. `overlay/r11_behavior.h` adds four opt-in search options ported from the upstream combat4r R11 driver (loss rescue, healthier finish, plan repair, potion-free opening); each is off unless its `STS_R11_*` variable is set in the environment or in a stage's `headless_tiers.json`, and with all four off a plan is identical to the plain driver's. `combat/StateDigest.h` gives `BattleContext` a read-only full-state digest (Python `state_digest`, `state_leaves`, plus `state_flip` and `state_mutation_audit` for self-tests); `tools/check_state_digest.py` uses it to diff two builds step by step, and CI runs its `--smoke` set, which also fails when a new data member of a digested struct is neither read nor marked `digest-skip`. The overlay path is a source location, not a dependency on the Java panel. Mod and collection consumers must use the same accepted source revision for these components. Product settings such as Feed weighting and Incense targets belong to the caller and are not implicitly copied into a frozen collection profile. A simulated state belongs to one request; the live game remains authoritative. Execution checks the observed result and stops on unsupported states or disagreement.

`overlay/runtime_files.py` is the shared Python runtime inventory for Windows and macOS packaging. A headless branch consumer needs `SEARCH_FILES`, its chosen `SEARCH_SETTINGS` and the native engine. Include `PLANNER_FILES` for the complete branch planner and recommendation policy. Only the Mod needs `MOD_FILES`. The worker watches their union. The previously frozen π_base v2.6 package retains its original adapter and hashes; this extraction does not mutate an in-flight collection or relabel old data. Future collection builds should consume the shared search API instead of copying method bodies from the Mod backend.

The collection harness also has an explicit `headless_xs128` end-turn shuffle profile. The Mod accepts the live game's `basemod_seeded` and `java_shared` profiles. Share the search algorithm, but retain each environment's importer and rule profile; changing a profile to make a fixture load invalidates the comparison. Cross-consumer checks use the same frozen routes with their original profile.

Full autopilot uses `OutsidePacket`, `Distill2`, `RoutePlanner` and the local rule classes to choose outside-combat actions. Menu ownership and legal execution stay in the Mod. The [outside rules](outside-rules.md) document the current decision chain; [event rules](event-rules.md) cover event handling. Optional foresight has a separate information boundary described in the README.

Diagnostics stay on the player's machine until the player exports and shares them. [Privacy](../PRIVACY.md) defines the data boundary. Release packages contain the Mod and a matching platform runtime; game JARs and private research sources are excluded. [Third-party notices](../THIRD_PARTY_NOTICES.md) identify bundled sources and licenses.

`ShopRecorder` observes actual shop state and saves bounded `ShopHistory` data with the game save. F6 carries that history through the existing diagnostic export. It does not choose or execute transactions. `worker_policy.py` belongs to the Mod runtime and controls its search child priority and concurrent branch limit; collection profiles and the shared search budget remain separate. `package_release_assets.py` produces platform-specific GitHub ZIPs from verified Workshop content, with a matching manifest in each ZIP.

### Request performance baseline

The Mod worker accepts an optional `STS_SOLVER_STATS` environment variable containing an absolute path to
a writable local JSONL file. Leave it unset for normal play. With matching native bindings, the worker appends
one record per completed `Advisor.handle` invocation (including exceptions). A hard-killed worker cannot
write a final record. A failed log write does not change the response. Use a separate path per worker
process. Records include request IDs and branch metrics, without game snapshots, action lists or seeds.

`request_stats.py` observes raw plans **below** the tier divisor and Feed retry, including plans that lose
the comparison. Its per-Advisor facade keeps the process-wide native module's plan entry unchanged.
The worker serializes requests, and all branch threads drain before aggregation. Inside each call,
`search_profile.h` times the driver, cycle probe, individual beam widths, native shortening and smoke
paths on the calling thread. Stage boundaries avoid polling the progress display, which can miss a short
call or a reused branch index. The counters do not participate in any decision.

- `wall_s` covers the handler through reply construction, excluding logging, process startup, IPC, the JVM
  and execution. `cpu_s` is process CPU time for the request and thread CPU time for a call. Short calls
  can be below the OS clock resolution. `native_busy_s` merges overlapping intervals. `native_worker_s`
  sums them, so stage shares use worker time. Per-call stage offsets start at the native probe.
- `selected_sims` preserves the reply's count. `simulations` sums returned plan counts. Beam
  `transitions` are separate, including cycle and shortening. `rounds` is the last driver progress count.
  Failed calls have partial data. `accounted_peak_bytes` takes the maximum of the shared search memory
  samples, not process RSS. Short MCTS calls can end before a sample. `first_win_s` and
  `last_score_gain_s` mark scored winning terminals within a call, including intermediate candidates.
  Equal-score shortening, downstream resource comparison and validation are separate. Neither timestamp
  is a safe stopping rule. Timed elite gates and deadlines remain sensitive to machine load.
- `tools/check_request_stats.py` guards isolation, overlap, tier handling, error paths and reply parity.
  For paired measurements with the same build inputs, run from the repository root. Use fresh file names.

```sh
python tools/benchmark_requests.py --out ../control.jsonl
python tools/benchmark_requests.py --stats --compare ../control.jsonl --out ../profile.jsonl
python tools/summarize_requests.py ../profile.jsonl
```

The default corpus contains the live root, recorded Defect roots and player replay roots. Supply paths for
other complete game states. The benchmark uses four requested workers and the original 8000 budget by
default, honors each snapshot's settings, and signals cancellation at the normal soft deadline. It checks
every selectable branch by legal replay, state digest sequence, actions, terminal resources, selected and
recommended branch and first command. Replays are outside the timer. Interrupted comparisons fail.
Use the same `--workers`, `--repeat`, environment and input list on both sides. The summary also accepts
the worker's JSONL and lists exclusions. Small-corpus p95 is the nearest rank, often the maximum.

### Four-character components

The registry check, coverage manifest, per-character dispatch, status capacity check and calibration toolchain below are in place; the snapshot item is partly in place (see its entry).

- **Character registry.** The supported characters are listed in `backend.py` and `SolverMod`, and the outside-combat gate in `OutsidePacket`; `tools/check_character_registry.py` asserts the combat lists agree and the outside list is a subset. Combat support and full autopilot open separately: autopilot needs a character's own outside model and rules.
- **Coverage manifest.** A generated table of implemented and missing cards, relics, powers and potions per character, derived from the card pools and the card dispatch. The backend uses it to refuse an unsupported item before search, and CI uses it to refuse a supported character with a gap.
- **Simulator core and character modules.** `BattleContext::useCard` owns the order of effects, triggers, energy and queue updates. `characters/CharacterCards.cpp` routes attacks, skills and powers by card identity and color, including foreign cards. `IroncladCards.cpp`, `SilentCards.cpp`, `DefectCards.cpp` and the `Watcher*.cpp` handlers own the effects. `SharedCards.cpp` owns basic Strike/Defend and common colorless cards. Colorless generated cards such as Shiv and Miracle stay with their creator's module. Unknown effects throw. `tools/coverage_manifest.py` rejects duplicate and wrong-owner cases. Combat state, RNG, damage, selections, stances and orbs remain shared.
- **Snapshot schema and character state fields.** The importer reads the character from the snapshot (absent means Ironclad, for old exports). Character state fields (orbs, orb slots and Focus today; stance, mantra and retained cards for Watcher) are listed in one field table that the snapshot builder and step comparison consume, and a check proves for each field that a recorded game export carries it, the importer reads it, and the strict comparison catches a changed value (proposed; Defect's fields were added without such a table). A new field changes the Mod export, the importer and the comparison in the same pull request. The live player's optional `first_orb_slot_on_channel` flag combines BaseMod's fixes setting and the zero base slot count. The engine consumes it when channeling raises the current slot count from zero to one. Old snapshots retain the vanilla zero-slot rule and comparison reports the missing observation.
- **Input states.** Search enumerates `PLAYER_NORMAL` and `CARD_SELECT`. A new player choice is added once to the engine and the search enumeration and reused by later characters; choosing several hand cards (discard N, retain up to N, Forethought, Gambling Chip) uses the `CARD_SELECT` multi-pick path, where one `MULTI_CARD_SELECT` action carries the whole set of hand indices in ascending order, so no set is listed twice. Cards and relics that need an input state the search cannot enumerate stay missing in the coverage manifest, so the backend refuses them before search.
- **Regression checks.** `tools/check_headless_planner.py` runs and replays a fight with each class without importing the Mod. Run `tools/check_four_class_core.py --runtime BASE --out base.json` then `tools/check_four_class_core.py --runtime CANDIDATE --compare base.json` to compare legal actions, routes, step digests and terminal results across two builds. Use `tools/check_step_replay.py` for recorded observations. These checks supplement the live acceptance suite.
- **Character-specific valuation.** Character concepts enter plan value through explicit inputs (Focus target today). Automatic potion keep costs in `auto_policy.py` are Ironclad and shared tables (Defect bottles price as ordinary today); they become per-character before a new character's combat auto opens. A general per-character goal interface waits for a second goal.
- **Calibration toolchain.** `tools/truth_calibration/` holds the case schema, the runner that drives any truth engine through the adapter protocol, a reference adapter for a headless-engine CLI, and the comparison, which reuses the strict comparator in `candidates/sts-ironclad-agent/sim_patch/parity/core.py`. Calibration cases and native parity fixtures are versioned under `fixtures/`. The maintainer's exporter that produces calibration cases runs on the private truth engine and is not part of this repository. Format and flow: [Truth calibration](truth-calibration.md).
- **CI.** Public CI on GitHub Actions runs on every pull request: native build and CTest, the existing offline checks, the coverage manifest check, and replay of every native parity fixture against the simulator. It needs neither Java nor the game. The maintainer's private CI replays newly contributed fixtures on the private truth engine before merge. Requirements for contributors are in [CONTRIBUTING](../CONTRIBUTING.md).

## Approach

Keep Java game integration and the native search worker separate (proposed). This preserves the existing game hooks and platform builds, and lets a failed worker be handled without transferring game-state ownership to another process. Replacing them with a server would add deployment and privacy costs without an established product need.

Reuse the existing runtime builder, packaging checks and CI matrix. Source synchronization, portable package validation and Workshop publication are separate steps; a Git push does not install or publish a release.

Four-character work stays in this repository rather than a new one, and `main` is the integration branch for outside pull requests. The characters share the simulator core, the import bridge, the Mod capture, packaging and CI; a second repository would fork all of them and drift. Native rule fixes found by the maintainer's research base are ported here as they are accepted, so contributors start from the current rules.

Truth stays private, and calibration replaces sharing it. Contributors build their own truth engine from their own copy of the game and calibrate it against published cases; the alternative, giving contributors the maintainer's decompiled engine, would redistribute game code. Calibration cases start from a seed rather than a mid-combat save, so a contributor's engine needs only "start a run, take an action, report the observation", not the maintainer's save import. The contributor's calibrated engine then produces native fixtures for new mechanics, and the maintainer's recheck catches any calibration gap the published cases did not cover.

## Route

1. Reliable Ironclad delivery (proposed): bounded search, cancellation, worker failure reporting and state verification remain testable through existing backend checks. Live-game reproduction must confirm fixes that depend on animation or menu timing. Version 0.6.0 ports the accepted native rule fixes from the research base.
2. Autopilot release confidence (proposed): validate each menu owner and recovery path in the client, retain manual takeover, and distinguish offline checks from complete live runs. Policy changes require their own evaluation evidence before a package adopts them.
3. Four-character foundation, M0 (done; character field table proposed, potion branch decisions shared): no change in player behavior. Character registry or consistency check; coverage manifest and pre-search refusal of unimplemented items; per-character dispatch files; status capacity increase with a compile-time check; snapshot schema with optional character fields; importer reads the character; the calibration toolchain with a first published case set covering all four characters; CI workflow fixed to run only scripts that exist. Acceptance: all Ironclad checks unchanged, the new checks pass, and the maintainer's truth reproduces the published cases.
4. Defect, M3 (done): the orb subsystem with Focus and RNG alignment; combat support opened in v0.9.8, full autopilot stays Ironclad only.
5. Watcher, M2 (in progress, outside contributor): stances, mantra, scry and generated cards, integrated on one branch: the shared mechanisms, scry as `CardSelectTask::SCRY`, all 71 reward cards, the eleven generated cards and the nine class relics are in, stance, mantra, retain, card history and Expunger's X are in the character field table, and the 264 maintainer-truth fixtures replay one action at a time. Its combat switch is open on the combined `feat/silent-watcher-switch` branch.
6. Silent, M1 (in progress in parallel with Watcher since 2026-11-24; see [Multi-character scope](multi-character.md#3-里程碑顺序proposed) for the sub-steps): M1a (starting cards, Shivs) and M1b (poison and Shiv cards) touch only the Silent card dispatch and run now. M1c (multi-card discard and retain selection: Concentrate, Prepared, Storm of Steel, Tools of the Trade, Well-Laid Plans) reuses the `CARD_SELECT` multi-pick path with two new tasks, `DISCARD_MANY` and `RETAIN_MANY`, and does not wait for Watcher's scry; class relics and potions follow. Card behaviour is ported against destire-mio/sts-silent-gpu (MIT): its Java-recorded traces become native fixtures (`tools/truth_calibration/upstream_traces.py`, graded one action at a time by `tools/check_step_replay.py`), and its engine is an offline differential oracle, not the runtime backend. Both switches are open on the combined branch after their acceptance sets passed; outside-combat automation stays Ironclad-only. Each switch opens only after its acceptance set passes, and per-character potion keep costs land before its combat auto opens.

Irreversible points: the snapshot schema version change in M0 (old diagnostic exports must still load, or the loader must say they are from an older version), and any renumbering of player status values (all fixtures and builds that store them move together). Keep prior release packages available for rollback. Any incompatible request or diagnostic format change must update both producer and consumer in the same release and document compatibility before publication.

## Open decisions

- The acceptance set for Watcher and Silent; it blocks their support switches.
- Whether the new characters get full autopilot; it blocks outside-combat work for them.
- Linux and Steam Deck portable-runtime delivery remains undecided; source-build support does not establish a bundled release.
