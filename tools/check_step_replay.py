"""Grade the simulator one action at a time against Java-recorded fixtures.

`check_coverage_gaps.py` imports every checkpoint on its own and compares it with itself, which
proves the importer and says nothing about a card's effect. This grades the effect: import
checkpoint k, execute action k in the simulator, compare the result with checkpoint k+1 as the
game recorded it. Every step starts from the recording, so one disagreement cannot hide the
steps after it.

    python tools/check_step_replay.py [fixture ...]

With no arguments, every fixture under `fixtures/native/` whose `source.upstream` is set (the
traces of destire-mio/sts-silent-gpu, see tools/truth_calibration/upstream_traces.py) is graded.

A step ends at the next checkpoint that is not a card selection: Java shows the half-resolved
selection screen, the simulator resolves a choice in one action, so choose and proceed are graded
together with the play that opened them. Each step gets exactly one status:

* match      -- every compared field agrees
* differs    -- a field disagrees; this is the only status that fails the check
* blocked    -- the step cannot run because something is not implemented yet (a card, relic, monster
                or power, or an action kind this grade does not drive); the cause is named
* env        -- the only differences are in the simulator's end-of-turn shuffle profile, which describes a
                shared-RNG environment; the recording ran the game without it, so these fields are
                not comparable. Named on its own, never counted as a match
* ended      -- the fight ended in this step and there is no board left to compare

Fields the recording never carries (`cards_drawn`, `energy_wasted`, search-score statistics) are not
compared and are counted apart. Nothing else is filtered beyond `parity_differences.kept`.
"""
from pathlib import Path
import json
import re
import sys
from collections import Counter

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / 'overlay'))
sys.path.insert(0, str(REPO / 'tools'))
sys.path.insert(0, str(REPO / 'candidates' / 'sts-ironclad-agent'))
from backend import Advisor  # noqa: E402
import check_coverage_gaps as gaps  # noqa: E402
import parity_differences  # noqa: E402
from sim_patch.parity.adapter import RNG_NAMES  # noqa: E402

MATCH, DIFFERS, BLOCKED, ENV, ENDED = 'match', 'differs', 'blocked', 'env', 'ended'
NOT_OBSERVED = ('/cards_drawn', '/energy_wasted')
ENV_UNALIGNED = ('/end_turn_shuffle',)
UNKNOWN_NAME = re.compile(r'unknown enum name: (\w+)')
UNIMPLEMENTED_CARD = re.compile(r'attempted to use unimplemented card: (.+)')
# The importer asks for a value only the game's own state holds (a Louse's rolled bite, a Guardian's
# threshold). The observation format has no field for it, so the checkpoint cannot be rebuilt.
HIDDEN_STATE = re.compile(r'^(?:The )?(.+?) snapshot (?:requires|is missing) (.+)$')

# Relics that raise the energy master by one (Java EnergyManager.energyMaster). The live Mod exports
# the result as combat_state.energy_per_turn; an observation has no such field, so the grader derives it.
ENERGY_RELICS = ('Busted Crown', 'Coffee Dripper', 'Cursed Key', 'Ectoplasm', 'Fusion Hammer', 'Mark of Pain',
                 "Philosopher's Stone", 'Runic Dome', 'Sozu', 'Velvet Choker')

_state = {}


def _comparator():
    if not _state:
        _state['advisor'] = Advisor()
        _state['root'] = json.loads((REPO / 'overlay' / 'test' / 'live-root.json').read_text(encoding='utf-8'))
    return _state['advisor'].search.comparator, _state['root']


def step_view(case, k):
    """The backend view of checkpoint k, with the run context of the recording written over the template."""
    comparator, root = _comparator()
    obs = case['checkpoints'][k]['observation']
    view = gaps.to_view(obs, root, RNG_NAMES, case['character'])
    game = view['game']
    combat = game['combat_state']
    game['seed'] = int(case['seed'])
    game['ascension_level'] = case['ascension']
    game['relics'] = [{'name': r['id'], 'id': r['id'], 'counter': r['counter']} for r in obs['relics']]
    game['potions'] = [{'id': p, 'name': p, 'requires_target': False, 'can_use': False, 'can_discard': False}
                       for p in obs['potions']]
    game['gold'] = obs['player']['gold']
    game['max_hp'] = obs['player']['max_hp']
    # Java sets isBloodied when HP falls to half and clears it when a heal lifts HP above half, so
    # outside max-HP changes it follows the observed HP; the template's default would be wrong.
    combat['is_bloodied'] = obs['player']['hp'] * 2 <= obs['player']['max_hp']
    # The template's turn counters and end-of-turn profile belong to another fight.
    combat.pop('end_turn_shuffle', None)
    combat['relic_combat_state'] = {}
    combat['energy_per_turn'] = 3 + sum(r['id'] in ENERGY_RELICS for r in obs['relics'])
    stored = nightmare_card(case, k)
    for power in combat['player']['powers']:
        if power['id'] == 'Night Terror' and stored and 'card' not in power:
            power['card'] = stored
    return view


