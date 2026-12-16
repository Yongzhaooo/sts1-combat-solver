"""Shared four-character branch planner for an imported battle.

The caller owns native configuration, input validation and execution. The
planner owns one root, all candidate plans and the worker pool for one solve.
"""
import copy
import itertools
import threading
import time
from concurrent.futures import ThreadPoolExecutor

from recovery import health, future_recovery
from combat_runtime import bind_deep_gate, has_deep_gate
from auto_policy import recommend, smoke_opening, smoke_probe_keeps, smoke_threshold
from solver_search import (DEEP_BUDGET, MULTI_POTION_LOSS, add_follow_ups, clean_no_potion, finalize_plan, first_stage,
                           focus_short, opening_plan, potion_margin_close, research_gate, research_line, search_plan,
                           stop_after_no_potion)

# A Heart win longer than this many actions is searched again at the deep budget, past the loop macro shortcut, and the
# shorter win is kept: any Heart win ends the run, and hundreds of plays are a poor watch (user, 2026-10-24).
LONG_HEART_ACTIONS = 150
STRENGTH_POTIONS = ('Strength Potion', 'SteroidPotion')  # game IDs; SteroidPotion is the Flex Potion
# After a Boss the next act heals (boss_heal): bottles are searched only past this loss or without a win.
BOSS_HEAL_POTION_LOSS = 50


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


