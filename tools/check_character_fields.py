"""Check every character state field is exported, imported and verified, with one table.

steam_mcts.CHARACTER_FIELDS lists each field a character carries into the simulator. For every
row this proves, against the native module:

  (a) a recording of a real game export has the export key (the Mod's producer side),
  (b) build_snapshot carries a non-default value into the importer and it reads back unchanged,
  (c) a simulator that holds a different value makes the strict comparison report a difference.

A snapshot player key the importer reads that is neither a table row nor a shared combat key
fails too, so a new field cannot reach the simulator without a row. Stance and mantra are
imported but the Mod does not export them yet; they stay in PENDING_EXPORT until their row
(with a recording) replaces them here.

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
# Projection of CardHistoryExport.put and the retained Windmill Strike's baseDamage from a Java headless Watcher combat.
WATCHER_HISTORY_EXPORT = root / 'overlay/test/watcher-history-export.json'
# Importer player keys that are shared combat state, verified with HP, block and piles.
SHARED = {'current_hp', 'max_hp', 'is_bloodied', 'block', 'energy', 'gold', 'necronomicon_used',
          'orange_pellets_mask', 'last_targeted_monster', 'energy_per_turn', 'card_draw_per_turn',
          'powers', 'centennial_puzzle_used', 'red_skull_active'}
PENDING_EXPORT = {'stance', 'mantra'}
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
    history = json.loads(WATCHER_HISTORY_EXPORT.read_text(encoding='utf-8'))
    # Non-default values, or the record would not show the exporter reads the game state.
    combat = history['combat_state']
    assert (combat['last_card_type_played'], combat['previous_card_type_played']) == ('SKILL', 'ATTACK'), combat
    assert combat['mantra_gained_this_combat'] == 2, combat
    assert combat['hand'][0]['id'] == 'WindmillStrike' and combat['hand'][0]['base_damage'] == 11, combat['hand']
    yield WATCHER_HISTORY_EXPORT, history


def resolve(node, path):
    """Walk 'a.b[id=X]'; True when the key is present."""
    for part in path.split('.'):
        match = re.fullmatch(r'(\w+)(?:\[(\w+)=(\w+)\])?', part)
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


PROBES = {
    'character': (lambda c, g: g.update({'class': 'THE_SILENT'}), 'SILENT'),
    'orbs': (lambda c, g: probe_orbs(c), ['LIGHTNING', 'FROST']),
    'orb_slots': (lambda c, g: probe_slots(c), 4),
    'focus': (lambda c, g: probe_focus(c), 1),
    'lightning_channeled_this_combat': (lambda c, g: c.update(lightning_channeled_this_combat=3), 3),
    'frost_channeled_this_combat': (lambda c, g: c.update(frost_channeled_this_combat=2), 2),
    'powers_played_this_combat': (lambda c, g: c.update(powers_played_this_combat=2), 2),
    'last_card_type_played': (lambda c, g: c.update(last_card_type_played='SKILL'), 'SKILL'),
    'previous_card_type_played': (lambda c, g: c.update(previous_card_type_played='ATTACK'), 'ATTACK'),
    'mantra_gained_this_combat': (lambda c, g: c.update(mantra_gained_this_combat=3), 3),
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
                                   previous_card_type_played='NONE', mantra_gained_this_combat=0)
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
known = SHARED | PENDING_EXPORT | {f['snapshot'].split('.', 1)[1] for f in FIELDS if f['snapshot'].startswith('player.')}
unlisted = keys - known
assert not unlisted, f'the importer reads player key(s) {sorted(unlisted)} that are not in steam_mcts.CHARACTER_FIELDS; ' \
                     'add a row with its export key, then a recording and a probe here'
assert PENDING_EXPORT <= keys, 'a pending field left the importer; drop it from PENDING_EXPORT'

print(f'PASS: {len(FIELDS)} character fields are exported in a recording, round-trip through build_snapshot '
      'and the importer, and make the strict comparison fail when the simulator differs; '
      f'the importer reads no unlisted player key ({len(keys)} keys, {len(PENDING_EXPORT)} pending export)')
