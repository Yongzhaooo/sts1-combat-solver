"""Projections and replay against the existing native simulator.

Only initial controlled fixtures use the production importer. Expected scalar
and card values below are read from the original observation, not re-imported
simulator states. The legacy enum/monster-slot tables are recorded dependencies;
unexposed fields and selection continuations remain explicit coverage gaps.
"""
from __future__ import annotations

from collections import Counter
import copy
import importlib
import os
from pathlib import Path
import re
import sys

from .core import Observation, differences, digest, field_family, leaves, sha256, verdict

RNG_NAMES = {"ai": "aiRng", "card_random": "cardRandomRng", "misc": "miscRng",
             "monster_hp": "monsterHpRng", "potion": "potionRng", "shuffle": "shuffleRng"}
# The map-level card stream: imported and compared only when the view carries it (Foreign Influence picks with it).
CARD_RNG = ("card", "cardRng")
PILES = ("hand", "draw_pile", "discard_pile", "exhaust_pile")
# The game's orb id -> engine name, and the amounts each orb shows at Focus 0.
# Plasma ignores Focus in the game, so it must ignore it in the projection too.
ORB_IDS = {"Lightning": "LIGHTNING", "Frost": "FROST", "Dark": "DARK", "Plasma": "FUSION"}
ORB_PASSIVE_EVOKE = {"LIGHTNING": (3, 8), "FROST": (2, 5), "DARK": (6, 8), "FUSION": (1, 2)}
ORB_IGNORES_FOCUS = {"FUSION"}
# An empty orb slot should export a null id, and usually does, but the same combat
# can also report the literal string "Empty" for one slot and null for the next.
# Both mean "no orb here", so a comparison must not treat "Empty" as a filled slot
# (it is truthy, which is exactly how it slipped through).
EMPTY_ORB_IDS = frozenset({None, "", "Empty"})
PRESENTATION = {"name", "raw_description", "description", "description_visible",
                "spire_lab_observer_version", "screen_name"}


class CoverageGap(ValueError):
    pass


class IdentityDifference(ValueError):
    def __init__(self, uuid, previous, current):
        self.difference = {"path": "/card_identity/" + uuid, "kind": "identity_relation",
                           "original": "same card instance", "simulator": [previous, current]}
        super().__init__("stable original identity maps to a different simulator identity")


def load_engine(engine: Path, repo: Path):
    engine = engine.resolve()
    os.environ["STS_LIGHTSPEED_BUILD"] = str(engine)
    os.environ["ALIGNMENT_BUILD"] = str(engine)
    os.environ["STS_AGENT_ROOT"] = str(repo.resolve())
    sys.path[:0] = [str(engine), str(repo / "steam"), str(repo / "sim_patch/alignment/tests")]
    sts = importlib.import_module("slaythespire")
    if Path(sts.__file__).resolve().parent != engine:
        raise RuntimeError("a different simulator is already loaded; use a fresh process")
    return sts, importlib.import_module("steam_mcts")


def enum_key(value: str) -> str:
    value = re.sub(r"([a-z0-9])([A-Z])", r"\1_\2", value.replace("'", "").replace("-", " "))
    return re.sub(r"[^A-Za-z0-9]+", "_", value).strip("_").upper()


def rng_bits(raw: dict) -> dict:
    # Representation mapping: signed Java long and unsigned native uint64.
    return {"seed0": int(raw["seed0"]) % (1 << 64), "seed1": int(raw["seed1"]) % (1 << 64),
            "counter": int(raw["counter"])}


