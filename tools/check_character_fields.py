"""Check every character state field is exported, imported and verified, with one table.

steam_mcts.CHARACTER_FIELDS lists each field a character carries into the simulator. For every
row this proves, against the native module:

  (a) a recording of a real game export has the export key (the Mod's producer side),
  (b) build_snapshot carries a non-default value into the importer and it reads back unchanged,
  (c) a simulator that holds a different value makes the strict comparison report a difference.

A snapshot player key the importer reads that is neither a table row nor a shared combat key
fails too, so a new field cannot reach the simulator without a row. Stance and mantra are
exported by the Mod (WatcherExport) and have table rows. The card-level retain bit is not a player
key, so it is checked after the table loop with the same three steps.

Needs the built runtime (tools/build_solver_runtime.py), not the game.
"""
import copy
import json
from pathlib import Path
import re
import sys

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'overlay'))
import backend
from backend import Advisor, view_from_state

s = Advisor().search
sts = s.sts
bridge = s.comparator.bridge
FIELDS = bridge.CHARACTER_FIELDS
RECORDED = sorted((root / 'overlay/test/recorded').glob('*/*.json'))
REPLAYS = sorted((root / 'fixtures/player-replays').glob('defect-*.json'))
# Projection of CombatStatePatch.postfix from a Java headless Defect combat.
FORCE_FIELD_EXPORT = root / 'overlay/test/force-field-export.json'
# Projection of the power export (stock CommunicationMod, reflection on NightmarePower.card) from a Java headless Silent combat.
NIGHTMARE_EXPORT = root / 'overlay/test/silent-nightmare-export.json'
# Projection of CombatStatePatch.postfix's HoveringKite branch (reflection on triggeredThisTurn) from a Java headless Silent combat.
KITE_EXPORT = root / 'overlay/test/silent-hovering-kite-export.json'
# Projection of WatcherPowerExport (Deva Form's next energy payment as the power's misc) from a Java headless Watcher combat.
WATCHER_DEVA_EXPORT = root / 'overlay/test/watcher-deva-export.json'
# Projection of WatcherExport (stance, Mantra amount, one-shot retain) from a Java headless Watcher combat.
WATCHER_EXPORT = root / 'overlay/test/watcher-state-export.json'
# Projection of CardHistoryExport.put and the retained Windmill Strike's baseDamage from a Java headless Watcher combat.
WATCHER_HISTORY_EXPORT = root / 'overlay/test/watcher-history-export.json'
# Importer player keys that are shared combat state, verified with HP, block and piles.
SHARED = {'current_hp', 'max_hp', 'is_bloodied', 'block', 'energy', 'gold', 'necronomicon_used',
          'orange_pellets_mask', 'last_targeted_monster', 'energy_per_turn', 'card_draw_per_turn',
          'powers', 'centennial_puzzle_used', 'red_skull_active'}
BASE = root / 'overlay/test/recorded/DEFECT/creative-ai-root.json'


