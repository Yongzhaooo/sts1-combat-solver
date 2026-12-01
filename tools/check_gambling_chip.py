"""Import and solve a recorded Gambling Chip picker with queued Plasma energy."""
import json
from pathlib import Path
import sys

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'overlay'))
from backend import Advisor, start_selection, view_from_state
from sim_patch.parity.adapter import ActionMapper

state = json.loads((root / 'overlay/test/gambling-chip-plasma-picker.json').read_text(encoding='utf-8'))
picker = view_from_state(state)
advisor = Advisor()
s = advisor.search
spec = start_selection(s.comparator, picker)
assert spec['task'] == 'GAMBLING_CHIP', spec
assert spec['queue'] == [dict(kind='energy', amount=1)], spec
print('PASS: Gambling Chip imported with only energy +1 pending')

# The original signed seed maps to the native unsigned seed, as in Advisor.solve.
game = picker['game']
imported = dict(picker, game=dict(game, seed=int(game['seed']) % (1 << 64)))
battle = s.comparator.import_battle(imported, require_search_state=True)
s.native.import_start_selection(battle, spec)
assert battle.player.energy == 4, battle.player.energy
confirm = ActionMapper(s.comparator, battle, picker).action('confirm', picker, battle)
assert confirm.is_valid(battle)
confirm.execute(battle)
assert battle.input_state == s.sts.InputState.PLAYER_NORMAL, battle.input_state
assert battle.player.energy == 5, battle.player.energy
print(f'PASS: Gambling Chip zero-discard confirmation leaves {battle.player.energy} energy')

advisor.solve(picker, 2000)
reply = advisor.result(picker)
assert advisor.plan['simulations'] > 0, advisor.plan
assert reply['status'] == 'ready' and (reply['command'] == 'confirm' or reply['command'].startswith('choose ')), reply
print(f"PASS: Gambling Chip picker search returned {reply['command']!r}")

actions = picker['live_run']['pending_actions']
without_full_name = dict(actions[0])
full = without_full_name.pop('class_full')
for action in (without_full_name, dict(actions[0], class_full='example.mod.VFXAction')):
    changed = dict(picker, live_run=dict(picker['live_run'], pending_actions=[action, *actions[1:]]))
    try:
        start_selection(s.comparator, changed)
    except ValueError as exc:
        assert str(exc) == 'unmapped original queued action: VFXAction', exc
    else:
        raise AssertionError(f'unverified VFX action was accepted: {action}')

# An older capture can recover the full name from the independent action audit.
legacy = dict(picker, live_run=dict(picker['live_run'], pending_actions=[without_full_name, *actions[1:]]),
              parity=dict(raw_state=dict(actions=[{'class': full}])))
assert start_selection(s.comparator, legacy) == spec
print('PASS: VFXAction requires the vanilla full class name, directly or from the legacy audit')

# Removing the stats callback shifts the unverified VFXAction into the audited
# vanilla action's original slot. That audit entry belongs to the vanilla action.
stats_action = {'class': 'PreCardDrawAction', 'class_full': 'relicstats.actions.PreCardDrawAction'}
pending = [stats_action, actions[0], without_full_name, *actions[1:]]
audit = [{'class': stats_action['class_full']}, {'class': full}]
shifted = dict(picker, live_run=dict(picker['live_run'], pending_actions=pending),
               parity=dict(raw_state=dict(actions=audit)))
try:
    start_selection(s.comparator, shifted)
except ValueError as exc:
    assert str(exc) == 'unmapped original queued action: VFXAction', exc
    print(f'PASS: filtered legacy queue rejected with {exc}')
else:
    raise AssertionError('unverified VFXAction was accepted after RelicStats filtering')
