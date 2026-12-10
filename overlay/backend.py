"""Game-only combat advisor. JSON lines in/out; native search lives in a killable child."""
from __future__ import annotations

import copy
from datetime import datetime
import functools
import os
import importlib.machinery
import itertools
from concurrent.futures import ThreadPoolExecutor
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

from recovery import health, future_recovery, incense_targets, carry_weight
from diagnostics import AsyncReports, battle_snapshot, export_run, fault_signature, reply_summary
from auto_policy import recommend, smoke_opening, smoke_probe_keeps, smoke_threshold
from solver_search import (DEEP_BUDGET, add_follow_ups, boss_fast_plan, clean_no_potion, finalize_plan, first_stage,
                           focus_short, focus_target, potion_margin_close, research_gate, research_line, search_plan,
                           stop_after_no_potion)
from runtime_files import OVERLAY_FILES
import heart_sim
from search_status import search_timeout, soft_deadline
from worker_policy import worker_limit, background_priority

ROOT = Path(__file__).resolve().parents[1]
REPO = ROOT / 'candidates/sts-ironclad-agent'
sys.path.insert(0, str(REPO))
# Classes the combat engine imports exactly. Adding one also needs its card/relic
# coverage in the engine and the same entry in SolverMod.SUPPORTED.
SUPPORTED_CLASSES = {'IRONCLAD': '战士', 'DEFECT': '机器人', 'THE_SILENT': '静默猎手', 'WATCHER': '观者'}
COVERAGE_MANIFEST = Path(__file__).with_name('coverage_manifest.json')
# A Heart win longer than this many actions is searched again at the deep budget, past the loop macro shortcut, and the
# shorter win is kept: any Heart win ends the run, and hundreds of plays are a poor watch (user, 2026-10-24).
LONG_HEART_ACTIONS = 150
# After a Boss the next act heals (boss_heal): bottles are searched only past this loss or without a win.
BOSS_HEAL_POTION_LOSS = 50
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


def heart_fight(game):
    return any(m['id'] == 'CorruptHeart' for m in game['combat_state']['monsters'])


def generated_potions(game, slots, budget):
    """Deep plans may drink bottles made in combat; a branch drinking an Entropic Brew may at any budget, since the brew
    is worth only what it makes (F16 Slime Boss 2026-10-24: Elixir then Brew kept 27 HP at 8k without the new bottles,
    36 with them)."""
    return budget >= DEEP_BUDGET or any(game['potions'][slot]['id'] == 'EntropicBrew' for slot in slots)


def toolbox_selection(game):
    return (game.get('screen_type') == 'CARD_REWARD'
            and game.get('solver_selection', {}).get('current_action', {}).get('class') == 'ChooseOneColorless')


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


def heart_view(state):
    """The outside-combat game state of a heart_sim request, dressed as the Heart fight it will start: the search settings
    (solve's helpers) read the act, room and monsters from it. The player's own data is kept as sent."""
    game = state.get('game_state') if isinstance(state, dict) else None
    if not isinstance(game, dict) or not state.get('in_game'):
        raise ValueError('无法模拟：游戏不在局内')
    context = game.get('solver_auto_context')
    context = {**(context if isinstance(context, dict) else {}), 'room': 'MonsterRoomBoss'}
    return {'game': {**game, 'act': 4, 'room_type': 'MonsterRoomBoss', 'screen_type': 'NONE', 'solver_auto_context': context,
                     'combat_state': {'turn': 1, 'monsters': [{'id': 'CorruptHeart'}]}}}


