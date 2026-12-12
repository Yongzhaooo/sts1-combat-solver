"""Copy layout, accounting and audit rejection tests. No native imports."""
import unittest

from copy_layout import assignments, FIELDS, leaves, MEMBER_PARTS
from copy_report import audit, CATEGORIES, exhaust_detail, partition
from cycle_report import summarize
from test_cycle_report import requests


def audits():
    rows = requests()
    for row in rows:
        row['stats']['mode'] = 'copy_audit'
        row['stats']['calls'][0]['experiment'] = {
            'bytes': [10]*8, 'beam': [4094, 2, 0, 0, 0, 0, 1, 2, 0, 0],
            'restore': [1, 1, 0, 0, 0, 0, 1, 2, 0, 0], 'save': [0]*10}
    return rows


class CopyParts(unittest.TestCase):
    def test_exact_coverage(self):
        flattened = list(leaves())
        self.assertEqual(len(flattened), len(set(flattened)))
        self.assertEqual(len(flattened), sum(map(len, FIELDS.values()))-2)
        for profile in (True, False):
            generated = assignments(profile).splitlines()
            self.assertEqual([s for s in generated if s.startswith('d.')],
                             [f'd.{name} = s.{name};' for name in flattened])
        self.assertEqual(sorted(n for group in CATEGORIES.values() for n in group),
                         sorted(set(MEMBER_PARTS)-{'fresh'}))

    def test_fresh_not_charged_to_assignment(self):
        rows = requests()
        for row in rows:
            row['stats']['mode'] = 'copy_members'
            obs = row['stats']['calls'][0]['experiment']
            obs['bins'] = {'beam.fresh': [4,20], 'beam.statuses': [2,10], 'tree.rng': [1,5]}
        summary = summarize(rows, member_parts=MEMBER_PARTS)
        assigned, groups = partition(summary)
        self.assertEqual((assigned, groups['player'], summary['groups']['state']), (150,100,350))
        with self.assertRaises(ValueError):
            summarize(rows)
        summary['costs']['tree', 'fresh'] += 1
        with self.assertRaisesRegex(ValueError, 'site'):
            partition(summary)

    def test_expected_digest_checks(self):
        rows = audits()
        calls, counts, _ = audit(rows)
        self.assertEqual(calls, 10)
        self.assertEqual(counts['beam']['checked'], 20)
        rows[0]['stats']['calls'][0]['experiment']['beam'][1] = 1
        with self.assertRaisesRegex(ValueError, 'digest checks'):
            audit(rows)

    def test_mixed_layout(self):
        rows = audits()
        rows[-1]['stats']['calls'][0]['experiment']['bytes'][0] += 1
        with self.assertRaisesRegex(ValueError, 'mixed layouts'):
            audit(rows)

    def test_impossible_growth(self):
        rows = audits()
        for cards, grows in ((5, 4), (0, 1)):
            rows[-1]['stats']['calls'][0]['experiment']['restore'][2:6] = [cards, 0, 0, grows]
            with self.assertRaisesRegex(ValueError, 'impossible'):
                audit(rows)

    def test_empty_audit(self):
        rows = audits()
        for row in rows:
            row['stats']['calls'][0]['experiment'].update(beam=[0]*10, restore=[0]*10)
        with self.assertRaisesRegex(ValueError, 'no assignments'):
            audit(rows)

    def test_exhaust_detail(self):
        rows = audits()
        self.assertEqual(next(exhaust_detail(rows, True))[3:], (None, None))
        for i in range(2):
            rows[i]['stats']['calls'][0]['experiment']['beam'][2:5] = [1, 2, i+1]
        self.assertEqual(next(exhaust_detail(rows, True)), (0, 1, 4, 1/3, 2/5))
        rows = requests()
        rows[0]['stats']['calls'][0]['experiment']['bins'] = {'beam.exhaustpile': [7, 35]}
        detail = list(exhaust_detail(rows, False))
        self.assertEqual(detail[0], (0, 35, 35, 1, 0))
        self.assertEqual(detail[1][-1], 1/9)


if __name__ == '__main__':
    unittest.main()
