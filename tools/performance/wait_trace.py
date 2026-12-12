"""Time existing Python reduction and recommendation functions in the offline runner only."""
from functools import wraps
from time import perf_counter
from unittest.mock import patch


def install(profile, stack):
    # Advisor has already loaded the native modules. Install once before starting
    # workers, restore after the benchmark drains the pool, even on failed requests.
    import backend
    import combat_planner
    import plan_reduction

    def measure(fn):
        @wraps(fn)
        def timed(*args, **kwargs):
            start = perf_counter()
            value = fn(*args, **kwargs)
            stop = perf_counter()
            profile.events.append(dict(name=fn.__name__, start_s=start-profile.start,
                                       end_s=stop-profile.start))
            return value
        return timed

    for module, name in ((plan_reduction, 'reduce_plan'), (plan_reduction, 'reduce_blocks'),
                         (plan_reduction, 'drop_potions'), (backend, 'recommend'),
                         (combat_planner, 'recommend')):
        stack.enter_context(patch.object(module, name, measure(getattr(module, name))))