class Advisor:
    def __init__(self):
        from steam.live_search import LiveSearch
        self.search = LiveSearch(REPO / 'runtime', REPO, simulations=8000, boss_multiplier=4.)
        self.pending = None
        self.plan = None
        sys.path.insert(0, str(Path(__file__).parent / 'build/native'))
        import overlay_search
        self.native_search = overlay_search
        self.branches = {}
        self.branch_info = []
        self.selected_branch = 'no-potion'
        self.root = None
        self.root_game = None
        self.smoke_opening = False
        self.searching = []
        self.interrupt = threading.Event()
        self.manual_choice = False
        self.max_workers = worker_limit()
        self.deep_gate = None

    def phase(self, name):
        if hasattr(self, 'on_phase'):
            self.on_phase(name)

    # Keep the existing consumer API while sharing the implementation.
    finalize_plan = staticmethod(finalize_plan)

    def search_plan(self, root, budget, slots, credit, index, kill_thieves, generated, initial_plan=None):
        return search_plan(self.native_search, root, budget, slots, credit, index,
                           kill_thieves, generated, game=self.root_game,
                           interrupt=self.interrupt, initial_plan=initial_plan, deep_gate=self.deep_gate)

    def configure_search(self, game):
        """Native search settings read from the game state: card pools, Discovery rules, feed/focus/carry weights; leaves a
        pending interrupt in force. Shared by solve and heart_sim."""
        s = self.search
        pools={name:[s.sts.CardId(s.sts.card_id_from_name(s.comparator.bridge.CARD_ALIASES.get(card,s.comparator.bridge.enum_key(card))))
                     for card in cards] for name,cards in game.get('solver_card_pools',{}).items()}
        self.native_search.set_card_pools(pools)
        reroll=game.get('solver_discovery_reroll',True)
        if type(reroll) is not bool:
            raise ValueError('无效的 Discovery 随机规则')
        self.native_search.set_discovery_reroll(reroll)
        self.native_search.set_discovery_frames(game.get('solver_discovery_frames') is True)
        # Feed mode (mod setting): max HP gained in this combat counts twice in the plan value.
        self.native_search.set_max_hp_gain_weight(2.0 if game.get('solver_auto_context', {}).get('feed_mode') is True else 1.0)
        self.native_search.set_focus_target(focus_target(game))
        self.native_search.set_incense_targets(incense_targets(game))
        self.native_search.set_carry_weight(carry_weight(game))
        self.native_search.resume()
        if self.interrupt.is_set():
            self.native_search.cancel()

    def solve(self, view, budget):
        self.deep_gate = None
        self.phase('导入战斗状态')
        from sim_patch.parity.adapter import ActionMapper
        s = self.search
        self.configure_search(view['game'])
        s.actions.clear()
        s.pending_multi = None
        self.plan = None
        self.smoke_opening = False
        self.branches = {}
        self.branch_info = []
        self.manual_choice = False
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
        before = s.comparator.clone_fingerprint(s.battle)
        self.phase('搜索战斗路线')
        started = time.monotonic()
        self.root_game = copy.deepcopy(view['game'])
        credit, _ = future_recovery(self.root_game)
        self.root = s.battle.clone()
        potions = [(slot, potion.get('name', potion['id']))
                   for slot, potion in enumerate(view['game'].get('potions', []))
                   if potion.get('can_use') and potion['id'] not in ('Potion Slot', 'FairyPotion')]
        opening = smoke_opening(self.root_game)
        potions = [(slot, name) for slot, name in potions
                   if view['game']['potions'][slot]['id'] != 'SmokeBomb' or opening]
        names = dict(potions)
        brew_slots = {slot for slot, _ in potions if view['game']['potions'][slot]['id'] == 'EntropicBrew'}
        brew_order = (bool(brew_slots) and not any(r['id'] == 'Sozu' for r in self.root_game.get('relics', []))) and any(view['game']['potions'][slot]['id'] not in ('EntropicBrew', 'SmokeBomb')
                                             for slot, _ in potions)
        smoke_slots = [slot for slot, _ in potions if view['game']['potions'][slot]['id'] == 'SmokeBomb']
        # The mod asks for the smoke policy only when this says the root is a smoke opening (#117).
        self.smoke_opening = bool(smoke_slots)
        if smoke_slots and self.root_game.get('solver_auto_context', {}).get('run_auto') is True:
            self.solve_smoke_opening(view, smoke_slots[0], credit, started, before)
            return
        if heart_fight(self.root_game):
            self.searching = [(0, 'heart-all', '心脏：全部资源求胜')]
            try:
                self.plan = self.heart_plan(self.root, self.root_game, budget, list(names))
                if before != s.comparator.clone_fingerprint(s.battle):
                    raise RuntimeError('搜索修改了输入快照')
                self.plan['seconds'] = round(time.monotonic() - started, 2)
                self.selected_branch = 'heart-all'
                self.branches = {'heart-all': self.plan}
                self.branch_info = [self.branch_summary('heart-all', '心脏：全部资源求胜', self.plan, view)]
                s.actions.extend(self.plan['actions'])
                s.mapper = ActionMapper(s.comparator, s.battle, view)
            finally:
                self.native_search.cancel()
                self.searching = []
            return
        if any(m['id'] in ('Looter', 'Mugger') and not m.get('is_gone')
               for m in view['game']['combat_state']['monsters']):
            self.solve_thief(view, budget, credit, started, before,
                             [(slot, name) for slot, name in potions if slot not in smoke_slots])
            if smoke_slots and not self.interrupt.is_set():
                self.native_search.resume()
            for slot in (smoke_slots if not self.interrupt.is_set() else []):
                from concurrent.futures import Future
                future = Future()
                future.set_result(self.native_search.plan(self.root, 1, [slot], credit, 31,
                    False, False, False, True))
                self.potion_branch((slot,), names, future, started, view, budget)
            return
        # Every branch searches its own copy of the root on its own thread (the
        # native call releases the GIL). A clean no-potion 8k plan avoids
        # submitting bottles; otherwise bottles overlap its refinement. Keep
        # the existing bottle comparison when the no-potion line has net
        # HP loss (beyond BOSS_HEAL_POTION_LOSS at a healing Boss). Bottle sets are
        # searched only if no line so far wins within the larger of that and MULTI_POTION_LOSS.
        fast_boss = view['game'].get('solver_auto_context', {}).get('boss_fast_finish') is True
        quiet_loss = BOSS_HEAL_POTION_LOSS if view['game'].get('solver_auto_context', {}).get('boss_heal') is True else 0
        initial_plan = None
        initial_seconds = None
        clean_regular = False
        if budget == 8000 and not fast_boss and potions and not smoke_slots:
            self.searching = [(0, 'no-potion', '不用药')]
            try:
                initial_seconds = time.monotonic()
                initial_plan = dict(self.native_search.plan(self.root, budget, [], credit, 0, False, False))
                initial_seconds = time.monotonic() - initial_seconds
            except BaseException:
                self.native_search.cancel()
                self.searching = []
                raise
            clean_regular = clean_no_potion(self.root_game, initial_plan,
                                            lambda: health(initial_plan, self.root_game, True)['loss'],
                                            quiet_loss, toolbox_selection(view['game']))
        context = self.root_game.get('solver_auto_context', {})
        if (_ELITE_DEEP_GATE is not None and self.root_game.get('act', 4) <= 3 and context.get('room') == 'MonsterRoomElite'
                and context.get('streak_mode') is not True):
            self.deep_gate = _ELITE_DEEP_GATE.bind(self.root_game, initial_plan, initial_seconds,
                                                   len(potions) - len(smoke_slots))
        slots_all = [slot for slot, _ in potions]
        strength_slots = [slot for slot in slots_all
                          if view['game']['potions'][slot]['id'] in ('Strength Potion', 'FlexPotion')]
        stages = first_stage(slots_all, smoke_slots, strength_slots, fast_boss, clean_regular, brew_order)
        self.searching = []
        pool = ThreadPoolExecutor(max_workers=min(self.max_workers, max(1, 2 ** len(potions))))
        try:
            for stage in stages:
                futures = {}
                for slots in stage:
                    index = len(self.searching)
                    branch_id = 'no-potion' if not slots else 'potion-' + '+'.join(map(str, slots))
                    self.searching.append((index, branch_id, '+'.join(names[i] for i in slots) or '不用药'))
                    if any(slot in smoke_slots for slot in slots):
                        futures[slots] = pool.submit(self.native_search.plan, self.root, 1,
                            list(slots), credit, index, False, False, False, True)
                        continue
                    futures[slots] = pool.submit(self.search_plan, self.root, budget,
                                                 list(slots), credit, index, False,
                                                 generated_potions(view['game'], slots, budget),
                                                 **({'initial_plan': initial_plan}
                                                    if not slots and initial_plan is not None else {}))
                if () in futures:
                    self.plan = dict(futures[()].result())
                    self.plan['seconds'] = round(time.monotonic() - started, 2)
                    if before != s.comparator.clone_fingerprint(s.battle):
                        raise RuntimeError('搜索修改了输入快照')
                    self.selected_branch = 'no-potion'
                    self.branches = {'no-potion': self.plan}
                    self.branch_info = [self.branch_summary('no-potion', '不主动用药', self.plan, view)]
                    if self.plan.get('boss_fast_finish'):
                        break
                    if stop_after_no_potion(self.root_game, self.plan, lambda: self.branch_info[0]['loss'], quiet_loss,
                                            toolbox_selection(view['game']), smoke_slots, brew_order, budget, brew_slots):
                        break
                for slots, future in futures.items():
                    if slots:
                        self.potion_branch(slots, names, future, started, view, budget)
                if self.interrupt.is_set():
                    break
                add_follow_ups(stages, stage, self.root_game, self.branch_info, quiet_loss, fast_boss, slots_all,
                               smoke_slots, brew_slots, brew_order, self.interrupt)
            if research_gate(self.root_game, self.plan, self.interrupt):
                self.research_potion_free(view, budget, credit, started)
        finally:
            # Drain cancelled branches before the next request can resume native search.
            self.native_search.cancel()
            pool.shutdown(wait=True, cancel_futures=True)
            self.searching = []
        # Keep no-potion and single bottles in slot order; best bottle sets first after them.
        head, sets = self.branch_info[:1 + len(potions)], self.branch_info[1 + len(potions):]
        sets.sort(key=lambda b: (not b['available'], not b.get('won'), b.get('loss', 0)))
        self.branch_info = head + sets
        if self.plan.get('used_tail') or self.plan.get('used_fairy'):
            available = [(key, plan) for key, plan in self.branches.items()
                         if plan['outcome'] == int(s.sts.Outcome.PLAYER_VICTORY)]
            if available:
                key, plan = max(available, key=lambda pair: pair[1]['value'])
                if plan['value'] > self.plan['value']:
                    self.selected_branch, self.plan = key, plan
                    self.branch_info.sort(key=lambda branch: branch['id'] != key)
        s.actions.extend(self.plan['actions'])
        s.mapper = ActionMapper(s.comparator, s.battle, view)

    def heart_plan(self, root, game, budget, slots, stages=None, partial_ok=False):
        """The Heart search, shared by solve and heart_sim: every bottle in `slots` allowed; searched at `budget`, then
        again at the deep budget when it found no win, found a very long one or missed the Focus target; the finished
        route is shortened and replayed against the search result. `stages` collects each search's simulation count;
        `partial_ok` returns an interrupted search without a win as it is (nobody will walk that route)."""
        plan = dict(self.native_search.plan(root, budget, slots, 0, 0, False, True))
        if stages is not None:
            stages.append(plan['simulations'])
        long_win = plan['outcome'] == 1 and len(plan['actions']) > LONG_HEART_ACTIONS
        short = focus_short(game, plan)
        if (plan['outcome'] != 1 or long_win or short) and budget < DEEP_BUDGET and not self.interrupt.is_set():
            refined = dict(self.native_search.plan(root, DEEP_BUDGET, slots, 0, 0, False, True))
            if stages is not None:
                stages.append(refined['simulations'])
            if (refined['value'] > plan['value'] if not long_win or short else
                    refined['outcome'] == 1 and len(refined['actions']) < len(plan['actions'])):
                plan = refined
        if partial_ok and plan['outcome'] != 1 and self.interrupt.is_set():
            return plan
        plan = self.finalize_plan(root, plan)
        replay = root.clone()
        for bits in plan['actions']:
            self.native_search.execute(replay, bits & 0xffffffff)
        if int(replay.outcome) != plan['outcome'] or replay.player.cur_hp != plan['hp']:
            raise RuntimeError('心脏路线回放与搜索结果不一致')
        return plan

    def heart_sim(self, view, seed):
        """Heart simulation: the first turn of a Heart fight built from the outside-combat game state, searched like the
        Heart in solve(); only win / no win line / not finished is reported (a deadline interrupt arrives as `interrupt`;
        a memory-capped search without a win is `timeout` with `memory_capped`)."""
        game = view['game']
        started = time.monotonic()
        self.deep_gate = None
        self.phase('拼出心脏战局面')
        seed = heart_sim.parse_seed(seed)
        root = heart_sim.build_heart_battle(game, seed, coverage_gaps)
        self.configure_search(game)
        self.plan = None
        self.branches = {}
        self.branch_info = []
        self.root_game = game
        self.root = root
        # Every held bottle may be drunk, as in the Heart branch of solve(); a Smoke Bomb cannot be used against a Boss.
        slots = [slot for slot, potion in enumerate(game['potions'])
                 if potion['id'] not in ('Potion Slot', 'FairyPotion', 'SmokeBomb')]
        self.phase('搜索心脏战')
        stages = []
        self.searching = [(0, 'heart-all', '心脏：全部资源求胜')]
        try:
            plan = self.heart_plan(self.root, game, 8000, slots, stages, partial_ok=True)
        finally:
            self.native_search.cancel()
            self.searching = []
        won = plan['outcome'] == int(self.search.sts.Outcome.PLAYER_VICTORY)
        capped = bool(plan.get('memory_capped'))
        # A search that stopped for the memory cap did not run out of line to try, so without a win it is "not finished".
        reply = {'status': 'ready', 'heart_result': 'win' if won else 'timeout' if capped or self.interrupt.is_set() else 'no_win',
                 'seconds': round(time.monotonic() - started, 2), 'simulations': sum(stages), 'seed': str(seed)}
        if won:
            reply['hp'] = int(plan['hp'])
        if capped:
            reply['memory_capped'] = True
        return reply

    def research_potion_free(self, view, budget, credit, started):
        """A bottle that saves under POTION_MARGIN_HP may only beat an under-searched potion-free line: search that
        line again at twice the deep budget and keep the better of the two."""
        if not potion_margin_close(self.root_game, self.branch_info):
            return
        # The deeper search only improves the potion-free line, so it cannot change a choice that already keeps the
        # bottles (F47 Nemesis export, 2026-11-07: 50 s for the same 157-action line).
        if recommend(self.root_game, self.branch_info)['branch'] == 'no-potion':
            return
        # Add a row of its own: the finished rows stay on the panel, and the deeper search is not shown as ready.
        rows, index = self.searching, len(self.searching)
        self.searching = rows + [(index, 'no-potion-research', '不用药 · 加搜')]
        try:
            line = research_line(self.branches['no-potion'], budget,
                                 lambda deeper: self.search_plan(self.root, deeper, [], credit, index, False,
                                                                 generated_potions(view['game'], (), deeper)),
                                 self.interrupt)
        finally:
            self.searching = rows
        if line is None:
            return
        line['seconds'] = round(time.monotonic() - started, 2)
        self.branches['no-potion'] = line
        if self.selected_branch == 'no-potion':
            self.plan = line
        row = self.branch_summary('no-potion', '不主动用药', line, view)
        self.branch_info = [row if b['id'] == 'no-potion' else b for b in self.branch_info]

    def solve_smoke_opening(self, view, slot, credit, started, before):
        """Automatic policy only: one bounded no-active-potion probe, then keep or escape."""
        from sim_patch.parity.adapter import ActionMapper
        context = self.root_game.get('solver_auto_context', {})
        simulations = context.get('smoke_probe_budget', 12000)
        if type(simulations) is not int or not 1 <= simulations <= DEEP_BUDGET:
            simulations = 12000
        self.searching = [(0, 'no-potion', '无药烟雾弹预检')]
        # The probe decides whether to burn the bomb and forfeit the rewards: it runs its own budget setting, never the
        # acts 1-3 divided one (F35 hallway: 1/10 found only a 15-loss win and escaped; undivided found 9 and kept).
        plan = getattr(self.native_search, '_act13_original_plan', None) or self.native_search.plan
        try:
            baseline = dict(plan(self.root, simulations, [], credit, 0,
                False, False, False, False, True, smoke_threshold(self.root_game)))
            keep = smoke_probe_keeps(baseline, self.root_game)
            if keep:
                baseline = self.finalize_plan(self.root, baseline)
            baseline['smoke_policy'] = True
            baseline['seconds'] = round(time.monotonic() - started, 2)
            self.branches = {'no-potion': baseline}
            self.branch_info = [self.branch_summary('no-potion', '不主动用药', baseline, view)]
            self.branch_info[0]['smoke_probe_keep'] = keep
            self.selected_branch, self.plan = 'no-potion', baseline
            if not keep and not self.interrupt.is_set():
                strength_slots = [i for i, p in enumerate(view['game'].get('potions', []))
                                  if p.get('can_use') and p['id'] in ('Strength Potion', 'FlexPotion')]
                plan = dict(self.native_search.plan(self.root, 1, [slot, *strength_slots], credit, 1,
                    False, False, False, True))
                plan['seconds'] = round(time.monotonic() - started, 2)
                plan['smoke_policy'] = True
                plan['smoke_stop_loss'] = True
                branch_id = 'potion-' + str(slot)
                self.branches[branch_id] = plan
                label = ('T1 收割致胜 · 保留烟雾弹' if plan['outcome'] == 1 else
                         'T1 收割后烟雾弹逃跑' if len(plan['actions']) > 1 else 'T1 烟雾弹 · 立即逃跑')
                self.branch_info.append(self.branch_summary(branch_id, label, plan, view))
                self.selected_branch, self.plan = branch_id, plan
            if before != self.search.comparator.clone_fingerprint(self.search.battle):
                raise RuntimeError('搜索修改了输入快照')
            self.search.actions.extend(self.plan['actions'])
            self.search.mapper = ActionMapper(self.search.comparator, self.search.battle, view)
        finally:
            self.native_search.cancel()
            self.searching = []

    def solve_thief(self, view, budget, credit, started, before, potions):
        """Show forced-kill and HP-preserving lines for the player to choose from."""
        from sim_patch.parity.adapter import ActionMapper

        s = self.search
        self.manual_choice = True
        specs = [('kill-thief', '不交药击杀 · 追回金币', True),
                 ('kill-thief-potion', '用药击杀 · 追回金币', True),
                 ('min-loss', '战损最少（可逃跑）', False)]
        slots = [slot for slot, _ in potions]
        choices = [()] + [combination for count in range(1, len(slots)+1)
                          for combination in itertools.combinations(slots, count)]
        jobs = [(branch_id, name, forced, option)
                for branch_id, name, forced in specs for option in choices
                if (branch_id != 'kill-thief' or not option)
                and (branch_id != 'kill-thief-potion' or option)]
        searching = [(index, branch_id, name + (' / 用药' if option else ' / 不用药'))
                     for index, (branch_id, name, _, option) in enumerate(jobs)]
        self.searching = searching[:1]
        pool = ThreadPoolExecutor(max_workers=min(self.max_workers, len(jobs)))
        try:
            self.phase('优先深搜：不交药击杀盗贼')
            first = pool.submit(self.search_plan, self.root, max(budget, DEEP_BUDGET),
                                [], credit, 0, True, False)
            best = {}
            futures = [first]
            for index, (branch_id, name, forced, option) in enumerate(jobs):
                if index == 1:
                    self.phase('比较用药击杀与最低战损路线')
                    self.searching = searching
                    futures.extend(pool.submit(self.search_plan, self.root, budget,
                                               list(other_option), credit, other_index, other_forced,
                                               bool(other_option) and generated_potions(view['game'], other_option, budget))
                                   for other_index, (_, _, other_forced, other_option) in enumerate(jobs[1:], 1))
                future = futures[index]
                try:
                    plan = dict(future.result())
                    won = plan['outcome'] == int(s.sts.Outcome.PLAYER_VICTORY)
                    # min-loss keeps a losing line when nothing wins (1 HP), as solve() does.
                    if not won and branch_id != 'min-loss':
                        continue
                    if forced and plan['escaped_thieves']:
                        continue
                    plan['seconds'] = round(time.monotonic() - started, 2)
                    plan['potion_slots'] = option
                    used = any(s.sts.SearchAction.from_bits(bits & 0xffffffff).action_type
                               == s.sts.SearchActionType.POTION for bits in plan['actions'])
                    if branch_id == 'kill-thief' and used:
                        raise ValueError('不交药路线包含用药动作')
                    if branch_id == 'kill-thief-potion' and not used:
                        continue
                    old = best.get(branch_id)
                    old_won = old is not None and old['outcome'] == int(s.sts.Outcome.PLAYER_VICTORY)
                    if old is None or (won, plan['value'], -len(option)) > (old_won, old['value'], -len(old['potion_slots'])):
                        best[branch_id] = plan
                        self.branches[branch_id] = plan
                        label = name + (' · 用药' if used and branch_id == 'min-loss' else '')
                        summary = self.branch_summary(branch_id, label, plan, view)
                        self.branch_info = [b for b in self.branch_info if b['id'] != branch_id] + [summary]
                except (ValueError, RuntimeError):
                    pass
            self.branch_info = []
            for branch_id, name, forced in specs:
                if branch_id == 'kill-thief-potion' and not slots:
                    continue
                plan = best.get(branch_id)
                if plan is not None:
                    self.branches[branch_id] = plan
                    used = any(s.sts.SearchAction.from_bits(bits & 0xffffffff).action_type
                               == s.sts.SearchActionType.POTION for bits in plan['actions'])
                    label = name + (' · 用药' if used and branch_id == 'min-loss' else '')
                    self.branch_info.append(self.branch_summary(branch_id, label, plan, view))
                else:
                    self.branch_info.append({'id': branch_id, 'name': name, 'available': False,
                                             'message': '本轮未找到完整路线'})
        finally:
            self.native_search.cancel()
            pool.shutdown(wait=True, cancel_futures=True)
            self.searching = []
        if before != s.comparator.clone_fingerprint(s.battle):
            raise RuntimeError('搜索修改了输入快照')
        by_id = {branch['id']: branch for branch in self.branch_info}
        kill = by_id['kill-thief']
        minimum = by_id['min-loss']
        if kill['available']:
            selected = 'kill-thief'
        elif by_id.get('kill-thief-potion', {}).get('available'):
            selected = 'kill-thief-potion'
        elif minimum['available']:
            selected = 'min-loss'
        else:
            raise ValueError('本轮尚无可用路线，请增加搜索预算')
        self.branch_info.sort(key=lambda branch: branch['id'] != selected)
        self.selected_branch = selected
        self.plan = self.branches[selected]
        s.actions.extend(self.plan['actions'])
        s.mapper = ActionMapper(s.comparator, s.battle, view)

    def potion_branch(self, slots, names, future, started, view, budget):
        """Validate initial bottles; deep and brew plans may also use generated bottles."""
        s = self.search
        branch_id = 'potion-' + '+'.join(map(str, slots))
        name = ' + '.join(names[i] for i in slots)
        try:
            plan = dict(future.result())
            plan['seconds'] = round(time.monotonic() - started, 2)
            replay = self.root.clone()
            uses = []
            generated_uses = []
            initial_slots_used = set()
            for step, bits in enumerate(plan['actions']):
                action = s.sts.SearchAction.from_bits(bits & 0xffffffff)
                if action.action_type == s.sts.SearchActionType.POTION:
                    slot = int(action.source_idx)
                    generated = generated_potions(view['game'], slots, budget) and (
                        view['game']['potions'][slot]['id'] == 'Potion Slot'
                        or replay.potions[slot] != self.root.potions[slot]
                        or slot in initial_slots_used)
                    if generated:
                        generated_uses.append({'slot': slot, 'turn': int(replay.turn)+1, 'step': step+1})
                    else:
                        if slot not in slots or slot in initial_slots_used:
                            raise ValueError('路线使用了未授权的药水')
                        initial_slots_used.add(slot)
                        uses.append({'slot': slot, 'turn': int(replay.turn)+1, 'step': step+1})
                self.native_search.execute(replay, int(action.bits))
            smoke = any(view['game']['potions'][slot]['id'] == 'SmokeBomb' for slot in slots)
            if not uses and not (smoke and plan['outcome'] == int(s.sts.Outcome.PLAYER_VICTORY)):
                # The native result does not say whether bottle lines were explored, only whether
                # the search was cut short and whether its best line wins while keeping the bottles.
                if self.interrupt.is_set() or plan.get('memory_capped'):
                    message = '搜索提前结束，未找到使用路线'
                elif plan['outcome'] == int(s.sts.Outcome.PLAYER_VICTORY):
                    message = '搜索完成，最佳胜线保留药水'
                else:
                    message = '本轮搜索未找到使用路线'
                self.branch_info.append({'id': branch_id, 'name': name, 'available': False,
                                         'message': message})
                return
            from plan_reduction import drop_potions
            won = plan['outcome'] == int(s.sts.Outcome.PLAYER_VICTORY)
            idle = drop_potions(self.root, plan['actions']) if uses and won and not generated_uses and not smoke else None
            if idle is not None:
                # The bottles changed nothing: the same victory is a no-potion line (each kept bottle is worth 4 HP of value).
                line = dict(plan, actions=idle, value=plan['value'] + 400 * len(uses),
                            empty_potion_slots=plan.get('empty_potion_slots', 0) - len(uses))
                current = self.branches.get('no-potion')
                if current is None or line['value'] > current['value']:
                    self.branches['no-potion'] = line
                    if self.selected_branch == 'no-potion' or current is None:
                        self.selected_branch, self.plan = 'no-potion', line
                    row = self.branch_summary('no-potion', '不主动用药', line, view)
                    self.branch_info = [row if b['id'] == 'no-potion' else b for b in self.branch_info]
                    if current is None:
                        self.branch_info.insert(0, row)
                self.branch_info.append({'id': branch_id, 'name': name, 'available': False,
                                         'message': '药水不改变结果，已并入不用药路线'})
                return
            if uses:
                plan['potion_use'] = uses[0]
            plan['potion_uses'] = uses
            plan['generated_potion_uses'] = generated_uses
            plan['potion_gain'] = sum(
                replay.potions[slot] != self.root.potions[slot]
                for slot, potion in enumerate(view['game']['potions'])
                if potion['id'] == 'Potion Slot')
            self.branches[branch_id] = plan
            # Compact for the panel row: bottles used on the same turn share one "Tn".
            turns = {}
            for u in uses:
                turns.setdefault(u['turn'], []).append(names[u['slot']])
            label = ' '.join(f"T{turn} " + '+'.join(bottles) for turn, bottles in turns.items())
            # A bottle set whose plan leaves some allowed bottles undrunk must not read like the single-bottle row.
            unused = [names[slot] for slot in slots if slot not in initial_slots_used]
            if unused and not smoke:
                label += ' · ' + '+'.join(unused) + ' 未用'
            if smoke:
                label = ('T1 收割致胜 · 保留烟雾弹' if plan['outcome'] == int(s.sts.Outcome.PLAYER_VICTORY)
                         else 'T1 收割后烟雾弹逃跑' if len(plan['actions']) > 1 else 'T1 烟雾弹 · 立即逃跑')
                if len(uses) > 1:
                    label += ' · ' + '+'.join(names[u['slot']] for u in uses if view['game']['potions'][u['slot']]['id'] != 'SmokeBomb')
            self.branch_info.append(self.branch_summary(branch_id, label, plan, view))
        except (ValueError, RuntimeError) as error:
            self.branch_info.append({'id': branch_id, 'name': name, 'available': False,
                                     'message': str(error)})

    def progress(self):
        """Live per-branch search counters while solve() runs; empty otherwise."""
        rows = []
        accepted = {branch['id']: branch for branch in list(self.branch_info) if branch['available']}
        root = self.root
        can_revive = root is not None and any(self.native_search.revival_inventory(root))
        for index, branch_id, name in list(self.searching):
            p = self.native_search.progress(index)
            done = accepted.get(branch_id, {})
            ready = branch_id in accepted
            # The running HP maximum has no revival metadata. Ready rows describe the accepted route.
            rows.append({'id': branch_id, 'name': name, 'simulations': p['simulations'], 'turn': p['turn'],
                         'best_hp': done.get('raw_hp', p['best_hp']),
                         'hp_provisional': can_revive and not ready and p['best_hp'] > 0,
                         'done': p['done'], 'ready': ready,
                         'phase': 'ready' if ready else 'finalizing' if p['done'] else p['phase'],
                         'transitions': p['transitions'], 'transition_limit': p['transition_limit'],
                         'budget': p['budget'], 'used_tail': bool(done.get('used_tail')),
                         'used_fairy': int(done.get('used_fairy', 0))})
        return rows

    def branch_summary(self, branch_id, name, plan, view):
        won = plan['outcome'] == int(self.search.sts.Outcome.PLAYER_VICTORY)
        if 'potion_uses' not in plan:
            # Thief searches also consume bottles; never infer use from branch names.
            used = set()
            for bits in plan['actions']:
                action = self.search.sts.SearchAction.from_bits(bits & 0xffffffff)
                if action.action_type == self.search.sts.SearchActionType.POTION:
                    slot = int(action.source_idx)
                    if view['game']['potions'][slot]['id'] != 'Potion Slot':
                        used.add(slot)
            plan['potion_uses'] = [{'slot': slot} for slot in sorted(used)]
        return {'id': branch_id, 'name': name, 'available': True,
                'won': won, 'escaped': plan['outcome'] == int(self.search.sts.Outcome.PLAYER_ESCAPE), 'potion_gain': plan.get('potion_gain', 0),
                'empty_potion_slots': plan.get('empty_potion_slots', 0),
                'smoke_stop_loss': plan.get('smoke_stop_loss', False),
                'potion_uses': plan.get('potion_uses', []),
                'focus': plan.get('focus', 0),
                **health(plan, view['game'], won)}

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
        # Same acceptance logic as LiveSearch, with production RNG validation in
        # view_from_state instead of the independent test-oracle requirement.
        s, action = self.search, self.pending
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

    def handle(self, request):
        self.max_workers = worker_limit(request.get('search_workers', 0))
        if request.get('op') == 'heart_sim':
            return self.heart_sim(heart_view(request.get('state')), request.get('seed'))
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
            if request.get('progress') and request.get('op') in ('solve', 'heart_sim'):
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
                if isinstance(error, (UnsupportedCombat, heart_sim.HeartUnsupported)):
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


