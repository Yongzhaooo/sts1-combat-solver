"""Convert Java-recorded traces of destire-mio/sts-silent-gpu (MIT) into native fixtures.

    python tools/truth_calibration/upstream_traces.py <upstream-clone> --out fixtures/native/THE_SILENT Neutralize ...

An upstream trace (schema 2, `tests/traces/<name>.jsonl.gz`) is a header row, then one row per
decision holding the full game snapshot, the legal actions and the action taken, then a terminal
snapshot. Every snapshot was read from the real game. This module turns the combat part into a
`sts1-calibration/1` case: one checkpoint per snapshot, and one action between two checkpoints.
Unlike the other native fixtures it also carries `rng_state` (docs/truth-calibration.md): the
upstream recorder saw the seed words of every random stream, and a replay that restarts from a
checkpoint needs them as soon as the engine draws again (a turn end shuffles).

A trace is cut into runs of snapshots this converter can express (the player's turn, the hand
selection of a card, the death screen). Everything else (map, rewards, shop, events, grid and card
reward screens) ends a run; the part of a trace outside combat is counted by reason, not dropped.
"""
import argparse
import gzip
import json
import subprocess
import sys
from collections import Counter
from pathlib import Path

REPO = 'destire-mio/sts-silent-gpu'
LICENSE = 'MIT'
# Our stream name -> the name the upstream snapshot uses.
RNG_KEYS = {'ai': 'aiRng', 'card': 'cardRng', 'card_random': 'cardRandomRng', 'event': 'eventRng',
            'map': 'mapRng', 'merchant': 'merchantRng', 'misc': 'miscRng', 'monster': 'monsterRng',
            'monster_hp': 'monsterHpRng', 'potion': 'potionRng', 'relic': 'relicRng',
            'shuffle': 'shuffleRng', 'treasure': 'treasureRng'}
PHASES = {'NONE': 'PLAYER_TURN', 'HAND_SELECT': 'CARD_SELECT', 'DEATH': 'GAME_OVER'}


def read_trace(path):
    with gzip.open(path, 'rt', encoding='utf-8') as handle:
        lines = [json.loads(line) for line in handle]
    if lines[0].get('schema') != 2:
        raise ValueError(f'unsupported trace schema {lines[0].get("schema")}')
    return lines[0], lines[1:]