def states():
    for path in RECORDED:
        yield path, json.loads(path.read_text(encoding='utf-8'))['game_state']
    for path in REPLAYS:
        yield path, json.loads(path.read_text(encoding='utf-8'))['root']['game_state']
    force_field = json.loads(FORCE_FIELD_EXPORT.read_text(encoding='utf-8'))
    history = force_field['cards_played_this_combat']
    # Both entries must be Powers, or the count below would not be a Power count.
    assert history == ['Biased Cognition', 'Defragment'], f'Force Field export: unexpected history {history}'
    powers = len(history)
    assert powers == 2, f'Force Field export: expected 2 Powers in the recorded history, got {powers}'
    exported_powers = force_field['combat_state']['powers_played_this_combat']
    assert exported_powers == powers, f'Force Field export: expected Powers played={powers}, got {exported_powers}'
    generated = force_field['generated_card']
    assert generated['id'] == 'Force Field', generated
    expected_cost = max(0, 4 - powers)
    for field in ('cost', 'cost_for_turn'):
        assert generated[field] == expected_cost, f'Force Field export: expected {field}={expected_cost}, got {generated[field]}'
    print(f'PASS: Force Field export has {powers} Powers played and both generated costs equal {expected_cost}')
    yield FORCE_FIELD_EXPORT, force_field
    nightmare = json.loads(NIGHTMARE_EXPORT.read_text(encoding='utf-8'))
    stored = next(x for x in nightmare['combat_state']['player']['powers'] if x['id'] == 'Night Terror')
    # Non-default values, or the record would not show the exporter reads the card the power holds.
    assert stored['amount'] == 3 and stored['card']['id'] == 'Strike_G' and stored['card']['upgrades'] == 1, stored
    yield NIGHTMARE_EXPORT, nightmare
    kite = json.loads(KITE_EXPORT.read_text(encoding='utf-8'))
    # After the manual discard the flag is true: a default value would not show the exporter reads it.
    assert kite['combat_state']['relic_combat_state']['hovering_kite_triggered'] is True, kite
    yield KITE_EXPORT, kite
    deva = json.loads(WATCHER_DEVA_EXPORT.read_text(encoding='utf-8'))
    power = deva['combat_state']['player']['powers'][0]
    # The payment differs from the power amount, or the record would not show the exporter reads the private field.
    assert power['id'] == 'DevaForm' and power['misc'] != power['amount'], power
    yield WATCHER_DEVA_EXPORT, deva
    watcher = json.loads(WATCHER_EXPORT.read_text(encoding='utf-8'))
    # The record must hold non-default values, or it would not show the exporter reads the game state.
    assert watcher['combat_state']['player']['stance'] == 'Wrath', watcher['combat_state']['player']
    assert watcher['combat_state']['player']['mantra'] == 2, watcher['combat_state']['player']
    assert any(c['retain'] for c in watcher['combat_state']['hand']), 'Watcher export: no retained card'
    yield WATCHER_EXPORT, watcher
    first_slot = root / 'overlay/test/first-orb-slot-export.json'
    yield first_slot, json.loads(first_slot.read_text(encoding='utf-8'))
    history = json.loads(WATCHER_HISTORY_EXPORT.read_text(encoding='utf-8'))
    # Non-default values, or the record would not show the exporter reads the game state.
    combat = history['combat_state']
    assert (combat['last_card_type_played'], combat['previous_card_type_played']) == ('SKILL', 'ATTACK'), combat
    assert combat['mantra_gained_this_combat'] == 2, combat
    assert combat['master_deck_upgradable_count'] == 10, combat   # the starter deck, nothing upgraded
    assert combat['hand'][0]['id'] == 'WindmillStrike' and combat['hand'][0]['base_damage'] == 11, combat['hand']
    yield WATCHER_HISTORY_EXPORT, history


def resolve(node, path):
    """Walk 'a.b[id=X]'; True when the key is present."""
    for part in path.split('.'):
        match = re.fullmatch(r'(\w+)(?:\[(\w+)=([\w ]+)\])?', part)
        key, sel_key, sel_val = match.groups()
        if not isinstance(node, dict) or key not in node:
            return False
        node = node[key]
        if sel_key:
            node = next((x for x in node if x.get(sel_key) == sel_val), None)
            if node is None:
                return False
    return True


# (a) Producer evidence: a recorded export of each listed character holds the key.
all_states = list(states())
for field in FIELDS:
    for character in field['characters']:
        hits = [p.name for p, g in all_states if character in ('*', g.get('class')) and resolve(g, field['export'])]
        assert hits, f"{field['name']}: no recorded {character} game export contains {field['export']}; " \
                     'record one (see overlay/test/recorded/README.md) before adding the field'

# Probes: how to give each field a non-default value in an export, and what the importer shows.
FOCUS = {'id': 'Focus', 'name': 'Focus', 'amount': 1}


def probe_orbs(c):
    c['player']['orbs'][1] = {'id': 'Frost', 'passive_amount': 2, 'evoke_amount': 5, 'name': 'Frost'}


def probe_slots(c):
    c['player']['orbs'].append({'id': None, 'passive_amount': 0, 'evoke_amount': 0, 'name': 'Empty'})


def probe_focus(c):
    c['player']['powers'].append(dict(FOCUS))
    c['player']['orbs'][0].update(passive_amount=4, evoke_amount=9)


