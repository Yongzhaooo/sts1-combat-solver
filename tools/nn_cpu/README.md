# Offline Ironclad CPU experiment

This directory is independent of the Mod, native search, and its existing scorer.
It measures a single change to the exported Apotheosis policy. A small AVX2 kernel
evaluates the GELU activation in one pass. The input, weight files, action ordering
and selection rule stay fixed. The normal solver never imports this module.

## Reproduce on Windows x64

Use the existing solver build environment with CMake, Visual Studio 2022, Python
3.11 and pybind11. Use an AVX2 CPU. The inference interpreter must have the same
Python ABI and NumPy 2.x (tested with 2.4.6). Keep the build outside the checkout.

Supply a trusted local pilot directory with the layout in
[the replay tool](../nn_combat_pilot.py). The reference implementation and
`models/pi3c10` live in `upstream/` from
[Apotheosis 088aebba](https://github.com/StS-Apotheosis/Apotheosis/tree/088aebba95ff58807094a7e744fc258062ca8f93).
No weights or captured games are included. The policy check works with that
checkout alone and NumPy. The trace benchmark also needs the local engine 1.5.2
under `deps/`, `complex.json` and the corresponding `trace<seed>.json` files.

Run from the repository root with Python from the build environment on PATH.
Set $pilot and $infer to the local directory and inference interpreter first.

```powershell
$build = Join-Path $pilot 'cpu-build'
$bind = python -m pybind11 --cmakedir
$python = python -c "import sys; print(sys.executable)"
cmake -S tools/nn_cpu -B $build -A x64 "-Dpybind11_DIR=$bind" "-DPython_EXECUTABLE=$python"
cmake --build $build --config Release
python -B tools/nn_cpu/test_gate.py
& $infer -B tools/nn_cpu/verify_policy.py $pilot "$build/Release"
& $infer -B tools/nn_cpu/benchmark.py $pilot "$build/Release"
```

## Reading the checks

Run each script in a fresh process. They temporarily replace the reference
activation in that process, restoring it on exit. The kernel accepts contiguous
float32 arrays in multiples of four. It uses the reference error-function
coefficients and evaluates the exponential by range reduction and a polynomial.
Tested inputs do not establish bitwise equivalence for every possible input.
A kernel mismatch, malformed input accepted by the kernel, changed trace action,
command or final HP fails validation. The policy check compares COMBAT_TURN
actions against exported logits. On a difference it also prints the unmodified
policy action for that row.

The benchmark uses one OpenBLAS thread, one warm-up per implementation and
alternating ABBA/BAAB at each observation. Both variants see the exact same
state before advancing once. Timings cover greedy selection only. They exclude
model loading, snapshot conversion and engine steps. The total is for two passes
per variant. Per-fight totals average the two passes. P95 uses nearest rank.
A result is eligible for further study if aggregate latency drops at least 10%
and P95 does not increase. Read `meets_latency_gate` in the output. Slower runs
are still valid measurements. The benchmark does not evaluate win rate or the
speed of the live planner.