class Snapshot:
    """Reads one upstream snapshot: objects are stored once and referenced as {"ref": index}."""

    def __init__(self, snapshot):
        self.s = snapshot
        self.objects = snapshot['objects']

    def fields(self, x):
        x = self.objects[x['ref']] if isinstance(x, dict) and set(x) == {'ref'} else x
        return x['fields']

    def screen(self):
        return self.s['screen']['type']

    def room_phase(self):
        return self.fields(self.s['room'])['AbstractRoom.phase']

    def in_combat(self):
        return self.room_phase() == 'COMBAT' and self.screen() in PHASES

    def player(self):
        return self.fields(self.s['player'])

    def card(self, x):
        c = self.fields(x)
        out = {'id': c['AbstractCard.cardID'], 'upgrades': c['AbstractCard.timesUpgraded'],
               'cost': c['AbstractCard.costForTurn'], 'retain': c['AbstractCard.retain']}
        if out['id'] == 'Glass Knife':
            # ModifyDamageAction lowers baseDamage in play; the importer turns it into the engine's count.
            out['base_damage'] = c['AbstractCard.baseDamage']
        return out

    def group(self, x):
        return [self.card(c) for c in self.fields(x)['CardGroup.group']]

    def powers(self, creature):
        return [{'id': self.fields(p)['AbstractPower.ID'], 'amount': self.fields(p)['AbstractPower.amount']}
                for p in creature['AbstractCreature.powers']]

    def monsters(self):
        group = self.fields(self.s['room']).get('AbstractRoom.monsters')
        out = []
        for m in self.fields(group)['MonsterGroup.monsters'] if group else []:
            f = self.fields(m)
            if f['AbstractCreature.isDead'] or f['AbstractCreature.currentHealth'] <= 0:
                continue
            out.append({'id': f['AbstractCreature.id'], 'hp': f['AbstractCreature.currentHealth'],
                        'max_hp': f['AbstractCreature.maxHealth'], 'block': f['AbstractCreature.currentBlock'],
                        'powers': self.powers(f), 'intent': f['AbstractMonster.intent'],
                        'move': f['AbstractMonster.nextMove']})
        return out

    def orbs(self, player):
        # A Silent holds no orbs; Prismatic Shard gives one empty slot, whose ID is null.
        out = []
        for orb in player['AbstractPlayer.orbs']:
            f = self.fields(orb)
            out.append({'id': f['AbstractOrb.ID'], 'passive': f['AbstractOrb.passiveAmount'],
                        'evoke': f['AbstractOrb.evokeAmount']})
        return out

    def living_index(self, position):
        """A target given as a position in the room's monster group, as an index among the living.

        The observation lists living monsters only, so a replay that starts from a checkpoint
        addresses them by that list, not by the group position the game's action uses.
        """
        group = self.fields(self.fields(self.s['room'])['AbstractRoom.monsters'])['MonsterGroup.monsters']
        alive = [not (self.fields(m)['AbstractCreature.isDead'] or self.fields(m)['AbstractCreature.currentHealth'] <= 0)
                 for m in group]
        if not alive[position]:
            raise ValueError(f'action targets dead monster {position}')
        return sum(alive[:position])

    def observation(self):
        p = self.player()
        powers = self.powers(p)
        amount = lambda name: sum(x['amount'] for x in powers if x['id'] == name)  # noqa: E731
        rng = self.s['rng']  # {name: [counter, seed0, seed1]}
        return {
            'phase': PHASES[self.screen()], 'floor': self.s['run']['floorNum'], 'turn': self.s['combat']['turn'],
            'player': {'hp': p['AbstractCreature.currentHealth'], 'max_hp': p['AbstractCreature.maxHealth'],
                       'block': p['AbstractCreature.currentBlock'], 'energy': self.s['combat']['energy'],
                       'gold': p['AbstractCreature.gold'], 'powers': powers,
                       'stance': self.fields(p['AbstractPlayer.stance'])['AbstractStance.ID'],
                       'mantra': amount('Mantra'), 'orbs': self.orbs(p), 'orb_slots': p['AbstractPlayer.maxOrbs'],
                       'focus': amount('Focus')},
            'deck': self.group(p['AbstractPlayer.masterDeck']),
            'piles': {'hand': self.group(p['AbstractPlayer.hand']), 'draw': self.group(p['AbstractPlayer.drawPile']),
                      'discard': self.group(p['AbstractPlayer.discardPile']),
                      'exhaust': self.group(p['AbstractPlayer.exhaustPile'])},
            'monsters': self.monsters(),
            'relics': [{'id': self.fields(r)['AbstractRelic.relicId'], 'counter': self.fields(r)['AbstractRelic.counter']}
                       for r in p['AbstractPlayer.relics']],
            'potions': [self.fields(x)['AbstractPotion.ID'] for x in p['AbstractPlayer.potions']],
            'rng': {key: rng[name][0] for key, name in RNG_KEYS.items()},
            'rng_state': {key: {'seed0': rng[name][1], 'seed1': rng[name][2], 'counter': rng[name][0]}
                          for key, name in RNG_KEYS.items()},
        }


