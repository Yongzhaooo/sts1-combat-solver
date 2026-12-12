"""Direct pi3c10 combat features for the native Ironclad pilot (schema 2.0)."""
from collections import Counter, defaultdict
import json
import math
from pathlib import Path
import struct
import subprocess
import sys
import threading

from nn_candidate import advance_native, LIMIT, SCHEMA
from nn_routes import fingerprint, require
from nn_vocab import Vocabulary


# Only the run fields the policy can see. No engine state, future rooms or RNG.
def run_context(game, run):
    flags = run['final_act']
    chances = [round(struct.unpack('>f', bytes.fromhex(run['event_chances'][k][2:]))[0]*1000)
               for k in ('monster', 'shop', 'treasure')]
    return dict(act=game['act'], floor=game['floor'], ascension=game['ascension_level'],
                boss=run['boss_key'], room=game['solver_auto_context']['room'],
                deck_size=len(game['deck']), relics=game['relics'], purge=run['purge_cost'],
                chances=chances, blizz=run['card_blizz_randomizer'], potion_mod=run['blizzard_potion_mod'],
                keys=[flags['has_'+k+'_key'] for k in ('ruby', 'emerald', 'sapphire')],
                bottled=[i for i, c in enumerate(game['combat_state']['hand'])
                         if any(c.get('in_bottle_'+n) for n in ('flame', 'lightning', 'tornado'))])


INTENTS = {
    2: {'THE_GUARDIAN_TWIN_SLAM'},
    3: {'GREMLIN_NOB_SKULL_BASH', 'TASKMASTER_SCOURING_WHIP', 'RED_SLAVER_SCRAPE',
        'BLUE_SLAVER_RAKE', 'TIME_EATER_HEAD_SLAM', 'THE_CHAMP_FACE_SLAP', 'DECA_BEAM',
        'AWAKENED_ONE_SLUDGE'},
    5: {'GREMLIN_NOB_BELLOW', 'CULTIST_INCANTATION', 'THE_CHAMP_ANGER', 'THE_CHAMP_GLOAT',
        'DONU_CIRCLE_OF_POWER', 'TIME_EATER_HASTE', 'THE_GUARDIAN_DEFENSIVE_MODE'},
    6: {'GIANT_HEAD_GLARE', 'NEMESIS_DEBUFF', 'THE_CHAMP_TAUNT'},
    7: {'LAGAVULIN_SIPHON_SOUL', 'BRONZE_ORB_STASIS', 'THE_GUARDIAN_VENT_STEAM'},
    9: {'THE_GUARDIAN_CHARGING_UP', 'BRONZE_ORB_SUPPORT_BEAM'},
    10: {'TIME_EATER_RIPPLE'},
    11: {'DECA_SQUARE_OF_PROTECTION', 'BRONZE_AUTOMATON_BOOST', 'THE_CHAMP_DEFENSIVE_STANCE'},
}
INTENT = {move: code for code, moves in INTENTS.items() for move in moves}
DEBUFF = {'Vulnerable', 'Weakened', 'Frail', 'Confusion', 'Draw Reduction', 'No Draw',
          'NoBlockPower', 'Slow', 'Flex', 'DexLoss', 'Entangled'}
FLAGS = {'Confusion', 'Painful Stabs', 'Barricade', 'Minion', 'Stasis', 'Corruption', 'No Draw'}
PURPOSE = {'EXHAUST_ONE': 2, 'EXHUME': 6, 'HEADBUTT': 7, 'WARCRY': 7,
           'DUAL_WIELD': 9, 'DISCOVERY': 11}
GRID = {'EXHUME': 4, 'HEADBUTT': 3}