NIGHT_TERROR = {'id': 'Night Terror', 'name': 'Nightmare', 'amount': 3,
                'card': {'id': 'Strike_G', 'name': 'Strike+', 'upgrades': 1, 'cost': 1, 'base_cost': 1, 'misc': 0}}
NIGHT_VIEW = {'id': int(sts.card_id_from_name('STRIKE_GREEN')), 'upgraded': True, 'misc': 0, 'cost': 1}

def probe_kite(c, g):
    g['relics'].append({'id': 'HoveringKite', 'name': 'Hovering Kite', 'counter': -1})
    c['relic_combat_state'] = {'hovering_kite_triggered': True}


PROBES = {
    'hovering_kite_triggered': (probe_kite, True),
    'nightmare_card': (lambda c, g: c['player']['powers'].append(copy.deepcopy(NIGHT_TERROR)), NIGHT_VIEW),
    'character': (lambda c, g: g.update({'class': 'THE_SILENT'}), 'SILENT'),
    'orbs': (lambda c, g: probe_orbs(c), ['LIGHTNING', 'FROST']),
    'orb_slots': (lambda c, g: probe_slots(c), 4),
    'first_orb_slot_on_channel': (lambda c, g: c['player'].update(first_orb_slot_on_channel=True), True),
    'focus': (lambda c, g: probe_focus(c), 1),
    'lightning_channeled_this_combat': (lambda c, g: c.update(lightning_channeled_this_combat=3), 3),
    'frost_channeled_this_combat': (lambda c, g: c.update(frost_channeled_this_combat=2), 2),
    'powers_played_this_combat': (lambda c, g: c.update(powers_played_this_combat=2), 2),
    'deva_form_energy': (lambda c, g: c['player']['powers'].append(
        {'id': 'DevaForm', 'name': 'Deva', 'amount': 2, 'misc': 5}), 5),
    'stance': (lambda c, g: c['player'].update(stance='Wrath'), 'Wrath'),
    'mantra': (lambda c, g: c['player'].update(mantra=4), 4),
    'last_card_type_played': (lambda c, g: c.update(last_card_type_played='SKILL'), 'SKILL'),
    'previous_card_type_played': (lambda c, g: c.update(previous_card_type_played='ATTACK'), 'ATTACK'),
    'mantra_gained_this_combat': (lambda c, g: c.update(mantra_gained_this_combat=3), 3),
    'master_deck_upgradable_count': (lambda c, g: c.update(master_deck_upgradable_count=4), 4),
}
assert set(PROBES) == {f['name'] for f in FIELDS}, \
    f"table rows without a probe, or probes without a row: {set(PROBES) ^ {f['name'] for f in FIELDS}}"


def recorded_view():
    saved = backend.SUPPORTED_CLASSES
    backend.SUPPORTED_CLASSES = {**saved, 'DEFECT': 'test only'}
    try:
        view = view_from_state(json.loads(BASE.read_text(encoding='utf-8')))
    finally:
        backend.SUPPORTED_CLASSES = saved
    return {**view, 'game': {**view['game'], 'seed': int(view['game']['seed']) % (1 << 64)}}


def imported(view):
    game = view['game']
    return sts.BattleContext.from_snapshot(bridge.build_snapshot(game), int(game['seed'])), bridge.build_snapshot(game)


base = recorded_view()
# Give the older recording explicit values for the optional counters so the comparison
# can detect a mismatch when only the simulator has the probe value.
base['game']['combat_state'].update(lightning_channeled_this_combat=0, frost_channeled_this_combat=0,
                                   powers_played_this_combat=0, last_card_type_played='NONE',
                                   previous_card_type_played='NONE', mantra_gained_this_combat=0,
                                   master_deck_upgradable_count=0)
# Same for the Watcher state, the way the Mod now exports it: explicit defaults, nothing retained.
base['game']['combat_state']['player'].update(stance='Neutral', mantra=0, first_orb_slot_on_channel=False)
for pile in ('hand', 'draw_pile', 'discard_pile', 'exhaust_pile'):
    for card in base['game']['combat_state'][pile]:
        card['retain'] = False