def convert_action(action, before, snap):
    """The sts1-calibration action for an upstream action, or None when it is not expressible."""
    kind, screen = action['type'], snap.screen()
    if kind == 'play' and screen == 'NONE':
        out = {'kind': 'play', 'hand': action['card'], 'card': before['piles']['hand'][action['card']]['id']}
        if action['target'] >= 0:
            out['target'] = snap.living_index(action['target'])
        return out
    if kind == 'end_turn' and screen == 'NONE':
        return {'kind': 'end'}
    if kind == 'choose' and screen == 'HAND_SELECT':
        return {'kind': 'hand_select', 'index': action['option']}
    if kind == 'proceed' and screen == 'HAND_SELECT':
        return {'kind': 'hand_confirm'}
    if kind == 'potion_use' and screen == 'NONE':
        out = {'kind': 'potion', 'slot': action['slot']}
        if action['target'] >= 0:
            out['target'] = snap.living_index(action['target'])
        return out
    if kind == 'potion_discard' and screen == 'NONE':
        return {'kind': 'discard_potion', 'slot': action['slot']}
    return None


def convert_trace(header, rows, name, commit):
    """(cases, skipped): the combat runs of one trace as cases, and Counter of reasons for the rest."""
    cases, skipped = [], Counter()
    run = []  # (observation, action-or-None) of the current run

    def close():
        nonlocal run
        if run:
            cases.append(_case(header, name, commit, len(cases), run))
        run = []

    for row in rows:
        snap = Snapshot(row['snapshot'])
        if not snap.in_combat():
            skipped[f'outside combat: screen {snap.screen()} in room phase {snap.room_phase()}'] += 1
            close()
            continue
        obs = snap.observation()
        action = None
        if row.get('action'):
            action = convert_action(row['action'], obs, snap)
            if action is None:
                skipped[f'action {row["action"]["type"]} on screen {snap.screen()} is not expressible'] += 1
        run.append((obs, action))
        if row.get('action') and action is None:
            close()  # the checkpoint stays as the last of its run; no action leaves it
    close()
    return cases, skipped


def _case(header, name, commit, index, run):
    suffix = '' if index == 0 else f'-part{index + 1}'
    ident = f'upstream-{name.lower()}{suffix}'
    actions = [a for _, a in run[:-1]]
    if any(a is None for a in actions):
        raise AssertionError('a run holds an action that was not converted')
    return {'schema': 'sts1-calibration/1', 'id': ident, 'game_jar_sha256': header['game_sha256'],
            'character': header['character'], 'ascension': header['ascension'], 'seed': str(header['seed']),
            'actions': actions,
            'checkpoints': [{'after': i, 'observation': obs} for i, (obs, _) in enumerate(run)],
            'source': {'truth': 'java-recorded trace of the real game, upstream recorder',
                       'truth_identity': f'{REPO} {commit[:7]} tests/traces/{name}.jsonl.gz',
                       'exporter': 'tools/truth_calibration/upstream_traces.py',
                       'upstream': {'repo': REPO, 'commit': commit, 'trace': f'tests/traces/{name}.jsonl.gz',
                                    'license': LICENSE},
                       'scenario': header['scenario']}}


def clone_commit(clone):
    return subprocess.run(['git', '-C', str(clone), 'rev-parse', 'HEAD'], check=True, capture_output=True,
                          text=True).stdout.strip()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('clone', help='local clone of destire-mio/sts-silent-gpu')
    parser.add_argument('--out', required=True, help='directory for the fixtures, e.g. fixtures/native/THE_SILENT')
    parser.add_argument('traces', nargs='+', help='trace names, without .jsonl.gz')
    args = parser.parse_args(argv)
    clone, commit = Path(args.clone), clone_commit(args.clone)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    for name in args.traces:
        header, rows = read_trace(clone / 'tests' / 'traces' / f'{name}.jsonl.gz')
        cases, skipped = convert_trace(header, rows, name, commit)
        if skipped:
            sys.exit(f'{name}: not a pure combat trace: {dict(skipped)}')
        for case in cases:
            with gzip.GzipFile(out / f'{case["id"]}.json.gz', 'wb', mtime=0) as handle:
                handle.write(json.dumps(case, ensure_ascii=False, separators=(',', ':')).encode('utf-8'))
            print(f'{case["id"]}: {len(case["actions"])} actions, {len(case["checkpoints"])} checkpoints')


if __name__ == '__main__':
    main()
