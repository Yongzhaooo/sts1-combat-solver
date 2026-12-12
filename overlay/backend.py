"""Game-only combat advisor. JSON lines in/out; native search lives in a killable child."""
from __future__ import annotations

import copy
import functools
import os
import importlib.machinery
import json
import multiprocessing as mp
from pathlib import Path
import queue
import sys
import threading
import time
import traceback

os.environ['PYTHONUTF8'] = '1'
os.environ['PYTHONIOENCODING'] = 'utf-8'
for s in (sys.stdin, sys.stdout, sys.stderr):
    if hasattr(s, 'reconfigure'):
        try:
            s.reconfigure(encoding='utf-8', errors='replace')
        except Exception:
            pass

from recovery import health
from combat_runtime import SearchRuntime
from combat_planner import CombatPlanner, toolbox_selection
from auto_policy import recommend
from solver_search import DEEP_BUDGET, focus_short
from diagnostics import AsyncReports, battle_snapshot, export_run, fault_signature, reply_summary
from runtime_files import OVERLAY_FILES
from search_status import search_timeout, soft_deadline
from worker_policy import worker_limit, background_priority

ROOT = Path(__file__).resolve().parents[1]
REPO = ROOT / 'candidates/sts-ironclad-agent'
sys.path.insert(0, str(REPO))
# Classes the combat engine imports exactly. Adding one also needs its card/relic
# coverage in the engine and the same entry in SolverMod.SUPPORTED.
SUPPORTED_CLASSES = {'IRONCLAD': '战士', 'DEFECT': '机器人', 'THE_SILENT': '静默猎手', 'WATCHER': '观者'}
COVERAGE_MANIFEST = Path(__file__).with_name('coverage_manifest.json')
# Safety net: if cardRandomRng still drifts after card generation, keep executing the planned
# route (later random cards are re-checked) instead of letting LiveSearch silently drop it.
FRAME_RNG = ('/rng/card_random',)
# A Smoke Bomb escape the original battle has not finished playing yet is not a divergence:
# the engine leaves the fight the moment the potion lands while the game still runs the haze
# and reports UNDECIDED. The comparator labels that case with this gap. A predicted kill or
# victory the game does not show is a real divergence and is never excused here.
TERMINAL_PENDING = 'original_combat_continues_after_predicted_terminal'


def unexplained_differences(comparison, tolerated=FRAME_RNG):
    """Differences that mean the simulation is no longer tracking the original battle.

    Only a simulated PLAYER_ESCAPE (Smoke Bomb) still playing out in the game, labelled by the
    TERMINAL_PENDING gap, is dropped here; every other difference stays.
    """
    differences = [d for d in comparison.get('differences', [])
                   if not d.get('path', '').startswith(tolerated)]
    if differences and all(d.get('path') == '/outcome' and d.get('simulator') == 'PLAYER_ESCAPE'
                           for d in differences):
        gaps = comparison.get('gaps') or ()
        if any(g.get('kind') == TERMINAL_PENDING for g in gaps):
            return []
    return differences

# Opt-in audit of every game/simulator state check. The checks themselves are
# silent when they pass, so a run only proves anything if it is written down:
# drop a file named parity-transcript.enable next to backend.log to get one
# JSON line per solve/advance, with the first difference verbatim on failure.
RUNTIME_DIR = Path(os.environ.get('LOCALAPPDATA', str(ROOT))) / 'STS1CombatSolver'
PARITY_FLAG = RUNTIME_DIR / 'parity-transcript.enable'
PARITY_LOG = RUNTIME_DIR / 'parity-transcript.jsonl'


def record_parity(op: str, view: dict, ok: bool, detail: str = '') -> None:
    if not PARITY_FLAG.exists():
        return
    game = view.get('game') or {}
    combat = game.get('combat_state') or {}
    player = combat.get('player') or {}
    line = {'time': round(time.time(), 3), 'op': op, 'ok': ok, 'floor': game.get('floor'),
            'turn': combat.get('turn'), 'hp': player.get('current_hp'),
            'block': player.get('block'), 'energy': player.get('energy'),
            'orbs': [orb.get('id') for orb in player.get('orbs') or []],
            'monsters': [(m.get('id'), m.get('current_hp')) for m in combat.get('monsters') or []]}
    if detail:
        line['detail'] = detail[:600]
    try:
        # A new run starts on the first floor: keep one file per run, not per machine.
        mode = 'w' if op == 'solve' and (game.get('floor') or 1) <= 1 else 'a'
        RUNTIME_DIR.mkdir(parents=True, exist_ok=True)
        with PARITY_LOG.open(mode, encoding='utf-8') as handle:
            handle.write(json.dumps(line, ensure_ascii=False) + '\n')
    except OSError:
        pass