base_battle = s.comparator.import_battle(base, require_search_state=True)
base_diff = s.comparator.compare_battle(base, base_battle)['differences']
assert not base_diff, base_diff[:3]  # an unmutated recording compares clean, so a difference below is the mutation's

for field in FIELDS:
    name = field['name']
    mutate, wanted = PROBES[name]
    game = copy.deepcopy(base['game'])
    mutate(game['combat_state'], game)
    view = {**base, 'game': game}
    # (b) the snapshot carries the value, the importer keeps it.
    battle, snapshot = imported(view)
    assert field['snap'](snapshot) == wanted, (name, field['snap'](snapshot), wanted)
    assert field['read'](battle.player) == wanted, (name, field['read'](battle.player), wanted)
    assert field['read'](base_battle.player) != wanted, (name, 'probe equals the recorded value')
    # (c) a simulator holding that value, compared against the unmutated game, must differ.
    sim = s.comparator.import_battle(view, require_search_state=True)
    paths = [d['path'] for d in s.comparator.compare_battle(base, sim)['differences']]
    assert any(p.startswith(prefix) for p in paths for prefix in field['compare']), (name, field['compare'], paths)
    print(f"  {name}: exported at {field['export']}, imported as {field['snapshot']}, compared at {field['compare']}")

# An old capture does not prove whether BaseMod would grant a slot.
old_orbs = copy.deepcopy(base)
del old_orbs['game']['combat_state']['player']['first_orb_slot_on_channel']
old_orb_battle, old_orb_snapshot = imported(old_orbs)
assert 'first_orb_slot_on_channel' not in old_orb_snapshot['player']
assert not old_orb_battle.player.first_orb_slot_on_channel
old_orb_report = s.comparator.compare_battle(old_orbs, base_battle)
assert not old_orb_report['differences'], old_orb_report['differences']
assert any(g['kind'] == 'missing_observation' and g['path'].endswith('/first_orb_slot_on_channel')
           for g in old_orb_report['gaps']), old_orb_report['gaps']

# Night Terror's stored card, beyond the table's three steps: a simulator holding a different card
# differs, a capture of the power without a card is a gap (neither a pass nor an error), and an
# imported power plays the stored card back at the start of the next turn.
with_card = copy.deepcopy(base['game'])
with_card['combat_state']['player']['powers'].append(copy.deepcopy(NIGHT_TERROR))
view = {**base, 'game': with_card}
assert not s.comparator.compare_battle(view, s.comparator.import_battle(view, require_search_state=True))['differences'],     'a Night Terror capture imported and compared against itself should be clean'
other = copy.deepcopy(with_card)
other['combat_state']['player']['powers'][-1]['card'].update(id='Defend_G', upgrades=0)
for change in ({'id': 'Defend_G'}, {'upgrades': 0}, {'misc': 2}, {'base_cost': 0, 'cost': 0}):
    other = copy.deepcopy(with_card)
    other['combat_state']['player']['powers'][-1]['card'].update(change)
    sim = s.comparator.import_battle({**base, 'game': other}, require_search_state=True)
    paths = [d['path'] for d in s.comparator.compare_battle(view, sim)['differences']]
    assert any(p.startswith('/player/nightmare_card') for p in paths), (change, paths)
old = copy.deepcopy(with_card)
del old['combat_state']['player']['powers'][-1]['card']
old_view = {**base, 'game': old}
report = s.comparator.compare_battle(old_view, s.comparator.import_battle(view, require_search_state=True))
assert not [d for d in report['differences'] if d['path'].startswith('/player/nightmare_card')], report['differences']
assert any(g['kind'] == 'missing_observation' and g['path'].endswith('/card') for g in report['gaps']), report['gaps']
assert s.comparator.import_battle(old_view, require_search_state=True).player.nightmare_card['id'] == 0, 'an old capture imports without a card'
print('  nightmare_card: a changed stored card differs, a capture without the card is a missing_observation gap')

