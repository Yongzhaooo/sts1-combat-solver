"""Reject broken pass scopes, infeasible sibling groups and invalid timings."""
from collections import Counter
import unittest

from test_cycle_report import requests
from width_report import check_cases, validate
from width_model import fraction, replay
from paired_stream import check_build, gate as request_gate


def record():
    # Two parents with five visits each, plus one macro. Two runs of four.
    return {'2048':[2,10,1,0,5,0,0,0,5,5,0,8,0,8,8,8,0]}


def cycle_rows():
    rows = requests()
    for row in rows:
        row['stats']['mode'] = 'width_cost'
        call = row['stats']['calls'][0]
        call.update(stages=[dict(stage='beam', width=2048, transitions=11)], transitions=11)
        call['experiment']['bins'] = {'w2048.copy':[4,20], 'tree.end':[2,10], 'w2048.sort':[1,5]}
    return rows


class Width(unittest.TestCase):
    def test_paired_identity(self):
        hashes = {}
        row = dict(native_sha256='a', python='py', platform='win', revision='base',
                   overrides=[], cpus=8, matches=True, stats=dict(mode='k1', calls=[dict(experiment={})]))
        config = check_build([row], 'k1', hashes, None)
        for update in (dict(cpus=4), dict(matches=False), dict(native_sha256='b')):
            with self.assertRaisesRegex(ValueError, 'build'):
                check_build([dict(row, **update)], 'k1', hashes, config)
        row['stats']['mode'] = 'stream_fast'
        with self.assertRaisesRegex(ValueError, 'build'):
            check_build([row], 'stream_fast', hashes, config)
        row['native_sha256'] = 'b'
        check_build([row], 'stream_fast', hashes, config)
        row['stats']['calls'][0]['experiment'] = {'sampled':1}
        with self.assertRaisesRegex(ValueError, 'build'):
            check_build([row], 'stream_fast', hashes, config)

    def test_request_gate(self):
        self.assertTrue(request_gate([(100,99)]*2))
        self.assertFalse(request_gate([(100,90),(100,101)]))
        self.assertFalse(request_gate([(100,99.1)]*2))
        self.assertTrue(request_gate([(100,98)]*3 + [(100,102)]))
        self.assertFalse(request_gate([(100,94)]*2 + [(100,101)]*2))
        for pairs in ([(100,90)], [(1,0)]*2, [(1,float('nan'))]*4):
            with self.assertRaisesRegex(ValueError, 'invalid paired'):
                request_gate(pairs)

    def test_width_local_fraction(self):
        result = validate(cycle_rows(), False)
        self.assertEqual(fraction(result[0,0], ('copy',)), .8)
        self.assertEqual(fraction(Counter(), ('copy',)), 0.)

    def test_misattributed_pass(self):
        rows = cycle_rows()
        call = rows[0]['stats']['calls'][0]
        call['stages'][0].update(stage='shorten', width=128)
        with self.assertRaisesRegex(ValueError, 'outside'):
            validate(rows, False)

    def test_missing_wide_samples(self):
        rows = cycle_rows()
        obs = rows[0]['stats']['calls'][0]['experiment']
        obs['bins'] = {'tree.end':[7,35]}
        with self.assertRaisesRegex(ValueError, 'missing wide'):
            validate(rows, False)

    def test_stage_total(self):
        self.assertEqual(check_cases(record(), 'ok', {2048:11})[2048]['runs4'], 8)
        with self.assertRaisesRegex(ValueError, 'transitions'):
            check_cases(record(), 'bad', {2048:10})

    def test_corrupt_counts(self):
        for index, v, error in [(3,1,'partition'), (4,2,'partition'), (9,11,'queue'),
                                (11,9,'incomplete'), (0,1,'missing siblings'),
                                (13,7,'batch'), (16,8,'batch'), (1,-1,'record')]:
            r = record()
            r['2048'][index] = v
            with self.subTest(i=index), self.assertRaisesRegex(ValueError,error):
                check_cases(r, 'bad')

    def test_key_gate(self):
        data = dict(loops=24, calls=514, keys=2, bytes=24)
        def gate(times):
            return replay(dict(data, rounds=[(100,t) for t in times]))[-1]
        self.assertTrue(gate([95]*4+[101]*2))
        self.assertFalse(gate([96]*6))
        self.assertFalse(gate([80]*3+[101]*3))
        for invalid in ([90]*5, [float('nan')]*6, [-2]*6):
            with self.assertRaisesRegex(ValueError,'replay'):
                gate(invalid)
        with self.assertRaisesRegex(ValueError, 'sampled key count'):
            replay(dict(data, keys=1, rounds=[(100,80)]*6))


if __name__ == '__main__':
    unittest.main()
