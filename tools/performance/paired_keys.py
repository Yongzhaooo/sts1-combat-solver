"""Balanced rounds of unsampled K1 or copy timings on frozen roots."""
import argparse
from collections import Counter
import json
import math
from pathlib import Path
from statistics import median
import subprocess
import sys

MODES = ('ref', 'hash_only', 'pack_only', 'k1')
# Each treatment occurs once per slot and follows every other treatment once.
ORDER = ((0, 1, 3, 2), (1, 2, 0, 3), (2, 3, 1, 0), (3, 0, 2, 1))
SAME_MODES = ('same_direct', 'same_skip')
SAME_ORDER = ((0, 1), (1, 0)) * 3


def meets_copy_target(rounds):
    if len(rounds) != len(SAME_ORDER):
        raise ValueError('need all six paired rounds')
    direct, skip = ([r[m]['all'] for r in rounds] for m in SAME_MODES)
    return (sum(b < a for a, b in zip(direct, skip)) >= 4 and
            median(skip) <= 0.99 * median(direct))


def pin_benchmark():
    """Pin only this Windows benchmark and its child processes to an allowed CPU."""
    import ctypes
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    mask, system = ctypes.c_size_t(), ctypes.c_size_t()
    process = ctypes.c_void_p(-1)
    if not kernel.GetProcessAffinityMask(process, ctypes.byref(mask), ctypes.byref(system)):
        raise ctypes.WinError(ctypes.get_last_error())
    cpu = mask.value & -mask.value
    if not kernel.SetProcessAffinityMask(process, ctypes.c_size_t(cpu)):
        raise ctypes.WinError(ctypes.get_last_error())
    return cpu


def batch(path, defect_beam=False):
    with path.open(encoding='utf8') as stream:
        rows = list(map(json.loads, stream))
    expected = Counter(DEFECT=11) if defect_beam else Counter(IRONCLAD=2, THE_SILENT=2, DEFECT=2, WATCHER=2)
    if len({r['path'] for r in rows}) != sum(expected.values()) or Counter(r['hero'] for r in rows) != expected:
        raise ValueError(f'{path}: incomplete roots')
    times = Counter()
    for row in rows:
        seconds = row['seconds']
        if (row['budget'] != (250 if defect_beam else 1000) or row['result']['plan']['memory_capped'] or row['stats']
                or not math.isfinite(seconds) or seconds <= 0):
            raise ValueError(f'{path}: invalid or instrumented run')
        times[row['hero']] += seconds
        times['all'] += seconds
    return times


def run(reference, out, defect_beam=False, same=False):
    if not __debug__:
        raise RuntimeError('Enable assertions')
    cpu = pin_benchmark()
    modes, orders = (SAME_MODES, SAME_ORDER) if same else (MODES, ORDER)
    out.mkdir(exist_ok=False)
    binaries = {}
    rounds = []
    for i, order in enumerate(orders, 1):
        observed = {}
        for index in order:
            mode = modes[index]
            path = out/f'{i}-{mode}.jsonl'
            cmd = [sys.executable, '-B', str(Path(__file__).with_name('verify.py')), mode,
                   '--compare', str(reference), '--out', str(path)]
            if defect_beam:
                cmd.extend(['--budget', '250', '--defect-beam'])
            proc = subprocess.run(cmd, stdout=subprocess.PIPE, text=True, check=True)
            hashes = [s.split()[1] for s in proc.stdout.splitlines() if s.startswith('binary ')]
            if len(hashes) != 1 or binaries.setdefault(mode, hashes[0]) != hashes[0]:
                raise ValueError('missing binary identity or binary changed during run')
            observed[mode] = batch(path, defect_beam)
            print(i, mode, round(observed[mode]['all'], 6), flush=True)
        rounds.append(observed)
    if len(set(binaries.values())) != len(modes):
        raise ValueError('two variants loaded the same binary')
    if same:
        print('this group meets copy target:', meets_copy_target(rounds))
    print('seconds by batch, including one terminal replay')
    heroes = ('DEFECT',) if defect_beam else ('all', 'IRONCLAD', 'THE_SILENT', 'DEFECT', 'WATCHER')
    for hero in heroes:
        baseline = [r[modes[0]][hero] for r in rounds]
        for mode in modes:
            times = [r[mode][hero] for r in rounds]
            wins = sum(b > t for b, t in zip(baseline, times))
            print(hero, mode, f'median {median(times):.6f} max {max(times):.6f}',
                  f'ratio of medians {median(baseline)/median(times):.3f} faster {wins}/{len(rounds)}')
    with (out/'summary.json').open('x', encoding='utf8') as stream:
        json.dump(dict(cpu_mask=cpu, binaries=binaries, rounds=rounds), stream, indent=2)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compare', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--defect-beam', action='store_true', help='use the full 250-budget control to select roots')
    parser.add_argument('--same', action='store_true', help='six rounds of direct vs. conditional assignment')
    args = parser.parse_args()
    run(args.compare, args.out, args.defect_beam, args.same)