# Heart simulation requests and their cancels count down from here (BackendClient.HEART_FIRST_ID); the solver's ids are positive.
HEART_FIRST_ID = -1000
# A cancelled heart_sim has this long to hand its worker back before the worker is replaced (the cancel must answer in 2 s).
HEART_CANCEL_GRACE = 1.5


def heart_id(value):
    return type(value) is int and value <= HEART_FIRST_ID


def request_timeout(request):
    """Seconds a request may run. A heart_sim has no budget of its own and runs the Heart's deep search: deep tier."""
    return search_timeout(DEEP_BUDGET if request.get('op') == 'heart_sim' else request.get('budget', 0))


def heart_sim_line(state, seed, reply, elapsed):
    """One heart-sim.jsonl record: the inventory the simulation was asked about and how it ended. `hp` and `max_hp` are the
    player's at the start; the HP left after a win is `win_hp`; `memory_capped` is present (true) when the search stopped at
    the memory limit."""
    game = (state or {}).get('game_state') or {}
    line = {'time': datetime.now().astimezone().isoformat(timespec='seconds'), 'floor': game.get('floor'), 'hp': game.get('current_hp'),
            'max_hp': game.get('max_hp')}
    try:
        line['deck'] = [card['id'] + ('+%d' % card['upgrades'] if card.get('upgrades') else '') for card in game.get('deck') or []]
        line['relics'] = [relic['id'] for relic in game.get('relics') or []]
        line['potions'] = [potion['id'] for potion in game.get('potions') or [] if potion['id'] != 'Potion Slot']
    except (KeyError, TypeError):
        line.setdefault('deck', None)
    ready = reply.get('status') == 'ready'
    line.update(seed=None if seed is None else str(seed), status=reply.get('status'),
                heart_result=reply.get('heart_result') if ready else None,
                seconds=reply.get('seconds', round(elapsed, 2)), simulations=reply.get('simulations') if ready else None,
                message=reply.get('message'))
    if 'hp' in reply:
        line['win_hp'] = reply['hp']
    if reply.get('memory_capped'):
        line['memory_capped'] = True
    return line


