"""Standard-library negative controls for offline network candidates."""
from copy import deepcopy
from types import SimpleNamespace as NS
import unittest
from unittest.mock import patch

import nn_routes as routes


class TestRoutes(unittest.TestCase):
    def test_search_witness(self):
        baseline = dict(work=dict(budget=8000, simulations=12000, stages=[['beam', 32, 100]]),
                        search=dict(actions=[1, 2], states='abc'), search_ms=5)
        for field, key, bad in [('work', 'budget', 2000), ('work', 'simulations', 11999),
                                ('work', 'stages', [['beam', 64, 100]]),
                                ('search', 'actions', [2, 1]), ('search', 'states', 'def')]:
            changed = deepcopy(baseline)
            changed[field][key] = bad
            with self.subTest(key=key), self.assertRaises(ValueError):
                routes.compare_work(baseline, changed)
        routes.compare_work(baseline, dict(baseline, search_ms=15))

    def test_reject_rng_drift(self):
        rt = NS(rng={'card_random': 'cardRandomRng'})
        battle = NS(rng_states={'card_random': dict(seed0=2**64-1, seed1=8, counter=91)})
        routes.verify_rng(rt, battle, dict(rng={'cardRandomRng': [-1, 8, 91]}))
        with self.assertRaisesRegex(ValueError, 'card_random'):
            routes.verify_rng(rt, battle, dict(rng={'cardRandomRng': [-1, 8, 94]}))

    def test_victory_projection(self):
        relics = {'Meat on the Bone', 'Burning Blood'}
        self.assertEqual(routes.project(38, 80, relics), 56)
        self.assertEqual(routes.project(41, 80, relics), 47)
        self.assertEqual(routes.project(75, 80, relics), 80)
        with self.assertRaises(ValueError):
            routes.project(40, 80, {'Mark of the Bloom'})

    def test_reject_unknown_or_masked_action(self):
        with self.assertRaises(ValueError):
            routes.advance(NS(mask=lambda: [0]), 0)
        rt = NS(sts=NS(SearchActionType=NS(END_TURN=4), SearchAction=lambda _: NS(bits=1),
                       get_legal_actions=lambda _: []))
        with self.assertRaisesRegex(ValueError, 'not enumerated'):
            routes.decode(rt, None, 'end')
        with self.assertRaises(ValueError):
            routes.decode(rt, None, 'opt 0')

    def test_rejection_still_runs_full_search(self):
        import tempfile
        import json
        from pathlib import Path
        from contextlib import ExitStack, redirect_stdout
        from io import StringIO
        state = {'player': {'relics': []}}
        root = NS(state_digest=lambda: 7)
        row = dict(seed=1, start=0, end=1, after=5, floor=6, enemies=['dummy'])
        result = dict(work={'budget': 8000}, search=dict(hp=5, max_hp=10))
        with tempfile.TemporaryDirectory() as folder, ExitStack() as stack:
            args = NS(pilot=Path(folder), runtime=None, out=Path(folder)/'out', control=Path(folder)/'ref')
            args.control.write_text(json.dumps(dict(key='1-0', opening=routes.fingerprint(state),
                                                    digest='7', **result)), encoding='utf8')
            mocks = dict(runtime=None, policy=None, cases=[('1-0', row, state)], import_root=root,
                         load={'trace': [[1, 0, 0, ['end']]]}, restore=None, full_search=result,
                         generate=([(1, 0, ['end'], {'player': {'hp': 5}})], 1))
            funcs = {k: stack.enter_context(patch.object(routes, k, return_value=v))
                     for k, v in mocks.items()}
            stack.enter_context(patch.object(routes, 'translate', side_effect=ValueError('drift')))
            with redirect_stdout(StringIO()):
                routes.paired(args)
            funcs['full_search'].assert_called_once_with(None, root, state)
            record = json.loads(args.out.read_text(encoding='utf8'))
            self.assertEqual(record['reject'], 'drift')
            self.assertNotIn('candidate', record)
            self.assertEqual(record['search'], result['search'])


if __name__ == '__main__':
    unittest.main()