def start_selection(comparator, view):
    from steam.selection_import import queued_actions, start_selection as original_selection
    # These RelicStats callbacks only measure hand size before/after a draw.
    # Preserve the actual draw actions and reject any other unknown mod action.
    stats_only = {'relicstats.actions.PreCardDrawAction',
                  'relicstats.actions.CardDrawFollowupAction'}
    actions = [a for a in queued_actions(view) if a.get('class_full') not in stats_only]
    filtered = []
    for action in actions:
        if action.get('class_full') == 'com.megacrit.cardcrawl.actions.common.SetDontTriggerAction':
            card = action.get('card', {})
            matches = [c for c in view['game']['combat_state']['hand']
                       if card.get('uuid') and c.get('uuid') == card['uuid']]
            # Doubt.triggerWhenDrawn queues a false reset. Only discard an
            # observed same-value write on its uniquely identified current card.
            if (view['game']['combat_state']['turn'] != 1
                    or action.get('trigger') is not False or card.get('id') != 'Doubt'
                    or card.get('dont_trigger_on_use') is not False or len(matches) != 1
                    or matches[0].get('id') != 'Doubt'
                    or matches[0].get('dont_trigger_on_use') is not False):
                raise ValueError('SetDontTriggerAction is not an observed same-value Doubt reset')
            continue
        filtered.append(action)
    actions = filtered
    for action in actions:
        # Undo the Spire replaces RedSkull$1 with this equivalent named callback.
        # Match its full identity; unrelated mod actions must still be rejected.
        if action.get('class_full') == 'undobutton.patches.TemporaryActionsPatches$RedSkullAction':
            if not any(r['id'] == 'Red Skull' for r in view['game']['relics']):
                raise ValueError('queued RedSkullAction requires Red Skull relic')
            action.update({'class': '', 'class_full': 'com.megacrit.cardcrawl.relics.RedSkull$1',
                           'this$0': 'Red Skull'})
    # The audit indices belong to the queue before filtering. Class names have
    # already been recovered from that queue where possible.
    parity = view.get('parity', {})
    raw_state = {**parity.get('raw_state', {}), 'actions': []}
    adapted = {**view, 'live_run': {**view['live_run'], 'pending_actions': actions},
               'parity': {**parity, 'raw_state': raw_state}}
    return original_selection(comparator, adapted)


class UnsupportedCombat(ValueError):
    """The combat holds items the simulator does not implement; reported as a limitation."""

    def __init__(self, items):
        super().__init__('战斗中有模拟器尚未实现的内容，不开始搜索：'
                         + '、'.join(f'{name}（{key}）' for key, name in items))
        self.items = [key for key, _ in items]


def _norm(value):
    return ''.join(ch for ch in str(value).lower() if ch.isalnum())


@functools.lru_cache(maxsize=1)
def coverage_manifest():
    return json.loads(COVERAGE_MANIFEST.read_text(encoding='utf-8'))


def coverage_gaps(game, manifest=None):
    """(id, display name) of every card and class relic in the combat that the coverage manifest lists as missing."""
    manifest = manifest or coverage_manifest()
    missing = {kind: {_norm(key) for key in manifest[kind]} for kind in ('missing_cards', 'missing_relics')}
    combat = game.get('combat_state', {})
    found = {}
    for pile in ('hand', 'draw_pile', 'discard_pile', 'exhaust_pile', 'limbo'):
        for card in combat.get(pile, ()):
            if _norm(card.get('id')) in missing['missing_cards']:
                found.setdefault(card['id'], card.get('name') or card['id'])
    for relic in game.get('relics', ()):
        if _norm(relic.get('id')) in missing['missing_relics']:
            found.setdefault(relic['id'], relic.get('name') or relic['id'])
    return list(found.items())


