"""Search from a scry grid, choose-one screen or Tools of the Trade discard already open.

The live game can ask for a plan while a picker is open: Foresight and Melange open a scry at the start of a
turn, Wish and Stance Potion open the choose-one screen. This builds those boards from the recorded live root,
imports them with the same path the backend uses (`start_selection` -> `import_start_selection`), and checks that
the picker state compares clean against the game, that the search enumerates the screen's choices, that the plan's
first action leaves as the Java command for that screen, and that an unsafe picker is refused instead of guessed.

Needs the built runtime, not the game.
"""
import copy
import json
from pathlib import Path
import sys
import struct
import tempfile

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "overlay"))
sys.path.insert(0, str(REPO / "tools"))
from backend import Advisor, start_selection, view_from_state  # noqa: E402
import check_coverage_gaps as gaps  # noqa: E402
import check_watcher_parity as parity  # noqa: E402
from sim_patch.parity.adapter import ActionMapper  # noqa: E402

CARD_ACTION = "com.megacrit.cardcrawl.actions.utility.%s"
SCREEN = dict(selected_cards=[], for_upgrade=False, for_transform=False, for_purge=False, confirm_up=False)


def card(name, number, cost=1, upgrades=0):
    entry = gaps.card(name, upgrades=upgrades, cost=cost)
    entry.update(uuid="00000000-0000-0000-0001-%012d" % number, name=name, has_target=False, target="NONE",
                 type="SKILL", rarity="COMMON", purge_on_use=False, dont_trigger_on_use=False,
                 return_to_hand=False, base_damage=-1, damage=-1, base_block=-1, block=-1,
                 magic_number=-1, base_magic_number=-1, exhausts=False, ethereal=False)
    return entry


def picker_view(root, search, screen_type, screen_state, current, pending=(), in_play=None, draw=(), commands=()):
    view = parity.watcher_view(root, search.sts.STANCE_NAMES[0])
    game, combat = view["game"], view["game"]["combat_state"]
    combat["hand"], combat["draw_pile"] = [], list(draw)
    combat["card_in_play"] = in_play
    game["screen_type"], game["screen_state"] = screen_type, screen_state
    view["live_run"] = dict(queued_cards=[], pending_actions=list(pending), current_action=dict(
        amount=screen_state.get("num_cards", 1), **{"class": current, "class_full": "x." + current}))
    view["available_commands"] = list(commands)
    return view


def imported(view):
    return {**view, "game": {**view["game"], "seed": int(view["game"]["seed"]) % (1 << 64)}}


def refused(search, view, why):
    try:
        start_selection(search.comparator, view)
    except ValueError:
        return
    raise AssertionError("unsafe picker accepted: " + why)


def check_prior_layout(native, battle, legal):
    # With x = 10 * selection feature 30, the two hidden layers give
    # [x, 1-x, 0] and [1-x, 5-x]. Non-square weights catch swapped strides.
    first = [0.] * (3 * 42)
    first[30], first[42 + 30] = 10., -10.
    weights = ([0.] * (512 + 64) + first + [0., 1., -1.]
               + [1., 2., 3., 4., 5., 6.] + [-1., 0.] + [3., 1., 7.])
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / 'picker.bin'
        path.write_bytes(struct.pack(f'<6i{len(weights)}f', 0x4e4e5031, 40, 1, 1, 3, 2, *weights))
        try:
            native.nn_load(str(path))
            assert native.nn_logits(battle, [a.bits for a in legal]) == [15., 11.]
        finally:
            native.nn_load(str(REPO / 'overlay/nn/scorer-v2.bin'))