class Comparator:
    def __init__(self, engine: Path, repo: Path):
        self.sts, self.bridge = load_engine(engine, repo)
        self.repo = repo
        self.identity = {"engine": str(self.sts.__file__), "engine_sha256": sha256(self.sts.__file__),
                         "importer_sha256": sha256(self.bridge.__file__),
                         "projection_sha256": sha256(__file__)}

    def original_card(self, raw: dict) -> dict:
        # One alias table for the whole pipeline: build_snapshot already uses
        # bridge.CARD_ALIASES, so a second copy here silently dropped every
        # character added after the Ironclad (Strike_B -> STRIKE_B, for one).
        name = self.bridge.CARD_ALIASES.get(raw["id"], enum_key(raw["id"]))
        misc = raw.get("misc", 0)
        if name == "SEARING_BLOW":
            misc = raw["upgrades"]
        elif name == "RAMPAGE":
            misc = raw["base_damage"] - 8
        elif name == "RITUAL_DAGGER":
            misc = raw["base_damage"]
        elif name == "CLAW":
            misc = raw["base_damage"] - (5 if raw["upgrades"] else 3)
        elif name == "GLASS_KNIFE":
            # ModifyDamageAction lowers baseDamage by 2 per play and leaves misc at 0; the
            # engine keeps the total taken off in specialData.
            misc = (12 if raw["upgrades"] else 8) - raw["base_damage"]
        elif name == "WINDMILL_STRIKE" and raw.get("base_damage", -1) >= 0:
            # onRetained raises the card's own baseDamage; the engine keeps the total raise in specialData.
            misc = raw["base_damage"] - (10 if raw["upgrades"] else 7)
        elif name == "EXPUNGER" and "magic_number" in raw:
            # Expunger.setX stored X (the number of hits) in magicNumber; the engine keeps it in specialData.
            misc = raw["magic_number"]
        elif name == "PERSEVERANCE":
            # Perseverance.onRetained raises its own baseBlock and leaves misc at 0; the engine keeps
            # the growth in specialData. build_snapshot derives the same value.
            # A capture that never recorded base_block cannot show the growth.
            if raw.get("base_block", -1) >= 0:
                misc = raw["base_block"] - (7 if raw["upgrades"] else 5)
        elif name == "STEAM_BARRIER":
            # SteamBarrier.java drops its own baseBlock by 1 on every play and leaves
            # misc at 0; the engine keeps that count in specialData. build_snapshot
            # derives the same value, so this only mirrors it for the comparison.
            misc = (8 if raw["upgrades"] else 6) - raw["base_block"]
        return {"id": name, "upgrades": raw["upgrades"], "cost": raw["cost"],
                "base_cost": raw["base_cost"], "free_to_play_once": raw["free_to_play_once"],
                "special_data": misc,
                # Part of the card's shape whether or not the capture recorded it, so
                # identity mapping compares like with like; whether the bit was actually
                # observed is decided in compare_battle, not here.
                "retain": bool(raw.get("retain", False))}

    def simulator_card(self, card) -> dict:
        return {"id": self.sts.CardId(card.id).name, "upgrades": int(card.upgrade_count),
                "cost": int(card.cost_for_turn), "base_cost": int(card.base_cost),
                "free_to_play_once": bool(card.free_to_play_once), "special_data": int(card.special_data),
                "retain": bool(card.retain)}

    def original_orb(self, raw: dict) -> dict:
        """One filled slot as the game reports it (CommunicationMod's shape)."""
        return {"id": ORB_IDS.get(raw["id"], raw["id"]),
                "passive": raw["passive_amount"], "evoke": raw["evoke_amount"]}

    def simulator_orb(self, orb: dict, focus: int) -> dict:
        """What the imported orb bar shows, rebuilt from stored state and Focus.

        The engine keeps no passive/evoke numbers: Lightning and Frost hold the
        card-granted bonus, Dark holds its accumulated damage, and Focus is a
        player field. Rebuilding the displayed amounts here is what makes a wrong
        Focus or a wrong derived bonus visible instead of silently accepted.

        Both amounts are floored at zero, like the game does in
        AbstractOrb.applyFocus (``max(0, base + Focus)``): a Focus of -3 or lower
        drives Lightning's passive to 0 rather than to a negative number.
        """
        name = orb["id"]
        passive, evoke = ORB_PASSIVE_EVOKE[name]
        if name in ORB_IGNORES_FOCUS:
            focus = 0
        evoke = orb["dark_counter"] if name == "DARK" else evoke + focus
        return {"id": name, "passive": max(0, passive + focus), "evoke": max(0, evoke)}

    def import_battle(self, view: dict, *, require_search_state=False):
        game = copy.deepcopy(view["game"])
        game["combat_state"]["rngs"] = {k: view["rng"][name] for k, name in RNG_NAMES.items()}
        if CARD_RNG[1] in view["rng"]:
            game["combat_state"]["rngs"][CARD_RNG[0]] = view["rng"][CARD_RNG[1]]
        snapshot = self.bridge.build_snapshot(game)
        # Historical captures already contain the original private flags in the
        # audit record. Use them only at the initial import, never during replay.
        for name, (value, _) in self.health_flags(view).items():
            snapshot["player"][name] = value
        battle = self.sts.BattleContext.from_snapshot(snapshot, int(snapshot["seed"]))
        battle.potion_bark_flip = self.potion_bark_flip(game)
        combat = game["combat_state"]
        counters = ("cards_drawn", "energy_wasted")
        if require_search_state or any(key in combat for key in counters):
            if not all(key in combat for key in counters):
                raise CoverageGap("live search requires original cards_drawn and energy_wasted")
            native = importlib.import_module("live_combat_search")
            native.import_search_state(battle, {
                **{key: combat[key] for key in counters},
                "relics": [int(relic["id"]) for relic in snapshot["relics"]],
            })
        return battle

    @staticmethod
    def potion_bark_flip(game: dict) -> int:
        """Slots whose observed Java potency doubling differs from the current Sacred Bark relic."""
        bark = any(r["id"] == "SacredBark" for r in game.get("relics", []))
        return sum(1 << i for i, p in enumerate(game.get("potions", []))
                   if "sacred_bark_doubled" in p and p["sacred_bark_doubled"] != bark)

    @staticmethod
    def health_flags(view: dict) -> dict:
        raw = view.get("parity", {}).get("raw_state", {})
        combat = view.get("game", {}).get("combat_state", {})
        result = {}
        if "AbstractCreature.isBloodied" in raw.get("player", {}):
            result["is_bloodied"] = (raw["player"]["AbstractCreature.isBloodied"],
                                    "/parity/raw_state/player/AbstractCreature.isBloodied")
        elif "is_bloodied" in combat:
            result["is_bloodied"] = (combat["is_bloodied"], "/game/combat_state/is_bloodied")
        for index, relic in enumerate(raw.get("relics", [])):
            if relic.get("class", "").endswith(".RedSkull") and "RedSkull.isActive" in relic.get("fields", {}):
                result["red_skull_active"] = (relic["fields"]["RedSkull.isActive"],
                    f"/parity/raw_state/relics/{index}/fields/RedSkull.isActive")
        if "red_skull_active" not in result and "red_skull_active" in combat.get("relic_combat_state", {}):
            result["red_skull_active"] = (combat["relic_combat_state"]["red_skull_active"],
                                        "/game/combat_state/relic_combat_state/red_skull_active")
        return result

    def simulator_state(self, battle) -> dict:
        p = battle.player
        state = {"player": {"hp": p.cur_hp, "max_hp": p.max_hp, "block": p.block,
                           "energy": p.energy, "gold": p.gold,
                           "energy_per_turn": p.energy_per_turn, "card_draw_per_turn": p.card_draw_per_turn,
                           # Stance keeps the game's spelling; mantra is a status in the
                           # engine, so it is exported the way the capture reports it.
                           "stance": p.stance,
                           "mantra": int(p.get_status(self.sts.PlayerStatus.MANTRA)),
                           "deva_energy": int(p.deva_form_energy_per_turn)},
                "turn": battle.turn + 1,
                "piles": {pile: [self.simulator_card(card) for card in getattr(battle, pile)] for pile in PILES},
                "monsters": [{"id": int(m.id), "hp": m.cur_hp, "max_hp": m.max_hp,
                              "block": m.block, "half_dead": m.half_dead}
                             for m in battle.monsters if m.alive or m.half_dead],
                "potions": [int(p) for p in battle.potions], "rng": dict(battle.rng_states),
                "relic_counters": dict(battle.snapshot_counters),
                "bomb_instances": [list(pair) for pair in p.bomb_instances]}
        if hasattr(p, "is_bloodied"):
            state["health_flags"] = {"is_bloodied": p.is_bloodied, "red_skull_active": p.red_skull_active}
        if hasattr(battle, "end_turn_shuffle"):
            state["end_turn_shuffle"] = dict(battle.end_turn_shuffle)
        return state

    def legal_simulator(self, battle, view: dict) -> list[str]:
        """All normal-turn validator inputs, separate from search pruning."""
        S = self.sts
        if battle.input_state != S.InputState.PLAYER_NORMAL or battle.outcome != S.Outcome.UNDECIDED:
            raise ValueError("normal-turn action domain unavailable")
        _, target_map = self.bridge.canonical_monsters(view["game"]["combat_state"]["monsters"], lambda m: m)
        commands = set()
        for index, card in enumerate(battle.hand):
            targets = range(len(battle.monsters)) if card.requires_target else [0]
            for target in targets:
                action = S.SearchAction(S.SearchActionType.CARD, index, target)
                if action.is_valid(battle):
                    if card.requires_target:
                        if target >= len(target_map) or target_map[target] < 0:
                            raise ValueError("unmapped live target")
                        commands.add(f"play {index + 1} {target_map[target]}")
                    else:
                        commands.add(f"play {index + 1}")
        for index, potion in enumerate(battle.potions):
            if int(potion) in (S.potion_id_from_name("EMPTY_POTION_SLOT"), S.potion_id_from_name("INVALID")):
                continue
            targeted = int(potion) in self.bridge.TARGETED_POTION_IDS
            for target in range(len(battle.monsters)) if targeted else [0]:
                action = S.SearchAction(S.SearchActionType.POTION, index, target)
                if action.is_valid(battle):
                    mapped = target_map[target] if targeted else 0
                    commands.add(f"potion use {index} {mapped}" if targeted else f"potion use {index}")
            action = S.SearchAction(S.SearchActionType.POTION, index, 6)
            if action.is_valid(battle):
                commands.add(f"potion discard {index}")
        if S.SearchAction(S.SearchActionType.END_TURN).is_valid(battle):
            commands.add("end")
        return sorted(commands)

    def compare_battle(self, view: dict, battle) -> dict:
        observation = Observation(view)
        S = self.sts
        game = view["game"]
        if game.get("current_hp", 1) <= 0:
            diff = differences("PLAYER_LOSS", battle.outcome.name, "/outcome")
            return {"differences": diff, "gaps": [], "observed_match": not diff,
                    "expected": {"outcome": "PLAYER_LOSS"}, "actual": {"outcome": battle.outcome.name}}
        if "combat_state" not in game:
            hp = observation.consume("/game/current_hp")
            expected = "PLAYER_VICTORY" if hp > 0 else "PLAYER_LOSS"
            if game.get("smoked") is True and hp > 0:
                expected = "PLAYER_ESCAPE"
            diff = differences(expected, battle.outcome.name, "/outcome")
            return {"differences": diff, "expected": {"outcome": expected},
                    "actual": {"outcome": battle.outcome.name},
                    "gaps": [{"kind": "battle_exit_requires_run_context"}],
                    "observed_match": not diff, "field_audit": observation.audit()}
        combat = game["combat_state"]
        if battle.outcome != S.Outcome.UNDECIDED:
            return {"differences": differences("UNDECIDED", battle.outcome.name, "/outcome"),
                    "gaps": [{"kind": "original_combat_continues_after_predicted_terminal"}],
                    "observed_match": False, "field_audit": observation.audit()}
        # A choice is a real decision boundary. Never silently count it as checked.
        if game["screen_type"] != "NONE" or battle.input_state != S.InputState.PLAYER_NORMAL:
            return self.compare_selection(view, battle, observation)
        actual = self.simulator_state(battle)
        expected = {}
        gaps = []
        if "end_turn_shuffle" in combat and "end_turn_shuffle" in actual:
            expected["end_turn_shuffle"] = observation.consume("/game/combat_state/end_turn_shuffle")
        else:
            actual.pop("end_turn_shuffle", None)
            gaps.append({"kind": "missing_end_turn_shuffle_observation" if "end_turn_shuffle" not in combat
                         else "unmapped_simulator_field", "path": "/end_turn_shuffle"})
        mapping = {"hp": "current_hp", "max_hp": "max_hp", "block": "block", "energy": "energy"}
        expected["player"] = {name: observation.consume("/game/combat_state/player/" + raw)
                              for name, raw in mapping.items()}
        expected["player"]["gold"] = observation.consume("/game/gold")
        if "class" in game:
            expected["player"]["character"] = self.bridge.engine_character(observation.consume("/game/class"))
            actual["player"]["character"] = battle.player.character
        if "health_flags" in actual:
            flags = self.health_flags(view)
            expected["health_flags"] = {name: observation.consume(path) for name, (_, path) in flags.items()}
            actual["health_flags"] = {name: actual["health_flags"][name] for name in flags}
            if "is_bloodied" not in flags:
                gaps.append({"kind": "missing_observation", "path": "/game/combat_state/is_bloodied"})
        # Berserk is stored as a power by Java and folded into native energy.
        for field in ("energy_per_turn", "card_draw_per_turn"):
            if field not in combat:
                gaps.append({"kind": "missing_observation", "path": "/game/combat_state/" + field})
                del actual["player"][field]
                continue
            value = observation.consume("/game/combat_state/" + field)
            if field == "energy_per_turn":
                value += sum(power["amount"] for power in combat["player"]["powers"] if power["id"] == "Berserk")
            expected["player"][field] = value
        # Watcher state is optional in a capture. When the recording has it, the value
        # is the game's spelling and the comparison reads it directly; when it does
        # not, the simulator's value was never observed and must not count as agreeing.
        for field in ("stance", "mantra"):
            if field not in combat["player"]:
                gaps.append({"kind": "missing_observation", "path": "/game/combat_state/player/" + field})
                del actual["player"][field]
                continue
            expected["player"][field] = observation.consume("/game/combat_state/player/" + field)
        # Deva Form's next energy payment is a private field the Mod exports as the power's misc. Without the
        # power the payment is 0; a capture that has the power but no misc never observed it.
        deva = next((i for i, power in enumerate(combat["player"]["powers"]) if power["id"] == "DevaForm"), None)
        if deva is None:
            expected["player"]["deva_energy"] = 0
        elif "misc" not in combat["player"]["powers"][deva]:
            gaps.append({"kind": "missing_observation", "path": f"/game/combat_state/player/powers/{deva}/misc"})
            del actual["player"]["deva_energy"]
        else:
            expected["player"]["deva_energy"] = observation.consume(f"/game/combat_state/player/powers/{deva}/misc")
        # Card history Crush Joints, Follow Up, Sash Whip, Sanctity and Brilliance read. Compared whenever the
        # capture has it; a Watcher capture without it never observed the simulator's value.
        for field in ("last_card_type_played", "previous_card_type_played", "mantra_gained_this_combat"):
            if field in combat:
                expected["player"][field] = observation.consume("/game/combat_state/" + field)
                actual["player"][field] = getattr(battle.player, field)
            elif game.get("class") == "WATCHER":
                gaps.append({"kind": "missing_observation", "path": "/game/combat_state/" + field})
        # Lesson Learned's miscRng draw count: compared only where the capture carries it (an older export has none and the
        # engine assumes an upgradable card, which a gap entry would only repeat for every Watcher capture).
        if "master_deck_upgradable_count" in combat:
            expected["player"]["master_deck_upgradable_count"] = observation.consume("/game/combat_state/master_deck_upgradable_count")
            actual["player"]["master_deck_upgradable_count"] = battle.player.master_deck_upgradable
        expected["turn"] = observation.consume("/game/combat_state/turn")
        if "orbs" in combat["player"]:
            # The game exports one entry per orb slot, null for an empty one; the
            # simulator keeps only filled orbs plus a slot count. Compare the
            # filled sequence, the slot count, and every displayed amount, so a
            # wrong Focus or a wrong derived evoke bonus cannot pass unnoticed.
            slots = combat["player"]["orbs"]
            expected["player"]["orbs"] = [
                self.original_orb(observation.consume(f"/game/combat_state/player/orbs/{index}"))
                for index, raw in enumerate(slots) if raw.get("id") not in EMPTY_ORB_IDS]
            expected["player"]["orb_slots"] = len(slots)
            actual["player"]["orbs"] = [self.simulator_orb(orb, battle.player.focus)
                                        for orb in battle.player.orbs]
            actual["player"]["orb_slots"] = int(battle.player.orb_slots)
        first_slot_path = "/game/combat_state/player/first_orb_slot_on_channel"
        if "first_orb_slot_on_channel" in combat["player"]:
            expected["player"]["first_orb_slot_on_channel"] = observation.consume(first_slot_path)
            actual["player"]["first_orb_slot_on_channel"] = battle.player.first_orb_slot_on_channel
        else:
            gaps.append({"kind": "missing_observation", "path": first_slot_path})
        # Night Terror's stored card: strict when the capture carries it. An old capture has the
        # power without the card: the simulator's value was never observed, so it is a gap.
        night = next(((i, p) for i, p in enumerate(combat["player"]["powers"]) if p["id"] == "Night Terror"), None)
        if night is None:
            expected["player"]["nightmare_card"] = None
            actual["player"]["nightmare_card"] = battle.player.nightmare_card
        elif "card" in night[1]:
            card = observation.consume(f"/game/combat_state/player/powers/{night[0]}/card")
            expected["player"]["nightmare_card"] = self.bridge.nightmare_card_view(self.bridge.card_snapshot(card))
            actual["player"]["nightmare_card"] = battle.player.nightmare_card
        else:
            gaps.append({"kind": "missing_observation", "path": f"/game/combat_state/player/powers/{night[0]}/card"})
        # Hovering Kite's triggered-this-turn flag (private relic state): strict when the capture
        # carries it; an old capture with the relic and no flag is a gap, not an agreement.
        kite_flag = combat.get("relic_combat_state", {}).get("hovering_kite_triggered")
        if not any(r.get("id") == "HoveringKite" for r in game.get("relics", [])):
            expected["player"]["hovering_kite_triggered"] = False
            actual["player"]["hovering_kite_triggered"] = bool(battle.player.hovering_kite_triggered)
        elif kite_flag is None:
            gaps.append({"kind": "missing_observation",
                         "path": "/game/combat_state/relic_combat_state/hovering_kite_triggered"})
        else:
            expected["player"]["hovering_kite_triggered"] = observation.consume(
                "/game/combat_state/relic_combat_state/hovering_kite_triggered")
            actual["player"]["hovering_kite_triggered"] = bool(battle.player.hovering_kite_triggered)
        for field in (*self.bridge.CHANNELED_FIELDS, "powers_played_this_combat"):
            if field in combat:
                expected["player"][field] = observation.consume("/game/combat_state/" + field)
                actual["player"][field] = int(getattr(battle.player, field))
        expected["piles"] = {}
        for pile in PILES:
            cards = combat[pile]
            expected["piles"][pile] = [self.original_card(c) for c in cards]
            for index, card in enumerate(cards):
                for field in ("id", "upgrades", "cost", "base_cost", "free_to_play_once"):
                    observation.consume(f"/game/combat_state/{pile}/{index}/{field}")
                for field in (("base_damage",) if card["id"] in ("Rampage", "RitualDagger", "Gash", "Glass Knife", "WindmillStrike")
                              else ("base_block",) if card["id"] == "Perseverance"
                              else ("magic_number",) if card["id"] == "Expunger" else ("misc",)):
                    if field in card:
                        observation.consume(f"/game/combat_state/{pile}/{index}/{field}")
                grown = {"WindmillStrike": "base_damage", "Perseverance": "base_block", "Expunger": "magic_number"}.get(card["id"])
                if grown and grown not in card:
                    # Without the card's own base value the retained growth was never observed.
                    gaps.append({"kind": "missing_observation", "path": f"/game/combat_state/{pile}/{index}/{grown}"})
                    expected["piles"][pile][index].pop("special_data", None)
                    if index < len(actual["piles"][pile]):
                        actual["piles"][pile][index].pop("special_data", None)
                if "retain" in card:
                    expected["piles"][pile][index]["retain"] = bool(
                        observation.consume(f"/game/combat_state/{pile}/{index}/retain"))
                else:
                    # The capture does not record the bit (an older Mod build does not export it). Both
                    # sides carry one, but neither was observed against the other, so it must
                    # not pass as agreement: drop it and report the gap below.
                    expected["piles"][pile][index].pop("retain", None)
                    if index < len(actual["piles"][pile]):
                        actual["piles"][pile][index].pop("retain", None)
            if any("retain" not in c for c in cards):
                # One gap per pile: the field is a per-card bit, but what the capture left out
                # is the column, and one entry per card would bury the report.
                gaps.append({"kind": "missing_observation", "path": f"/game/combat_state/{pile}/retain"})
        canonical, _ = self.bridge.canonical_monsters(combat["monsters"], lambda m: m)
        expected["monsters"] = [{"id": S.monster_id_from_name(self.bridge.MONSTER_ALIASES.get(m["id"], enum_key(m["id"]))),
                                 "hp": m["current_hp"], "max_hp": m["max_hp"], "block": m["block"],
                                 "half_dead": m.get("half_dead", False)} for m in canonical
                                if m["current_hp"] > 0 or m.get("half_dead")]
        for index, monster in enumerate(combat["monsters"]):
            for field in ("id", "current_hp", "max_hp", "block", "half_dead"):
                if field in monster:
                    observation.consume(f"/game/combat_state/monsters/{index}/{field}")
        expected["potions"] = [self.sts.potion_id_from_name(
            self.bridge.POTION_ALIASES.get(p["id"], p["id"])) for p in game["potions"]]
        for index in range(len(game["potions"])):
            observation.consume(f"/game/potions/{index}/id")
        if any("sacred_bark_doubled" in p for p in game["potions"]):
            expected["potion_bark_flip"] = self.potion_bark_flip(game)
            actual["potion_bark_flip"] = int(battle.potion_bark_flip)
            for index, potion in enumerate(game["potions"]):
                if "sacred_bark_doubled" in potion:
                    observation.consume(f"/game/potions/{index}/sacred_bark_doubled")
        expected["rng"] = {name: rng_bits(observation.consume("/rng/" + raw)) for name, raw in RNG_NAMES.items()}
        if CARD_RNG[1] in view["rng"]:
            expected["rng"][CARD_RNG[0]] = rng_bits(observation.consume("/rng/" + CARD_RNG[1]))
        counters = ("cards_drawn", "energy_wasted")
        if all(key in combat for key in counters):
            native = importlib.import_module("live_combat_search")
            score_state = native.search_state(battle)
            for key in counters:
                expected[key] = observation.consume("/game/combat_state/" + key)
                actual[key] = score_state[key]
        else:
            gaps.append({"kind": "missing_search_score_observation"})
        wanted_counters = dict(combat.get("relic_combat_state", {}))
        # The base original export exposes this persistent counter on the
        # relic, even when the optional combat counter export omits it.
        for index, relic in enumerate(game.get("relics", [])):
            if relic["id"] == "Pen Nib":
                wanted_counters["pen_nib"] = observation.consume(f"/game/relics/{index}/counter")
        for key in list(wanted_counters):
            if key not in actual["relic_counters"]:
                gaps.append({"kind": "unmapped_simulator_field", "path": "/relic_counters/" + key})
                del wanted_counters[key]
        expected["relic_counters"] = wanted_counters
        actual["relic_counters"] = {key: actual["relic_counters"].get(key) for key in wanted_counters}
        if "relic_combat_state" in combat:
            observation.consume("/game/combat_state/relic_combat_state")
        expected["bomb_instances"] = [[p["amount"], p["damage"]] for p in combat["player"]["powers"]
                                      if p["id"].startswith("TheBomb")]
        if hasattr(battle, "parity_state"):
            expected["turn_counters"], actual["turn_counters"] = {}, {}
            for key, value in battle.parity_state["counters"].items():
                if key in combat:
                    expected["turn_counters"][key] = observation.consume("/game/combat_state/" + key)
                    actual["turn_counters"][key] = value
                else:
                    gaps.append({"kind": "missing_observation", "path": "/game/combat_state/" + key})
        diff = differences(expected, actual)
        # Retain the established detailed status/move checks as supplemental
        # evidence; their shared alias tables are not an independent proof.
        legacy_game = game
        if wanted_counters != combat.get("relic_combat_state", {}):
            # The legacy helper indexes every supplied counter. Unsupported
            # counters were recorded as gaps above, not comparison failures.
            legacy_game = {**game, "combat_state": {**combat, "relic_combat_state": wanted_counters}}
        extras = importlib.import_module("compare_powers").extras(legacy_game, battle)
        for key, value in extras.items():
            # Most legacy checks return one pair; attacks return one pair per
            # monster. Preserve each finding rather than crashing the audit.
            rows = value if isinstance(value, list) else [value]
            for index, row in enumerate(rows):
                diff.append({"path": "/legacy/" + key + ("/" + str(index) if isinstance(value, list) else ""),
                             "kind": "value", **row})
        gaps.append({"kind": "unobserved_internal_state", "fields": ["pending_actions", "card_identity_links",
                 "all_monster_private_fields", "all_card_private_fields"]})
        if "parity" in view and view["parity"].get("legal_complete"):
            legal_original = sorted(set(view["parity"]["legal_actions"]))
            legal_simulator = self.legal_simulator(battle, view)
            diff += differences(legal_original, legal_simulator, "/legal_actions")
            expected["legal_actions"], actual["legal_actions"] = legal_original, legal_simulator
            observation.consume("/parity/legal_actions")
        else:
            # A per-card boolean cannot prove per-target/potion/selection legality.
            gaps.append({"kind": "complete_original_legal_actions_unobserved"})
            playable = []
            for index, card in enumerate(combat["hand"]):
                if index >= len(battle.hand):
                    continue  # The ordered pile length difference above is retained.
                if "is_playable" not in card:
                    gaps.append({"kind": "card_legality_unobserved", "index": index})
                    continue
                flag = observation.consume(f"/game/combat_state/hand/{index}/is_playable")
                targets = range(len(battle.monsters)) if battle.hand[index].requires_target else [0]
                got = any(S.SearchAction(S.SearchActionType.CARD, index, target).is_valid(battle) for target in targets)
                playable.append([flag, got])
                diff += differences(flag, got, f"/card_playability/{index}")
            expected["card_playability"] = [pair[0] for pair in playable]
            actual["card_playability"] = [pair[1] for pair in playable]
        for path in leaves(view):
            if path.rsplit("/", 1)[-1] in PRESENTATION:
                observation.exclusions[path] = "localized/display label; rule IDs and numeric state compared separately"
        audit = observation.audit()
        if audit["uncompared_fields"]:
            gaps.append({"kind": "uncompared_original_fields", "fields": audit["uncompared_fields"]})
        return {"differences": diff, "gaps": gaps, "observed_match": not diff,
                "expected": expected, "actual": actual, "field_audit": audit}

    def compare_selection(self, view: dict, battle, observation: Observation) -> dict:
        screen = view["game"]["screen_state"]
        info = battle.parity_state.get("selection") if hasattr(battle, "parity_state") else None
        gaps = [{"kind": "pending_choice_state_and_continuation", "original_screen": view["game"]["screen_type"],
                 "simulator_input": str(battle.input_state)}]
        diff, expected, actual = [], {}, {}
        if info and "generated_cards" in info:
            if "cards" in screen:
                expected["generated_choices"] = [self.original_card(card)["id"] for card in screen["cards"]]
                actual["generated_choices"] = [self.sts.CardId(card).name for card in info["generated_cards"]]
                diff = differences(expected, actual)
                for index in range(len(screen["cards"])):
                    observation.consume(f"/game/screen_state/cards/{index}/id")
            else:
                gaps.append({"kind": "generated_selection_candidates_unobserved"})
        audit = observation.audit()
        if audit["uncompared_fields"]:
            gaps.append({"kind": "uncompared_original_fields", "fields": audit["uncompared_fields"]})
        return {"differences": diff, "expected": expected, "actual": actual, "gaps": gaps,
                "observed_match": bool(expected) and not diff, "field_audit": audit}

    def clone_fingerprint(self, battle) -> str:
        return digest({"exposed": self.simulator_state(battle), "rng": battle.rng_states,
                       "power_order": battle.player.power_order,
                       "parity_state": battle.parity_state if hasattr(battle, "parity_state") else None,
                       "repr": re.sub(r"\bsum: \d+", "sum: diagnostic", repr(battle))})


