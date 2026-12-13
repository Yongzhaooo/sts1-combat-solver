"""Run the real planner in a process with no Mod backend or live-game adapter."""
from pathlib import Path
import sys

root = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(root / 'overlay'), str(root / 'overlay/build/native'),
                str(root / 'candidates/sts-ironclad-agent/runtime/engine')]
import slaythespire as sts
import overlay_search
from combat_planner import CombatPlanner
from combat_runtime import SearchRuntime

raw = overlay_search.plan
runtime = SearchRuntime(overlay_search)
planner = CombatPlanner(sts, runtime, max_workers=2)
for hero in ('IRONCLAD', 'SILENT', 'DEFECT', 'WATCHER'):
    battle = sts.BattleContext()
    battle.init_encounter(sts.GameContext(getattr(sts.CharacterClass, hero), 123, 0),
                          sts.MonsterEncounter.CULTIST)
    before = battle.state_digest()
    game = dict(act=1, current_hp=battle.player.cur_hp, max_hp=battle.player.max_hp,
                potions=[], relics=[], combat_state=dict(monsters=[dict(id='Cultist')]))
    planner.configure(game, sts.card_id_from_name)
    planner.plan_imported(battle, {'game': game}, 2000)
    assert battle.state_digest() == before and not planner.searching
    plan = planner.branches['no-potion']
    assert plan['actions'] and planner.plan is plan
    for bits in plan['actions']:
        bits &= 0xffffffff
        assert sts.SearchAction.from_bits(bits).is_valid(battle)
        runtime.execute(battle, bits)
    assert int(battle.outcome) == plan['outcome'] == 1 and battle.player.cur_hp == plan['hp']
    print(hero, len(plan['actions']), 'actions, HP', plan['hp'])

try:
    planner.configure(dict(game, solver_discovery_reroll='invalid'), sts.card_id_from_name)
except ValueError as exc:
    assert 'Discovery' in str(exc)
else:
    raise AssertionError('bad configuration accepted')
assert planner.root is None and planner.plan is None and not planner.branches and not planner.branch_info
assert overlay_search.plan is raw
assert not {'backend', 'diagnostics', 'steam.live_search', 'sim_patch.parity.adapter'} & sys.modules.keys()
print('PASS: four headless plans, replay and input immutability without the Mod adapter')
