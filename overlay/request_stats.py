"""Opt-in request accounting. One Advisor handles one request at a time and drains its pool before returning."""
import json
from pathlib import Path
import sys
import time


def summarize(calls):
    # Union of intervals is elapsed time with any native call active.
    # Sums by stage are worker-seconds and can overlap across branches.
    busy = end = 0.
    stages = {}
    for call in sorted(calls, key=lambda c: c['start_s']):
        finish = call['start_s'] + call['wall_s']
        busy += max(0., finish - max(end, call['start_s']))
        end = max(end, finish)
        for stage in call['stages']:
            row = stages.setdefault(stage['stage'], dict(worker_s=0., transitions=0, count=0))
            row['worker_s'] += stage['wall_s']
            row['transitions'] += stage['transitions']
            row['count'] += 1
    return dict(call_count=len(calls), native_busy_s=busy, native_worker_s=sum(c['wall_s'] for c in calls),
                native_cpu_s=sum(c['cpu_s'] for c in calls),
                simulations=sum(c.get('simulations', 0) for c in calls),
                transitions=sum(row['transitions'] for row in stages.values()),
                stages=stages, capped_calls=sum(bool(c.get('memory_capped')) for c in calls),
                accounted_peak_bytes=max((c.get('memory_peak', 0) for c in calls), default=0),
                incomplete_calls=sum('error' in c or c['overflow'] for c in calls),
                first_win_s=min((c['start_s'] + c['first_win_s'] for c in calls if 'first_win_s' in c),
                                default=None))


class RequestStats:
    """Advisor-local native facade. Observe the native calls inside SearchRuntime, including Feed retries."""
    def __init__(self, advisor, path=None):
        self.advisor = advisor
        self.path = Path(path) if path else None
        self.native = advisor.native_search.native
        if not hasattr(self.native, '_start_profile'):
            raise RuntimeError('Rebuild overlay_search before enabling request statistics')
        self.raw = self.native.plan
        self.last = None
        self.calls = []
        self.phases = []
        self.start = time.perf_counter()
        advisor.native_search.native = self
        advisor.stats = self

    def __getattr__(self, name):
        return getattr(self.native, name)

    def phase(self, name):
        self.phases.append(dict(phase=name, start_s=time.perf_counter() - self.start))

    def plan(self, root, simulations, slots, credit, index, *args):
        branch = next((key for i, key, _ in getattr(self.advisor, 'searching', ()) if i == index), None)
        if branch is None and slots:
            branch = 'potion-' + '+'.join(map(str, slots))
        row = dict(branch=branch, index=index, slots=list(slots), budget=simulations,
                   kill_thieves=bool(args and args[0]), generated=bool(len(args) > 1 and args[1]))
        self.calls.append(row)
        cpu = time.thread_time()
        start = time.perf_counter()
        row['start_s'] = start - self.start
        self.native._start_profile()
        try:
            out = self.raw(root, simulations, slots, credit, index, *args)
        except Exception as exc:
            row['error'] = type(exc).__name__
            raise
        finally:
            row.update(wall_s=time.perf_counter() - start, cpu_s=time.thread_time() - cpu)
            row.update(self.native._finish_profile())
        row.update({k: out[k] for k in ('simulations', 'memory_peak', 'memory_mcts', 'memory_beam',
                    'memory_capped', 'outcome', 'hp', 'value', 'loop_beam_used', 'fast_ready',
                    'shortened_from', 'smoke_prefixes', 'r11_work')})
        row['actions'] = len(out['actions'])
        progress = self.native.progress(index)
        row['rounds'] = progress['rounds']
        # The legacy plan field may exclude a shorten-only pass. The live counter includes it.
        row['transitions'] = progress['transitions']
        row['overflow'] |= row['transitions'] != sum(s['transitions'] for s in row['stages'])
        return out

    def handle(self, request, handle):
        self.calls, self.phases, self.last = [], [], None
        self.start, cpu = time.perf_counter(), time.process_time()
        result = {}
        try:
            result = handle(request)
            return result
        finally:
            wall, used = time.perf_counter() - self.start, time.process_time() - cpu
            try:
                self.last = dict(version=1, id=request.get('id'), op=request.get('op'),
                                 status=result.get('status', 'error'), interrupted=self.advisor.interrupt.is_set(),
                                 budget=request.get('budget', 8000), workers=self.advisor.max_workers,
                                 wall_s=wall, cpu_s=used, phases=self.phases, calls=self.calls,
                                 recommended=(result.get('auto_recommendation') or {}).get('branch'),
                                 selected=result.get('branch'), selected_sims=result.get('simulations'),
                                 **summarize(self.calls))
                if self.path:
                    with self.path.open('a', encoding='utf-8') as output:
                        print(json.dumps(self.last, ensure_ascii=False), file=output)
            except Exception as exc:
                # Diagnostics must not mask a result or replace the original exception.
                print('Request statistics unavailable:', type(exc).__name__, file=sys.stderr)