def check_tools_discard(advisor, root):
    # F39, seed 4398009646825897501: the extra draw is already in hand, no card is resolving.
    state = copy.deepcopy(root)
    s = advisor.search
    game = state["game_state"]
    game["class"] = "THE_SILENT"
    combat = game["combat_state"]
    hand = [card("Defend_G", 1), card("Backflip", 2), card("Defend_G", 3), card("Deflect", 4, cost=0)]
    combat.update(turn=2, cards_played_this_turn=0, hand=hand, discard_pile=[], draw_pile=[card("Defend_G", 5)])
    combat["player"].update(energy=3, powers=[dict(id="Tools Of The Trade", amount=1)])
    game["screen_type"] = "HAND_SELECT"
    screen = game["screen_state"] = dict(hand=hand, selected=[], max_cards=1, can_pick_zero=False)
    state["available_commands"] = ["choose"]
    common = "com.megacrit.cardcrawl.actions.common."
    action = {"class": "DiscardAction", "class_full": common + "DiscardAction", "amount": 1,
              "source": {"kind": "player"}, "target": {"kind": "player"}}
    enable = {"class": "EnableEndTurnButtonAction", "class_full": common + "EnableEndTurnButtonAction"}
    live = game["solver_selection"] = dict(queued_cards=[], pending_actions=[enable], current_action=action)
    view = view_from_state(state)
    advisor.solve(view, 2000)
    reply = advisor.result(view)
    assert reply["status"] == "ready" and reply["branch_current"] and reply["command"].startswith("choose "), reply
    assert s.native.selection_info(s.battle)["task"] == "DISCARD_ONE"
    chosen = hand[int(reply["command"].split()[1])]
    combat["hand"] = screen["hand"] = [c for c in hand if c != chosen]
    screen["selected"] = [chosen]
    view["available_commands"] = ["confirm"]
    advisor.advance(view, 2000)
    assert advisor.result(view)["command"] == "confirm"
    game.update(screen_type="NONE", screen_state={})
    combat["discard_pile"] = [chosen]
    combat["cards_discarded_this_turn"] += 1
    view["available_commands"] = ["play", "end"]
    advisor.advance(view, 2000)
    assert s.battle.input_state == s.sts.InputState.PLAYER_NORMAL
    assert not s.comparator.compare_battle(view, s.battle)["differences"]

    # Stacked powers require exactly two cards, without another draw.
    game["screen_type"], game["screen_state"] = "HAND_SELECT", screen
    combat["hand"] = screen["hand"] = hand
    combat["discard_pile"], screen["selected"] = [], []
    combat["cards_discarded_this_turn"] -= 1
    action["amount"] = screen["max_cards"] = combat["player"]["powers"][0]["amount"] = 2
    view["available_commands"] = ["choose"]
    battle = s.comparator.import_battle(imported(view), require_search_state=True)
    s.native.import_start_selection(battle, start_selection(s.comparator, view))
    assert s.native.selection_info(battle)["task"] == "DISCARD_MANY"
    picks = s.sts.get_legal_actions(battle)
    assert len(picks) == 6 and all(len(pick.selected_idxs) == 2 for pick in picks)
    picks[0].execute(battle)
    assert (len(battle.hand), len(battle.discard_pile), len(battle.draw_pile)) == (2, 2, 1)

    for change in (dict(selected=[hand[0]]), dict(max_cards=1), dict(can_pick_zero=True),
                   dict(hand=[hand[2], hand[1], hand[0], hand[3]])):
        refused(s, {**view, "game": {**game, "screen_state": dict(screen, **change)}}, str(change.keys()))
    for change in (dict(queued_cards=["card"]), dict(pending_actions=[{"class": "UnknownAction"}]),
                   dict(current_action=dict(action, class_full="mod.DiscardAction"))):
        refused(s, {**view, "live_run": dict(live, **change)}, str(change.keys()))
    combat["player"]["powers"] = []
    refused(s, view, "discard without Tools of the Trade")


