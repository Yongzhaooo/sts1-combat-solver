"""Single opening adapter shared by the planner and isolated route workers."""
from nn_routes import card, game_view, import_root, monster_view, require, same


def prepare(rt, state, seed):
    from combat_runtime import SearchRuntime
    from combat_planner import CombatPlanner
    from request_stats import RequestStats

    game = game_view(rt, state, seed)
    p = state['player']
    game.update(deck=[card(state['cards'][i]) for i in p['master_deck']],
                act=state['run']['act'], ascension_level=state['run']['ascension'],
                current_hp=p['hp'], max_hp=p['max_hp'],
                solver_auto_context=dict(room=state['room']['class'].split('.')[-1]),
                potions=[dict(x, can_use=x['id'] not in ('Potion Slot', 'FairyPotion'))
                         for x in game['potions']])
    runtime = SearchRuntime(rt.native)
    planner = CombatPlanner(rt.sts, runtime, max_workers=1)
    RequestStats(planner)
    runtime.configure(game, rt.sts.card_id_from_name, planner.interrupt)
    root = import_root(rt, state, seed, game)
    return planner, root, game


def check_stats(rt, entity, powers, owner, names):
    convert = rt.sts.PlayerStatus if owner == 'player' else rt.sts.MonsterStatus
    expected = {int(x['id']): x['amount'] for x in powers}
    for name in names:
        key = getattr(convert, name)
        same(f'{owner}.{name}', entity.get_status(key), expected.get(int(key), 0))


def check_boundary(rt, b, state):
    """Additional shared fields at normal decisions, on top of nn_routes.verify_state."""
    p = state['player']
    same('turn', b.turn+1, state['am']['turn'])
    same('gold', b.player.gold, p['gold'])
    same('free hand', [c.free_to_play_once for c in b.hand],
         [state['cards'][i]['free_to_play_once'] for i in p['hand']])
    powers = [rt.bridge.power_snapshot(x, 'player') for x in p['powers']]
    check_stats(rt, b.player, powers, 'player',
                ('STRENGTH', 'DEXTERITY', 'WEAK', 'VULNERABLE', 'FRAIL', 'ARTIFACT', 'PLATED_ARMOR'))
    alive = [m for m in b.monsters if m.alive]
    enemies = [m for m in state['monsters'] if m['hp'] > 0]
    require(len(alive) == len(enemies), 'enemy count')
    for native, enemy in zip(alive, enemies):
        view = monster_view(enemy)
        view['powers'] = [dict(x, card=card(state['cards'][x['f']['card']]))
                          if x['id'] == 'Stasis' else x for x in enemy['powers']]
        info = rt.bridge.monster_snapshot(view)
        same('enemy id, max HP, move', (int(native.id), native.max_hp, int(native.move_id)),
             (int(info['id']), info['max_hp'], int(info['move'])))
        check_stats(rt, native, info['powers'], 'monster',
                    ('STRENGTH', 'WEAK', 'VULNERABLE', 'ARTIFACT', 'METALLICIZE', 'THORNS'))


def observation(rt, b):
    """Public native decision. Indices are meaningful only within this ordered frame."""
    require(b.outcome == rt.sts.Outcome.UNDECIDED, 'terminal observation')
    player = b.player
    selection = None
    if b.input_state == rt.sts.InputState.CARD_SELECT:
        info = rt.live.selection_info(b)
        selection = dict(task=info['task'])
        if info['task'] == 'DISCOVERY':
            selection['choices'] = [int(x) for x in info['generated_cards']]
    else:
        require(b.input_state == rt.sts.InputState.PLAYER_NORMAL, 'unsupported decision')
    legal = [int(a.bits) for a in rt.sts.get_legal_actions(b)]
    require(legal and len(set(legal)) == len(legal), 'empty or ambiguous action set')
    return dict(schema='native-decision-v1', character=player.character, turn=b.turn+1,
                player=[player.cur_hp, player.max_hp, player.block, player.energy,
                        player.strength, player.dexterity, player.gold],
                hand=[[int(c.id), c.upgrade_count, c.cost_for_turn, c.free_to_play_once]
                      for c in b.hand],
                pile_sizes=[len(b.draw_pile), len(b.discard_pile), len(b.exhaust_pile)],
                enemies=[[i, int(m.id), m.cur_hp, m.max_hp, m.block, int(m.move_id),
                          m.strength, m.weak, m.vulnerable, m.targetable]
                         for i, m in enumerate(b.monsters) if m.alive],
                potions=list(b.potions), selection=selection, legal=legal)