CHOOSE_ONE_OPTION_IDS = {"Wrath", "Calm", "BecomeAlmighty", "FameAndFortune", "LiveForever"}


class ActionMapper:
    """Translate recorded commands; no fallback to legal[idx] on ambiguity."""
    def __init__(self, comparator: Comparator, battle, view: dict):
        self.c = comparator
        self.pending = 0
        self.uuids: dict[str, int] = {}
        self.previous: set[str] = set()   # truth identities in the view at the last completed refresh
        self.refresh(battle, view)

    def refresh(self, battle, view: dict) -> None:
        combat = view["game"].get("combat_state", {})
        for pile in PILES:
            if (pile == "hand" and self.uuids
                    and view["game"].get("screen_type") == "HAND_SELECT"
                    and len(combat.get("hand", [])) != len(battle.hand)
                    and battle.input_state == self.c.sts.InputState.CARD_SELECT):
                # Armaments temporarily removes non-upgradeable cards from the
                # original hand. The native selection retains the full hand;
                # its ordinal positions cannot establish original identities.
                simulated = {card.unique_id: card for card in battle.hand}
                reserved = set(self.uuids.values())
                updates = {}
                for original in combat.get(pile, []):
                    uuid = original["uuid"]
                    if uuid in updates:
                        raise CoverageGap("duplicate original hand selection identity")
                    old = self.uuids.get(uuid)
                    if old is not None:
                        card = simulated.get(old)
                        if card is None or self.c.original_card(original) != self.c.simulator_card(card):
                            raise CoverageGap("known hand selection identity differs from its predicted card")
                        updates[uuid] = old
                    else:
                        candidates = [card for unique, card in simulated.items()
                                      if unique not in reserved
                                      and self.c.original_card(original) == self.c.simulator_card(card)]
                        if not candidates:
                            # StasisPower.onDeath returns its card by MakeTempCardInHandAction(card, false, true): a
                            # same-UUID copy the truth export lists under a new iid while the native card keeps its id.
                            # Take over only a native hand card whose bound identity was already out of the view at
                            # the last refresh (held by Stasis), never one seen there. Cards Armaments holds out are
                            # not upgradeable, so none equals an upgrade candidate.
                            present = self._present(combat)
                            live = {unique for key, unique in self.uuids.items() if key in present}
                            stale = {unique for key, unique in self.uuids.items()
                                     if key not in present and key not in self.previous}
                            stale -= live | set(updates.values())
                            candidates = [card for unique, card in simulated.items() if unique in stale
                                          and self.c.original_card(original) == self.c.simulator_card(card)]
                        # Every candidate equals the original's projection, which holds each native card field but
                        # unique_id (retain is never set in production), so any choice gives the same state; take the
                        # first unreserved one in hand order (Dual Wield copies under Duplication).
                        if not candidates:
                            raise CoverageGap("new hand selection identity is absent")
                        updates[uuid] = candidates[0].unique_id
                        reserved.add(candidates[0].unique_id)
                self.uuids.update(updates)
                continue
            for original, simulated in zip(combat.get(pile, []), getattr(battle, pile)):
                if self.c.original_card(original) == self.c.simulator_card(simulated):
                    old = self.uuids.get(original["uuid"])
                    if old is not None and old != simulated.unique_id:
                        raise IdentityDifference(original["uuid"], old, simulated.unique_id)
                    self.uuids[original["uuid"]] = simulated.unique_id
        self.previous = self._present(combat)

    @staticmethod
    def _present(combat: dict) -> set[str]:
        present = {card["uuid"] for key in PILES for card in combat.get(key, [])}
        present |= {card["uuid"] for card in combat.get("limbo") or []}
        if combat.get("card_in_play"):
            present.add(combat["card_in_play"]["uuid"])
        return present

    def action(self, command: str, view: dict, battle):
        S = self.c.sts
        words = command.lower().split()
        kind = words[0]
        if kind == "play":
            target = int(words[2]) if len(words) > 2 else 0
            if len(words) > 2 and battle.hand[int(words[1]) - 1].requires_target:
                _, target_map = self.c.bridge.canonical_monsters(view["game"]["combat_state"]["monsters"], lambda m: m)
                target = target_map.index(target)
            return S.SearchAction(S.SearchActionType.CARD, int(words[1]) - 1, target)
        if kind == "end":
            return S.SearchAction(S.SearchActionType.END_TURN)
        if kind == "potion":
            index = int(words[2])
            target = 6 if words[1] == "discard" else (int(words[3]) if len(words) > 3 else 0)
            if words[1] == "use" and int(battle.potions[index]) in self.c.bridge.TARGETED_POTION_IDS:
                _, target_map = self.c.bridge.canonical_monsters(view["game"]["combat_state"]["monsters"], lambda m: m)
                target = target_map.index(target)
            return S.SearchAction(S.SearchActionType.POTION, index, target)
        if kind == "choose":
            screen = view["game"]["screen_state"]
            options = screen.get("cards", screen.get("hand", []))
            selected = options[int(words[1])]
            if (battle.input_state == S.InputState.CARD_SELECT and options
                    and {c.get("id") for c in options} <= CHOOSE_ONE_OPTION_IDS):
                # Stance Potion or Wish: the options are made on the spot and have no identity to look up.
                return S.SearchAction(S.SearchActionType.SINGLE_CARD_SELECT, int(words[1]))
            info = battle.parity_state.get("selection") if hasattr(battle, "parity_state") else None
            if info and "generated_cards" in info:
                index = int(words[1])
                expected = self.c.original_card(selected)["id"]
                if index >= len(info["generated_cards"]) or S.CardId(info["generated_cards"][index]).name != expected:
                    raise ValueError("generated selection candidate differs at the requested position")
                return S.SearchAction(S.SearchActionType.SINGLE_CARD_SELECT, index)
            unique = self.uuids.get(selected.get("uuid"))
            legal = S.get_legal_actions(battle)
            if unique is None:
                raise CoverageGap("selection identity is unobserved; no ordinal fallback")
            candidates = [(pile, index) for pile in PILES for index, card in enumerate(getattr(battle, pile))
                          if card.unique_id == unique]
            if len(candidates) != 1:
                raise CoverageGap("selection identity ambiguous")
            index = candidates[0][1]
            if legal and all(a.action_type == S.SearchActionType.MULTI_CARD_SELECT for a in legal):
                self.pending |= 1 << index
                return None
            return S.SearchAction(S.SearchActionType.SINGLE_CARD_SELECT, index)
        if kind == "confirm" and battle.input_state == S.InputState.CARD_SELECT:
            action = S.SearchAction(S.SearchActionType.MULTI_CARD_SELECT, self.pending)
            self.pending = 0
            return action
        if kind == "confirm" and view["game"]["screen_type"] == "HAND_SELECT" and "confirm" in view["available_commands"]:
            # Native single-card selection can resolve on choose, while the Java
            # hand-selection screen requires an explicit acknowledgement.
            return None
        raise ValueError("unsupported command mapping: " + command)