def main():
    advisor = Advisor()
    s = advisor.search
    sts = s.sts
    root = json.loads((REPO / "overlay/test/live-root.json").read_text(encoding="utf-8"))
    neutral = sts.STANCE_NAMES[0]
    check_tools_discard(advisor, root)

    # ---- A scry open at the start of a turn (Foresight): top three of eight shown, the draw of 5 still queued ----
    names = ["Eruption", "Vigilance"] * 4
    draw = [card(name, i + 1, cost=1 if name == "Eruption" else 2) for i, name in enumerate(names)]  # bottom first
    for entry in draw:
        entry.update(has_target=entry["id"] == "Eruption", target="MONSTER" if entry["id"] == "Eruption" else "SELF")
    shown = [draw[-1], draw[-2], draw[-3]]
    draw_action = {"class": "DrawCardAction", "class_full": "com.megacrit.cardcrawl.actions.common.DrawCardAction",
                   "amount": 5}
    queue = [draw_action, {"class": "EnableEndTurnButtonAction", "class_full": "x.EnableEndTurnButtonAction"}]
    screen = dict(SCREEN, cards=shown, num_cards=3, any_number=True)
    scry = picker_view(root, s, "GRID", screen, "ScryAction", queue, draw=draw,
                       commands=["choose", "confirm", "key", "click", "wait", "state"])
    spec = start_selection(s.comparator, scry)
    assert spec["task"] == "SCRY" and spec["pick_count"] == 3 and [a["kind"] for a in spec["queue"]] == ["draw"], spec
    battle = s.comparator.import_battle(imported(scry), require_search_state=True)
    s.native.import_start_selection(battle, spec)
    assert battle.input_state == sts.InputState.CARD_SELECT
    info = s.native.selection_info(battle)
    assert info["task"] == "SCRY" and info["pick_count"] == 3 and info["source_pile"] == "draw_pile", info
    assert not s.comparator.compare_battle(scry, battle)["differences"]
    legal = sts.get_legal_actions(battle)
    assert len(legal) == 8 and all(a.action_type == sts.SearchActionType.MULTI_CARD_SELECT for a in legal), len(legal)
    # The scorer-v2 ordering shortcut relies on identical inputs for every subset.
    bits, dense, cards, potions = advisor.native_search.nn_candidates(battle)
    assert set(bits) == {a.bits for a in legal}
    assert len({(tuple(row), c, p) for row, c, p in zip(dense, cards, potions)}) == 1

    # The picks leave as clicks on the grid, top card first, then the grid's own confirmation; the queued draw follows.
    mapper = ActionMapper(s.comparator, battle, scry)
    s.battle, s.mapper = battle, mapper
    s.actions.clear()
    action = sts.SearchAction(sts.SearchActionType.MULTI_CARD_SELECT, 0b101)
    s.actions.append(int(action.bits))
    s.pending_multi = None
    sent = []
    for _ in range(3):
        chosen, command = s.next_action(scry)
        sent.append(command)
    assert sent == ["choose 0", "choose 2", "confirm"], sent
    assert chosen is not None and int(chosen.bits) == int(action.bits)
    chosen.execute(battle)
    assert [c.id.name for c in battle.discard_pile] == ["VIGILANCE", "VIGILANCE"], [c.id.name for c in battle.discard_pile]
    assert len(battle.draw_pile) == 1 and len(battle.hand) == 5, (len(battle.draw_pile), len(battle.hand))

    # The search itself starts inside the picker and its reply is a grid command.
    advisor.solve(scry, 2000)
    assert advisor.plan["simulations"] > 0 and not advisor.plan.get("mid_turn_pick"), advisor.plan
    reply = advisor.result(scry)
    assert reply["status"] == "ready" and reply["command"].split()[0] in ("choose", "confirm"), reply

    refused(s, {**scry, "game": {**scry["game"], "screen_state": dict(screen, selected_cards=[shown[0]])}},
            "a scry the player already clicked")
    refused(s, {**scry, "game": {**scry["game"], "screen_state": dict(screen, cards=list(reversed(shown)))}},
            "a grid that is not the top of the draw pile")
    refused(s, {**scry, "game": {**scry["game"], "screen_state": dict(screen, any_number=False)}},
            "a grid that is not an any-number scry")
    refused(s, {**scry, "live_run": {**scry["live_run"], "pending_actions": queue + [{"class": "UnmappedAction"}]}},
            "an unmapped queued action")

    # ---- Stance Potion: Wrath or Calm, nothing else queued ----
    wrath, calm = card("Wrath", 90, cost=-2), card("Calm", 91, cost=-2)
    stance = picker_view(root, s, "CARD_REWARD", dict(cards=[wrath, calm], skip_available=False, bowl_available=False),
                         "ChooseOneAction", commands=["choose", "key", "click", "wait", "state"])
    spec = start_selection(s.comparator, stance)
    assert spec == dict(task="CHOOSE_ONE", kind=0, queue=[]), spec
    battle = s.comparator.import_battle(imported(stance), require_search_state=True)
    s.native.import_start_selection(battle, spec)
    assert not s.comparator.compare_battle(stance, battle)["differences"]
    legal = sts.get_legal_actions(battle)
    assert [int(a.select_idx) for a in legal] == [0, 1], legal
    assert len({tuple(row) for row in advisor.native_search.nn_candidates(battle)[1]}) == 2
    info = s.native.selection_info(battle)
    assert info["option_ids"] == ["Wrath", "Calm"] and "source_pile" not in info, info
    s.battle, s.mapper, s.pending_multi = battle, ActionMapper(s.comparator, battle, stance), None
    s.actions.clear()
    s.actions.append(int(legal[1].bits))
    assert s.next_action(stance)[1] == "choose 1"
    swapped = {**stance, "game": {**stance["game"], "screen_state": dict(cards=[calm, wrath])}}
    try:
        s.next_action(swapped)
    except ValueError:
        pass
    else:
        raise AssertionError("options in another order must not be clicked by position")
    legal[0].execute(battle)
    assert battle.player.stance == sts.STANCE_NAMES[2], battle.player.stance  # Wrath
    advisor.solve(stance, 2000)
    reply = advisor.result(stance)
    assert reply["status"] == "ready" and reply["command"] in ("choose 0", "choose 1"), reply
    refused(s, picker_view(root, s, "CARD_REWARD", dict(cards=[calm, wrath]), "ChooseOneAction"), "Calm before Wrath")

    # ---- Wish: the card in play is still waiting for its UseCardAction behind the choice ----
    for upgraded in (0, 1):
        wish = card("Wish", 80, cost=3, upgrades=upgraded)
        options = [card(name, 81 + i, cost=-2, upgrades=upgraded)
                   for i, name in enumerate(["BecomeAlmighty", "FameAndFortune", "LiveForever"])]
        finish = {"class": "UseCardAction", "class_full": CARD_ACTION % "UseCardAction", "targetCard": wish,
                  "exhaustCard": True, "returnToHand": False, "reboundCard": False}
        view = picker_view(root, s, "CARD_REWARD", dict(cards=options, skip_available=False, bowl_available=False),
                           "ChooseOneAction", [finish], in_play=wish, commands=["choose", "key", "click", "wait", "state"])
        spec = start_selection(s.comparator, view)
        assert spec["task"] == "CHOOSE_ONE" and spec["kind"] == 1 + upgraded, spec
        assert [a["kind"] for a in spec["queue"]] == ["finish_card"] and spec["queue"][0]["exhaust"], spec
        battle = s.comparator.import_battle(imported(view), require_search_state=True)
        s.native.import_start_selection(battle, spec)
        assert not s.comparator.compare_battle(view, battle)["differences"]
        assert [int(a.select_idx) for a in sts.get_legal_actions(battle)] == [0, 1, 2]
        s.battle, s.mapper, s.pending_multi = battle, ActionMapper(s.comparator, battle, view), None
        s.actions.clear()
        s.actions.append(int(sts.get_legal_actions(battle)[2].bits))
        assert s.next_action(view)[1] == "choose 2"
        sts.get_legal_actions(battle)[0].execute(battle)
        assert battle.player.strength == 3 + upgraded and [c.id.name for c in battle.exhaust_pile] == ["WISH"]
        advisor.solve(view, 2000)
        reply = advisor.result(view)
        assert reply["status"] == "ready" and reply["command"].split()[0] == "choose", reply

    wish = card("Wish", 80, cost=3)
    options = [card(name, 81 + i, cost=-2) for i, name in enumerate(["BecomeAlmighty", "FameAndFortune", "LiveForever"])]
    finish = {"class": "UseCardAction", "class_full": CARD_ACTION % "UseCardAction", "targetCard": wish,
              "exhaustCard": True, "returnToHand": False, "reboundCard": False}
    base = picker_view(root, s, "CARD_REWARD", dict(cards=options), "ChooseOneAction", [finish], in_play=wish)
    refused(s, picker_view(root, s, "CARD_REWARD", dict(cards=options), "ChooseOneAction", [], in_play=wish),
            "a Wish choice without its UseCardAction")
    refused(s, picker_view(root, s, "CARD_REWARD", dict(cards=options), "ChooseOneAction", [finish]),
            "a Wish choice without the card in play")
    mixed = [dict(options[0], upgrades=1)] + options[1:]
    refused(s, {**base, "game": {**base["game"], "screen_state": dict(cards=mixed)}}, "options at two upgrade levels")
    refused(s, {**base, "game": {**base["game"], "screen_state": dict(cards=options[:2])}}, "two of Wish's three options")
    refused(s, picker_view(root, s, "CARD_REWARD", dict(cards=[wrath, calm]), "ChooseOneAction", [finish], in_play=wish),
            "a stance choice while a card is resolving")

    print("PASS: Tools of the Trade, scry, Stance Potion and Wish resume from their screens; unsafe pickers refused")


if __name__ == "__main__":
    main()
