"""Execute the P300 reuse plan against original-game decision boundaries."""
from __future__ import annotations

from collections import deque
import importlib
import json
from pathlib import Path
import time

from sim_patch.parity.adapter import Comparator, ActionMapper, IdentityDifference
from sim_patch.parity.core import sha256, differences
from steam.rng_contract import validate


def check_selection_screen(view, battle, sts):
    """Refuse a card play while the game is on a hand picker.

    The plan is searched for one decision boundary. If the game opened a picker the
    plan does not know about, its next action belongs to a different boundary, and the
    game answers the card play with InvalidCommandException instead of a state diff.
    """
    screen = view["game"].get("screen_type")
    if screen in ("HAND_SELECT", "GRID") and battle.input_state != sts.InputState.CARD_SELECT:
        raise ValueError("游戏正在选牌，模拟计划却要出牌：请重新计算后再执行。")


class LiveSearch:
    def __init__(self, runtime: Path, repo: Path, simulations=32000, boss_multiplier=12.0):
        self.runtime = runtime.resolve()
        manifest = json.loads((self.runtime / "live-manifest.json").read_text())
        for name, expected in manifest["engine_files"].items():
            if sha256(self.runtime / "engine" / name) != expected:
                raise ValueError("frozen live engine changed: " + name)
        self.comparator = Comparator(self.runtime / "engine", repo)
        self.sts = self.comparator.sts
        self.native = importlib.import_module("live_combat_search")
        if Path(self.native.__file__).resolve().parent != self.runtime / "engine":
            raise ValueError("live search loaded from another runtime")
        self.simulations, self.boss_multiplier = simulations, boss_multiplier
        self.actions = deque()
        self.battle = None
        self.mapper = None
        self.pending_multi = None
        self.pending_single = None
        self.plans = 0
        self.planned_roots = set()

    def replan(self, view, recorded_plan=None):
        # Discard all state from the stale plan before importing the authority.
        self.actions.clear()
        self.battle = None
        self.mapper = None
        self.pending_multi = None
        self.pending_single = None
        errors = validate(view, require_oracle=True)
        if errors:
            raise ValueError("original RNG export incomplete: " + repr(errors))
        battle = self.comparator.import_battle(view, require_search_state=True)
        selection = None
        if view["game"]["screen_type"] != "NONE":
            from steam.selection_import import start_selection
            selection = start_selection(self.comparator, view)
            self.native.import_start_selection(battle, selection)
        comparison = self.comparator.compare_battle(view, battle)
        if comparison["differences"]:
            raise ValueError("import does not reproduce original: " + repr(comparison["differences"]))
        before = self.comparator.clone_fingerprint(battle)
        from sim_patch.parity.core import digest
        root_key = digest(dict(fingerprint=before,search_state=dict(self.native.search_state(battle)),
                              selection=json.loads(json.dumps(selection,default=int)), floor=view['game']['floor']))
        if root_key in self.planned_roots:
            raise ValueError('same actual state was already planned; refusing repeat search')
        self.planned_roots.add(root_key)
        started = time.monotonic()
        if recorded_plan is None:
            plan = dict(self.native.plan_reusing(battle, self.simulations, self.boss_multiplier))
        else:
            root_diff=differences(recorded_plan['import_comparison']['actual'],comparison['actual'])
            if root_diff:raise ValueError('recorded plan root differs: '+repr(root_diff[:8]))
            plan={k:v for k,v in recorded_plan.items() if k not in ('import_comparison','seconds')}
            plan['replayed_plan']=True
        if before != self.comparator.clone_fingerprint(battle):
            raise RuntimeError("search mutated the caller's battle")
        self.battle = battle
        self.mapper = ActionMapper(self.comparator, battle, view)
        self.actions.extend(plan["actions"])
        self.plans += 1
        return {**plan, "root_key": root_key, "search_state": dict(self.native.search_state(battle)), "seconds": time.monotonic() - started, "import_comparison": comparison,
                "start_selection": (json.loads(json.dumps(selection,default=int)) if selection else None), "base_simulations": self.simulations}

    def next_action(self, view):
        if self.battle is None:
            raise ValueError("no active plan; import and plan before executing")
        game, available = view["game"], view["available_commands"]
        # A Java hand picker may need confirmation after the native selection
        # has resolved. This is a UI acknowledgement, not another search action,
        # and it is still owed when that selection was the plan's last action.
        if self.confirmation(view):
            if "confirm" not in available:
                raise ValueError("original selection still pending after native resolution")
            if self.pending_single is not None:
                self.pending_single = (*self.pending_single[:-1], True)
            return None, "confirm"
        check_selection_screen(view, self.battle, self.sts)
        if not self.actions:
            raise ValueError("no active plan; import and plan before executing")
        action = self.sts.SearchAction.from_bits(self.actions[0] & 0xffffffff)
        if not action.is_valid(self.battle):
            raise RuntimeError("saved plan action is invalid in its own prediction")
        if self.battle.input_state == self.sts.InputState.CARD_SELECT:
            info = self.native.selection_info(self.battle)
            options = game["screen_state"].get("cards", game["screen_state"].get("hand", []))
            if action.action_type == self.sts.SearchActionType.SINGLE_CARD_SELECT:
                index = int(action.select_idx)
                if "option_ids" in info:
                    option = options[index] if index < len(options) else {}
                    if (option.get("id") != info["option_ids"][index]
                            or bool(option.get("upgrades")) != info["option_upgraded"]):
                        raise ValueError("choose-one option differs from the predicted card")
                    return action, f"choose {index}"
                if "generated_cards" in info:
                    if info["task"] == "CODEX" and index == 3:
                        if not (game["screen_state"].get("skip_available") or "skip" in available or "return" in available):
                            raise ValueError("Codex skip is not available in the original")
                        return action, "skip"
                    expected = int(info["generated_cards"][index])
                    if index >= len(options) or self.comparator.bridge.card_snapshot(options[index])["id"] != expected:
                        raise ValueError("generated selection candidate differs from the predicted card")
                    return action, f"choose {index}"
                uuid = self._selection_uuid(info["source_pile"], index, options)
                # Only a pick that resolves the native selection leaves a pure UI confirmation. Forethought+
                # (any number, pick_count 10) keeps selecting; its confirm is the plan's MULTI_CARD_SELECT.
                if game["screen_type"] == "HAND_SELECT" and info["pick_count"] == 1:
                    self.pending_single = (self.mapper, self._picker_context(game), uuid,
                        self.comparator.original_card(options[self._option_index(options, uuid)]),
                        sorted(card["uuid"] for card in options if card["uuid"] != uuid), False)
                return action, f"choose {self._option_index(options, uuid)}"
            if action.action_type != self.sts.SearchActionType.MULTI_CARD_SELECT:
                raise ValueError("unsupported native selection action")
            if self.pending_multi is None:
                indices = [int(index) for index in action.selected_idxs]
                # Native chooseGambleCards/chooseExhaustCards remove cards in
                # descending hand order. Java preserves click order, including
                # discard/exhaust trigger order, so send that exact sequence.
                if info["task"] in ("GAMBLE", "EXHAUST_MANY"):
                    indices.sort(reverse=True)
                elif info["task"] == "SCRY":
                    # A scry pick counts from the top of the draw pile, whose last card is the top one; the grid
                    # lists them top first and the clicks go in that order, which is the order the engine discards.
                    indices = [len(self.battle.draw_pile) - 1 - index for index in indices]
                self.pending_multi = {"action": action, "picked": [], "remaining": deque(
                    self._selection_uuid(info["source_pile"], index, options) for index in indices)}
            if self.pending_multi["remaining"]:
                uuid = self.pending_multi["remaining"].popleft()
                self.pending_multi["picked"].append(uuid)
                return None, f"choose {self._option_index(options, uuid)}"
            if "confirm" not in available:
                raise ValueError("multi-card selection lacks its original confirmation")
            return action, "confirm"
        snapshot = self.comparator.bridge.build_snapshot(view["game"])
        command = self.comparator.bridge.action_command(action, self.battle, snapshot).lower()
        return action, command

    def multi_picker_open(self, view):
        """True while the picker the plan's multi-card selection is clicked in still waits for it.

        Java closes a picker as soon as its last pick is clicked when the pick count is reached, and the
        next action may open another picker at once (Well-Laid Plans retain, then Tools of the Trade discard
        at the next turn start). A picker that no longer holds the planned picks as selected is that next one.
        """
        game = view["game"]
        if game["screen_type"] == "NONE":
            return False
        pending = self.pending_multi
        state = game.get("screen_state") or {}
        if pending["remaining"] or "selected" not in state:
            return True
        chosen = {card.get("uuid") for card in state["selected"]}
        return all(uuid in chosen for uuid in pending["picked"])

    def _selection_uuid(self, pile, index, options):
        unique_id = getattr(self.battle, pile)[index].unique_id
        # Native IDs may be reused after a purged copy disappears. Restrict the
        # inverse lookup to the current observed picker, retaining strict unique
        # identity matching rather than choosing by card name or position.
        current = {card["uuid"] for card in options}
        candidates = [uuid for uuid, mapped in self.mapper.uuids.items()
                      if mapped == unique_id and uuid in current]
        if len(candidates) != 1:
            raise ValueError("selection card has no unique original identity")
        return candidates[0]

    @staticmethod
    def _option_index(options, uuid):
        matches = [i for i, card in enumerate(options) if card.get("uuid") == uuid]
        if len(matches) != 1:
            raise ValueError("planned selection card is absent or ambiguous in the original picker")
        return matches[0]

    def accept(self, action, view):
        errors = validate(view, require_oracle=True)
        if errors:
            self.actions.clear()
            raise ValueError("post-action RNG export incomplete: " + repr(errors))
        if action is None:
            if self.pending_multi is not None:
                if self.multi_picker_open(view):
                    return {"differences": [], "observed_match": False,
                            "gaps": [{"kind": "multi_selection_transport_pending"}]}
                if self.pending_multi["remaining"]:
                    raise ValueError("original picker closed before the planned selection completed")
                action = self.pending_multi["action"]
            else:
                return self._compare(view)
        if (int(action.bits) & 0xffffffff) != (self.actions[0] & 0xffffffff):
            raise ValueError("executed action differs from pending plan")
        action.execute(self.battle)
        self.actions.popleft()
        self.pending_multi = None
        return self._compare(view)

    def _compare(self, view, tolerated=()):
        """tolerated: path prefixes the caller accepts; only other differences drop the plan."""
        if self.confirmation(view):
            return {'differences': [], 'observed_match': False,
                    'gaps': [{'kind': 'original_selection_confirmation_pending'}]}
        comparison = self.comparator.compare_battle(view, self.battle)
        if any(not d.get("path", "").startswith(tolerated) for d in comparison["differences"]):
            self.actions.clear()
        elif view["game"].get("screen_type") == "NONE" and self.battle.input_state == self.sts.InputState.PLAYER_NORMAL:
            try:
                self.mapper.refresh(self.battle, view)
            except IdentityDifference as error:
                comparison["differences"].append(error.difference)
                comparison["observed_match"] = False
                self.actions.clear()
        return comparison

    def confirmation(self, view):
        pending = self.pending_single
        game = view['game']
        if pending is not None:
            mapper, context, uuid, card, remaining, confirming = pending
            selected = game.get('screen_state', {}).get('selected', [])
            if mapper is not self.mapper or game['screen_type'] != 'HAND_SELECT' or not selected:
                self.pending_single = None
            else:
                if confirming:
                    raise ValueError('original selection confirmation has not settled')
                if (context != self._picker_context(game) or len(selected) != 1
                        or selected[0].get('uuid') != uuid
                        or self.comparator.original_card(selected[0]) != card
                        or sorted(c['uuid'] for c in game['screen_state']['hand']) != remaining):
                    raise ValueError('original selected card or picker context differs from the planned selection')
                return True
        return (self.battle is not None and self.pending_multi is None and
                view['game']['screen_type'] in ('HAND_SELECT','GRID') and
                'confirm' in view['available_commands'] and
                (self.battle.input_state == self.sts.InputState.PLAYER_NORMAL or
                 self.battle.outcome != self.sts.Outcome.UNDECIDED))

    @staticmethod
    def _picker_context(game):
        combat = game['combat_state']
        return (combat['turn'], combat.get('cards_played_this_turn'),
                combat.get('card_in_play', {}).get('uuid'),
                json.dumps(game.get('solver_selection', {}).get('current_action'), sort_keys=True))
