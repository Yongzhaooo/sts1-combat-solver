"""Sensitivity estimate using *control* stage timings, never observer timings.

Add the architecture checkout's tools directory to PYTHONPATH before running.
"""
import argparse
from collections import Counter
from pathlib import Path

from overlap_report import FIELDS, REPEATS, summarize


def discount(obs, width, transitions, labels):
    """Assume equal time per transition within a pass, including ranking and copying."""
    c = Counter(dict(zip(FIELDS, obs['widths'].get(str(width), []))))
    if not c['sampled'] or not transitions:
        return 0.
    # Blocked parents and macro transitions earn no credit. The sample includes
    # ineligible children, so those also earn zero. No transfer between widths.
    return ((c['all'] - c['blocked']) / transitions *
            sum(c[k] for k in labels) / c['sampled'])


def estimate(control, observed, labels):
    from request_path import path, waves
    # request_path.load(..., reference) already checked the per-index work signature.
    # Match retries by occurrence within an index, never by thread interleaving.
    samples = {}
    for c in observed['stats']['calls']:
        obs = c['experiment']
        samples[c['index'], obs['ordinal']] = obs
    graph = waves(control)
    baseline = path(graph)
    seen = Counter()
    for wave in graph:
        for chain in wave:
            for i, call in enumerate(chain):
                index = call['index']
                seen[index] += 1
                obs = samples[index, seen[index]]
                counts = Counter()
                for s in call['stages']:
                    if s['stage'] == 'beam':
                        counts[s['width']] += s['transitions']
                saved = sum(s['wall_s'] * discount(obs, s['width'], counts[s['width']], labels)
                            for s in call['stages'] if s['stage'] == 'beam')
                chain[i] = dict(call, wall_s=call['wall_s']-saved)
    return baseline - path(graph)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('control', type=Path)
    parser.add_argument('probe', type=Path)
    args = parser.parse_args()
    from request_path import load
    original = load(args.control)
    if any(r['stats'].get('mode', 'ref') != 'ref' for r in original):
        parser.error('use control timings without an experimental kernel')
    rows = load(args.probe, args.control)
    summarize(rows)
    by_id = {r['id']: r for r in rows}
    wait = sum(r['wall_s'] for r in original)
    for label, fields in [('budget', ('budget',)), ('width', ('width',)), ('local', ('local',)),
                          ('other history', tuple(k+'_other' for k in REPEATS)), ('combined', REPEATS)]:
        savings = [estimate(r, by_id[r['id']], fields) for r in original]
        print(label, f'hypothetical seconds saved {sum(savings):.4f}, factor {wait/(wait-sum(savings)):.4f}')
        if fields == REPEATS:
            for r, seconds in zip(original, savings):
                print(r['id'], f'{seconds:.4f}s')
