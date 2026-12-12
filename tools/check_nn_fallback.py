"""Exercise provider failures with real four-character planning and native replay."""
from pathlib import Path
import sys
from unittest.mock import patch

import nn_candidate
from check_nn_candidate import witness
from nn_routes import require, runtime, same


def run(path):
    rt = runtime(path)
    from combat_planner import CombatPlanner
    from combat_runtime import SearchRuntime
    from request_stats import RequestStats

    sts = rt.sts
    for hero in ('IRONCLAD', 'SILENT', 'DEFECT', 'WATCHER'):
        root = sts.BattleContext()
        root.init_encounter(sts.GameContext(getattr(sts.CharacterClass, hero), 123, 20),
                            sts.MonsterEncounter.CULTIST)
        before = root.state_digest()
        game = dict(act=1, ascension_level=20, current_hp=root.player.cur_hp,
                    max_hp=root.player.max_hp, potions=[], relics=[],
                    combat_state=dict(monsters=[dict(id='Cultist')]))

        def configured():
            planner = CombatPlanner(sts, SearchRuntime(rt.native), max_workers=1)
            RequestStats(planner)
            planner.native_search.configure(game, sts.card_id_from_name, planner.interrupt)
            return planner

        planner = configured()
        planner.plan_imported(root, {'game': game}, 8000)
        reference = witness(rt, planner, root)
        controls = [(None, None, 'disabled')]
        if hero == 'IRONCLAD':
            controls.extend([('scorer-v2', 'import os; os._exit(17)', 'exit 17'),
                             ('scorer-v2', 'import time; time.sleep(30)', 'timeout'),
                             ('scorer-v2', 'print("bad")', 'JSONDecodeError'),
                             ('scorer-v2', 'raise ImportError()', 'exit 1')])
        else:
            controls.append(('scorer-v2', None, 'unsupported character'))
        launch = nn_candidate.isolated
        for model, code, expected in controls:
            planner = configured()

            def invoke(command, timeout):
                return launch([sys.executable, '-B', '-c', code], timeout)

            with patch.object(nn_candidate, 'isolated', side_effect=invoke) as worker:
                primary, result = nn_candidate.plan_with_candidate(
                    planner, rt, root, game, 8000, model=model, timeout=.1 if expected == 'timeout' else 5)
                same('worker calls', worker.call_count, int(code is not None))
            require(primary is planner.plan and 'route' not in result, 'provider replaced plan')
            require(expected in result.get('reason', result['status']), f'{hero} {result}')
            same('root', root.state_digest(), before)
            require(reference == witness(rt, planner, root), f'{hero} fallback mismatch')
            print(hero, expected)
    require('sts_bridge.net' not in sys.modules, 'model imported by host')


if __name__ == '__main__':
    require(__debug__, 'run without -O')
    run(Path(sys.argv[1]).resolve())