def view_from_state(state):
    from steam.rng_contract import validate, COMBAT_STREAMS
    game = state.get('game_state', {})
    if (not state.get('in_game') or game.get('class') not in SUPPORTED_CLASSES
            or game.get('room_phase') != 'COMBAT'
            or game.get('screen_type') not in ('NONE', 'HAND_SELECT', 'GRID', 'CARD_REWARD')):
        raise ValueError('仅支持' + '、'.join(SUPPORTED_CLASSES.values())
                         + '的战斗阶段；选奖励牌、路线和商店由你操作。')
    gaps = coverage_gaps(game)
    if gaps:
        raise UnsupportedCombat(gaps)
    if not state.get('ready_for_command'):
        raise ValueError('游戏动画尚未结算，请稍候。')
    # CommunicationMod's canUse(player, null) flag does not guarantee a target.
    # A half-dead Awakened One is still in combat but cannot be attacked.
    combat = game.get('combat_state', {})
    monsters = combat.get('monsters', [])
    if monsters and not any(m['current_hp'] > 0 and not m['is_gone']
                            and not m['half_dead'] for m in monsters):
        game = copy.deepcopy(game)
        for card in game['combat_state']['hand']:
            if card.get('has_target') and 'is_playable' in card:
                card['is_playable'] = False
    view = {'game': game, 'available_commands': state['available_commands']}
    if 'solver_selection' in game:
        view['live_run'] = game['solver_selection']
    errors = validate(view)  # Production export; no invented independent oracle evidence.
    if errors:
        raise ValueError('随机状态导出不完整：' + repr(errors[:2]))
    streams = game['full_rng_state']['streams']
    view['rng'] = {name: {k: int(streams[name][k]) for k in ('seed0', 'seed1', 'counter')}
                   for name in COMBAT_STREAMS.values()}
    # The map-level card stream, when the export has it; Foreign Influence picks with it.
    if streams['cardRng'].get('initialized'):
        view['rng']['cardRng'] = {k: int(streams['cardRng'][k]) for k in ('seed0', 'seed1', 'counter')}
    return view