class CombatPlanner:
    def __init__(self, sts, runtime, max_workers):
        self.sts = sts
        self.native_search = runtime
        self.max_workers = max_workers
        self.interrupt = threading.Event()
        self.searching = []
        self.reset_plans()

    def reset_plans(self):
        self.root = self.root_game = None
        self.deep_gate = None
        self.selected_branch = 'no-potion'
        self.plan = None
        self.smoke_opening = False
        self.branches = {}
        self.branch_info = []
        self.manual_choice = False

    def configure(self, game, resolve_card):
        """Begin a headless request before importing its battle, discarding the previous result."""
        self.reset_plans()
        self.native_search.configure(game, resolve_card, self.interrupt)

    def input_fingerprint(self):
        return self.root.state_digest()

    def plan_ready(self, view):
        """Optional execution adapter hook. Headless users read plan and branches."""

    def phase(self, name):
        if hasattr(self, 'on_phase'):
            self.on_phase(name)

    # Keep the existing consumer API while sharing the implementation.
    finalize_plan = staticmethod(finalize_plan)

    def search_plan(self, root, budget, slots, credit, index, kill_thieves, generated, initial_plan=None):
        return search_plan(self.native_search, root, budget, slots, credit, index,
                           kill_thieves, generated, game=self.root_game,
                           interrupt=self.interrupt, initial_plan=initial_plan, deep_gate=self.deep_gate)

    def plan_imported(self, battle, view, budget):
        """Call after configuration and importing the battle. Only view['game'] is required."""
        self.reset_plans()
        self.root = battle.clone()
        before = self.input_fingerprint()
        self.phase('搜索战斗路线')
        started = time.monotonic()
        self.root_game = copy.deepcopy(view['game'])
        credit, _ = future_recovery(self.root_game)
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
                self.plan = dict(self.native_search.plan(self.root, budget,
                    list(names), 0, 0, False, True))
                long_win = self.plan['outcome'] == 1 and len(self.plan['actions']) > LONG_HEART_ACTIONS
                short = focus_short(self.root_game, self.plan)
                if (self.plan['outcome'] != 1 or long_win or short) and budget < DEEP_BUDGET and not self.interrupt.is_set():
                    refined = dict(self.native_search.plan(self.root, DEEP_BUDGET,
                        list(names), 0, 0, False, True))
                    if (refined['value'] > self.plan['value'] if not long_win or short else
                            refined['outcome'] == 1 and len(refined['actions']) < len(self.plan['actions'])):
                        self.plan = refined
                self.plan = self.finalize_plan(self.root, self.plan)
                replay = self.root.clone()
                for bits in self.plan['actions']:
                    self.native_search.execute(replay, bits & 0xffffffff)
                if int(replay.outcome) != self.plan['outcome'] or replay.player.cur_hp != self.plan['hp']:
                    raise RuntimeError('心脏路线回放与搜索结果不一致')
                if before != self.input_fingerprint():
                    raise RuntimeError('搜索修改了输入快照')
                self.plan['seconds'] = round(time.monotonic() - started, 2)
                self.selected_branch = 'heart-all'
                self.branches = {'heart-all': self.plan}
                self.branch_info = [self.branch_summary('heart-all', '心脏：全部资源求胜', self.plan, view)]
                self.plan_ready(view)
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
        # With a required Brew order, a clean win cannot skip singles. Only the elite gate needs the opening result.
        parallel_brew = (self.max_workers >= 4 and budget == 8000 and brew_order and len(potions) == 2 and not fast_boss
                         and not smoke_slots and not has_deep_gate(self.root_game) and not self.interrupt.is_set())
        if budget == 8000 and not fast_boss and potions and not smoke_slots and not parallel_brew:
            self.searching = [(0, 'no-potion', '不用药')]
            try:
                initial_seconds = time.monotonic()
                initial_plan = opening_plan(self.native_search, self.root, budget, [], credit, 0, False, False)
                initial_seconds = time.monotonic() - initial_seconds
            except BaseException:
                self.native_search.cancel()
                self.searching = []
                raise
            clean_regular = clean_no_potion(self.root_game, initial_plan,
                                            lambda: health(initial_plan, self.root_game, True)['loss'],
                                            quiet_loss, toolbox_selection(view['game']))
        self.deep_gate = bind_deep_gate(self.root_game, initial_plan, initial_seconds,
                                        len(potions) - len(smoke_slots))
        slots_all = [slot for slot, _ in potions]
        strength_slots = [slot for slot in slots_all
                          if view['game']['potions'][slot]['id'] in STRENGTH_POTIONS]
        stages = first_stage(slots_all, smoke_slots, strength_slots, fast_boss, clean_regular, brew_order)
        if parallel_brew:
            # The only pair contains Brew regardless of the singles' loss. Keep its normal collection order.
            add_follow_ups(stages, stages[0], self.root_game, [], quiet_loss, fast_boss, slots_all,
                           smoke_slots, brew_slots, brew_order, self.interrupt)

        def costly(plan):
            return not plan.get('memory_capped') and (
                plan['outcome'] != 1 or health(plan, self.root_game, True)['loss'] > 2 * MULTI_POTION_LOSS)

        # A fourth worker can try the pair while three costly openings refine. The ordinary
        # follow-up gate still decides whether to collect it. Keep timed elite probes unchanged.
        overlap = (self.max_workers >= 4 and initial_plan is not None and len(potions) == 2
                   and not brew_slots and not quiet_loss and self.deep_gate is None and costly(initial_plan))
        self.searching = []
        pool = ThreadPoolExecutor(max_workers=min(self.max_workers, max(1, 2 ** len(potions))))
        try:
            futures = {}
            for stage in stages:
                probes = {}
                jobs = itertools.chain.from_iterable(stages) if parallel_brew and stage is stages[0] else stage
                for slots in jobs:
                    if slots in futures:
                        continue
                    index = len(self.searching)
                    branch_id = 'no-potion' if not slots else 'potion-' + '+'.join(map(str, slots))
                    self.searching.append((index, branch_id, '+'.join(names[i] for i in slots) or '不用药'))
                    if any(slot in smoke_slots for slot in slots):
                        futures[slots] = pool.submit(self.native_search.plan, self.root, 1,
                            list(slots), credit, index, False, False, False, True)
                        continue
                    if overlap and len(slots) == 1:
                        probe = pool.submit(opening_plan, self.native_search, self.root, budget,
                                            list(slots), credit, index, False, False)
                        probes[slots] = index, probe
                        continue
                    futures[slots] = pool.submit(self.search_plan, self.root, budget,
                                                 list(slots), credit, index, False,
                                                 generated_potions(view['game'], slots, budget),
                                                 **({'initial_plan': initial_plan}
                                                    if not slots and initial_plan is not None else {}))
                for slots, (index, probe) in probes.items():
                    if probe.exception() is not None:
                        futures[slots] = probe  # potion_branch handles failed openings as usual
                        overlap = False
                        continue
                    first = probe.result()
                    overlap = overlap and costly(first)
                    futures[slots] = pool.submit(self.search_plan, self.root, budget, list(slots), credit,
                                                 index, False, False, initial_plan=first)
                if probes and overlap and not self.interrupt.is_set():
                    index = len(self.searching)
                    self.searching.append((index, 'potion-' + '+'.join(map(str, slots_all)), '+'.join(names.values())))
                    futures[tuple(slots_all)] = pool.submit(self.search_plan, self.root, budget, slots_all,
                                                            credit, index, False, False)
                if () in stage:
                    self.plan = dict(futures[()].result())
                    self.plan['seconds'] = round(time.monotonic() - started, 2)
                    if before != self.input_fingerprint():
                        raise RuntimeError('搜索修改了输入快照')
                    self.selected_branch = 'no-potion'
                    self.branches = {'no-potion': self.plan}
                    self.branch_info = [self.branch_summary('no-potion', '不主动用药', self.plan, view)]
                    if self.plan.get('boss_fast_finish'):
                        break
                    if stop_after_no_potion(self.root_game, self.plan, lambda: self.branch_info[0]['loss'], quiet_loss,
                                            toolbox_selection(view['game']), smoke_slots, brew_order, budget, brew_slots):
                        break
                for slots in stage:
                    if slots:
                        self.potion_branch(slots, names, futures[slots], started, view, budget)
                if self.interrupt.is_set():
                    break
                if not parallel_brew:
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
                         if plan['outcome'] == int(self.sts.Outcome.PLAYER_VICTORY)]
            if available:
                key, plan = max(available, key=lambda pair: pair[1]['value'])
                if plan['value'] > self.plan['value']:
                    self.selected_branch, self.plan = key, plan
                    self.branch_info.sort(key=lambda branch: branch['id'] != key)
        self.plan_ready(view)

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
        context = self.root_game.get('solver_auto_context', {})
        simulations = context.get('smoke_probe_budget', 12000)
        if type(simulations) is not int or not 1 <= simulations <= DEEP_BUDGET:
            simulations = 12000
        self.searching = [(0, 'no-potion', '无药烟雾弹预检')]
        # The probe decides whether to burn the bomb and forfeit the rewards: it runs its own budget setting, never the
        # acts 1-3 divided one (F35 hallway: 1/10 found only a 15-loss win and escaped; undivided found 9 and kept).
        plan = self.native_search.plan_unscaled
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
                                  if p.get('can_use') and p['id'] in STRENGTH_POTIONS]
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
            if before != self.input_fingerprint():
                raise RuntimeError('搜索修改了输入快照')
            self.plan_ready(view)
        finally:
            self.native_search.cancel()
            self.searching = []

    def solve_thief(self, view, budget, credit, started, before, potions):
        """Show forced-kill and HP-preserving lines for the player to choose from."""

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
                    won = plan['outcome'] == int(self.sts.Outcome.PLAYER_VICTORY)
                    # min-loss keeps a losing line when nothing wins (1 HP), as solve() does.
                    if not won and branch_id != 'min-loss':
                        continue
                    if forced and plan['escaped_thieves']:
                        continue
                    plan['seconds'] = round(time.monotonic() - started, 2)
                    plan['potion_slots'] = option
                    used = any(self.sts.SearchAction.from_bits(bits & 0xffffffff).action_type
                               == self.sts.SearchActionType.POTION for bits in plan['actions'])
                    if branch_id == 'kill-thief' and used:
                        raise ValueError('不交药路线包含用药动作')
                    if branch_id == 'kill-thief-potion' and not used:
                        continue
                    old = best.get(branch_id)
                    old_won = old is not None and old['outcome'] == int(self.sts.Outcome.PLAYER_VICTORY)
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
                    used = any(self.sts.SearchAction.from_bits(bits & 0xffffffff).action_type
                               == self.sts.SearchActionType.POTION for bits in plan['actions'])
                    label = name + (' · 用药' if used and branch_id == 'min-loss' else '')
                    self.branch_info.append(self.branch_summary(branch_id, label, plan, view))
                else:
                    self.branch_info.append({'id': branch_id, 'name': name, 'available': False,
                                             'message': '本轮未找到完整路线'})
        finally:
            self.native_search.cancel()
            pool.shutdown(wait=True, cancel_futures=True)
            self.searching = []
        if before != self.input_fingerprint():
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
        self.plan_ready(view)

    def potion_branch(self, slots, names, future, started, view, budget):
        """Validate initial bottles; deep and brew plans may also use generated bottles."""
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
                action = self.sts.SearchAction.from_bits(bits & 0xffffffff)
                if action.action_type == self.sts.SearchActionType.POTION:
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
            if not uses and not (smoke and plan['outcome'] == int(self.sts.Outcome.PLAYER_VICTORY)):
                # The native result does not say whether bottle lines were explored, only whether
                # the search was cut short and whether its best line wins while keeping the bottles.
                if self.interrupt.is_set() or plan.get('memory_capped'):
                    message = '搜索提前结束，未找到使用路线'
                elif plan['outcome'] == int(self.sts.Outcome.PLAYER_VICTORY):
                    message = '搜索完成，最佳胜线保留药水'
                else:
                    message = '本轮搜索未找到使用路线'
                self.branch_info.append({'id': branch_id, 'name': name, 'available': False,
                                         'message': message})
                return
            from plan_reduction import drop_potions
            won = plan['outcome'] == int(self.sts.Outcome.PLAYER_VICTORY)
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
                label = ('T1 收割致胜 · 保留烟雾弹' if plan['outcome'] == int(self.sts.Outcome.PLAYER_VICTORY)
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
        won = plan['outcome'] == int(self.sts.Outcome.PLAYER_VICTORY)
        if 'potion_uses' not in plan:
            # Thief searches also consume bottles; never infer use from branch names.
            used = set()
            for bits in plan['actions']:
                action = self.sts.SearchAction.from_bits(bits & 0xffffffff)
                if action.action_type == self.sts.SearchActionType.POTION:
                    slot = int(action.source_idx)
                    if view['game']['potions'][slot]['id'] != 'Potion Slot':
                        used.add(slot)
            plan['potion_uses'] = [{'slot': slot} for slot in sorted(used)]
        return {'id': branch_id, 'name': name, 'available': True,
                'won': won, 'escaped': plan['outcome'] == int(self.sts.Outcome.PLAYER_ESCAPE), 'potion_gain': plan.get('potion_gain', 0),
                'empty_potion_slots': plan.get('empty_potion_slots', 0),
                'smoke_stop_loss': plan.get('smoke_stop_loss', False),
                'potion_uses': plan.get('potion_uses', []),
                'focus': plan.get('focus', 0),
                **health(plan, view['game'], won)}