def serve(runs_dir=None):
    inbox = queue.Queue()
    held = []   # requests that arrived while a cancelled heart_sim was still handing its worker back, in arrival order
    data_dir = Path(os.environ.get('STS_SOLVER_DATA', Path(__file__).parent/'runtime'))
    heart_log = data_dir/'heart-sim.jsonl'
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

    def emit(value, state=None, record=True):
        value = {k: v for k, v in value.items() if k != '_plan'}
        if not record:
            pass    # heart_sim writes its own heart-sim.jsonl (errors included); nothing of it goes into a run's record
        elif value.get('status') == 'error':
            tail = '\n'.join((value.get('stderr') or '').strip().splitlines()[-30:])
            note('fault', {'id': value.get('id'), 'message': value.get('message'), 'stderr': tail,
                                  'exitcode': value.get('exitcode'), 'traceback': value.get('traceback'),
                                  'sig': fault_signature(value.get('message'), tail), 'frame': state}, state)
        elif value.get('status') not in ('progress',):
            note('reply', reply_summary(value), state)
        print(json.dumps(value, ensure_ascii=False), flush=True)

    def heart_final(act, reply):
        """The one terminal reply of a heart_sim request, and its line in heart-sim.jsonl. A cancel that is pending wins over
        whatever the worker returned: the player has already been told it was cancelled."""
        reply = {'id': act[5], 'status': 'cancelled'} if act[5] is not None else {**reply, 'id': act[0]}
        try:
            data_dir.mkdir(parents=True, exist_ok=True)
            with heart_log.open('a', encoding='utf-8') as handle:
                handle.write(json.dumps(heart_sim_line(act[2], act[8], reply, time.monotonic() - act[1]),
                                        ensure_ascii=False) + '\n')
        except OSError:
            pass
        return reply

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
            # The worker of a cancelled heart_sim has not handed back yet: killing it for a new request would lose the
            # cancelled reply, so requests wait their turn, in order, for exactly that long.
            draining = bool(active and active[4] == 'heart_sim' and active[5] is not None)
            if held and not draining:
                # Once the worker is back, the waiting requests go first and one by one, with or without an active request, so
                # a later cancel or re-solve still reaches the request in front of it instead of queueing behind its search.
                request = held.pop(0)
            else:
                try:
                    request = inbox.get(timeout=.03)
                except queue.Empty:
                    request = 'poll'
                if request not in (None, 'poll') and draining:
                    held.append(request)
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
                if request.get('op') != 'heart_sim' and not (request.get('op') == 'cancel' and heart_id(request.get('id'))):
                    note('request', {k: request[k] for k in ('id', 'op', 'budget') if k in request},
                                request.get('state'))  # UI event, no worker mutation or reply/active-ID change.
                if request.get('op') == 'cancel':
                    running = active[4] if active else None
                    if heart_id(request.get('id')) != (running == 'heart_sim'):
                        # A heart cancel never touches a solver request, nor a solver cancel a heart_sim.
                        emit({'id': request['id'], 'status': 'cancelled'}, record=not heart_id(request['id']))
                    elif running in ('solve', 'heart_sim'):
                        interrupt.set()
                        active = (*active[:5], request['id'], active[6], time.monotonic(), active[8])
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
                if active and active[4] == 'heart_sim':
                    # Another request takes the worker (the panel normally cancels first): the simulation still gets its one
                    # terminal reply and its heart-sim.jsonl line, before the new request is handled.
                    emit(heart_final(active, {'status': 'cancelled'}), active[2], record=False)
                received_at = time.monotonic()
                if request.get('progress'):
                    emit({'id': request['id'], 'status': 'progress', 'phase': '后台已接收，准备工作进程',
                          'timeout_seconds': request_timeout(request)}, request.get('state'))
                if active:
                    stop()
                if request.get('op') in ('solve', 'heart_sim') and worker_version() != loaded_version:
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
                timeout_limit = request_timeout(request)
                deadline_cut = False
                active = (request['id'], received_at, request.get('state'), log_offset, request.get('op'), None, timeout_limit,
                          None, request.get('seed'))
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
                if result.get('status') != 'progress' and completed_active[4] == 'heart_sim':
                    if deadline_cut and result.get('status') == 'ready':
                        result['deadline'] = True
                    result['backend_seconds'] = round(time.monotonic()-completed_active[1], 3)
                    if result.get('status') == 'error':
                        result['stderr'] = stderr_since(log_offset)
                    active = None
                    emit(heart_final(completed_active, result), active_state, record=False)
                    continue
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
            if (active and active[4] in ('solve', 'heart_sim') and not deadline_cut
                    and time.monotonic() - active[1] > soft_deadline(active[6])):
                # Same path as a player cancel: the worker returns its best plan so far; the hard kill below stays as the fallback.
                deadline_cut = True
                interrupt.set()
            if active and active[4] == 'heart_sim' and active[5] is not None and time.monotonic() - active[7] > HEART_CANCEL_GRACE:
                # The worker did not hand back in time (a cancel must answer within 2 s): replace it, answer the cancel.
                cancelled_active = active
                stop()
                start()
                emit(heart_final(cancelled_active, {}), cancelled_active[2], record=False)
            if active and (not process.is_alive() or time.monotonic() - active[1] > active[6]):
                request_id = active[0]
                active_state = active[2]
                exitcode = process.exitcode
                log_offset = active[3]
                late = active[4] == 'heart_sim' and process.is_alive()
                failed = active
                stop()
                if failed[4] == 'heart_sim':
                    # Past the limit the worker is killed and the run counts as not finished; a dead worker is an error.
                    reply = ({'status': 'ready', 'heart_result': 'timeout', 'seed': str(failed[8]), 'deadline': True,
                              'seconds': round(time.monotonic() - failed[1], 2)} if late else
                             {'status': 'error', 'message': '求解进程意外退出；请重新计算。', 'exitcode': exitcode,
                              'stderr': stderr_since(log_offset)})
                    emit(heart_final(failed, reply), active_state, record=False)
                    continue
                emit({'id': request_id, 'status': 'error', 'message': '搜索超时，请手动接管当前战斗并选择路线（或在设置中降低预算）。',
                      'exitcode': exitcode, 'stderr': stderr_since(log_offset)}, active_state)
    finally:
        stop()
        reports.close()


