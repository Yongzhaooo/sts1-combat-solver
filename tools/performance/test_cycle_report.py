"""Accounting invariants and negative controls for the offline cycle study."""
from itertools import permutations
import unittest

from cycle_tags import GROUPS, PARTS
from cycle_report import parse_call, summarize
from paired_keys import MODES, ORDER


def observation():
    return dict(bins={'beam.copy': [4, 20], 'tree.end': [2, 10], 'beam.hash': [1, 5]},
                samples=7, elapsed=36, tail=1)


def requests():
    rows = []
    for key in range(10):
        call = dict(overflow=False, memory_capped=False, experiment=observation())
        stats = dict(mode='breakdown', width=2048, version=1, status='ready', op='solve',
                     interrupted=False, capped_calls=0, incomplete_calls=0, id=key,
                     workers=4, budget=8000, calls=[call], call_count=1)
        rows.append(dict(id=key, stats=stats, native_sha256='native', tiers_sha256='tiers',
                         overrides=[], matches=True, interrupted=False, workers=4, budget=8000))
    return rows


class Accounting(unittest.TestCase):
    def test_partition(self):
        names = [p for family in GROUPS.values() for p in family]
        self.assertEqual(sorted(names), sorted(set(PARTS)))
        result = summarize(requests())
        self.assertEqual(result['total'], 350)
        self.assertEqual(result['tail'], 10)
        self.assertEqual(result['groups']['execution'], 100)
        self.assertEqual(result['groups']['state'], 200)
        self.assertEqual(result['costs']['beam', 'hash'], 50)

    def test_per_call_balance(self):
        rows = requests()
        # Aggregate still balances. Opposite errors in separate calls must fail.
        rows[0]['stats']['calls'][0]['experiment']['elapsed'] += 1
        rows[1]['stats']['calls'][0]['experiment']['elapsed'] -= 1
        with self.assertRaisesRegex(ValueError, 'cycle balance'):
            summarize(rows)

    def test_bad_observation(self):
        for changes in (dict(samples=6), dict(tail=-1), dict(bins={'tree.unknown': [7,35]}),
                        dict(bins={'unknown.end': [7,35]}), dict(bins={'tree.end': [0,35]})):
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                parse_call(dict(observation(), **changes), 'call')

    def test_incomplete_or_mixed(self):
        rows = requests()
        with self.assertRaisesRegex(ValueError, 'ten requests'):
            summarize(rows[:-1])
        rows[1]['native_sha256'] = 'another'
        with self.assertRaisesRegex(ValueError, 'configuration'):
            summarize(rows)
        rows[2]['id'] = rows[0]['id']
        with self.assertRaisesRegex(ValueError, 'duplicate'):
            summarize(rows)

    def test_capped_or_incomplete_call(self):
        for key in ('memory_capped', 'overflow'):
            rows = requests()
            rows[0]['stats']['calls'][0][key] = True
            with self.assertRaises(ValueError):
                summarize(rows)

    def test_balanced_orders(self):
        indices = list(range(len(MODES)))
        for order in (*ORDER, *zip(*ORDER)):
            self.assertEqual(sorted(order), indices)
        adjacent = [(a,b) for seq in ORDER for a,b in zip(seq,seq[1:])]
        self.assertEqual(sorted(adjacent), list(permutations(indices, 2)))


if __name__ == '__main__':
    unittest.main()