class Advisor(CombatPlanner):
    def __init__(self):
        from steam.live_search import LiveSearch
        self.search = LiveSearch(REPO / 'runtime', REPO, simulations=8000, boss_multiplier=4.)
        self.stats = None
        self.pending = None
        sys.path.insert(0, str(Path(__file__).parent / 'build/native'))
        import overlay_search
        super().__init__(self.search.sts, SearchRuntime(overlay_search), worker_limit())

    def input_fingerprint(self):
        return self.search.comparator.clone_fingerprint(self.search.battle)

    def plan_ready(self, view):
        from sim_patch.parity.adapter import ActionMapper
        s = self.search
        s.actions.extend(self.plan['actions'])
        s.mapper = ActionMapper(s.comparator, s.battle, view)

    def solve(self, view, budget):
        self.phase('导入战斗状态')
        s = self.search
        bridge = s.comparator.bridge

        def resolve_card(card):
            key = bridge.CARD_ALIASES.get(card, bridge.enum_key(card))
            return s.sts.CardId(s.sts.card_id_from_name(key))

        self.native_search.configure(view['game'], resolve_card, self.interrupt)
        s.actions.clear()
        s.pending_multi = None
        # A rejected import must leave no selectable route from the previous fight.
        self.reset_plans()
        # Validate the original signed Java seed first. Only the native importer
        # needs uint64 representation; keep the authoritative RNG envelope intact.
        import_view = {**view, 'game': {**view['game'],
                       'seed': int(view['game']['seed']) % (1 << 64)}}
        # A search needs the channel counts once Thunder Strike or Blizzard can read them.
        s.comparator.bridge.require_channel_counts(import_view['game'])
        s.battle = s.comparator.import_battle(import_view, require_search_state=True)
        if view['game']['screen_type'] != 'NONE':
            if 'live_run' not in view:
                raise ValueError('缺少战斗选牌动作导出，请重启游戏加载新版模组。')
            # Battle-start and mid-turn pickers alike are searched from the picker state.
            s.native.import_start_selection(s.battle, start_selection(s.comparator, view))
        self.phase('核对游戏与模拟状态')
        comparison = s.comparator.compare_battle(view, s.battle)
        if comparison['differences']:
            raise ValueError('模拟器无法精确导入当前状态：' + repr(comparison['differences'][:2]))
        self.plan_imported(s.battle, view, budget)

    def choose(self, view, branch_id):
        from sim_patch.parity.adapter import ActionMapper
        if branch_id not in self.branches:
            raise ValueError('所选药水路线不可用')
        comparison = self.search.comparator.compare_battle(view, self.root)
        if comparison['differences']:
            raise ValueError('局面已经变化，请重新计算药水路线。')
        self.selected_branch = branch_id
        self.plan = self.branches[branch_id]
        s = self.search
        s.battle = self.root.clone()
        s.actions.clear()
        s.actions.extend(self.plan['actions'])
        s.pending_multi = None
        s.mapper = ActionMapper(s.comparator, s.battle, view)

    def advance(self, view, budget):
        self.native_search.configure_tiers(view['game'])
        # Same acceptance logic as LiveSearch, with production RNG validation in
        # view_from_state instead of the independent test-oracle requirement.
        s, action = self.search, self.pending
        if s.battle is None:
            raise ValueError('没有可继续执行的路线，请重新计算。')
        # action is None after a pure confirmation; the plan may already be empty then.
        if not s.actions and action is not None:
            raise ValueError('没有可继续执行的路线')
        if action is None:
            if s.pending_multi is not None:
                if s.multi_picker_open(view):
                    return
                if s.pending_multi['remaining']:
                    raise ValueError('战斗选牌提前关闭')
                action = s.pending_multi['action']
            else:
                comparison = s._compare(view, FRAME_RNG)
                diffs = unexplained_differences(comparison)
                if diffs:
                    raise ValueError('确认选牌后状态偏离预测：' + repr(diffs[:4]))
                if s.battle.outcome != s.sts.Outcome.UNDECIDED:
                    # The fight is already decided for the simulation; the game is
                    # only playing it out, so there is nothing left to execute.
                    s.actions.clear()
                    s.pending_multi = None
                return
        if (int(action.bits) & 0xffffffff) != (s.actions[0] & 0xffffffff):
            raise ValueError('执行动作与路线不一致')
        self.native_search.execute(s.battle,int(action.bits))
        s.actions.popleft()
        s.pending_multi = None
        comparison = s._compare(view, FRAME_RNG)
        diffs = unexplained_differences(comparison)
        if diffs:
            raise ValueError('实际状态偏离预测；已停止执行。' + repr(diffs[:2]))
        if s.battle.outcome != s.sts.Outcome.UNDECIDED:
            # Only a Smoke Bomb escape reaches here (any other predicted terminal raised
            # above). Drop the rest of the plan; the game reports combat_end on its own.
            s.actions.clear()
            s.pending_multi = None
            return
        if s.battle.input_state == s.sts.InputState.CARD_SELECT:
            # Toolbox can generate a card and immediately open Gambling Chip,
            # with no normal-play frame in which LiveSearch refreshes identities.
            # Only bind observed cards after the complete state comparison passes.
            s.mapper.refresh(s.battle, view)

    def result(self, view):
        s = self.search
        # A final hand selection resolves natively but the Java picker still needs its confirm.
        if not s.actions and not s.confirmation(view):
            return {'status': 'complete', 'message': '当前路线已执行完毕。'}
        # next_action prepares the first multi-select click and mutates its
        # transport queue. That preparation has not yet executed in the game.
        branch_current = len(s.actions) == len(self.plan['actions']) and s.pending_multi is None
        self.pending, command = s.next_action(view)
        if command.split()[0] not in ('play', 'end', 'potion', 'choose', 'confirm', 'skip'):
            raise ValueError('拒绝非战斗命令')
        replay = s.battle.clone()
        route = []
        game = view['game']
        cards = list(game.get('deck', []))
        for pile in ('hand', 'draw_pile', 'discard_pile', 'exhaust_pile'):
            cards.extend(game['combat_state'][pile])
        names = {s.comparator.bridge.CARD_ALIASES.get(c['id'], s.comparator.bridge.enum_key(c['id'])):
                 c.get('name', c['id']) for c in cards}
        monsters = {int(s.comparator.bridge.monster_snapshot(m)['id']): m.get('name', m['id'])
                    for m in game['combat_state']['monsters'] if not m.get('is_gone')}
        for bits in s.actions:
            a = s.sts.SearchAction.from_bits(bits & 0xffffffff)
            if not a.is_valid(replay):
                raise ValueError('路线回放出现非法动作')
            row = {'turn': int(replay.turn) + 1, 'text': a.desc(replay)}
            if a.action_type == s.sts.SearchActionType.CARD:
                card = replay.hand[int(a.source_idx)]
                row.update(kind='card', card=card.id.name, upgrades=int(card.upgrade_count))
                row['label'] = names.get(card.id.name, card.id.name)
                if card.upgrade_count and not row['label'].endswith('+'):
                    row['label'] += '+'
                if card.requires_target:
                    target = int(replay.monsters[int(a.target_idx)].id)
                    row['label'] += ' → ' + monsters.get(target, '敌人 ' + str(int(a.target_idx)+1))
            elif a.action_type == s.sts.SearchActionType.END_TURN:
                row.update(kind='end', text='结束回合')
            elif a.action_type == s.sts.SearchActionType.POTION:
                row.update(kind='potion', text='药水：' + a.desc(replay))
                slot = int(a.source_idx)
                original = game['potions'][slot]
                row['label'] = '使用 ' + (original.get('name', '药水')
                    if replay.potions[slot] == self.root.potions[slot] and original['id'] != 'Potion Slot'
                    else a.desc(replay))
            else:
                row.update(kind='select', text='选牌：' + a.desc(replay))
                if (a.action_type == s.sts.SearchActionType.SINGLE_CARD_SELECT
                        and s.native.selection_info(replay)['task'] == 'HEADBUTT'):
                    card = replay.discard_pile[int(a.select_idx)]
                    row['label'] = '弃牌置顶：' + names.get(card.id.name, card.id.name)
            before_gold = int(replay.player.gold)
            before_max_hp = int(replay.player.max_hp)
            before_revives = self.native_search.revival_inventory(replay)
            self.native_search.execute(replay,int(a.bits))
            after_revives = self.native_search.revival_inventory(replay)
            spent_revives = []
            if after_revives[0] < before_revives[0]:
                spent_revives.append('消耗蜥蜴尾巴')
            if after_revives[1] < before_revives[1]:
                spent_revives.append(f'消耗小精灵×{before_revives[1]-after_revives[1]}')
            if spent_revives:
                row['label'] = '【' + '；'.join(spent_revives) + '】' + row.get('label', row['text'])
            benefit = None
            if row.get('card') == 'HAND_OF_GREED' and int(replay.player.gold) > before_gold:
                benefit = f"打钱 +{int(replay.player.gold) - before_gold}金"
            elif row.get('card') == 'FEED' and int(replay.player.max_hp) > before_max_hp:
                benefit = f"狂宴 +{int(replay.player.max_hp) - before_max_hp}生命上限"
            if benefit:
                row['finisher'] = benefit
                row['label'] = f"【{benefit}】" + row['label']
            route.append(row)
            if len(route) >= 160:
                break  # ponytail: cap displayed rows; full executable plan is retained.
        won = int(self.plan['outcome']) == int(s.sts.Outcome.PLAYER_VICTORY)
        healing = health(self.plan, self.root_game, won)
        return {'status': 'ready', 'command': command, 'route': route,
                **healing,
                'outcome': int(self.plan['outcome']),
                'won': won,
                'focus': self.plan.get('focus', 0),
                'boss_fast_finish': self.plan.get('boss_fast_finish', False),
                'smoke_policy': self.plan.get('smoke_policy', False),
                'smoke_opening': self.smoke_opening,
                'seconds': self.plan['seconds'], 'simulations': self.plan['simulations'],
                'remaining': len(s.actions), 'branch': self.selected_branch,
                'branches': self.branch_info,
                'auto_recommendation': recommend(self.root_game, self.branch_info),
                'branch_current': branch_current,
                'manual_choice': self.manual_choice,
                'needs_confirmation': self.manual_choice or (self.selected_branch == 'no-potion'
                    and any(b['id'] != 'no-potion' and b['available'] for b in self.branch_info)
                    and (toolbox_selection(view['game'])
                         or self.plan['outcome'] != int(s.sts.Outcome.PLAYER_VICTORY)
                         or healing['loss'] > 0
                         or focus_short(self.root_game, self.plan)
                         or any(b['available'] and b.get('potion_gain', 0) > 0
                                for b in self.branch_info)))}

    def phase(self, name):
        if self.stats:
            self.stats.phase(name)
        super().phase(name)

    def handle(self, request):
        if self.stats:
            return self.stats.handle(request, self._handle)
        return self._handle(request)

    def _handle(self, request):
        self.max_workers = worker_limit(request.get('search_workers', 0))
        view = view_from_state(request['state'])
        budget = request.get('budget', 8000)
        if type(budget) is not int or budget not in (2000, 8000, DEEP_BUDGET):
            raise ValueError('无效搜索预算')
        op = request['op']
        try:
            if op == 'solve':
                self.solve(view, budget)
            elif op == 'advance':
                self.advance(view, budget)
            elif op == 'choose':
                self.choose(view, request.get('branch'))
            else:
                raise ValueError('未知操作')
        except Exception as error:
            record_parity(op, view, False, '%s | %s' % (fault_signature(error), error))
            raise
        record_parity(op, view, True)
        if self.stats:
            self.stats.phase('生成路线与推荐')
        return self.result(view)