# ---- Executor tiers (pi_base v2.8), shared by headless stages and the desktop mod, which ships
# headless_tiers.json too. Without the file and with every variable unset nothing below applies.
# Acts 1-3 divide each native plan() budget by
# STS_ACT13_BUDGET_DIVISOR, overridable per room type with STS_ACT13_ROOM_DIVISORS (JSON);
# act 4 is never divided. STS_NN_PRIOR_WEIGHTS enables the learned move-ordering prior in
# acts 1-3, limited to the room types in STS_NN_PRIOR_ROOMS when that is set.
# A frozen headless stage ships headless_tiers.json beside this file with its defaults; a set
# variable (even empty) overrides the file, and relative weight paths resolve from this directory.
_TIERS_FILE = Path(__file__).with_name('headless_tiers.json')
_TIERS = json.loads(_TIERS_FILE.read_text(encoding='utf-8')) if _TIERS_FILE.exists() else {}
_tier = lambda key, default='': os.environ.get(key, _TIERS.get(key, default))
_ACT13_DIVISOR = int(_tier('STS_ACT13_BUDGET_DIVISOR', '1'))
_ACT13_ROOM_DIVISORS = {k: int(v) for k, v in json.loads(_tier('STS_ACT13_ROOM_DIVISORS') or '{}').items()}
_NN_WEIGHTS = str(_TIERS_FILE.parent / _tier('STS_NN_PRIOR_WEIGHTS')) if _tier('STS_NN_PRIOR_WEIGHTS') else ''
_NN_ROOMS = {r for r in _tier('STS_NN_PRIOR_ROOMS').split(',') if r}
# Small-loop rescue beam in acts 1-3 (act 4 keeps the native defaults): STS_RESCUE_ACT13 is JSON with per_sim,
# per_sim_nogate (fights the loop gate rejects), max_width and plateau; STS_RESCUE_PER_SIM sets both per_sim values.
_RESCUE = json.loads(_tier('STS_RESCUE_ACT13') or '{}')
if _tier('STS_RESCUE_PER_SIM'):
    _RESCUE.update(per_sim=int(_tier('STS_RESCUE_PER_SIM')), per_sim_nogate=int(_tier('STS_RESCUE_PER_SIM')))
