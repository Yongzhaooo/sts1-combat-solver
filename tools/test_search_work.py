"""Regression cases for the offline v1 accounting check. No game or model imports."""
from copy import deepcopy
import json
from pathlib import Path
import tempfile
import unittest

from check_search_work import compare, read, signature


def example():
    first = dict(branch='no-potion', index=0, slots=[], budget=8, simulations=8, rounds=1,
                 kill_thieves=False, generated=False, transitions=4, actions=1, outcome=1,
                 hp=5, value=5, loop_beam_used=True, fast_ready=False, shortened_from=0,
                 smoke_prefixes=0, r11_work=0, overflow=False, memory_capped=False,
                 stages=[dict(stage='beam', width=32, transitions=4)])
    second = dict(first, index=1, slots=[0], branch='potion-0')
    calls = [first, second, dict(first, budget=16, simulations=16)]
    plan = dict(actions=[42], states='digest', outcome=1, hp=5, gold=0,
                potions=[], revival=[], post_hp=5, max_hp=8, value=5)
    result = dict(selected='no-potion', recommendation='no-potion', command='play',
                  loss=0, branches={'no-potion': plan})
    common = dict(id='root', workers=2, budget=8, selected_sims=16, interrupted=False)
    stats = dict(**common, version=1, op='solve', status='ready', calls=calls,
                 selected='no-potion', recommended='no-potion', capped_calls=0,
                 incomplete_calls=0, call_count=3, simulations=32, transitions=12)
    return dict(**common, result=result, stats=stats, fixture_sha256='root-hash',
                tiers_sha256='tiers-hash', overrides=[])


class SearchWork(unittest.TestCase):
    def setUp(self):
        self.row = deepcopy(example())
        self.calls = self.row['stats']['calls']

    def check_pair(self):
        compare(signature(example()), signature(self.row), 'root')

    def test_interleaving_and_independent_metrics(self):
        self.calls[0], self.calls[1] = self.calls[1], self.calls[0]
        self.calls[0].update(wall_s=20, experiment={'visits': 7})
        self.check_pair()

    def test_skipped_initial_call_with_identical_result(self):
        self.calls.pop(0)
        self.row['stats'].update(call_count=2, simulations=24, transitions=8)
        with self.assertRaisesRegex(ValueError, 'native.0 count'):
            self.check_pair()

    def test_same_index_order(self):
        self.calls.reverse()
        with self.assertRaisesRegex(ValueError, 'budget'):
            self.check_pair()

    def test_changed_work_with_identical_totals(self):
        self.calls[0]['simulations'] -= 1
        self.calls[1]['simulations'] += 1
        with self.assertRaisesRegex(ValueError, 'simulations'):
            self.check_pair()

    def test_route_digest(self):
        self.row['result']['branches']['no-potion']['states'] = 'different'
        with self.assertRaisesRegex(ValueError, 'states'):
            self.check_pair()

    def test_lost_branch(self):
        self.row['result']['branches'].clear()
        with self.assertRaisesRegex(ValueError, 'missing branch'):
            self.check_pair()

    def test_bad_input(self):
        for key in ('interrupted', 'capped_calls', 'incomplete_calls'):
            with self.subTest(key=key), self.assertRaises(ValueError):
                signature(dict(self.row, stats=dict(self.row['stats'], **{key: 1})))
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)/'records.jsonl'
            for n in (1, 2):
                path.write_text((json.dumps(self.row)+'\n')*n, encoding='utf8')
                with self.assertRaises(ValueError):
                    read(path, 2)


if __name__ == '__main__':
    unittest.main()