class Encoder:
    """One per fight. History follows executed actions only, including forced ends."""
    def __init__(self, rt, vocab, context, root):
        self.rt, self.v, self.ctx = rt, vocab, context
        self.relics = {x['id'] for x in context['relics']}
        require(not self.relics.intersection({'Runic Dome', 'Frozen Eye'}), 'unsupported visibility')
        self.bottled = {root.hand[i].unique_id for i in context['bottled']}
        self.seen = set()
        self.played = Counter()
        self.lost = 0
        self.history = defaultdict(list)
        self.source = None
        self.potion = None

    def step(self, b, bits, frames=None):
        sts = self.rt.sts
        legal = [a for a in sts.get_legal_actions(b) if int(a.bits) == bits]
        require(len(legal) == 1, 'action not unique')
        a, = legal
        self.seen.update(c.unique_id for c in b.hand)
        if a.action_type == sts.SearchActionType.CARD:
            c = b.hand[a.source_idx]
            self.source = self.card(c, 5, -1)
            self.played[c.type.name] += 1
        if a.action_type == sts.SearchActionType.POTION:
            self.potion = self.v.potions[int(b.potions[a.source_idx])]
        turn, hp = b.turn, b.player.cur_hp
        moves = [(i, m.intent) for i, m in enumerate(b.monsters) if m.alive]
        digest = advance_native(self.rt, b, bits, frames)
        self.lost += max(0, hp-b.player.cur_hp)
        if turn != b.turn:
            self.played.clear()
            for i, move in moves:
                self.history[i].insert(0, self.v.moves.get(move, 0))
        if b.input_state != sts.InputState.CARD_SELECT:
            self.source = self.potion = None
        return digest

    def card(self, c, loc, pos):
        generated = not hasattr(c, 'upgrade_count')
        name = self.v.cards[int(c if generated else c.id)]
        up = 0 if generated else c.upgrade_count
        s = self.v.stats[name, bool(up)]
        cost = s['cost'] if generated else c.base_cost
        now = cost if generated else c.cost_for_turn
        f = s['flags']
        damage, block = s['base_damage'], s['base_block']
        if name == 'Rampage' and not generated:
            damage += c.special_data
        row = [self.v.ids['cards'][name], loc, pos, 1, up, cost, now, damage, -1,
               block, s['block'], s['base_magic_number'], s['misc'], 0, 0]
        if not generated and c.unique_id in self.seen:
            row[8], row[10] = damage, block
        flags = [0, 0, cost != s['cost'], now != cost, not generated and c.free_to_play_once,
                 bool(f & 2), bool(f & 4), not generated and c.retain, bool(f & 8), 0,
                 not generated and c.unique_id in self.bottled, 0]
        return row, flags

    def hand(self, b, c, targets, row, preview):
        p, sts = b.player, self.rt.sts
        name = self.v.cards[int(c.id)]
        damage = row[7]
        if name == 'Body Slam':
            damage = p.block
        if damage >= 0:
            factor = 5 if c.upgrade_count else 3
            damage += p.strength * (factor if name == 'Heavy Blade' else 1)
            if 'StrikeDummy' in self.relics and 'Strike' in name:
                damage += 3
            if p.has_status(sts.PlayerStatus.WEAK):
                damage *= .75
            damage = max(0, damage)
            for j, (_, m) in enumerate(targets):
                value = damage
                if m.vulnerable:
                    value *= 1.75 if 'Paper Frog' in self.relics else 1.5
                if m.has_status(sts.MonsterStatus.SLOW):
                    value *= 1 + .1*m.get_status(sts.MonsterStatus.SLOW)
                if m.has_status(sts.MonsterStatus.INTANGIBLE):
                    value = min(value, 1)
                preview[j] = int(value)
        row[8] = max(0, int(damage))
        block = max(0, row[9]+p.dexterity) if row[9] >= 0 else 0
        row[10] = int(block * (.75 if p.has_status(sts.PlayerStatus.FRAIL) else 1))

    def entities(self, b, targets, t):
        def powers(entity, owner):
            entries = self.v.status['monster' if owner else 'player']
            if not owner:
                order = {p['id']: i for i, p in enumerate(entity.power_order)}
                entries = sorted(entries, key=lambda x: order.get(int(x[1]), 1000))
            for key, status, label in entries:
                if not entity.has_status(status):
                    continue
                amount = -1 if label in FLAGS else 1 if key == 'DRAW_REDUCTION' else entity.get_status(status)
                debuff = label in DEBUFF or (label in ('Strength', 'Dexterity') and amount < 0)
                yield [owner, self.v.ids['powers'][label], amount, 0, 0, 1+debuff, 0, 0]

        rows = list(powers(b.player, 0))
        for j, (slot, m) in enumerate(targets):
            history = self.history[slot]
            move = m.intent
            dmg, hits = m.intent_damage(b)
            if dmg:
                dmg += m.strength
                if m.weak:
                    dmg *= .75
                if b.player.has_status(self.rt.sts.PlayerStatus.VULNERABLE):
                    dmg *= 1.5
                dmg = max(0, int(dmg))
            intent = INTENT.get(move, 1 if hits else 17)
            if move == 'LAGAVULIN_SLEEP':
                intent = 15 if m.has_status(self.rt.sts.MonsterStatus.ASLEEP) else 16
            aux = [0, 0]
            if m.name == 'GIANT_HEAD':
                aux[0] = max(0, 3-b.turn)
            if m.name == 'THE_GUARDIAN':
                aux = [int(m.has_status(self.rt.sts.MonsterStatus.MODE_SHIFT)), m.misc_info]
            if m.name == 'AWAKENED_ONE':
                aux[0] = int(self.v.moves.get('AWAKENED_ONE_REBIRTH') not in history)
            mid = self.v.ids['monsters'][self.v.monsters[m.name]]
            t['monsters'][j][:21] = [mid, j if b.turn == 0 else slot, j if b.turn == 0 else slot, m.cur_hp, m.max_hp, m.block, intent, dmg, hits,
                                     m.half_dead, 0, 0, m.has_status(self.rt.sts.MonsterStatus.MINION),
                                     m.targetable, m.targetable, *(history+[0]*3)[:3], len(history), *aux]
            rows.extend(powers(m, j+1))
        require(len(rows) <= len(t['powers']), 'power overflow')
        t['powers'][:len(rows)] = rows
        for i, relic in enumerate(self.ctx['relics']):
            name = relic['id']
            counter = relic['counter']
            if name in ('Velvet Choker', 'Pocketwatch'):
                counter = self.played.total()
            if name == 'Ornamental Fan':
                counter = self.played['ATTACK'] % 3
            if name == 'Letter Opener':
                counter = self.played['SKILL'] % 3
            if name == 'Nunchaku':
                counter = b.snapshot_counters['nunchaku']
            t['relics'][i][:4] = [self.v.ids['relics'][name], counter, relic['used_up'], relic['grayscale']]
            if name == 'Art of War':
                t['relics'][i][4] = self.played['ATTACK'] == 0

    def encode(self, b, picked=()):
        sts, v, ctx = self.rt.sts, self.v, self.ctx
        # Plain Python in the planner. The model worker owns NumPy and the weights.
        t = {name: [[0]*cols for _ in range(rows)] for name, (rows, cols) in
             dict(cards=(96, 15), cards_b=(96, 12), monsters=(6, 24), powers=(64, 8),
                  potions=(5, 8), relics=(48, 6)).items()}
        t['hand_dmg'] = [[-1]*6 for _ in range(10)]
        t['scalars'] = [0]*80
        normal = b.input_state == sts.InputState.PLAYER_NORMAL
        require(normal or b.input_state == sts.InputState.CARD_SELECT, 'unsupported input state')
        info = {} if normal else self.rt.live.selection_info(b)
        task = info.get('task')
        kind = 1 if normal else 3 if task in GRID else 4 if task == 'DISCOVERY' else 2
        legal = list(sts.get_legal_actions(b))
        targets = [(i, m) for i, m in enumerate(b.monsters) if m.alive]
        target_row = {slot: j for j, (slot, _) in enumerate(targets)}
        self.entities(b, targets, t)
        piles = {2: b.draw_pile, 3: b.discard_pile, 4: b.exhaust_pile}
        hand = list(enumerate(b.hand))
        multi = task == 'EXHAUST_MANY' and self.potion == 'ElixirPotion'
        if multi:
            hand = [(i, c) for i, c in hand if i not in picked]
        aside = []
        if task == 'DUAL_WIELD':
            keep = {a.source_idx for a in legal}
            aside = [c for i, c in hand if i not in keep]
            hand = [(i, c) for i, c in hand if i in keep]
        p = b.player
        sc = t['scalars']
        sc[:16] = [kind, 512, ctx['act'], ctx['floor'], p.cur_hp, p.max_hp, p.block, p.energy,
                   p.energy_per_turn, b.turn+1, self.played.total(), self.played['ATTACK'],
                   len(hand), *(len(x) for x in piles.values())]
        sc[28:30] = [self.lost]*2
        sc[32:35] = [p.gold, ctx['deck_size'], len(b.potions)]
        sc[36:38] = [{'MonsterRoomElite': 2, 'MonsterRoomBoss': 7, 'MonsterRoom': 1}[ctx['room']],
                     v.ids['encounters'][ctx['boss']]]
        sc[40:52] = [ctx['purge'], ctx['ascension'], 0, *ctx['chances'], ctx['blizz'],
                     ctx['potion_mod'], 1, *ctx['keys']]
        sc[60] = 1
        sc[62] = ('NONE', 'ATTACK', 'SKILL', 'POWER', 'STATUS', 'CURSE').index(p.last_card_type_played)
        if multi:
            sc[18:27] = [3, v.ids['potions'][self.potion], 2, 0, info['pick_count'], len(picked), 1, 0, 1]
        elif not normal:
            require(task in PURPOSE and self.source is not None, f'unsupported selection {task}')
            sc[18:23] = [1, self.source[0][0], PURPOSE[task], 1, 1]

        for i, bottle in enumerate(b.potions):
            t['potions'][i][0] = 1
            if bottle == v.empty:
                continue
            name = v.potions[int(bottle)]
            targeted, amount = v.bottles[name]
            if name == 'EntropicBrew':
                amount = len(b.potions)
            t['potions'][i][1:6] = [v.ids['potions'][name], 0, targeted, 0, amount]

        def put(i, pair):
            t['cards'][i], t['cards_b'][i] = map(list, pair)

        select = {}
        for i, (slot, c) in enumerate(hand):
            pair = self.card(c, 1, i)
            self.hand(b, c, targets, pair[0], t['hand_dmg'][i])
            put(i, pair)
            if kind == 2:
                select[slot] = i

        def grouped(start, cards, loc, source=0):
            # Sort first. Never encode a hidden draw position or a native instance id.
            groups = defaultdict(list)
            for idx, c in cards:
                row, flags = self.card(c, loc, -1)
                row[14] = source
                groups[tuple(row), tuple(flags)].append(idx)
            for (row, flags), indices in sorted(groups.items()):
                put(start, (row, flags))
                t['cards'][start][3] = len(indices)
                if source:
                    # The export groups identical grid choices into one row.
                    select[indices[0]] = start
                start += 1
            return start

        cursor = 10
        for j, slot in enumerate(picked):
            put(cursor, self.card(b.hand[slot], 7, j))
            t['cards_b'][cursor][11] = 1
            cursor += 1
        if kind == 3:
            own = GRID[task]
            cursor = grouped(cursor, enumerate(piles[own]), 12, own)
        if kind == 4:
            for j, c in enumerate(info['generated_cards']):
                put(cursor, self.card(c, 11, j))
                select[j] = cursor
                cursor += 1
        cursor = grouped(cursor, enumerate(aside), 6)
        if self.source:
            put(cursor, self.source)
            cursor += 1
        for loc, cards in piles.items():
            cursor = grouped(cursor, enumerate(cards), loc)

        actions = {}
        types = sts.SearchActionType
        if multi:
            # Native Elixir is one subset action. The policy selects one card at a
            # time, then confirms. Only a fully enumerated subset may execute.
            for a in legal:
                require(a.action_type == types.MULTI_CARD_SELECT, 'expected hand subsets')
                if sorted(picked) == list(a.selected_idxs):
                    require(239 not in actions, 'ambiguous confirm')
                    actions[239] = int(a.bits)
            require(239 in actions, 'no valid confirm')
            for slot, row in select.items():
                t['cards_b'][row][0] = 1
                actions[111+row] = ('pick', slot)
            return t, actions
        for a in legal:
            slot, target = a.source_idx, a.target_idx
            if not normal:
                require(a.action_type == types.SINGLE_CARD_SELECT, 'unsupported multi-select')
                if slot not in select and kind == 3:
                    continue  # same public grid group as its first occurrence
                row = select[slot]
                t['cards_b'][row][0] = 1
                action = 111+row
            elif a.action_type == types.END_TURN:
                action = 0
            elif a.action_type == types.CARD:
                if target and not b.hand[slot].requires_target:
                    continue  # native also enumerates irrelevant target slots
                action = 1+7*slot+(1+target_row[target] if b.hand[slot].requires_target else 0)
                t['cards_b'][slot][:2] = [1, 1]
            else:
                require(a.action_type == types.POTION, 'unknown action type')
                if target == 6:
                    continue  # combat discard is masked in the export
                if target and not t['potions'][slot][3]:
                    continue
                t['potions'][slot][2] = 1
                action = 71+7*slot+(1+target_row[target] if t['potions'][slot][3] else 0)
            require(action not in actions and a.is_valid(b), 'invalid or ambiguous action')
            actions[action] = int(a.bits)
        require(actions, 'empty action mask')
        return t, actions