# Hovering Kite's flag, beyond the table's three steps: a capture of the relic without the flag
# (an old export) is a gap, neither a pass nor an error, and the flag the Mod exports is not
# silently replaced by the simulator's own value.
kite_game = copy.deepcopy(base['game'])
kite_game['relics'].append({'id': 'HoveringKite', 'name': 'Hovering Kite', 'counter': -1})
kite_game['combat_state']['relic_combat_state'] = {'hovering_kite_triggered': False}
kite_view = {**base, 'game': kite_game}
assert not s.comparator.compare_battle(kite_view, s.comparator.import_battle(kite_view, require_search_state=True))['differences'],     'a Hovering Kite capture imported and compared against itself should be clean'
old_kite = copy.deepcopy(kite_game)
del old_kite['combat_state']['relic_combat_state']['hovering_kite_triggered']
old_report = s.comparator.compare_battle({**base, 'game': old_kite}, s.comparator.import_battle(kite_view, require_search_state=True))
assert not [d for d in old_report['differences'] if d['path'].startswith('/player/hovering_kite_triggered')], old_report['differences']
assert any(g['kind'] == 'missing_observation' and g['path'].endswith('hovering_kite_triggered') for g in old_report['gaps']), old_report['gaps']
assert not s.comparator.import_battle({**base, 'game': old_kite}, require_search_state=True).player.hovering_kite_triggered,     'an old capture imports with the flag clear'
print('  hovering_kite_triggered: a capture without the flag is a missing_observation gap')

# Retain is a card-level field: the recording has it on cards, build_snapshot writes it, the importer
# keeps it, and a simulator holding a retained card makes the comparison fail.
assert any('retain' in c for p, g in all_states if g.get('class') == 'WATCHER'
           for c in g['combat_state'].get('hand', [])), 'no recorded Watcher export carries retain on a card'
retained = copy.deepcopy(base['game'])
retained['combat_state']['hand'][0]['retain'] = True
view = {**base, 'game': retained}
battle, snapshot = imported(view)
assert snapshot['hand'][0]['retain'] is True and battle.hand[0].retain, 'retain did not survive the import'
assert not base_battle.hand[0].retain
paths = [d['path'] for d in s.comparator.compare_battle(base, s.comparator.import_battle(view, require_search_state=True))['differences']]
assert any(p.endswith('/retain') for p in paths), ('retain', paths)
print('  retain: exported on each card, imported as hand[].retain, compared per card')
# Windmill Strike's retained growth is a card field: the recording has the card's baseDamage, build_snapshot turns
# it into misc, the importer keeps it, and a simulator holding another growth makes the comparison fail.
windmill = copy.deepcopy(base['game'])
hand = windmill['combat_state']['hand']
hand[0].update(id='WindmillStrike', name='Windmill Strike', upgrades=0, cost=2, base_cost=2, base_damage=7, misc=0)
view = {**base, 'game': windmill}
grown = copy.deepcopy(windmill)
grown['combat_state']['hand'][0]['base_damage'] = 15  # 7 + two retains of 4
grown_view = {**base, 'game': grown}
battle, snapshot = imported(grown_view)
assert snapshot['hand'][0]['misc'] == 8 and battle.hand[0].special_data == 8, 'Windmill Strike growth did not survive the import'
upgraded = copy.deepcopy(grown)
upgraded['combat_state']['hand'][0].update(upgrades=1, base_damage=19)  # 10 + two retains of 5
assert imported({**base, 'game': upgraded})[1]['hand'][0]['misc'] == 9
plain = s.comparator.import_battle(view, require_search_state=True)
paths = [d['path'] for d in s.comparator.compare_battle(grown_view, plain)['differences']]
assert any(p.endswith('/special_data') for p in paths), ('windmill growth', paths)
old = copy.deepcopy(windmill)
del old['combat_state']['hand'][0]['base_damage']
gaps_seen = s.comparator.compare_battle({**base, 'game': old}, plain)['gaps']
assert any(g['path'].endswith('/hand/0/base_damage') and g['kind'] == 'missing_observation' for g in gaps_seen), gaps_seen
print('  windmill strike growth: exported as the card baseDamage, imported as misc, compared as special_data')