_RESCUE_DEFAULT = (160, 160, 2048, False)
# Desktop high-speed mode (solver_auto_context.high_speed): every fight in every act gets 1/20 of the
# budget, the prior in every room and a 40-transition rescue beam (the r40 arm of the v2.8 rescue pricing).
# Desktop streak mode (solver_auto_context.streak_mode, never with high speed): acts 1-3 search like act 4, with
# no divisor, prior, beam-only room, acts 1-3 rescue setting or elite deep gate.
_FAST_DIVISOR, _FAST_RESCUE = 20, (40, 40, 2048, False)
_RESCUE_ARGS = (_RESCUE.get('per_sim', 160), _RESCUE.get('per_sim_nogate', _RESCUE.get('per_sim', 160)),
                _RESCUE.get('max_width', 2048), bool(_RESCUE.get('plateau', False)))
# STS_ELITE_DEEP_GATE: model JSON (relative to this directory) that lets acts 1-3 elites skip the standard
# search's deep refinement when it is predicted to buy little HP per second; see deep_gate.py.
_ELITE_DEEP_GATE = None
if _tier('STS_ELITE_DEEP_GATE'):
    from deep_gate import DeepGate
    _ELITE_DEEP_GATE = DeepGate(str(_TIERS_FILE.parent / _tier('STS_ELITE_DEEP_GATE')))
