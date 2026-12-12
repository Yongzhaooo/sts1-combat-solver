"""Negative controls for list accounting and the paired experiment design."""
import unittest

from paired_keys import SAME_MODES, SAME_ORDER, meets_copy_target
from cycle_report import observations
from same_report import audit, corpus, rate, SITES
from test_cycle_report import requests


def examples():
    rows = requests()
    for row in rows:
        row['stats']['mode'] = 'same_audit'
        row['stats']['calls'][0]['experiment'] = {
            site: [[5, 4, 3, 1, 2, 7, 3], [5, 1, 1, 1, 1, 2, 2], [5, 0, 0, 0, 0, 0, 0]]
            for site in SITES}
    return rows


def check(rows):
    return audit(observations(rows, False, ('same_audit',)))


class Conditional(unittest.TestCase):
    def test_balance(self):
        self.assertEqual(SAME_MODES, ('same_direct', 'same_skip'))
        self.assertEqual(SAME_ORDER, ((0, 1), (1, 0))*3)

    def test_both_timing_conditions(self):
        def meets(times):
            return meets_copy_target([dict(same_direct={'all': 100}, same_skip={'all': t}) for t in times])
        self.assertTrue(meets([99]*4 + [105]*2))
        self.assertFalse(meets([96]*3 + [100]*3))
        self.assertFalse(meets([99.5]*6))
        with self.assertRaisesRegex(ValueError, 'six'):
            meets([90]*5)

    def test_nonempty_only(self):
        calls, sites = check(examples())
        self.assertEqual(calls, 10)
        c = sites['restore', 'exhaust']
        self.assertEqual((c['identical'], c['equal'], c['skipped']), (10, 20, 30))
        self.assertEqual(rate(c['identical'], c['nonempty']), '25.000%')
        self.assertEqual(rate(0, sites['save', 'bombs']['nonempty']), '-')

    def test_impossible_counts(self):
        for index, value, reason in ((0, 6, 'disagree'), (1, 6, 'equality'), (2, 1, 'equality'),
                                     (3, 3, 'equality'), (4, 0, 'equality'), (5, 5, 'elements'),
                                     (6, 0, 'elements'), (6, -1, 'counters')):
            rows = examples()
            rows[-1]['stats']['calls'][0]['experiment']['save'][0][index] = value
            with self.subTest(index=index), self.assertRaisesRegex(ValueError, reason):
                check(rows)

    def test_no_signal(self):
        rows = examples()
        for row in rows:
            row['stats']['calls'][0]['experiment'] = {site: [[0]*7]*3 for site in SITES}
        with self.assertRaisesRegex(ValueError, 'nonempty'):
            check(rows)

    def test_missing_field(self):
        rows = examples()
        rows[0]['stats']['calls'][0]['experiment']['beam'].pop()
        with self.assertRaisesRegex(ValueError, 'fields'):
            check(rows)

    def test_partial_corpus(self):
        row = dict(path='abc', hero='WATCHER', budget=250, error='missing')
        with self.assertRaisesRegex(ValueError, 'coverage'):
            corpus([row])
        with self.assertRaisesRegex(ValueError, 'duplicate'):
            corpus([row, row])
        with self.assertRaisesRegex(ValueError, 'rejection'):
            corpus([dict(row, stats={})])


if __name__ == '__main__':
    unittest.main()