# Perseverance's retained growth is a card field like Windmill Strike's, read from baseBlock.
persevere = copy.deepcopy(base['game'])
persevere['combat_state']['hand'][0].update(id='Perseverance', name='Perseverance', upgrades=0, cost=1, base_cost=1, base_block=9, misc=0)
snapshot_card = imported({**base, 'game': persevere})[1]['hand'][0]
assert snapshot_card['misc'] == 4 and imported({**base, 'game': persevere})[0].hand[0].special_data == 4, 'Perseverance growth did not survive the import'
assert imported({**base, 'game': persevere})[1]['hand'][0]['misc'] == 4
old = copy.deepcopy(persevere)
del old['combat_state']['hand'][0]['base_block']
plain = s.comparator.import_battle({**base, 'game': persevere}, require_search_state=True)
gaps_seen = s.comparator.compare_battle({**base, 'game': old}, plain)['gaps']
assert any(g['path'].endswith('/hand/0/base_block') and g['kind'] == 'missing_observation' for g in gaps_seen), gaps_seen
print('  perseverance growth: exported as the card baseBlock, imported as misc, a capture without it is a gap')

# Expunger's X (the number of hits Conjure Blade stored through setX) is the card's magicNumber: the Mod exports
# it, the importer keeps it as specialData and the comparison checks it. A capture without it (the truth
# fixtures' cards carry no magic number) is a gap, and the importer refuses to guess a number of hits.
expunger = copy.deepcopy(base['game'])
expunger['combat_state']['hand'][0].update(id='Expunger', name='Expunger', upgrades=0, cost=1, base_cost=1,
                                           base_damage=9, magic_number=3, base_magic_number=3, misc=0)
view = {**base, 'game': expunger}
battle, snapshot = imported(view)
assert snapshot['hand'][0]['misc'] == 3 and battle.hand[0].special_data == 3, 'Expunger X did not survive the import'
fewer = copy.deepcopy(expunger)
fewer['combat_state']['hand'][0]['magic_number'] = 2
paths = [d['path'] for d in s.comparator.compare_battle({**base, 'game': fewer}, s.comparator.import_battle(view, require_search_state=True))['differences']]
assert any(p.endswith('/special_data') for p in paths), ('expunger X', paths)
old = copy.deepcopy(expunger)
del old['combat_state']['hand'][0]['magic_number']
report = s.comparator.compare_battle({**base, 'game': old}, s.comparator.import_battle(view, require_search_state=True))
assert not [d for d in report['differences'] if d['path'].endswith('/special_data')], report['differences']
assert any(g['path'].endswith('/hand/0/magic_number') and g['kind'] == 'missing_observation' for g in report['gaps']), report['gaps']
try:
    imported({**base, 'game': old})
    raise AssertionError('an Expunger without its X imported')
except ValueError as error:
    assert 'magic_number' in str(error), error
print('  expunger X: exported as magic_number, imported as special_data, compared; a capture without it is a gap')

# Every Java starter id of the four characters resolves to an engine card through CARD_ALIASES.
STARTERS = {'Strike_R', 'Defend_R', 'Bash', 'Strike_G', 'Defend_G', 'Neutralize', 'Survivor',
            'Strike_B', 'Defend_B', 'Zap', 'Dualcast', 'Strike_P', 'Defend_P', 'Eruption', 'Vigilance'}
for identifier in sorted(STARTERS):
    key = bridge.CARD_ALIASES.get(identifier, bridge.enum_key(identifier))
    sts.card_id_from_name(key)  # raises for an id the importer cannot resolve
print(f'  starter decks: {len(STARTERS)} Java card ids resolve')

# Importer player keys: every one is shared state, a table row, or pending export.
source = next((root / 'candidates').rglob('slaythespire.cpp')).read_text(encoding='utf-8')
keys = set(re.findall(r'\bplayer(?:\.contains\(|\[)"(\w+)"', source))
known = SHARED | {f['snapshot'].split('.', 1)[1] for f in FIELDS if f['snapshot'].startswith('player.')}
unlisted = keys - known
assert not unlisted, f'the importer reads player key(s) {sorted(unlisted)} that are not in steam_mcts.CHARACTER_FIELDS; ' \
                     'add a row with its export key, then a recording and a probe here'

print(f'PASS: {len(FIELDS)} character fields are exported in a recording, round-trip through build_snapshot '
      'and the importer, and make the strict comparison fail when the simulator differs; '
      f'the importer reads no unlisted player key ({len(keys)} keys); retain is checked as a card field')