def report_progress(advisor, connection, request, stop, send_lock):
    """Stream search counters to the panel while a solve runs (opt-in per request)."""
    while not stop.wait(.25):
        rows = advisor.progress()
        if rows:
            with send_lock:
                connection.send({'id': request['id'], 'status': 'progress', 'branches': rows})


def worker(connection, interrupt):
    priority = background_priority()
    for s in (sys.stdin, sys.stdout, sys.stderr):
        if hasattr(s, 'reconfigure'):
            try:
                s.reconfigure(encoding='utf-8', errors='replace')
            except Exception:
                pass
    last_error_key = None
    suppressed_count = 0

    def flush_suppressed():
        nonlocal suppressed_count, last_error_key
        if suppressed_count > 0:
            now_str = time.strftime('%Y-%m-%d %H:%M:%S')
            sys.stderr.write(f"[{now_str}] (suppressed {suppressed_count} identical errors)\n")
            sys.stderr.flush()
            suppressed_count = 0

    try:
        init_started = time.monotonic()
        advisor = Advisor()
        if os.environ.get('STS_SOLVER_STATS') and hasattr(advisor.native_search, '_start_profile'):
            from request_stats import RequestStats
            RequestStats(advisor, os.environ['STS_SOLVER_STATS'])
        init_seconds = time.monotonic() - init_started
        send_lock = threading.Lock()
        while True:
            request = connection.recv()
            request_started = time.monotonic()
            timings = []
            phase_started = request_started
            phase_name = None
            def phase(name):
                nonlocal phase_started, phase_name
                now = time.monotonic()
                if phase_name is not None:
                    timings.append({'phase': phase_name, 'seconds': round(now-phase_started, 3)})
                phase_name, phase_started = name, now
                if request.get('progress'):
                    with send_lock:
                        connection.send({'id': request['id'], 'status': 'progress',
                                         'phase': name, 'worker_init_seconds': round(init_seconds, 3)})
            advisor.on_phase = phase
            phase('校验请求与随机状态')
            advisor.interrupt = interrupt      # cleared by the parent before it forwards each request
            stop = threading.Event()
            reporter = None
            def watch_interrupt():
                if interrupt.wait() and not stop.is_set():
                    advisor.native_search.cancel()
            watcher = threading.Thread(target=watch_interrupt, daemon=True)
            watcher.start()
            if request.get('progress') and request.get('op') == 'solve':
                reporter = threading.Thread(target=report_progress, daemon=True,
                                            args=(advisor, connection, request, stop, send_lock))
                reporter.start()
            try:
                result = advisor.handle(request)
                result['search_workers'] = advisor.max_workers
                result['search_priority'] = priority
                if request['op'] in ('solve', 'choose'):
                    result['_plan'] = advisor.plan
                flush_suppressed()
                last_error_key = None
            except Exception as error:
                tb_str = traceback.format_exc()
                req_id = request.get('id', '?')
                state = request.get('state') or {}
                game = state.get('game_state') or {}
                seed = game.get('seed') or request.get('seed') or 'NO_SEED'
                floor = game.get('floor')
                floor_str = f"F:{floor}" if floor is not None else "F:?"
                sig = fault_signature(str(error), tb_str)
                now_str = time.strftime('%Y-%m-%d %H:%M:%S')
                err_msg = str(error)
                dedup_key = (str(seed), str(floor), sig, err_msg)

                if dedup_key == last_error_key:
                    suppressed_count += 1
                else:
                    flush_suppressed()
                    last_error_key = dedup_key
                    # Structured single line: [YYYY-MM-DD HH:MM:SS] [Seed] [F:楼层] [REQ:ID] [SIG:签名] 错误描述
                    sys.stderr.write(f"[{now_str}] [{seed}] [{floor_str}] [REQ:{req_id}] [SIG:{sig}] {err_msg}\n")
                    compact_trace = ''.join(traceback.format_exception(type(error), error, error.__traceback__))
                    sys.stderr.write(compact_trace)
                    sys.stderr.flush()

                result = {'status': 'error', 'message': err_msg, 'traceback': tb_str}
                if isinstance(error, UnsupportedCombat):
                    result['limitation'] = error.items
            finally:
                was_interrupted = interrupt.is_set()
                stop.set()
                interrupt.set()
                watcher.join()
                if reporter:
                    reporter.join()  # No progress message may follow the final reply.
            result['interrupted'] = result.get('status') == 'ready' and was_interrupted
            timings.append({'phase': phase_name, 'seconds': round(time.monotonic()-phase_started, 3)})
            result['timings'] = timings
            result['worker_init_seconds'] = round(init_seconds, 3)
            result['worker_seconds'] = round(time.monotonic()-request_started, 3)
            connection.send({'id': request['id'], **result})
    except EOFError:
        pass
    except Exception:
        flush_suppressed()
        now_str = time.strftime('%Y-%m-%d %H:%M:%S')
        sys.stderr.write(f"[{now_str}] [NO_SEED] [F:?] [REQ:?] [SIG:worker_exit] 工作进程异常崩溃\n")
        traceback.print_exc(file=sys.stderr)
        sys.stderr.flush()
    finally:
        flush_suppressed()


