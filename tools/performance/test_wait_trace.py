"""Exercise the optional interval observer without loading the solver."""
from contextlib import ExitStack
from types import SimpleNamespace
import sys
from time import perf_counter
import unittest
from unittest.mock import patch

from wait_trace import install


class Trace(unittest.TestCase):
    def test_forward_and_restore(self):
        def recommend(x):
            return x

        def reduce_plan(a,b):
            return a+b

        modules = dict(backend=SimpleNamespace(recommend=recommend),
                       combat_planner=SimpleNamespace(recommend=recommend),
                       plan_reduction=SimpleNamespace(reduce_plan=reduce_plan,reduce_blocks=reduce_plan,
                                                      drop_potions=reduce_plan))
        profile = SimpleNamespace(start=perf_counter(),events=[])
        with patch.dict(sys.modules,modules):
            with self.assertRaises(TypeError), ExitStack() as stack:
                install(profile,stack)
                self.assertEqual(modules['plan_reduction'].reduce_plan(2,b=3),5)
                self.assertIs(modules['backend'].recommend(profile),profile)
                modules['combat_planner'].recommend()
            self.assertIs(modules['backend'].recommend,recommend)
            self.assertIs(modules['combat_planner'].recommend,recommend)
            self.assertIs(modules['plan_reduction'].reduce_plan,reduce_plan)
        self.assertEqual([e['name'] for e in profile.events],['reduce_plan','recommend'])
        self.assertTrue(all(0 <= e['start_s'] <= e['end_s'] for e in profile.events))


if __name__ == '__main__':
    unittest.main()
