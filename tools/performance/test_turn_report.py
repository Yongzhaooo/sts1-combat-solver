"""Negative controls for joined P5 logs."""
from contextlib import redirect_stdout
from io import StringIO
import unittest

from turn_report import join, summarize


class TurnReport(unittest.TestCase):
    def setUp(self):
        self.dispatch = {'beam.end': [2, 1, 0, 2, 2, 3, 0, 0, 0], 'outside': [0]*9}
        self.sample = dict(bins={'beam.end': [1, 200], 'outside': [2, 600]}, samples=3, tail=1)
        self.writes = {'beam.end': [2, 5, 2, 3, 4, 0, 1, 6, 3], 'outside': [0]*9}

    def run_report(self):
        with redirect_stdout(StringIO()):
            return summarize([('case', self.dispatch, self.sample, self.writes)])

    def test_partition(self):
        cycles, events = self.run_report()
        self.assertEqual(cycles['end']/cycles['all'], 0.25)
        self.assertEqual(events['all']['callbacks'], 5)

    def test_lost_callback(self):
        self.writes['beam.end'][1] -= 1
        with self.assertRaisesRegex(ValueError, 'dispatch mismatch'):
            self.run_report()

    def test_unknown_tag(self):
        self.sample['bins']['tree.card'] = [1, 50]
        with self.assertRaisesRegex(ValueError, 'unknown tag'):
            self.run_report()

    def test_diagnostics_does_not_accept_drift(self):
        self.writes['beam.end'][0] += 1
        with redirect_stdout(StringIO()), self.assertRaises(SystemExit) as result:
            summarize([('case', self.dispatch, self.sample, self.writes)], diagnostics=True)
        self.assertEqual(result.exception.code, 2)

    def test_missing_sample(self):
        self.sample['samples'] += 1
        with self.assertRaisesRegex(ValueError, 'sample count'):
            self.run_report()

    def test_interleaving(self):
        root = {'x': ('state', {0: [(1, 'a')], 1: [(2, 'b')]})}
        other = {'x': ('state', {1: [(2, 'B')], 0: [(1, 'A')]})}
        self.assertEqual(list(join(root, other, root))[0][1:], ('a', 'A', 'a'))
        other['x'][1][0][0] = (9, 'A')
        with self.assertRaisesRegex(ValueError, 'call metadata'):
            list(join(root, other, root))


if __name__ == '__main__':
    unittest.main()