def worker_version():
    """Detect a replaced build without hashing it on every frame or losing warm workers."""
    here = Path(__file__).resolve().parent
    paths = [here / name for name in OVERLAY_FILES]
    paths.extend(here / 'build/native' / ('overlay_search'+suffix)
                 for suffix in importlib.machinery.EXTENSION_SUFFIXES
                 if (here / 'build/native' / ('overlay_search'+suffix)).exists())
    return tuple((str(path), path.stat().st_ino, path.stat().st_mtime_ns,
                  path.stat().st_size) for path in paths)


def start_worker(process):
    if sys.platform != 'win32':
        process.start()
        return
    # CPython bpo-34780: a child inheriting stdin while another thread reads
    # that pipe can block before Python initialization. Workers use Pipe, not
    # stdin. Change only the Win32 startup handle; our sys.stdin keeps its fd.
    import ctypes
    import msvcrt
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.GetStdHandle.argtypes = [ctypes.c_ulong]
    kernel.GetStdHandle.restype = ctypes.c_void_p
    kernel.SetStdHandle.argtypes = [ctypes.c_ulong, ctypes.c_void_p]
    kernel.SetStdHandle.restype = ctypes.c_int
    previous = kernel.GetStdHandle(-10)  # STD_INPUT_HANDLE
    with open(os.devnull, 'rb') as null:
        if not kernel.SetStdHandle(-10, msvcrt.get_osfhandle(null.fileno())):
            raise ctypes.WinError(ctypes.get_last_error())
        try:
            process.start()
        finally:
            if not kernel.SetStdHandle(-10, previous):
                raise ctypes.WinError(ctypes.get_last_error())