def predict(proc, data, mapping):
    payload = json.dumps([data, sorted(mapping)], separators=(',', ':'), allow_nan=False)
    proc.stdin.write((payload+'\n').encode('ascii'))
    proc.stdin.flush()
    line = proc.stdout.readline(257)
    require(line and len(line) <= 256 and line.endswith(b'\n'), 'invalid worker output')
    action, ms = json.loads(line)
    require(type(action) is int and action in mapping, 'invalid model action')
    require(type(ms) in (int, float) and math.isfinite(ms) and ms >= 0, 'invalid model time')
    return mapping[action], ms


def rollout(rt, root, encoder, proc, token):
    b = root.clone()
    states, frames, actions, picked = [], [], [], []
    calls, elapsed = 0, 0
    while b.outcome == rt.sts.Outcome.UNDECIDED:
        require(calls < LIMIT, 'decision cap')
        data, mapping = encoder.encode(b, picked)
        choice, ms = predict(proc, data, mapping)
        elapsed += ms
        calls += 1
        if isinstance(choice, tuple):
            picked.append(choice[1])
            continue
        picked.clear()
        states.append(encoder.step(b, choice, frames))
        actions.append(choice)
    return dict(schema=SCHEMA, root=token, model='pi3c10', calls=calls, inference_ms=elapsed,
                actions=actions, states=states, frames=fingerprint(frames))


def infer_command(pilot):
    return [sys.executable, '-B', str(Path(__file__).with_name('nn_infer.py')), str(pilot)]


def propose(rt, root, context, pilot, timeout, token):
    require(math.isfinite(timeout) and timeout > 0, 'bad timeout')
    enc = Encoder(rt, Vocabulary(rt, Path(pilot)/'upstream'), context, root)
    command = infer_command(pilot)
    # One watchdog for the entire conversation, including loading and blocked pipe IO.
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.DEVNULL) as proc:
        expired = threading.Event()

        def stop():
            expired.set()
            proc.kill()

        timer = threading.Timer(timeout, stop)
        timer.start()
        try:
            result = rollout(rt, root, enc, proc, token)
            proc.stdin.close()
            require(proc.wait() == 0, 'policy worker failed')
            return result
        finally:
            timer.cancel()
            timer.join()
            if proc.poll() is None:
                proc.kill()
            if expired.is_set():
                raise subprocess.TimeoutExpired(command, timeout)