# Beam alone (no MCTS), transitions per simulation: STS_BEAM_ONLY for all rooms in every act, STS_BEAM_ONLY_ROOMS (JSON)
# per room type in acts 1-3 only, e.g. {"MonsterRoomBoss": 160} (the Heart keeps MCTS: the beam alone cost more there).
_BEAM_ONLY = int(_tier('STS_BEAM_ONLY') or 0)
_BEAM_ONLY_ROOMS = {k: int(v) for k, v in json.loads(_tier('STS_BEAM_ONLY_ROOMS') or '{}').items()}
# R11 behavior options from the upstream combat4r R11 driver, one switch each (overlay/r11_behavior.h), all off unless set to
# a value other than "" or "0": STS_R11_LOSS_RESCUE, STS_R11_FINISH, STS_R11_PLAN_REPAIR, STS_R11_POTION_FREE.
# A headless stage selects them in its headless_tiers.json; the environment overrides the file.
_R11_MASK = sum(bit for key, bit in (('STS_R11_LOSS_RESCUE', 1), ('STS_R11_FINISH', 2), ('STS_R11_PLAN_REPAIR', 4), ('STS_R11_POTION_FREE', 8)) if _tier(key) not in ('', '0'))
if (_ACT13_DIVISOR > 1 or _ACT13_ROOM_DIVISORS or _NN_WEIGHTS or _RESCUE_ARGS != _RESCUE_DEFAULT or _BEAM_ONLY
        or _BEAM_ONLY_ROOMS or _R11_MASK):
    _act13_divisor = [1]
    # Feed escalation (default, user 2026-10-21): a divided non-Boss plan that wins without Feed's max HP is searched
    # once more at 2x its divided budget (natural roots: Feed 199 -> 210 of 250, CPU 1.37x, no win lost).
    _FEED_ESCALATE = 2
    _feed_stake = [None]   # root max HP while Feed is in the piles of a non-Boss fight, else None
    _NN_CONFIG = json.loads(_tier('STS_NN_PRIOR_CONFIG')) if _NN_WEIGHTS else None

    def _tier_install(native):
        if getattr(native, '_act13_original_plan', None) is None:
            original = native.plan
            native._act13_original_plan = original
            def plan(root, simulations, *args):
                divided = max(1, simulations // _act13_divisor[0])
                out = original(root, divided, *args)
                if (_feed_stake[0] is not None and divided < simulations and out['outcome'] == 1
                        and out['max_hp'] <= _feed_stake[0]):
                    out = original(root, min(simulations, divided * _FEED_ESCALATE), *args)
                return out
            native.plan = plan
        if _R11_MASK and getattr(native, '_r11_mask', 0) != _R11_MASK:
            native.set_r11(_R11_MASK)
            native._r11_mask = _R11_MASK
        if _NN_WEIGHTS and not getattr(native, '_nn_loaded', False):
            native.nn_load(_NN_WEIGHTS)
            native._nn_loaded = True

    def _tier_wrap(method):
        def run(self, view, *args):
            native = sys.modules['overlay_search']
            _tier_install(native)
            act = int(view['game'].get('act', 4))
            context = view['game'].get('solver_auto_context') or {}
            room = context.get('room', '')
            # Streak and High Focus modes search every act like act 4; High Focus also overrides high speed.
            focus = context.get('focus_mode') is True
            fast = context.get('high_speed') is True and not focus
            tiered = act <= 3 and context.get('streak_mode') is not True and not focus
            _act13_divisor[0] = _FAST_DIVISOR if fast else _ACT13_ROOM_DIVISORS.get(room, _ACT13_DIVISOR) if tiered else 1
            cs = view['game'].get('combat_state') or {}
            feed = room != 'MonsterRoomBoss' and any(c['id'] == 'Feed' for k in ('hand', 'draw_pile', 'discard_pile')
                                                      for c in cs.get(k) or [])
            _feed_stake[0] = cs['player']['max_hp'] if feed else None
            if _BEAM_ONLY or _BEAM_ONLY_ROOMS:
                native.set_beam_only((_BEAM_ONLY_ROOMS.get(room, 0) if tiered else 0) or _BEAM_ONLY)
            # Set every call: a previous high-speed call must not leave its beam behind.
            native.set_rescue(*(_FAST_RESCUE if fast else _RESCUE_ARGS if tiered else _RESCUE_DEFAULT))
            if _NN_WEIGHTS:
                c = _NN_CONFIG
                native.nn_config(fast or tiered and (not _NN_ROOMS or room in _NN_ROOMS), c['widen_c'], c['widen_alpha'],
                                 c['min_width'], c['prior_weight'], c['rank_tau'], c['leaf_greedy'])
            return method(self, view, *args)
        return run

    Advisor.solve = _tier_wrap(Advisor.solve)
    Advisor.advance = _tier_wrap(Advisor.advance)
    Advisor.heart_sim = _tier_wrap(Advisor.heart_sim)   # a Heart fight is act 4: the same tiers as the Heart in solve


if __name__ == '__main__':
    serve()
