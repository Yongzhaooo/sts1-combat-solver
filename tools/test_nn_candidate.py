"""Negative controls for the isolated route contract. Standard library only."""
from copy import deepcopy
import sys
from types import SimpleNamespace as NS
import unittest
from unittest.mock import Mock, patch

import nn_candidate as c
from nn_state import observation


class Battle:
    def __init__(self):
        self.outcome = 0
        self.player = NS(character='IRONCLAD', cur_hp=5, max_hp=20, gold=3, block=0,
                         energy=1, strength=0, dexterity=0)
        self.input_state = 1
        self.turn = 0
        self.potions = []
        self.hand = self.discard_pile = self.exhaust_pile = self.monsters = []
        self.draw_pile = [2, 1]
        self.rng_states = {'hidden': 42}

    def clone(self):
        return deepcopy(self)

    def state_digest(self):
        return 123 + self.outcome


class Contract(unittest.TestCase):
    def setUp(self):
        self.battle = Battle()
        action = NS(bits=0, action_type=1, is_valid=lambda b: True)
        self.rt = NS(sts=NS(Outcome=NS(UNDECIDED=0, PLAYER_VICTORY=1),
                            InputState=NS(PLAYER_NORMAL=1, CARD_SELECT=2),
                            SearchActionType=NS(POTION=2), SearchAction=NS(from_bits=lambda bits: action),
                            get_legal_actions=lambda b: [action]),
                     native=NS(execute=lambda b, bits: setattr(b, 'outcome', 1)))
        self.game = {'ascension_level': 20}
        self.plan = {'actions': [99]}
        self.planner = NS(plan_imported=Mock(), plan=self.plan, interrupt=NS(is_set=lambda: False))
        self.args = self.planner, self.rt, self.battle, self.game, 8000
        self.reply = dict(schema=c.SCHEMA, model='scorer-v2', root=c.binding(self.battle, self.game),
                          actions=[0], states=['124'], calls=1, inference_ms=1.0,
                          frames=c.fingerprint([c.fingerprint(observation(self.rt, self.battle))]))

    def solve(self, **kw):
        self.planner.plan_imported.reset_mock()
        plan, result = c.plan_with_candidate(*self.args, **kw)
        self.planner.plan_imported.assert_called_once_with(self.battle, {'game': self.game}, 8000)
        self.assertIs(plan, self.plan)
        self.assertEqual(plan, {'actions': [99]})
        self.assertEqual(self.battle.outcome, 0)
        return result

    def test_no_worker(self):
        with patch.object(c, 'isolated') as child:
            self.assertEqual(self.solve()['status'], 'disabled')
            self.battle.player.character = 'SILENT'
            self.assertEqual(self.solve(model='scorer-v2')['status'], 'rejected')
            self.battle.player.character = 'IRONCLAD'
            self.battle.turn = 1
            self.assertEqual(self.solve(model='scorer-v2')['status'], 'rejected')
            self.planner.interrupt.is_set = lambda: True
            self.assertEqual(self.solve(model='scorer-v2')['status'], 'cancelled')
            child.assert_not_called()

    def test_native_failure_propagates(self):
        self.planner.plan_imported.side_effect = RuntimeError('search failed')
        with self.assertRaisesRegex(RuntimeError, 'search failed'):
            self.solve(model='scorer-v2')

    def test_legal(self):
        with patch.object(c, 'isolated', return_value=self.reply):
            result = self.solve(model='scorer-v2')
        self.assertEqual(result['status'], 'verified')
        self.assertEqual(result['route']['hp'], 5)

    def test_reject_payloads(self):
        for update in [dict(actions=[True]), dict(actions=[-1]), dict(actions=[1 << 32]),
                       dict(actions=[1]), dict(states=['125']), dict(actions=[], states=[]),
                       dict(actions=[0, 0], states=['124', '124']), dict(hp=999), dict(frames='stale'),
                       dict(schema='old'), dict(root='foreign'), dict(model='other'),
                       dict(inference_ms=float('nan')), dict(calls=False),
                       dict(actions=[0]*601, states=['124']*601), dict(error='failed load')]:
            with self.subTest(change=str(update)[:60]), patch.object(c, 'isolated', return_value=dict(self.reply, **update)):
                result = self.solve(model='scorer-v2')
                self.assertEqual(result['status'], 'rejected')
                self.assertNotIn('route', result)

    def test_reject_incomplete(self):
        self.rt.native.execute = lambda b, bits: None
        with patch.object(c, 'isolated', return_value=dict(self.reply, states=['123'])):
            self.assertIn('incomplete', self.solve(model='scorer-v2')['reason'])

    def test_process_faults(self):
        launch = c.isolated
        for code, timeout, reason in [
                ('import os; os._exit(13)', 5, 'exit 13'),
                ('import time; time.sleep(30)', .1, 'timeout'),
                ('print("x"*70000)', 5, 'oversized'),
                ('print("{")', 5, 'JSONDecodeError'),
                ('raise FileNotFoundError()', 5, 'exit 1')]:
            def invoke(command, seconds):
                return launch([sys.executable, '-B', '-c', code], seconds)
            with self.subTest(code=code), patch.object(c, 'isolated', side_effect=invoke):
                result = self.solve(model='scorer-v2', timeout=timeout)
                self.assertEqual(result['status'], 'rejected')
                self.assertIn(reason, result['reason'])

    def test_private_state_excluded(self):
        before = observation(self.rt, self.battle)
        self.battle.rng_states.clear()
        self.battle.draw_pile.reverse()
        self.assertEqual(before, observation(self.rt, self.battle))
        self.assertEqual(before['legal'], [0])
        self.battle.player.energy = 0
        self.assertNotEqual(before, observation(self.rt, self.battle))


if __name__ == '__main__':
    unittest.main()
