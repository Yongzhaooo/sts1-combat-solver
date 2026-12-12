"""Offline controls for identical repeats and the rejected small-budget proposal."""
import argparse
import copy
import json
from pathlib import Path

from runtime import load

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('mode', choices=('warm', 'proposal'))
parser.add_argument('--out', type=Path, required=True)
parser.add_argument('--compare', type=Path, required=True)
parser.add_argument('files', nargs='*', type=Path)
args = parser.parse_intermixed_args()
ext = load('p1' if args.mode == 'warm' else 'ref')
import benchmark_requests as b
from request_stats import RequestStats


class Probe(RequestStats):
    def handle(self, request, handle):
        if args.mode == 'warm':
            ext._new_batch()
        self.new = {}
        self.hits = []
        result = super().handle(request, handle)
        assert self.last and not any(self.last[k] for k in ('incomplete_calls', 'interrupted', 'capped_calls'))
        return result

    def plan(self, root, simulations, slots, credit, index, *flags):
        assert root is self.advisor.root
        if args.mode == 'proposal':
            key = (tuple(slots), credit, index, flags + (False,) * (5-len(flags)))
            if key not in self.new:
                self.new[key] = super().plan(root, min(64, simulations), slots, credit, index, *flags)
            return copy.deepcopy(self.new[key])
        key = (simulations, tuple(slots), credit, index, flags)
        if key in self.previous:
            self.hits.append(key)
            return copy.deepcopy(self.previous[key])
        plan = super().plan(root, simulations, slots, credit, index, *flags)
        self.new[key] = copy.deepcopy(plan)
        return plan


paths = args.files or [b.ROOT/'overlay/test/live-root.json',
                       *sorted((b.ROOT/'overlay/test/recorded').rglob('*-root.json')),
                       *sorted((b.ROOT/'fixtures/player-replays').glob('*.json'))]
control = list(map(json.loads, args.compare.read_text(encoding='utf8').splitlines()))
assert len(paths) == len(control) and len({p.stem for p in paths}) == len(paths)
advisor = b.Advisor()
assert advisor.native_search.native is ext and advisor.stats is None
probe = Probe(advisor)
differences = []
with args.out.open('x', encoding='utf8') as out:
    for path, old in zip(paths, control):
        data = path.read_bytes()
        case = json.loads(data)
        key = path.stem + '-0'
        assert old['id'] == key and old['fixture_sha256'] == b.digest(data)
        assert old['workers'] == 4 and old['budget'] == 8000 and not old['interrupted']
        assert old['tiers_sha256'] == b.digest((b.ROOT/'overlay/headless_tiers.json').read_bytes())
        assert old['overrides'] == sorted(k for k in b.os.environ if k.startswith('STS_'))
        request = dict(id=key, op='solve', state=case.get('root', case), budget=8000, search_workers=4)
        # No cache survives a change of fixture. Repeat the identical request only.
        probe.previous = {}
        for repeat in range(4 if args.mode == 'warm' else 1):
            row = b.run(advisor, copy.deepcopy(request), probe)
            if repeat:
                assert len(probe.hits) == cold_calls and not row['stats']['call_count']
            else:
                cold_calls = row['stats']['call_count']
                assert cold_calls and not probe.hits
                probe.previous = probe.new
            same = row['result'] == old['result'] and row['selected_sims'] == old['selected_sims']
            if not same:
                differences.append((key, repeat))
            row.update(id=key, mode=args.mode, repeat=repeat, hits=len(probe.hits), matches=same)
            print(json.dumps(row), file=out, flush=True)
            print(key, repeat, row['hits'], same)
if differences:
    raise SystemExit(f'Diverged from the full search: {differences}')
