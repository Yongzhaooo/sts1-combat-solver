"""Native combat configuration and per-consumer plan budgets.

Use one active solve per native worker. Configure before launching branches and
join them before changing native settings. The native rule setters are global.
"""
import json
import os
from pathlib import Path

from recovery import carry_weight, incense_targets
from solver_search import focus_target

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
_ENABLED = bool(_ACT13_DIVISOR > 1 or _ACT13_ROOM_DIVISORS or _NN_WEIGHTS
                or _RESCUE_ARGS != _RESCUE_DEFAULT or _BEAM_ONLY or _BEAM_ONLY_ROOMS or _R11_MASK)
_NN_CONFIG = json.loads(_tier('STS_NN_PRIOR_CONFIG')) if _NN_WEIGHTS else None
_FEED_ESCALATE = 2


def has_deep_gate(game):
    context = game.get('solver_auto_context', {})
    return (_ELITE_DEEP_GATE is not None and game.get('act', 4) <= 3 and context.get('room') == 'MonsterRoomElite'
            and context.get('streak_mode') is not True)


def bind_deep_gate(game, initial_plan, initial_seconds, bottles):
    if has_deep_gate(game):
        return _ELITE_DEEP_GATE.bind(game, initial_plan, initial_seconds, bottles)


class SearchRuntime:
    """Own the budget settings without replacing the extension module's plan function."""

    def __init__(self, native):
        self.native = native
        self.divisor = 1
        self.feed_stake = None

    def __getattr__(self, name):
        return getattr(self.native, name)

    def configure(self, game, resolve_card, interrupt):
        """The caller supplies the card-name adapter and owns snapshot import."""
        self.configure_tiers(game)
        native = self.native
        pools = {name: [resolve_card(card) for card in cards]
                 for name, cards in game.get('solver_card_pools', {}).items()}
        native.set_card_pools(pools)
        reroll = game.get('solver_discovery_reroll', True)
        if type(reroll) is not bool:
            raise ValueError('无效的 Discovery 随机规则')
        native.set_discovery_reroll(reroll)
        native.set_discovery_frames(game.get('solver_discovery_frames') is True)
        feed = game.get('solver_auto_context', {}).get('feed_mode') is True
        native.set_max_hp_gain_weight(2.0 if feed else 1.0)
        native.set_focus_target(focus_target(game))
        native.set_incense_targets(incense_targets(game))
        native.set_carry_weight(carry_weight(game))
        native.resume()
        if interrupt.is_set():
            native.cancel()

    def configure_tiers(self, game):
        if not _ENABLED:
            return
        native = self.native
        if _R11_MASK and getattr(native, '_r11_mask', 0) != _R11_MASK:
            native.set_r11(_R11_MASK)
            native._r11_mask = _R11_MASK
        if _NN_WEIGHTS and not getattr(native, '_nn_loaded', False):
            native.nn_load(_NN_WEIGHTS)
            native._nn_loaded = True
        act = int(game.get('act', 4))
        context = game.get('solver_auto_context') or {}
        room = context.get('room', '')
        # Streak and High Focus modes search every act like act 4; High Focus also overrides high speed.
        focus = context.get('focus_mode') is True
        fast = context.get('high_speed') is True and not focus
        tiered = act <= 3 and context.get('streak_mode') is not True and not focus
        self.divisor = _FAST_DIVISOR if fast else _ACT13_ROOM_DIVISORS.get(room, _ACT13_DIVISOR) if tiered else 1
        cs = game.get('combat_state') or {}
        feed = room != 'MonsterRoomBoss' and any(c['id'] == 'Feed' for k in ('hand', 'draw_pile', 'discard_pile')
                                                  for c in cs.get(k) or [])
        self.feed_stake = cs['player']['max_hp'] if feed else None
        if _BEAM_ONLY or _BEAM_ONLY_ROOMS:
            native.set_beam_only((_BEAM_ONLY_ROOMS.get(room, 0) if tiered else 0) or _BEAM_ONLY)
        # Set every call: a previous high-speed call must not leave its beam behind.
        native.set_rescue(*(_FAST_RESCUE if fast else _RESCUE_ARGS if tiered else _RESCUE_DEFAULT))
        if _NN_WEIGHTS:
            c = _NN_CONFIG
            native.nn_config(fast or tiered and (not _NN_ROOMS or room in _NN_ROOMS), c['widen_c'], c['widen_alpha'],
                             c['min_width'], c['prior_weight'], c['rank_tau'], c['leaf_greedy'])

    def plan_unscaled(self, *args, **kwargs):
        """Smoke probes own a fixed budget even when ordinary plans are divided."""
        return self.native.plan(*args, **kwargs)

    def plan(self, root, simulations, *args, **kwargs):
        divided = max(1, simulations // self.divisor) if _ENABLED else simulations
        out = self.native.plan(root, divided, *args, **kwargs)
        # Give a divided non-boss win one more chance to grow max HP with Feed.
        if (self.feed_stake is not None and divided < simulations and out['outcome'] == 1
                and out['max_hp'] <= self.feed_stake):
            out = self.native.plan(root, min(simulations, divided * _FEED_ESCALATE), *args, **kwargs)
        return out
