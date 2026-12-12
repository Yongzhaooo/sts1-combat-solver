"""Accounting and negative controls for the offline repeat probe."""
import unittest

from overlap_report import validate, summarize
from overlap_model import discount
from test_cycle_report import requests


def entry():
    return dict(widths={'32': [10, 2, 7, 2, 2, 1, 1, 1, 0, 1, 1]},
                macros=2, ordinal=2, budget=128000, records=4, bytes=100)


class RepeatProbe(unittest.TestCase):
    def test_no_credit_for_ineligible_transitions(self):
        self.assertAlmostEqual(discount(entry(), 32, 12, ('budget','width','local')), 8/12 * 3/7)
        self.assertAlmostEqual(discount(entry(), 32, 12, ('width_other','local_other')), 8/12 * 2/7)
        self.assertEqual(discount(entry(), 128, 12, ('width',)), 0)

    def check(self, obs, stages=None):
        return validate(obs, 'case', 128000, 2, 2, 12, stages)

    def test_disjoint_classes(self):
        c, _ = self.check(entry(), [dict(stage='beam', width=32, transitions=12)])
        self.assertEqual(c['fresh'], 2)
        self.assertEqual(c['sampled']-c['unknown'], 5)
        self.assertEqual(c['budget']+c['local']+c['width'], 3)

    def test_negative_counters(self):
        for index, value, error in ((1,4,'scope'), (3,1,'partition'), (9,2,'partition'),
                                    (6,-1,'counters'), (0,11,'transitions')):
            obs = entry()
            obs['widths']['32'][index] = value
            with self.subTest(index=index), self.assertRaisesRegex(ValueError, error):
                self.check(obs)

    def test_branch_reset_and_bounds(self):
        for args, error in ((dict(ordinal=1),'order'), (dict(budget=8000),'budget'),
                            (dict(records=3),'history'), (dict(bytes=2**28),'limit')):
            with self.subTest(args=args), self.assertRaisesRegex(ValueError, error):
                self.check(dict(entry(), **args))

    def test_stage_attribution(self):
        with self.assertRaisesRegex(ValueError, 'stage totals'):
            self.check(entry(), [dict(stage='beam', width=128, transitions=12)])
        with self.assertRaisesRegex(ValueError, 'scope'):
            self.check(dict(entry(), widths={'8': entry()['widths']['32']}))

    def test_ten_independent_requests(self):
        rows = requests()
        for row in rows:
            row['stats']['mode'] = 'overlap'
            obs = dict(entry(), ordinal=1, records=3)
            obs['widths']['32'][4:6] = [3, 0]
            row['stats']['calls'][0].update(index=0, experiment=obs, budget=128000, transitions=12,
                                           stages=[dict(stage='beam', width=32, transitions=12)])
        self.assertEqual(summarize(rows)[0]['fresh'], 30)
        rows[-1]['stats']['calls'][0]['experiment']['ordinal'] = 2
        with self.assertRaisesRegex(ValueError, 'order'):
            summarize(rows)


if __name__ == '__main__':
    unittest.main()