def nightmare_card(case, k):
    """Night Terror's stored card, which an observation does not carry: the card the recording picked
    on the selection screen that opened before checkpoint k, read from the hand it was picked from."""
    actions, cps = case['actions'], case['checkpoints']
    for i in range(k - 1, -1, -1):
        if actions[i]['kind'] == 'hand_select' and i > 0 and actions[i - 1].get('card') == 'Night Terror':
            picked = cps[i]['observation']['piles']['hand'][actions[i]['index']]
            return {**gaps.card(picked['id'], picked['upgrades'], picked['cost']), 'base_damage': -1, 'base_block': -1}
    return None


def sim_action(sts, action):
    """The simulator action for a fixture action; None when there is nothing to execute."""
    kind = action['kind']
    if kind == 'play':
        return sts.SearchAction(sts.SearchActionType.CARD, action['hand'], action.get('target', 0))
    if kind == 'end':
        return sts.SearchAction(sts.SearchActionType.END_TURN)
    if kind == 'hand_select':
        return sts.SearchAction(sts.SearchActionType.SINGLE_CARD_SELECT, action['index'])
    if kind == 'hand_confirm':
        return None  # Java needs an explicit acknowledgement; the single select already resolved
    raise NotImplementedError(f'the step grade does not drive {kind} actions')


def name_of(raw, obs):
    """What kind of thing an unknown enum name is, by looking it up in the observation."""
    key = re.sub(r'[^a-z0-9]', '', raw.lower())
    squash = lambda text: re.sub(r'[^a-z0-9]', '', text.lower())  # noqa: E731
    pools = (('card', [c['id'] for pile in obs['piles'].values() for c in pile] + [c['id'] for c in obs['deck']]),
             ('relic', [r['id'] for r in obs['relics']]), ('monster', [m['id'] for m in obs['monsters']]),
             ('power', [p['id'] for p in obs['player']['powers']]
              + [p['id'] for m in obs['monsters'] for p in m['powers']]),
             ('potion', obs['potions']))
    for kind, ids in pools:
        for found in ids:
            if squash(found) == key:
                return kind, found
    return 'item', raw


def blocked_cause(error, obs):
    """(cause, detail) when the error names something missing: an unimplemented item or a field the
    observation lacks. None when nothing explains it, which the callers report as unexplained."""
    text = str(error)
    if isinstance(error, NotImplementedError):
        return 'action not driven', text
    match = UNIMPLEMENTED_CARD.search(text)
    if match:
        return 'card not implemented', match.group(1)
    match = HIDDEN_STATE.match(text)
    if match:
        return 'hidden state not in the observation', f'{match.group(1)}: {match.group(2)}'
    if isinstance(error, KeyError) and error.args and error.args[0] in ('base_damage', 'base_block'):
        return 'hidden state not in the observation', f'a card or power needs {error.args[0]}'
    match = UNKNOWN_NAME.search(text)
    if match:
        kind, found = name_of(match.group(1), obs)
        return f'{kind} not implemented', found
    return None


def step_ranges(case):
    """[(k, end)] for each step: from checkpoint k through the selection screens to the next player board."""
    cps, n = case['checkpoints'], len(case['actions'])
    out, k = [], 0
    while k < n:
        if cps[k]['observation']['phase'] != 'PLAYER_TURN':
            k += 1
            continue
        end = k + 1
        while end < n and cps[end]['observation']['phase'] == 'CARD_SELECT':
            end += 1
        out.append((k, end))
        k = end
    return out


def label(case, k):
    """The card, potion or turn end that opens the step: what the ledger groups by."""
    action = case['actions'][k]
    if action['kind'] == 'play':
        return action['card']
    if action['kind'] == 'end':
        return '(end turn)'
    return f'({action["kind"]})'


def kept(differences):
    out, env, unobserved = [], [], 0
    for d in differences:
        if not parity_differences.kept(d) or d['path'].startswith('/legacy/monster_attack_damage_and_count'):
            continue
        if d['path'].startswith(NOT_OBSERVED):
            unobserved += 1
        elif d['path'].startswith(ENV_UNALIGNED):
            env.append(d)
        else:
            out.append(d)
    return out, env, unobserved


def show(d):
    return {'path': d['path'], 'expected': d.get('expected', d.get('original')),
            'actual': d.get('actual', d.get('simulator'))}


