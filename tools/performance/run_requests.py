"""Run the repository request benchmark with one isolated, instrumented extension."""
import argparse
from contextlib import ExitStack
import sys
from common import variants
from runtime import load

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('mode', choices=('ref', *variants))
parser.add_argument('--width', type=int, choices=(128, 512, 2048), default=2048)
parser.add_argument('--out', required=True)
parser.add_argument('--compare')
parser.add_argument('--wait', action='store_true', help='time Python reduction and recommendation intervals')
parser.add_argument('--workers', type=int, default=4)
parser.add_argument('files', nargs='*')
args = parser.parse_intermixed_args()
if (args.mode != 'ref' or args.width != 2048) and not args.compare:
    parser.error('Generate the ref control first, then provide --compare')
if args.workers < 1:
    parser.error('Use a positive number of workers')
if args.wait and (not args.compare or args.mode not in ('ref','k1','stream_fast','scope_key') or
                  args.width != 2048 or args.workers != 4):
    parser.error('--wait needs a control, four workers, full width and ref, k1, stream_fast or scope_key')
ext = load(args.mode)
import benchmark_requests
import request_stats


class Observation(request_stats.RequestStats):
    def __init__(self, advisor, path=None):
        assert advisor.native_search.native is ext
        assert advisor.stats is None
        super().__init__(advisor, path)
        if args.wait:
            from wait_trace import install
            install(self, stack)

    def handle(self, request, handle):
        if args.mode in ('p1', 'overlap'):
            ext._new_batch()
        if args.wait:
            self.events = []
        result = super().handle(request, handle)
        assert self.last and self.last['calls'] and not self.last['capped_calls']
        if args.wait:
            self.last['wait_events'] = sorted(self.events, key=lambda event: event['start_s'])
        self.last.update(mode=args.mode, width=args.width)
        if args.mode == 'scope_key':
            self.last['key_scope'] = ext._key_scope
        return result

    def set_rescue(self, per_sim, nogate, width, plateau):
        ext.set_rescue(per_sim, nogate, min(width, args.width), plateau)

    def plan(self, root, simulations, slots, credit, index, *rest):
        result = super().plan(root, simulations, slots, credit, index, *rest)
        # One live call per branch index. Other branches can interleave.
        row = next(c for c in reversed(self.calls) if c['index'] == index)
        row['experiment'] = result.pop('_stats', {})
        for key in ('saved_steps', 'saved_passes'):
            if key in result:
                row['experiment'][key] = result.pop(key)
        return result


# Keep the fixture order, witness and comparison rules identical to the regular
# benchmark. This process exits after one run and never starts a game worker.
request_stats.RequestStats = Observation
sys.argv[1:] = ['--stats', '--workers', str(args.workers), '--out', args.out]
if args.compare:
    sys.argv.extend(['--compare', args.compare])
sys.argv.extend(args.files)
with ExitStack() as stack:
    benchmark_requests.main()
if args.mode == 'stream_key':
    import json
    from paired_keys import pin_benchmark
    with open(args.out + '.keys.json', 'x', encoding='utf8') as stream:
        cpu = pin_benchmark()
        calls, count, size, loops, rounds = ext._stream_bench()
        json.dump(dict(cpu=cpu, calls=calls, keys=count, bytes=size, loops=loops, rounds=rounds), stream)
        print('key replay', calls, count, size, loops, rounds)