ALLOWED_DIAGNOSTIC_EVENTS = {
    'outside',
    'execute',
    'potion_reward_execute',
    'potion_reward_complete',
    'error',
    'state_changed',
    'combat_end',
    'recalculate',
}


def serve(runs_dir=None):
    inbox = queue.Queue()
    data_dir = Path(os.environ.get('STS_SOLVER_DATA', Path(__file__).parent/'runtime'))
    runs_dir = Path(runs_dir or data_dir/'runs')
    reports = AsyncReports(runs_dir)
    error_log = data_dir/'backend.log'
    run_log = [True]  # The panel switch; the per-seed record is on by default.

    def note(*args):
        if run_log[0]:
            reports.run(*args)

    def stderr_since(offset):
        if not error_log.exists():
            return ''
        with error_log.open('rb') as stream:
            stream.seek(offset)
            return stream.read().decode('utf-8', errors='replace')

    def read():
        try:
            for line in sys.stdin:
                inbox.put(json.loads(line))
        finally:
            inbox.put(None)

    threading.Thread(target=read, daemon=True).start()
    process = connection = active = interrupt = None
    last_solve_ready = None
    deadline_cut = False
    loaded_version = None
    ctx = mp.get_context('spawn')

    def stop():
        nonlocal process, connection, active, interrupt
        if process:
            if process.is_alive():
                process.terminate()
            process.join(2)
            if process.is_alive():
                process.kill()
                process.join()
        if connection:
            connection.close()
        process = connection = active = interrupt = None

    def emit(value, state=None):
        value = {k: v for k, v in value.items() if k != '_plan'}
        if value.get('status') == 'error':
            tail = '\n'.join((value.get('stderr') or '').strip().splitlines()[-30:])
            note('fault', {'id': value.get('id'), 'message': value.get('message'), 'stderr': tail,
                                  'exitcode': value.get('exitcode'), 'traceback': value.get('traceback'),
                                  'sig': fault_signature(value.get('message'), tail), 'frame': state}, state)
        elif value.get('status') not in ('progress',):
            note('reply', reply_summary(value), state)
        print(json.dumps(value, ensure_ascii=False), flush=True)

    def start():
        nonlocal process, connection, loaded_version, interrupt
        if process is None:
            loaded_version = worker_version()
            connection, child = ctx.Pipe()
            interrupt = ctx.Event()
            process = ctx.Process(target=worker, args=(child, interrupt), daemon=True)
            start_worker(process)
            child.close()

    try:
        # Warm worker: engine import happens before the first fight, not during it.
        start()
        while True:
            try:
                request = inbox.get(timeout=.03)
            except queue.Empty:
                request = 'poll'
            if request is None:
                break
            if request != 'poll':
                if request.get('op') == 'run_log':
                    run_log[0] = bool(request.get('enabled'))
                    continue
                if request.get('op') == 'export_run':
                    try:
                        reports.flush()
                        seed = request.get('seed') or reports.runs_seed()
                        target = export_run(runs_dir, seed, request['directory'], request.get('metadata'),
                                            request.get('recent_battles'), request.get('shop_history'))
                        answer = {'status': 'debug_run_export', 'file': target.name, 'directory': str(target.parent)}
                    except Exception as failure:
                        answer = {'status': 'debug_error', 'message': str(failure)}
                    print(json.dumps(answer, ensure_ascii=False), flush=True)
                    continue
                if request.get('op') == 'diagnostic':
                    ev = request.get('event')
                    if ev not in ALLOWED_DIAGNOSTIC_EVENTS:
                        continue
                    keep = ev in ('error', 'state_changed')
                    note('diag', {k: request[k] for k in ('event', 'message', 'floor')
                                         if k in request}, request.get('state') if keep else None,
                                request.get('seed'))
                    continue
                note('request', {k: request[k] for k in ('id', 'op', 'budget') if k in request},
                            request.get('state'))  # UI event, no worker mutation or reply/active-ID change.
                if request.get('op') == 'cancel':
                    if active and active[4] == 'solve':
                        interrupt.set()
                        active = (*active[:4], active[4], request['id'], active[6])
                    else:
                        # Executing or idle work has no partial search to retain.
                        if active:
                            stop()
                            start()
                        if not active and last_solve_ready is not None:
                            emit({**last_solve_ready, 'id': request['id'], 'interrupted': True})
                        else:
                            emit({'id': request['id'], 'status': 'cancelled'})
                    continue
                last_solve_ready = None
                received_at = time.monotonic()
                if request.get('progress'):
                    emit({'id': request['id'], 'status': 'progress', 'phase': '后台已接收，准备工作进程',
                          'timeout_seconds': search_timeout(request.get('budget', 0))}, request.get('state'))
                if active:
                    stop()
                if request.get('op') == 'solve' and worker_version() != loaded_version:
                    stop()  # A plan starts against one build; never switch midway through it.
                start()
                if request.get('progress'):
                    emit({'id': request['id'], 'status': 'progress', 'phase': '等待工作进程（启动或加载引擎）'}, request.get('state'))
                log_offset = error_log.stat().st_size if error_log.exists() else 0
                if not process.is_alive():
                    stop()
                    start()
                # Cleared here, before forwarding: a cancel that arrives while the worker is still picking up this request must survive.
                interrupt.clear()
                try:
                    connection.send(request)
                except (BrokenPipeError, OSError):
                    stop()
                    start()
                    connection.send(request)
                timeout_limit = search_timeout(request.get('budget', 0))
                deadline_cut = False
                active = (request['id'], received_at, request.get('state'), log_offset, request.get('op'), None, timeout_limit)
            while active and connection.poll():
                completed_active = active
                active_state = active[2]
                log_offset = active[3]
                try:
                    result = connection.recv()
                except EOFError:
                    result = {'id': active[0], 'status': 'error', 'message': '求解进程意外退出；请重新计算。',
                              'exitcode': process.exitcode}
                    stop()
                if result.get('status') != 'progress':
                    result['backend_seconds'] = round(time.monotonic()-completed_active[1], 3)
                    if completed_active[5] is not None:
                        result['id'] = completed_active[5]
                        if result.get('status') == 'ready':
                            result['interrupted'] = True
                    if deadline_cut and result.get('status') == 'ready':
                        result['interrupted'] = result['deadline'] = True
                    if completed_active[4] == 'solve' and result.get('status') == 'ready':
                        last_solve_ready = result
                    active = None
                if result.get('status') == 'error':
                    result['stderr'] = stderr_since(log_offset)
                emit(result, active_state)
            if (active and active[4] == 'solve' and not deadline_cut
                    and time.monotonic() - active[1] > soft_deadline(active[6])):
                # Same path as a player cancel: the worker returns its best plan so far; the hard kill below stays as the fallback.
                deadline_cut = True
                interrupt.set()
            if active and (not process.is_alive() or time.monotonic() - active[1] > active[6]):
                request_id = active[0]
                active_state = active[2]
                exitcode = process.exitcode
                log_offset = active[3]
                stop()
                emit({'id': request_id, 'status': 'error', 'message': '搜索超时，请手动接管当前战斗并选择路线（或在设置中降低预算）。',
                      'exitcode': exitcode, 'stderr': stderr_since(log_offset)}, active_state)
    finally:
        stop()
        reports.close()


if __name__ == '__main__':
    serve()