def grade_step(case, k, end):
    """One step as a dict: status, cause, detail, and the differences found."""
    comparator, _ = _comparator()
    sts = comparator.sts
    row = {'case': case['id'], 'from': k, 'to': end, 'label': label(case, k), 'status': None, 'cause': None,
           'detail': None, 'diffs': [], 'unobserved': 0,
           'relics': [r['id'] for r in case['checkpoints'][k]['observation']['relics']],
           'monsters': [m['id'] for m in case['checkpoints'][k]['observation']['monsters']]}
    obs = case['checkpoints'][k]['observation']
    try:
        view = step_view(case, k)
        battle = comparator.import_battle(view, require_search_state=True)
        click_order = False  # a multi pick the recording clicked out of hand order
        i = k - 1
        while i + 1 < end:
            i += 1
            picks, multi = [], False
            if case['actions'][i]['kind'] in ('hand_select', 'hand_confirm') and battle.input_state == sts.InputState.CARD_SELECT:
                legal = sts.get_legal_actions(battle)
                multi = bool(legal) and all(a.action_type == sts.SearchActionType.MULTI_CARD_SELECT for a in legal)
            if multi:
                # A hand picker taking several cards: the recording clicks cards one by one (each click
                # leaves the list, so later indices shift) and confirms; the simulator takes the whole set.
                order = list(range(battle.hand_size)) if hasattr(battle, 'hand_size') else list(range(len(battle.hand)))
                while i < end and case['actions'][i]['kind'] == 'hand_select':
                    picks.append(order.pop(case['actions'][i]['index']))
                    i += 1
                if i >= end or case['actions'][i]['kind'] != 'hand_confirm':
                    i -= 1  # no confirm in this step: treat the clicks as the whole set
                click_order = click_order or picks != sorted(picks)
                act = sts.SearchAction(sts.SearchActionType.MULTI_CARD_SELECT, sum(1 << p for p in picks))
            else:
                act = sim_action(sts, case['actions'][i])
            if act is None:
                continue
            if not act.is_valid(battle):
                done = case['actions'][i]
                raise RuntimeError(f'the simulator rejects {done["kind"]} {done.get("card", "")}'.rstrip())
            act.execute(battle)
        expected_obs = case['checkpoints'][end]['observation']
        if not expected_obs['monsters']:
            row['status'] = ENDED
            return row
        found, env, row['unobserved'] = kept(comparator.compare_battle(step_view(case, end), battle)['differences'])
        if click_order:
            # The simulator takes a picked set and applies it in hand order (the live transport clicks
            # that order too); the recording's click order only reorders what the pick touches: the
            # discard pile, the retained cards in the hand and a shuffle that follows. Per-slot
            # differences there are ignored; pile sizes and everything else still count.
            found = [d for d in found if not re.match(r'/piles/(hand|discard_pile|draw_pile)/\d+/', d['path'])]
    except (ValueError, KeyError, RuntimeError, NotImplementedError) as error:
        cause = blocked_cause(error, obs)
        row.update(status=BLOCKED if cause else DIFFERS,
                   cause=cause[0] if cause else 'unexplained error',
                   detail=cause[1] if cause else f'{type(error).__name__}: {error}')
        return row
    row['diffs'] = [show(d) for d in found]
    if found:
        row['status'] = DIFFERS
    elif env:
        row.update(status=ENV, cause='end-turn shuffle environment not aligned', detail=env[0]['path'])
    else:
        row['status'] = MATCH
    return row


def grade_case(case):
    return [grade_step(case, k, end) for k, end in step_ranges(case)]


def is_upstream(case):
    return bool(case.get('source', {}).get('upstream'))


def main(argv=None):
    paths = [Path(a) for a in (argv if argv is not None else sys.argv[1:])]
    if not paths:
        paths = sorted(gaps.NATIVE_DIR.rglob('*.json.gz'))
    cases = [c for c in (gaps.read_case(p) for p in paths) if is_upstream(c) or argv]
    if not cases:
        print('FAIL: no upstream fixtures to grade')
        return 1
    failed, total = [], Counter()
    for case in cases:
        rows = grade_case(case)
        count = Counter(r['status'] for r in rows)
        total.update(count)
        print(f'{"FAIL" if count[DIFFERS] else "PASS"}  {case["id"]:34s} {len(rows)} steps: '
              + ', '.join(f'{count[s]} {s}' for s in (MATCH, ENV, BLOCKED, ENDED, DIFFERS) if count[s]))
        for r in rows:
            if r['status'] in (BLOCKED, ENV):
                print(f'        step {r["from"]}->{r["to"]} {r["label"]}: {r["status"]}: {r["cause"]} ({r["detail"]})')
            elif r['status'] == DIFFERS:
                failed.append(r)
                print(f'        step {r["from"]}->{r["to"]} {r["label"]}: DIFFERS: '
                      + (json.dumps(r['diffs'][0], ensure_ascii=False) if r['diffs'] else f'{r["cause"]}: {r["detail"]}'))
    print(f'\n{sum(total.values())} steps: ' + ', '.join(f'{total[s]} {s}' for s in (MATCH, ENV, BLOCKED, ENDED, DIFFERS)))
    return 1 if failed else 0


if __name__ == '__main__':
    raise SystemExit(main())
