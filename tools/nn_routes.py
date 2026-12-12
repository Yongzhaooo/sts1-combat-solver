"""Offline paired Ironclad route experiment. See nn_routes.md before use."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import sys
import time
from types import SimpleNamespace

from nn_combat_pilot import audit, load, require


def fingerprint(obj):
    return hashlib.sha256(json.dumps(obj, sort_keys=True).encode()).hexdigest()


def runtime(path):
    sys.path.insert(0, str(path / 'overlay'))
    from backend import Advisor
    from request_stats import RequestStats
    from sim_patch.parity.adapter import RNG_NAMES
    a = Advisor()
    native = a.native_search.native
    require(Path(native.__file__).resolve().is_relative_to(path), 'wrong native extension')
    return SimpleNamespace(sts=a.search.sts, native=native, live=a.search.native,
                           bridge=a.search.comparator.bridge, stats=RequestStats(a),
                           rng=dict(RNG_NAMES, card='cardRng'))


PILES = (('hand', 'hand'), ('draw', 'draw_pile'), ('discard', 'discard_pile'),
         ('exhaust', 'exhaust_pile'))


def card(c):
    return dict(c, upgrades=c['times_upgraded'], cost=c['cost_for_turn'], base_cost=c['cost'])


def monster_view(m):
    return dict(m, current_hp=m['hp'], move_id=m['next_move'], internal=m['f'],
                move_base_damage=m['intent_base_dmg'])


def game_view(rt, state, seed):
    p = state['player']
    rng = {key: dict(zip(('seed0', 'seed1', 'counter'), state['rng'][name]))
           for key, name in rt.rng.items()}
    monsters = [monster_view(m) for m in state['monsters']]
    combat = dict(player=dict(p, current_hp=p['hp']), monsters=monsters, rngs=rng,
                  energy_per_turn=p['energy_master'], card_draw_per_turn=p['master_hand_size'])
    for src, dest in PILES:
        combat[dest] = [card(state['cards'][i]) for i in p[src]]
    game = dict(seed=seed, floor=state['run']['floor'], gold=p['gold'], ascension_level=20,
                relics=p['relics'], potions=[x or {'id': 'Potion Slot'} for x in p['potions']],
                combat_state=combat)
    return game


def import_root(rt, state, seed, game=None):
    p = state['player']
    if game is None:
        game = game_view(rt, state, seed)
    snap = rt.bridge.build_snapshot(game)
    b = rt.sts.BattleContext.from_snapshot(snap, seed)
    rt.live.import_search_state(b, dict(cards_drawn=len(p['hand']), energy_wasted=0,
                                       relics=[int(x['id']) for x in snap['relics']]))
    verify_state(rt, b, state)
    return b


def same(field, left, right):
    if left != right:
        raise ValueError(f'{field}: {left} vs {right}')


def verify_state(rt, b, state):
    p = state['player']
    same('player', (b.player.cur_hp, b.player.max_hp, b.player.energy, b.player.block),
         (p['hp'], p['max_hp'], p['energy'], p['block']))
    same('enemy', [(m.cur_hp, m.block) for m in b.monsters if m.alive],
         [(m['hp'], m['block']) for m in state['monsters'] if m['hp'] > 0])
    for src, dest in PILES:
        cards = [card(state['cards'][i]) for i in p[src]]
        same(src, [(int(c.id), c.upgrade_count) for c in getattr(b, dest)],
             [(int(rt.bridge.card_snapshot(c)['id']), c['upgrades']) for c in cards])
    empty = 'EMPTY_POTION_SLOT'
    same('potions', list(b.potions), [int(rt.sts.potion_id_from_name(x['id'] if x else empty))
                                     for x in p['potions']])
    same('hand costs', [c.cost_for_turn for c in b.hand],
         [state['cards'][i]['cost_for_turn'] for i in p['hand']])
    verify_rng(rt, b, state)


def verify_rng(rt, b, state):
    for k, v in rt.rng.items():
        r = b.rng_states[k]
        same(k, [r[x] % (1 << 64) for x in ('seed0', 'seed1', 'counter')],
             [x % (1 << 64) for x in state['rng'][v]])


def replay(rt, root, actions):
    b = root.clone()
    steps, used = [], []
    for bits in actions:
        a = rt.sts.SearchAction.from_bits(bits)
        require(b.outcome == rt.sts.Outcome.UNDECIDED and a.is_valid(b), f'invalid replay {bits}')
        if a.action_type == rt.sts.SearchActionType.POTION:
            used.append((int(b.potions[a.source_idx]), int(a.target_idx)))
        rt.native.execute(b, bits)
        steps.append(str(b.state_digest()))
    return dict(hp=b.player.cur_hp, max_hp=b.player.max_hp, gold=b.player.gold,
                outcome=int(b.outcome), potions=list(b.potions), spent=used,
                actions=actions, states=fingerprint(steps), final=str(b.state_digest()))


def full_search(rt, root, state):
    slots = [i for i, x in enumerate(state['player']['potions']) if x]
    rt.stats.calls.clear()
    rt.native.resume()
    tic = time.perf_counter()
    plan = rt.stats.plan(root, 8000, slots, 0, 0, False, False, False)
    ms = (time.perf_counter() - tic)*1000
    call, = rt.stats.calls
    require(plan['outcome'] == 1, 'this experiment compares winning routes only')
    require(not call['overflow'] and not call['memory_capped'], 'incomplete search')
    keys = 'budget slots simulations transitions rounds actions outcome hp value'.split()
    work = {k: call[k] for k in keys}
    work['stages'] = [(x['stage'], x['width'], x['transitions']) for x in call['stages']]
    result = replay(rt, root, [int(x) & 0xffffffff for x in plan['actions']])
    same('plan versus replay', (result['outcome'], result['hp']), (plan['outcome'], plan['hp']))
    same('native victory HP', project(result['hp'], result['max_hp'],
         {x['id'] for x in state['player']['relics']}), plan['post_hp'])
    return dict(work=work, search=result, search_ms=ms)


def cases(root):
    _, groups = audit(root)
    for seed, fights in groups.items():
        for r in sorted(fights, key=lambda x: x['start']):
            key = f"{seed}-{r['start']}"
            d = load(root / f'open{key}.json')
            same('opening', (d['run']['floor'], d['player']['hp'], [m['id'] for m in d['monsters']]),
                 (r['floor'], r['hp'], r['enemies']))
            yield key, r, d


def control(args):
    rt = runtime(args.runtime)
    with args.out.open('x', encoding='utf8') as out:
        for key, row, state in cases(args.pilot):
            root = import_root(rt, state, row['seed'])
            before = root.state_digest()
            result = full_search(rt, root, state)
            same('control root', before, root.state_digest())
            record = dict(key=key, opening=fingerprint(state), digest=str(before), **result)
            print(json.dumps(record), file=out, flush=True)
            print(key, result['work']['simulations'], result['work']['transitions'], flush=True)

def advance(shadow, action):
    require(0 <= action < len(shadow.mask()) and shadow.mask()[action], 'masked engine input')
    shadow.step(action)
    commands = shadow.take_inputs()
    for cmd in commands:
        shadow.replica.act(cmd)
    return commands


def restore(seed, prefix, expected, net):
    from sts_bridge.shadow import Shadow
    s = Shadow(seed, 20, net.cfg['env_config'], 'none', True, False)
    for _, action, _, commands in prefix:
        same('prefix', advance(s, action), commands)
    same('opening hash', fingerprint(s.replica_state()), fingerprint(expected))
    return s


def decode(rt, b, cmd):
    st = rt.sts
    types = st.SearchActionType
    parts = cmd.split()
    require(cmd == 'end' or len(parts) == 3, f'bad command: {cmd}')
    if cmd == 'end':
        a = st.SearchAction(types.END_TURN)
    elif parts[0] in ('play', 'potion'):
        kind = types.CARD if parts[0] == 'play' else types.POTION
        slot = int(parts[1])
        require(parts[2] in ('tn', 't0', 't1', 't2', 't3', 't4'), 'unsupported target')
        target = 0 if parts[2] == 'tn' else int(parts[2][1:])
        if kind == types.CARD:
            require(0 <= slot < len(b.hand), 'bad hand slot')
            require(bool(b.hand[slot].requires_target) == (parts[2] != 'tn'), 'target mismatch')
        else:
            require(0 <= slot < len(b.potions), 'bad potion slot')
        a = st.SearchAction(kind, slot, target)
    elif parts[0] == 'pick':
        require(b.input_state == st.InputState.CARD_SELECT, 'unexpected picker')
        task = rt.live.selection_info(b)['task']
        index = int(parts[2])
        allowed = {'hand': ('EXHAUST_ONE', 'WARCRY', 'DUAL_WIELD'),
                   'grid': ('EXHUME', 'HEADBUTT'), 'choice': ('DISCOVERY',)}
        require(task in allowed.get(parts[1], ()), f'unsupported selection {task}')
        require(0 <= index < 96, 'bad selection index')
        if task == 'DUAL_WIELD':
            eligible = [i for i, c in enumerate(b.hand) if c.type in (st.CardType.ATTACK, st.CardType.POWER)]
            index = eligible[index]
        a = st.SearchAction(types.SINGLE_CARD_SELECT, index)
    else:
        raise ValueError(f'unsupported input {cmd}')
    require(any(x.bits == a.bits for x in st.get_legal_actions(b)), f'not enumerated: {cmd}')
    require(a.is_valid(b), f'invalid native action {cmd}')
    return int(a.bits)


def execute(rt, b, commands, actions):
    for i, cmd in enumerate(commands):
        if b.outcome == rt.sts.Outcome.PLAYER_VICTORY and cmd.startswith('opt '):
            continue  # the engine auto-claims post-combat rewards
        if cmd == 'confirm' and i and commands[i-1].startswith('pick hand '):
            require(b.input_state != rt.sts.InputState.CARD_SELECT, 'pending selection')
            continue
        bits = decode(rt, b, cmd)
        rt.native.execute(b, bits)
        actions.append(bits)


def policy(root):
    os.environ['OPENBLAS_NUM_THREADS'] = '1'
    sys.path[:0] = [str(root/'deps'), str(root/'upstream/python')]
    from sts_bridge.net import Net
    return Net.load(root/'upstream/models/pi3c10')


def project(hp, maximum, relics):
    # VictoryHp.h subset for these Ironclad roots. Validate against both engines.
    require(not {'Mark of the Bloom', 'FaceOfCleric', 'Face of Cleric', 'Black Blood'} & relics,
            'unsupported victory effects')
    amount = 12 if 'Meat on the Bone' in relics and 0 < hp <= maximum // 2 else 0
    if 'Burning Blood' in relics:
        amount += 6
    if 'Magic Flower' in relics:
        amount = amount * 3 // 2
    return min(hp + amount, maximum)


def decisions(shadow, net):
    for _ in range(300):
        obs = shadow.observation()
        kind = int(obs['scalars'][0, net.col['scalars']['decision_kind']])
        require(kind in (1, 2, 3, 4), f'unexpected decision {kind}')
        tic = time.perf_counter()
        action = int(net.greedy(obs, shadow.mask()))
        elapsed = time.perf_counter() - tic
        commands = advance(shadow, action)
        state = shadow.replica_state()
        yield (kind, action, commands, state), elapsed * 1000
        if state['room']['is_battle_over']:
            require(state['player']['hp'] > 0, 'policy died')
            return
    raise ValueError('decision cap')


def generate(shadow, net):
    steps, elapsed = zip(*decisions(shadow, net))
    return list(steps), sum(elapsed)


def translate_step(rt, b, kind, commands, state, actions, relics, final):
    same('decision boundary', b.input_state == rt.sts.InputState.CARD_SELECT, kind != 1)
    execute(rt, b, commands, actions)
    if final:
        require(b.outcome == rt.sts.Outcome.PLAYER_VICTORY, 'no native victory')
        same('post HP', project(b.player.cur_hp, b.player.max_hp, relics), state['player']['hp'])
        same('max HP', b.player.max_hp, state['player']['max_hp'])
    else:
        require(b.outcome == rt.sts.Outcome.UNDECIDED, 'early native terminal')
        if b.input_state == rt.sts.InputState.PLAYER_NORMAL:
            verify_state(rt, b, state)
        else:
            verify_rng(rt, b, state)
            info = rt.live.selection_info(b)
            if info['task'] == 'DISCOVERY':
                ids = state['ui']['card_reward']['reward_group']
                same('choice cards', [int(c) for c in info['generated_cards']],
                     [int(rt.bridge.card_snapshot(card(state['cards'][i]))['id']) for i in ids])


def translate(rt, root, steps, log, relics):
    b = root.clone()
    actions = []
    for i, (kind, _, commands, state) in enumerate(steps):
        log.update(at=i, commands=commands)
        translate_step(rt, b, kind, commands, state, actions, relics, i == len(steps)-1)
    result = replay(rt, root, actions)
    same('final digest', result['final'], str(b.state_digest()))
    return result


def compare_work(control, actual):
    # JSON normalizes tuples and lists. Exclude only elapsed time.
    for field in ('work', 'search'):
        same(field, control[field], json.loads(json.dumps(actual[field])))


def paired(args):
    rt = runtime(args.runtime)
    net = policy(args.pilot)
    controls = [json.loads(line) for line in args.control.read_text(encoding='utf8').splitlines()]
    inputs = list(cases(args.pilot))
    same('control keys', [r['key'] for r in controls], [k for k, _, _ in inputs])
    with args.out.open('x', encoding='utf8') as out:
        for ref, (key, row, state) in zip(controls, inputs):
            root = import_root(rt, state, row['seed'])
            before = root.state_digest()
            same('control input', (ref['digest'], ref['opening']), (str(before), fingerprint(state)))
            trace = load(args.pilot / f"trace{row['seed']}.json")['trace']
            s = restore(row['seed'], trace[:row['start']], state, net)
            steps, elapsed = generate(s, net)
            same('policy actions', [list(x[:3]) for x in steps],
                 [[k, a, cmds] for k, a, _, cmds in trace[row['start']:row['end']]])
            same('engine HP', steps[-1][-1]['player']['hp'], row['after'])
            log = dict(key=key, floor=row['floor'], enemies=row['enemies'], opening=ref['opening'],
                       decisions=len(steps), inference_ms=elapsed, policy_hp=row['after'],
                       policy_actions=[x[1] for x in steps])
            relics = {x['id'] for x in state['player']['relics']}
            try:
                log['candidate'] = translate(rt, root, steps, log, relics)
            except (ValueError, IndexError) as exc:
                log['reject'] = str(exc)
            same('root after candidate', before, root.state_digest())
            # Full native search is mandatory even when the route is rejected.
            actual = full_search(rt, root, state)
            same('root after search', before, root.state_digest())
            compare_work(ref, actual)
            search = actual['search']
            log['search_hp'] = project(search['hp'], search['max_hp'], relics)
            log.update(actual)
            log['digest'] = ref['digest']
            print(json.dumps(log), file=out, flush=True)
            print(key, log.get('reject', 'verified'), log['policy_hp'], log['search_hp'], flush=True)

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('pilot', type=Path)
    parser.add_argument('runtime', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--control', type=Path)
    args = parser.parse_args()
    args.runtime = args.runtime.resolve()
    args.pilot = args.pilot.resolve()
    require(__debug__, 'run without -O for native adapter checks')
    if args.control:
        paired(args)
    else:
        control(args)