def replay_sequence(comparator: Comparator, row: dict, *, check_clones: bool = True,
                    require_actions: bool = True) -> dict:
    name = row.get("spec", {}).get("name", "unnamed")
    result = {"name": name, "status": "execution_error", "observed_match": False,
              "mode": "controlled_import_once", "resynchronized": False, "steps": [], "gaps": []}
    if row.get("status") != "executed":
        commands = row.get("spec", {}).get("commands", [])
        words = commands[0].split() if commands else []
        if not row.get("trace") and words and words[0] == "play" and "Selected card cannot be played" in row.get("error", ""):
            try:
                index = int(words[1]) - 1
                raw = row["before"]["game"]["combat_state"]["hand"][index]
                battle = comparator.import_battle(row["before"])
                action = ActionMapper(comparator, battle, row["before"]).action(commands[0], row["before"], battle)
                if raw.get("is_playable") is False and not action.is_valid(battle):
                    result.update(status="coverage_gap", observed_match=True, rejection_verified=True,
                        gaps=[{"kind": "rejected_action_after_state_unobserved"}])
                    return result
            except Exception:
                pass  # Remains original_error; a damaged rejection is not a pass.
        result.update(status="original_error", error=row.get("error", str(row.get("status"))))
        return result
    if require_actions and not row.get("trace"):
        result.update(status="coverage_gap", gaps=[{"kind": "empty_action_trace"}])
        return result
    try:
        battle = comparator.import_battle(row["before"])
        mapper = ActionMapper(comparator, battle, row["before"])
        previous = row["before"]
        initial = comparator.compare_battle(previous, battle)
        result["steps"].append({"index": -1, "command": "INITIAL_IMPORT", **initial})
        if initial["differences"]:
            result.update(status="import_mismatch", first_divergence=result["steps"][-1], replay_prefix=[])
            return result
        for index, step in enumerate(row["trace"]):
            action = mapper.action(step["command"], previous, battle)
            if action is not None:
                if not action.is_valid(battle):
                    diff = {"path": "/executed_action", "kind": "legality", "original": step["command"],
                            "simulator": "rejected"}
                    result.update(status="mismatch", first_divergence={"index": index, "command": step["command"],
                                  "differences": [diff]},
                                  replay_prefix=[s["command"] for s in row["trace"][:index + 1]])
                    return result
                if check_clones:
                    sibling, repeat = battle.clone(), battle.clone()
                    before = comparator.clone_fingerprint(sibling)
                action.execute(battle)
                if check_clones:
                    if comparator.clone_fingerprint(sibling) != before:
                        raise RuntimeError("branch isolation failure: sibling mutated")
                    action.execute(repeat)
                    if comparator.clone_fingerprint(repeat) != comparator.clone_fingerprint(battle):
                        raise RuntimeError("branch repeatability failure")
            previous = step["after"]
            comparison = comparator.compare_battle(previous, battle)
            checkpoint = {"index": index, "command": step["command"], **comparison}
            result["steps"].append(checkpoint)
            if comparison["differences"]:
                result.update(status="mismatch", first_divergence=checkpoint,
                              replay_prefix=[s["command"] for s in row["trace"][:index + 1]])
                return result
            if comparator.sts.InputState.PLAYER_NORMAL == battle.input_state:
                mapper.refresh(battle, previous)
        gaps = {digest(gap): gap for step in result["steps"] for gap in step["gaps"]}
        result.update(gaps=list(gaps.values()), status=verdict([], list(gaps.values())),
                      observed_match=any(s["observed_match"] for s in result["steps"]),
                      checked_actions=len(row["trace"]), clone_checks=check_clones)
    except IdentityDifference as error:
        result.update(status="identity_difference", first_divergence={"index": len(result["steps"]) - 2,
                      "differences": [error.difference]},
                      replay_prefix=[s["command"] for s in row["trace"][:max(0, len(result["steps"]) - 1)]],
                      gaps=[{"kind": "identity_semantics_requires_continuation_check"}])
    except CoverageGap as error:
        result.update(status="coverage_gap", error=str(error),
                      gaps=[{"kind": "unmapped_selection", "reason": str(error)}],
                      observed_match=False)
    except Exception as error:
        result.update(status="adapter_error", error=f"{type(error).__name__}: {error}")
    return result
