"""Known dependency shapes and adverse logs for the P5 waiting-time model."""
from pathlib import Path
import sys
import unittest

from request_path import load, timeline, waves, refinement, path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'overlay'))
from request_stats import summarize


def example():
    def call(index, start, time, deep=False, wide=False):
        slots = ([], [0], [1], [0, 1])[index]
        branch = 'potion-' + '+'.join(map(str, slots)) if slots else 'no-potion'
        stage = dict(stage='beam' if wide else 'mcts', width=2048 if wide else 0,
                     transitions=1, offset_s=0, wall_s=time)
        return dict(index=index, branch=branch, slots=slots, budget=32000 if deep else 2000,
                    start_s=start, wall_s=time, cpu_s=time, stages=[stage],
                    value=10, actions=4, kill_thieves=False, generated=False, overflow=False)

    # Opening 1, then max(5, 1+8, 1+2), then a 1+2 pair. One second outside.
    calls = [call(0, 0, 1), call(0, 1, 5, True), call(1, 1, 1), call(2, 1, 1),
             call(1, 2, 8, True, True), call(2, 2, 2, True),
             call(3, 10, 1), call(3, 11, 2, True)]
    calls[1]['value'] += 1
    calls[-1]['actions'] -= 1
    stats = dict(calls=calls, wall_s=14, **summarize(calls))
    return dict(id='defect-f33-automaton-echo-rebound-0', stats=stats, wall_s=14, workers=4)


class CriticalPath(unittest.TestCase):
    def test_self_comparison(self):
        with self.assertRaisesRegex(ValueError, 'independent logs'):
            load(Path(__file__), Path(__file__))

    def test_new_bottleneck(self):
        row = example()
        timeline(row)
        graph = waves(row)
        self.assertEqual(path(graph), 13)
        self.assertEqual(path(graph, 'beam2048'), 9)
        self.assertEqual(path(graph, 'deep'), 3)
        self.assertEqual(path(graph, 'keep'), 9)
        self.assertAlmostEqual(path(graph, 'native100'), .13)

    def test_refinement_is_not_hp_only(self):
        a = dict(value=5, actions=4)
        self.assertEqual(refinement(a, dict(value=6, actions=10)), 'higher')
        self.assertEqual(refinement(a, dict(value=5, actions=3)), 'shorter')
        self.assertEqual(refinement(a, dict(value=4, actions=1)), 'keep')
        self.assertEqual(refinement(a, a), 'keep')

    def test_reject_graph_changes(self):
        for i, edits, reason in [(2, dict(start_s=.5), 'opening dependency'),
                                 (4, dict(start_s=1.5), 'overlapping retries'),
                                 (4, dict(budget=8000), 'budget'),
                                 (4, dict(generated=True), 'flags'),
                                 (5, dict(slots=[0]), 'identity'),
                                 (6, dict(start_s=9), 'pair dependency')]:
            row = example()
            row['stats']['calls'][i].update(edits)
            with self.subTest(reason=reason), self.assertRaisesRegex(ValueError, reason):
                waves(row)
        row = example()
        row['stats']['calls'].pop()
        with self.assertRaisesRegex(ValueError, 'budget'):
            waves(row)

    def test_reject_bad_timing(self):
        for change, reason in [(dict(offset_s=-1), 'seconds'), (dict(wall_s=float('nan')), 'seconds'),
                               (dict(wall_s=2), 'exceeds'), (dict(wall_s=.5), 'totals')]:
            row = example()
            row['stats']['calls'][0]['stages'][0].update(change)
            with self.subTest(reason=reason), self.assertRaisesRegex(ValueError, reason):
                timeline(row)
        row = example()
        stages = row['stats']['calls'][0]['stages']
        stages.append(stages[0].copy())
        with self.assertRaisesRegex(ValueError, 'overlapping stages'):
            timeline(row)

    def test_wrong_union(self):
        row = example()
        row['stats']['native_busy_s'] += 1
        with self.assertRaisesRegex(ValueError, 'union'):
            timeline(row)

    def test_single(self):
        row = example()
        row['id'] = 'live-root-0'
        row['stats']['calls'] = row['stats']['calls'][:1]
        with self.assertRaisesRegex(ValueError, 'unknown'):
            waves(row)
        row['stats']['calls'][0]['budget'] = 800
        self.assertEqual(path(waves(row), 'keep'), 1)


if __name__ == '__main__':
    unittest.main()
