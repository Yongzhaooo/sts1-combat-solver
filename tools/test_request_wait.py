"""Adverse elapsed-time accounting and two-sweep comparisons."""
import unittest

from request_wait import PHASES, partition, repeated
from test_request_path import example


def event(name, start, stop):
    return dict(name=name,start_s=start,end_s=stop)


def timed():
    row = example()
    row['stats']['phases'] = [dict(phase=k,start_s=t) for k,t in zip(PHASES,(0,0,0,13.8))]
    row['wall_s'] = 14.1
    return row


class Wait(unittest.TestCase):
    def test_parallel_is_not_additive(self):
        cost,winners = partition(timed())
        self.assertEqual(winners,[0,1,3])
        self.assertEqual(cost['beam2048'],8)
        self.assertEqual(cost['mcts'],5)
        self.assertAlmostEqual(cost['drain'],.8)
        self.assertAlmostEqual(cost['outer'],.1)
        self.assertAlmostEqual(sum(cost.values()),14.1)

    def test_intersection_and_union(self):
        r = timed()
        # Only the spans after t=13 are exposed. Two reductions overlap there.
        events = [event('reduce_plan',12.9,13.3),event('reduce_blocks',13.2,13.4),
                  event('recommend',13.85,13.95)]
        for i in range(3):
            events.extend([event('reduce_plan',4,5),event('reduce_blocks',6,7)])
        r['stats']['wait_events'] = events
        cost,_ = partition(r)
        self.assertAlmostEqual(cost['reduce_plan'],.2)
        self.assertAlmostEqual(cost['concurrent_python'],.1)
        self.assertAlmostEqual(cost['reduce_blocks'],.1)
        self.assertAlmostEqual(cost['drain'],.4)
        self.assertAlmostEqual(cost['reply'],.1)
        self.assertAlmostEqual(cost['recommend'],.1)

    def test_stagger(self):
        r = timed()
        calls = r['stats']['calls']
        for i in (2,4,6,7):
            calls[i]['start_s'] += .25
        r['stats']['native_busy_s'] += .25
        cost,_ = partition(r)
        self.assertAlmostEqual(cost['stagger'],.25)
        self.assertAlmostEqual(cost['drain'],.55)

    def test_bad_boundaries(self):
        for index,value,error in [(1,.5,'phase order'),(3,12,'outside search'),(3,15,'phase order')]:
            r = timed()
            r['stats']['phases'][index]['start_s'] = value
            with self.subTest(t=value), self.assertRaisesRegex(ValueError,error):
                partition(r)
        r = timed()
        r['stats']['phases'][0]['phase'] = 'unknown'
        with self.assertRaisesRegex(ValueError,'unexpected phases'):
            partition(r)

    def test_missing_or_corrupt_trace(self):
        r = timed()
        for events in ([], [event('recommend',13,14)], [event('unknown',2,3)],
                       [event('reduce_plan',4,3)], [event('recommend',14,14.1)]):
            r['stats']['wait_events'] = events
            with self.assertRaisesRegex(ValueError,'event'):
                partition(r)

    def test_plain_repeats(self):
        row = dict(id='a-0',stats=None,fixture_sha256='f', tiers_sha256='t', overrides=[],
                   budget=8000,workers=4,selected_sims=123,interrupted=False,result={'branch':'x'},
                   native_sha256='a',python='3',platform='win',cpus=8,wall_s=1,cpu_s=.5)
        other = dict(row,id='a-1')
        self.assertEqual(len(repeated([row,other],[row],False)),2)
        for edit in (dict(id='a-0'),dict(stats={}),dict(interrupted=True),dict(native_sha256='b'),
                     dict(result={'branch':'y'}),dict(wall_s=float('nan')),dict(matches=False)):
            with self.subTest(edit=edit), self.assertRaises(ValueError):
                repeated([row,dict(other,**edit)],[row],False)


if __name__ == '__main__':
    unittest.main()
