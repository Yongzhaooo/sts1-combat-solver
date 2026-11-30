// R11 behavior options, ported from the upstream combat4r R11 driver (b8e67d6: CombatSearchReuse.h, LossRescue.cpp,
// PlanRepair.cpp, CardPlanRepair.cpp, PerfectOpening.cpp, PotionFreeActions.h; MIT). Included once by native.cpp,
// after its resource helpers. Every option is off by default (r11Mask == 0 never enters this header's driver).
//
// Deviations from upstream, all deliberate:
//  * the options do not depend on combat4Enabled (our plan() runs with it off); each has its own switch;
//  * victory HP is bc.victoryHp() (relic and end-of-fight card heals), as everywhere in this overlay;
//  * a candidate that replaces a winning incumbent must also not lower our end-state value (r11Guard), so counters
//    such as Pen Nib, Sundial and Incense Burner, gold, curses and thief gold keep our valuation;
//  * a perfect-HP opening line must keep our resource counters at least as high as the opening (r11OpeningGuard);
//  * searches check overlayInterrupted() and the retry searches reset fastReady, which is sticky per plan() call;
//  * rescueAfterOpeningPotion only drinks a bottle the branch authorizes (overlayPotionAllowed);
//  * not ported: replaceEscape (smoke is a user-authorized branch), the in-search perfect-opening checkpoints and
//    commitPerfectContinuation (CPU saving only), refineWinningFinish in the agent's execution path.
#pragma once
#include <algorithm>
#include <functional>
#include <limits>
#include <random>
#include <string>
#include <vector>
#include "combat/HandPlayRules.h"

namespace r11 {
using namespace sts;
using namespace sts::search;
using sts::search::Action;
using sts::search::ActionType;
using RescueReplay = std::function<std::vector<int>(BattleContext &, int)>;

// Our guards (see the deviation list above).
static bool r11Guard(const BattleContext &candidate, const BattleContext &incumbent) {
    if (incumbent.outcome != Outcome::PLAYER_VICTORY) return true;
    if (candidate.outcome != Outcome::PLAYER_VICTORY) return false;
    return search::BattleScumSearcher2::evaluateEndState4r(candidate, initialMaxHp)
        >= search::BattleScumSearcher2::evaluateEndState4r(incumbent, initialMaxHp);
}
static bool r11OpeningGuard(const BattleContext &start, const BattleContext &line) {
    return !focusShort(line) && !escapedThieves(line) && !newPermanentCurse(line)
        && deckCurseHp(line) <= deckCurseHp(start) && goldWealth(line) >= goldWealth(start)
        && fairyCount(line) >= fairyCount(start)
        && carriedRelicValue(line) + 1e-9 >= carriedRelicValue(start);
}
bool mightRemoveDrink(const BattleContext &initial, const std::vector<int> &actions, std::int64_t &work);
int perfectVictoryHpCeiling(const BattleContext &battle);
bool rescueAtOpening(const BattleContext &initial, BattleContext &terminal, std::vector<int> &actions,
                     double openingBudget, int effort, const RescueReplay &retry);

// ---- PotionFreeActions.h
// Card-first policy shared by the opening scout and short alternative finishes.
inline void potionFreeChoices(const BattleContext &state, std::vector<Action> &choices) {
    choices.clear();
    if (state.inputState == InputState::CARD_SELECT) {
        choices = Action::enumerateCardSelectActions(state);
    } else if (state.inputState == InputState::PLAYER_NORMAL) {
        if (state.outcome == Outcome::UNDECIDED && state.isCardPlayAllowed()) {
            fixed_list<int, 5> targets;
            if (!state.monsters.areMonstersBasicallyDead()) {
                for (int i = 0; i < state.monsters.monsterCount; ++i)
                    if (state.monsters.arr[i].isTargetable()) targets.push_back(i);
            }
            const HandPlayRules rules(state.player, !targets.empty());
            for (int slot = 0; slot < state.cards.cardsInHand; ++slot) {
                const auto &card = state.cards.hand[slot];
                const auto flags = HandPlayRules::flagsFor(card);
                if (!rules.allows(card, flags, state)) continue;
                if (HandPlayRules::needsTarget(flags)) {
                    for (int target : targets) choices.emplace_back(ActionType::CARD, slot, target);
                } else {
                    choices.emplace_back(ActionType::CARD, slot);
                }
            }
        }
        if (choices.empty()) choices.emplace_back(ActionType::END_TURN);
    }
}

// Abort when a Fairy or another game effect changes a slot. The caller owns
// the trial state, keeping the real fight and its six RNG streams unchanged.
inline void samplePotionFreeLine(BattleContext &trial, std::minstd_rand &random,
                                 std::vector<Action> &path, std::vector<Action> &choices,
                                 std::size_t maxActions, std::int64_t &work) {
    const auto inventory = trial.potions;
    path.clear();
    while (trial.outcome == Outcome::UNDECIDED && path.size() < maxActions && !overlayInterrupted()) {
        potionFreeChoices(trial, choices);
        if (choices.empty()) break;
        const auto action = choices[random() % choices.size()];
        if (!action.isValidAction(trial)) break;
        path.push_back(action);
        action.execute(trial);
        ++work;
        if (trial.potions != inventory) break;
    }
}

// ---- PlanRepair.cpp
bool keepsPlanGold(const BattleContext &candidate, const BattleContext &incumbent) {
    if (candidate.player.gold < incumbent.player.gold) return false;
    if (incumbent.outcome != Outcome::PLAYER_VICTORY) return true;
    const int lost = escapedThiefGold(candidate);
    return lost == 0 || lost <= escapedThiefGold(incumbent);
}

namespace {
int victoryHp(const BattleContext &state) {
    return state.victoryHp().curHp;
}

bool keepsInventory(const BattleContext &initial, const BattleContext &terminal) {
    for (int i = 0; i < terminal.potionCapacity; ++i) {
        const Potion kept = terminal.potions[i];
        if (kept != Potion::EMPTY_POTION_SLOT && kept != Potion::INVALID && kept != initial.potions[i])
            return false;
    }
    return true;
}
} // namespace

bool improveRecordedPlan(const BattleContext &initial, BattleContext &terminal,
                         std::vector<int> &actions, std::int64_t &rolloutActions) {
    if (actions.empty() || initial.outcome != Outcome::UNDECIDED ||
        terminal.outcome == Outcome::UNDECIDED || !keepsInventory(initial, terminal)) return false;
    const bool escaped = terminal.outcome == Outcome::PLAYER_ESCAPE;
    const auto referenceHp = terminal.victoryHp();
    int bestHp = terminal.outcome == Outcome::PLAYER_LOSS ? -1 : referenceHp.curHp;
    bool canSavePotion = initial.potionCount > terminal.potionCount;
    if (terminal.outcome == Outcome::PLAYER_VICTORY &&
        bestHp == referenceHp.maxHp &&
        !canSavePotion) return false;

    struct Restore {
        BattleContext &live;
        ~Restore() { g_debug_bc = &live; }
    } restore{terminal};
    // The budget counts inspected suffix actions, including illegal actions and
    // potions. It bounds the cost even when an edited line stops making progress.
    int remaining = 4096;
    BattleContext prefix(initial);
    std::vector<int> prefixActions, best;
    std::vector<int> suffix;
    const auto consider = [&](const BattleContext &trial) {
        if (trial.outcome != Outcome::PLAYER_VICTORY || trial.potions != initial.potions ||
            trial.player.maxHp < terminal.player.maxHp || !keepsPlanGold(trial, terminal) || !r11Guard(trial, terminal) ||
            (terminal.player.hasRelic<RelicId::LIZARD_TAIL>() && !trial.player.hasRelic<RelicId::LIZARD_TAIL>()))
            return;
        const int hp = victoryHp(trial);
        if (hp < bestHp || (hp == bestHp && !canSavePotion && !(escaped && best.empty()))) return;
        bestHp = hp;
        canSavePotion = false;
        best = prefixActions;
        best.insert(best.end(), suffix.begin(), suffix.end());
    };
    const auto trySuffix = [&](std::size_t nextIndex, const Action *replacement) {
        if (!remaining) return;
        BattleContext trial(prefix);
        suffix.clear();
        auto play = [&](Action action) {
            if (action.getActionType() != ActionType::POTION && action.isValidAction(trial)) {
                action.execute(trial);
                suffix.push_back(static_cast<int>(action.bits));
                ++rolloutActions;
            }
        };
        if (replacement) {
            --remaining;
            play(*replacement);
        }
        for (auto index = nextIndex; index < actions.size() && remaining &&
                trial.outcome == Outcome::UNDECIDED && trial.potions == initial.potions; ++index) {
            --remaining;
            play(Action(static_cast<std::uint32_t>(actions[index])));
        }
        consider(trial);
    };

    std::minstd_rand random(1);
    std::vector<Action> choices, sampled;
    const auto sample = [&](int count, std::size_t maxMoves) {
        for (int index = 0; index < count; ++index) {
            BattleContext trial(prefix);
            samplePotionFreeLine(trial, random, sampled, choices, maxMoves, rolloutActions);
            suffix.clear();
            for (const auto move : sampled) suffix.push_back(static_cast<int>(move.bits));
            consider(trial);
            if (escaped && !best.empty()) break;
        }
    };

    // An escape has an HP outcome to preserve. Try to turn it into a win from
    // the opening, before the smoke bomb. The existing escape survives a miss.
    if (escaped) sample(1024, 128);
    else trySuffix(0, nullptr);

    // Replay the tape without drinks. Sample fresh finishes at turn boundaries
    // and five-action checkpoints, and try omitting or replacing one instruction.
    int lastTurn = -1;
    for (std::size_t i = 0; !escaped && i < actions.size() && !overlayInterrupted() &&
         prefix.outcome == Outcome::UNDECIDED && prefix.potions == initial.potions; ++i) {
        const Action old(static_cast<std::uint32_t>(actions[i]));
        if (prefix.turn != lastTurn || i % 5 == 0) {
            lastTurn = prefix.turn;
            sample(32, 64);
        }
        if (remaining) {
            trySuffix(i + 1, nullptr);
            potionFreeChoices(prefix, choices);
            for (const auto change : choices) {
                if (!remaining) break;
                if (change != old && change.isValidAction(prefix)) trySuffix(i + 1, &change);
            }
        }
        if (old.getActionType() != ActionType::POTION && old.isValidAction(prefix)) {
            old.execute(prefix);
            prefixActions.push_back(static_cast<int>(old.bits));
            ++rolloutActions;
        }
    }
    if (best.empty()) return false;
    // Publish the tape and battle from a fresh checked replay. Never splice
    // states from different prefixes or carry exploratory RNG into a miss.
    BattleContext verified(initial);
    for (const auto bits : best) {
        const Action move(static_cast<std::uint32_t>(bits));
        if (move.getActionType() == ActionType::POTION || !move.isValidAction(verified)) return false;
        move.execute(verified);
        if (verified.potions != initial.potions) return false;
    }
    if (verified.outcome != Outcome::PLAYER_VICTORY || victoryHp(verified) != bestHp ||
        verified.player.maxHp < terminal.player.maxHp || !keepsPlanGold(verified, terminal) || !r11Guard(verified, terminal) ||
        (terminal.player.hasRelic<RelicId::LIZARD_TAIL>() && !verified.player.hasRelic<RelicId::LIZARD_TAIL>()))
        return false;
    terminal = std::move(verified);
    actions = std::move(best);
    return true;
}

// ---- LossRescue.cpp
// A replacement potion, an automatic Fairy and a discard can all change a
// slot. Count actual consumption on each transition rather than bar size.
int replayPotionCost(const std::vector<int> &actions, BattleContext &battle, std::int64_t *work) {
    int used = 0;
    for (int bits : actions) {
        const Action action(static_cast<std::uint32_t>(bits));
        if (battle.outcome != Outcome::UNDECIDED || !action.isValidAction(battle)) return -1;
        const auto before = battle.potions;
        const bool potion = action.getActionType() == ActionType::POTION;
        used += potion && action.getTargetIdx() <= 5;
        action.execute(battle);
        if (work) ++*work;
        for (int i = 0; i < battle.potionCapacity; ++i)
            if (before[i] == Potion::FAIRY_POTION && battle.potions[i] != Potion::FAIRY_POTION &&
                !(potion && action.getSourceIdx() == i)) ++used;
    }
    return used;
}

namespace {
bool acceptLossRescue(const BattleContext &initial, BattleContext &terminal,
                      const std::vector<int> &losingActions, const std::vector<int> &candidateActions,
                      std::int64_t *work = nullptr) {
    if (initial.outcome != Outcome::UNDECIDED || terminal.outcome != Outcome::PLAYER_LOSS) return false;
    BattleContext victory(initial);
    const int cost = replayPotionCost(candidateActions, victory, work);
    if (cost < 0 || victory.outcome != Outcome::PLAYER_VICTORY ||
        victory.player.maxHp < terminal.player.maxHp || victory.player.gold < terminal.player.gold)
        return false;
    for (int i = 0; i < terminal.potionCapacity; ++i) {
        const Potion kept = terminal.potions[i];
        if (kept != Potion::INVALID && kept != Potion::EMPTY_POTION_SLOT && kept != victory.potions[i])
            return false;
    }
    BattleContext original(initial);
    const int allowance = replayPotionCost(losingActions, original, work);
    if (allowance < cost || original.outcome != Outcome::PLAYER_LOSS) return false;

    terminal = std::move(victory);
    return true;
}
} // namespace

bool rescueAfterOpeningPotion(const BattleContext &initial, BattleContext &terminal, std::vector<int> &actions,
                              double openingBudget, std::int64_t &work, const RescueReplay &retry) {
    constexpr int effort = 65536;
    if (terminal.outcome != Outcome::PLAYER_LOSS || initial.potionCount == 0 ||
        effort > 2 * openingBudget) return false;
    struct Restore {
        BattleContext &live;
        ~Restore() { g_debug_bc = &live; }
    } restore{terminal};
    // Only spend an opening potion from a slot the losing plan left empty.
    // Keep the original tape until replay verifies a legal, affordable win.
    for (int slot = 0; slot < initial.potionCapacity; ++slot) {
        const auto potion = initial.potions[slot];
        if (potion == Potion::EMPTY_POTION_SLOT || potion == Potion::INVALID ||
            terminal.potions[slot] != Potion::EMPTY_POTION_SLOT || !overlayPotionAllowed(initial, slot)) continue;
        const int targets = potionRequiresTarget(potion) ? initial.monsters.monsterCount : 1;
        for (int target = 0; target < targets; ++target) {
            const Action drink(ActionType::POTION, slot, target);
            if (!drink.isValidAction(initial)) continue;
            BattleContext trial(initial);
            drink.execute(trial);
            ++work;
            std::vector<int> tape{static_cast<int>(drink.bits)};
            if (trial.outcome == Outcome::UNDECIDED) {
                const auto suffix = retry(trial, effort);
                tape.insert(tape.end(), suffix.begin(), suffix.end());
            }
            if (trial.outcome != Outcome::PLAYER_VICTORY ||
                !acceptLossRescue(initial, terminal, actions, tape, &work)) continue;
            actions = std::move(tape);
            return true;
        }
    }
    return false;
}

bool rescueAtAlternateOpening(const BattleContext &initial, BattleContext &terminal, std::vector<int> &actions,
                              double openingBudget, const RescueReplay &alternate) {
    return rescueAtOpening(initial, terminal, actions, openingBudget, 8192, alternate);
}

bool rescueAtOpening(const BattleContext &initial, BattleContext &terminal, std::vector<int> &actions,
                     double openingBudget, int effort, const RescueReplay &retry) {
    if (terminal.outcome != Outcome::PLAYER_LOSS || effort <= 0 || effort > 2 * openingBudget) return false;
    struct Restore {
        BattleContext &live;
        ~Restore() { g_debug_bc = &live; }
    } restore{terminal};
    BattleContext trial(initial);
    auto candidate = retry(trial, effort);
    if (trial.outcome != Outcome::PLAYER_VICTORY || !acceptLossRescue(initial, terminal, actions, candidate))
        return false;
    actions = std::move(candidate);
    return true;
}

bool rescueAtTurnStarts(const BattleContext &initial, BattleContext &terminal, std::vector<int> &actions,
                        double openingBudget, const RescueReplay &retry, int effort, std::int64_t *work) {
    if (terminal.outcome != Outcome::PLAYER_LOSS || effort <= 0 || effort > 2 * openingBudget) return false;
    struct Restore {
        BattleContext &live;
        ~Restore() { g_debug_bc = &live; }
    } restore{terminal};
    BattleContext prefix(initial);
    for (std::size_t index = 0; index < actions.size(); ++index) {
        if (overlayInterrupted()) return false;
        const int previousTurn = prefix.turn;
        Action(static_cast<std::uint32_t>(actions[index])).execute(prefix);
        if (work) ++*work;
        if (prefix.turn == previousTurn || prefix.outcome != Outcome::UNDECIDED) continue;
        BattleContext trial(prefix);
        auto suffix = retry(trial, effort);
        if (trial.outcome != Outcome::PLAYER_VICTORY ||
            (terminal.player.hasRelic<RelicId::LIZARD_TAIL>() && !trial.player.hasRelic<RelicId::LIZARD_TAIL>())) continue;
        std::vector<int> candidate(actions.begin(), actions.begin() + index + 1);
        candidate.insert(candidate.end(), suffix.begin(), suffix.end());
        if (!acceptLossRescue(initial, terminal, actions, candidate, work)) continue;
        actions = std::move(candidate);
        return true;
    }
    return false;
}

bool rescueLoss(const BattleContext &initial, BattleContext &terminal, std::vector<int> &actions,
                double openingBudget, const RescueReplay &retry) {
    if (initial.outcome != Outcome::UNDECIDED || terminal.outcome != Outcome::PLAYER_LOSS) return false;
    struct RestoreDebugState {
        BattleContext &terminal;
        ~RestoreDebugState() { g_debug_bc = &terminal; }
    } restore{terminal};

    const auto tryFrom = [&](const BattleContext &start, std::size_t prefixLength, int effort) {
        BattleContext trial(start);
        auto suffix = retry(trial, effort);
        if (trial.outcome != Outcome::PLAYER_VICTORY) return false;
        std::vector<int> candidate(actions.begin(), actions.begin() + prefixLength);
        candidate.insert(candidate.end(), suffix.begin(), suffix.end());
        if (!acceptLossRescue(initial, terminal, actions, candidate)) return false;
        actions = std::move(candidate);
        return true;
    };

    // Limit the nominal retry budget against the original opening budget.
    // An unresolved retry can search twice before its first action, then replan.
    for (const int effort : {16384, 65536}) {
        if (effort > 2 * openingBudget) break;
        if (effort != openingBudget && tryFrom(initial, 0, effort)) return true;
    }
    if (2048 > 2 * openingBudget) return false;

    // Keep one original checkpoint at a time. Replaying the committed prefix
    // also retains the exact shuffle, enemy intent and potion RNG states.
    BattleContext prefix(initial);
    for (std::size_t i = 0; i < actions.size(); ++i) {
        if (overlayInterrupted()) return false;
        if (i % 5 == 0 && tryFrom(prefix, i, 2048)) return true;
        const Action action(static_cast<std::uint32_t>(actions[i]));
        action.execute(prefix);
    }
    return false;
}

// ---- PerfectOpening.cpp
namespace {
// This bound covers HP and potion inventory, deliberately ignoring the turn
// tie-break. Exclude current sources of max-HP growth and arbitrary generation.
static bool hasFixedVictoryResources(const BattleContext &bc) {
    if (bc.player.cc != CharacterClass::IRONCLAD ||
        bc.inputState != InputState::PLAYER_NORMAL ||
        !bc.actionQueue.isEmpty() || !bc.cardQueue.isEmpty()) return false;
    if (bc.player.hasRelicRuntime(RelicId::DEAD_BRANCH) ||
        bc.player.hasRelicRuntime(RelicId::NILRYS_CODEX) ||
        bc.player.hasRelicRuntime(RelicId::DARKSTONE_PERIAPT) ||
        bc.player.hasStatus<PS::MAGNETISM>() ||
        bc.player.hasStatus<PS::CREATIVE_AI>() ||
        bc.player.hasStatus<PS::HELLO_WORLD>()) return false;
    const auto safeCard = [](const CardInstance &card) {
        if (card.getId() == CardId::INVALID) return true;
        const auto color = getCardColor(card.getId());
        if (color != CardColor::RED && color != CardColor::COLORLESS &&
            color != CardColor::CURSE) return false;
        switch (card.getId()) {
            case CardId::RITUAL_DAGGER: case CardId::HAND_OF_GREED:
            case CardId::FEED: case CardId::INFERNAL_BLADE:
            case CardId::CHRYSALIS: case CardId::DISCOVERY:
            case CardId::JACK_OF_ALL_TRADES: case CardId::METAMORPHOSIS:
            case CardId::TRANSMUTATION: case CardId::MAGNETISM: return false;
            default: return true;
        }
    };
    for (int i = 0; i < bc.cards.cardsInHand; ++i)
        if (!safeCard(bc.cards.hand[i])) return false;
    for (const auto &card : bc.cards.drawPile) if (!safeCard(card)) return false;
    for (const auto &card : bc.cards.discardPile) if (!safeCard(card)) return false;
    // Exhume and Stasis can make these cards available again.
    for (const auto &card : bc.cards.exhaustPile) if (!safeCard(card)) return false;
    for (const auto &card : bc.cards.stasisCards) if (!safeCard(card)) return false;
    for (const auto potion : bc.potions) {
        switch (potion) {
            case Potion::FRUIT_JUICE: case Potion::ENTROPIC_BREW:
            case Potion::ATTACK_POTION: case Potion::SKILL_POTION:
            case Potion::POWER_POTION: case Potion::COLORLESS_POTION: return false;
            default: break;
        }
    }
    return true;
}

// Called only after arbitrary generation and max-HP growth have been excluded.
static bool canHealDuringFight(const BattleContext &bc, bool retainConsumables) {
    bool canHeal = bc.player.hasStatus<PS::REGEN>() ||
        bc.player.hasRelicRuntime(RelicId::BLOODY_IDOL) ||
        bc.player.hasRelicRuntime(RelicId::BIRD_FACED_URN);
    if (!retainConsumables) {
        canHeal |= bc.player.hasRelicRuntime(RelicId::LIZARD_TAIL) ||
            bc.player.hasRelicRuntime(RelicId::TOY_ORNITHOPTER);
        for (const auto potion : bc.potions)
            canHeal |= potion == Potion::BLOOD_POTION || potion == Potion::REGEN_POTION ||
                potion == Potion::FAIRY_POTION;
    }
    const auto healingCard = [](const CardInstance &card) {
        return card.getId() == CardId::BITE || card.getId() == CardId::BANDAGE_UP ||
            card.getId() == CardId::REAPER;
    };
    for (int i = 0; i < bc.cards.cardsInHand; ++i) canHeal |= healingCard(bc.cards.hand[i]);
    for (const auto &card : bc.cards.drawPile) canHeal |= healingCard(card);
    for (const auto &card : bc.cards.discardPile) canHeal |= healingCard(card);
    for (const auto &card : bc.cards.exhaustPile) canHeal |= healingCard(card);
    for (const auto &card : bc.cards.stasisCards) canHeal |= healingCard(card);
    if (bc.victoryHpRelics.healingBlocked) canHeal = false;
    return canHeal;
}

static int victoryHpCeiling(const BattleContext &bc, bool retainConsumables = false) {
    const int upper = canHealDuringFight(bc, retainConsumables) ? bc.player.maxHp : bc.player.curHp;
    const auto project = [&](int hp) { return bc.victoryHpRelics.project(hp, bc.player.maxHp).curHp; };
    // Meat on the Bone makes projection nonmonotone at the half-HP threshold.
    return std::max(project(upper), project(std::min(upper, bc.player.maxHp / 2)));
}


// Without an in-fight heal, HP at a frontier state bounds every continuation.
// Search every normal card/target and voluntary turn end. At any unsupported
// choice or exhausted budget, use the unresolved prefix’s optimistic bound.
static int boundedPotionFreeHp(const BattleContext &battle, int target, int budget, int turns,
                              std::int64_t &work) {
    const int maxHp = battle.player.maxHp;
    const auto project = [&](int hp) {
        return battle.victoryHpRelics.project(hp, maxHp).curHp;
    };
    int best = -1;
    const bool hasTail = battle.player.hasRelic<RelicId::LIZARD_TAIL>();
    const auto visit = [&](auto &self, const BattleContext &state, int depth) -> void {
        if (state.potions != battle.potions ||
            (hasTail && !state.player.hasRelic<RelicId::LIZARD_TAIL>()))
            return;
        if (state.outcome == Outcome::PLAYER_VICTORY) {
            best = std::max(best, project(state.player.curHp));
            return;
        }
        if (state.outcome != Outcome::UNDECIDED) return;
        const int hp = state.player.curHp;
        const int ceiling = std::max(project(hp), project(std::min(hp, maxHp / 2)));
        if (ceiling <= best) return;
        if (state.turn - battle.turn >= turns || depth == 16 || state.inputState != InputState::PLAYER_NORMAL) {
            best = ceiling;
            return;
        }
        std::vector<Action> actions;
        potionFreeChoices(state, actions);
        // potionFreeChoices adds End Turn only when the hand cannot play.
        // A voluntary End Turn is a legal option for the tree and turn scouts.
        if (actions.back().getActionType() != ActionType::END_TURN)
            actions.emplace_back(ActionType::END_TURN);
        for (auto it = actions.rbegin(); it != actions.rend(); ++it) {
            if (budget == 0) { best = std::max(best, ceiling); return; }
            BattleContext child(state);
            it->execute(child);
            ++work;
            --budget;
            self(self, child, depth + 1);
            if (best >= std::min(ceiling, target)) break;
        }
    };
    visit(visit, battle, 0);
    return std::min(target, best);
}

} // namespace

int perfectVictoryHpCeiling(const BattleContext &battle) {
    return hasFixedVictoryResources(battle) ? victoryHpCeiling(battle) : -1;
}

int potionFreeOpeningTarget(const BattleContext &battle) {
    const int target = perfectVictoryHpCeiling(battle);
    // A certified line must keep every potion and an unused Lizard Tail.
    if (target < 0 || victoryHpCeiling(battle, true) < target) return -1;
    return target;
}

int boundedOpeningTarget(const BattleContext &battle, int limit, std::int64_t &work) {
    int target = potionFreeOpeningTarget(battle);
    if (target < 0 || limit <= 0 || canHealDuringFight(battle, true)) return target;
    struct Restore {
        BattleContext *previous = g_debug_bc;
        ~Restore() { g_debug_bc = previous; }
    } restore;
    const bool hasConsumable = battle.player.hasRelic<RelicId::LIZARD_TAIL>() ||
        std::any_of(battle.potions.begin(), battle.potions.end(), [](Potion p) {
            return p != Potion::INVALID && p != Potion::EMPTY_POTION_SLOT;
        });
    // In a fight with a consumable, an unrestricted plan could avoid damage
    // by spending it. A lower card-only bound then only rules out the scout.
    for (int turns : {1, 2}) {
        const int bound = boundedPotionFreeHp(battle, target, limit, turns, work);
        if (bound < 0 || (hasConsumable && bound < target)) return -1;
        target = bound;
    }
    return target;
}

static bool perfectTerminal(const BattleContext &start, const BattleContext &line, int ceiling) {
    return line.outcome == Outcome::PLAYER_VICTORY && line.player.maxHp == start.player.maxHp &&
        line.player.gold >= start.player.gold && escapedThiefGold(line) == 0 &&
        (!start.player.hasRelic<RelicId::LIZARD_TAIL>() || line.player.hasRelic<RelicId::LIZARD_TAIL>()) &&
        line.victoryHp().curHp == ceiling && r11OpeningGuard(start, line);
}

// A certified witness must be a legal, complete victory with no consumable
// changes. Use a separate state until all checks pass.
template<class Iterator>
static bool commitLine(const BattleContext &start, Iterator first, Iterator last,
                       int ceiling, BattleContext &battle) {
    struct RestoreDebugBattle {
        BattleContext &live;
        ~RestoreDebugBattle() { g_debug_bc = &live; }
    } restore{battle};
    BattleContext line(start);
    for (; first != last; ++first) {
        const auto action = *first;
        if (action.getActionType() == ActionType::POTION || line.outcome != Outcome::UNDECIDED ||
            !action.isValidAction(line)) return false;
        action.execute(line);
        if (line.potions != start.potions) return false;
    }
    if (!perfectTerminal(start, line, ceiling)) return false;
    battle = std::move(line);
    return true;
}

bool commitPerfectWin(const BattleScumSearcher2 &search, int ceiling, BattleContext &battle) {
    return search.outcomePlayerHp > 0 && !search.bestActionSequence.empty() &&
        commitLine(*search.rootState, search.bestActionSequence.begin(), search.bestActionSequence.end(), ceiling, battle);
}

bool commitPerfectContinuation(BattleContext &battle, const std::vector<Action> &bestActions,
                               int promisedHp) {
    const int ceiling = perfectVictoryHpCeiling(battle);
    if (ceiling < 0 || battle.victoryHpRelics.project(promisedHp, battle.player.maxHp).curHp != ceiling)
        return false;
    return commitLine(battle, bestActions.rbegin(), bestActions.rend(), ceiling, battle);
}

// Restart from an exact state along the best sampled line. Each batch has an
// independent incumbent so an early irreversible card choice can be abandoned.
static bool refineOpening(const BattleContext &battle, int ceiling, int trials,
                         std::vector<Action> &winner, std::int64_t &work) {
    std::minstd_rand rng(1);
    std::vector<Action> elite, tail, legal;
    std::vector<BattleContext> checkpoints;
    constexpr int maxMoves = 64;
    checkpoints.reserve(maxMoves);
    std::int64_t best = std::numeric_limits<std::int64_t>::lowest();
    for (int trial = 0; trial < trials; ++trial) {
        if (overlayInterrupted()) return false;
        if (trial % 256 == 0) {
            elite.clear();
            best = std::numeric_limits<std::int64_t>::lowest();
        }
        // Independent roots keep the policy from becoming trapped on one line.
        const std::size_t pivot = elite.empty() || trial % 8 == 0 ? 0 : rng() % elite.size();
        BattleContext line(pivot ? checkpoints[pivot] : battle);
        samplePotionFreeLine(line, rng, tail, legal, maxMoves - pivot, work);
        if (tail.empty() || line.potions != battle.potions) continue;
        const bool win = line.outcome == Outcome::PLAYER_VICTORY;
        const int hp = line.victoryHp().curHp;
        std::int64_t score = hp;
        if (!win) {
            score = -1;
            for (int i = 0; i < line.monsters.monsterCount; ++i)
                score -= std::max(0, line.monsters.arr[i].curHp);
        }
        if (perfectTerminal(battle, line, ceiling)) {
            winner.assign(elite.begin(), elite.begin() + pivot);
            winner.insert(winner.end(), tail.begin(), tail.end());
            return true;
        }
        if (score <= best) continue;
        best = score;
        elite.resize(pivot);
        elite.insert(elite.end(), tail.begin(), tail.end());
        // Rebuild only the mutated suffix; checkpoint[i] precedes action i.
        BattleContext state(pivot ? checkpoints[pivot] : battle);
        checkpoints.resize(pivot);
        for (const auto move : tail) {
            checkpoints.push_back(state);
            move.execute(state);
            ++work;
        }
    }
    return false;
}

constexpr std::size_t turnScoutActionLimit = 96;

static void sampleTurn(BattleContext &line, int turn, std::size_t prefixLength,
                       const BattleContext &opening, int sampleIndex, std::minstd_rand &rng,
                       std::vector<Action> &sample, std::vector<Action> &choices,
                       std::int64_t &work) {
    sample.clear();
    while (!overlayInterrupted() && line.outcome == Outcome::UNDECIDED && line.turn == turn &&
           prefixLength + sample.size() < turnScoutActionLimit && line.potions == opening.potions) {
        potionFreeChoices(line, choices);
        if (choices.empty()) break;
        auto move = choices[rng() % choices.size()];
        if (sampleIndex % 4 == 3 && line.inputState == InputState::PLAYER_NORMAL && rng() % 8 == 0)
            move = Action(ActionType::END_TURN);
        if (!move.isValidAction(line)) break;
        move.execute(line);
        ++work;
        sample.push_back(move);
    }
}

static std::int64_t turnScoutScore(const BattleContext &line, std::int64_t healthWeight) {
    std::int64_t score = healthWeight * line.player.curHp + 4LL * line.player.strength
                         + 3LL * line.player.dexterity;
    for (int i = 0; i < line.monsters.monsterCount; ++i)
        score -= std::max(0, line.monsters.arr[i].curHp);
    return score;
}

// Resolve several alternatives through the enemy turn. This exposes the actual
// damage taken, block used and new hand before choosing how to continue.
template<class Accept>
static bool scoutByTurn(const BattleContext &battle, const Accept &accept, int trials,
                        std::vector<Action> &winner, std::int64_t &work) {
    std::minstd_rand random(17);
    std::vector<Action> choices, sample, chosen, path;
    for (int trial = 0; trial < trials; ++trial) {
        if (overlayInterrupted()) return false;
        BattleContext current(battle);
        path.clear();
        const std::int64_t healthWeight = 1 << (trial % 5);
        const int samples = 2 << ((trial / 5) % 4);
        while (current.outcome == Outcome::UNDECIDED && path.size() < turnScoutActionLimit) {
            BattleContext next(current);
            std::int64_t best = std::numeric_limits<std::int64_t>::lowest();
            chosen.clear();
            for (int i = 0; i < samples; ++i) {
                BattleContext line(current);
                sampleTurn(line, current.turn, path.size(), battle, i, random, sample, choices, work);
                if (sample.empty() || line.potions != battle.potions) continue;
                if (accept(line)) {
                    winner = path;
                    winner.insert(winner.end(), sample.begin(), sample.end());
                    return true;
                }
                if (line.outcome != Outcome::UNDECIDED) continue;
                const auto score = turnScoutScore(line, healthWeight);
                if (score > best) {
                    best = score;
                    next = line;
                    chosen = sample;
                }
            }
            if (chosen.empty()) break;
            current = next;
            path.insert(path.end(), chosen.begin(), chosen.end());
        }
    }
    return false;
}

bool scoutHealthierFinish(const BattleContext &initial, BattleContext &terminal,
                            std::vector<int> &actions, std::int64_t &work) {
    if (terminal.outcome != Outcome::PLAYER_VICTORY) return false;
    const bool inventoryChanged = initial.potions != terminal.potions;
    struct Restore {
        BattleContext &live;
        ~Restore() { g_debug_bc = &live; }
    } restore{terminal};
    const auto hp = [](const BattleContext &state) {
        return state.victoryHp();
    };
    const int bestHp = hp(terminal).curHp;
    if (inventoryChanged) {
        // A later exact deletion could make the incumbent cheaper than its raw tape.
        if (mightRemoveDrink(initial, actions, work)) return false;
    } else {
        if (bestHp == hp(terminal).maxHp || bestHp == perfectVictoryHpCeiling(initial)) return false;
        for (const int bits : actions)
            if (Action(static_cast<std::uint32_t>(bits)).getActionType() == ActionType::POTION) return false;
    }
    const auto qualifies = [&](const BattleContext &line) {
        if (line.outcome != Outcome::PLAYER_VICTORY) return false;
        if (!inventoryChanged && line.potions != initial.potions) return false;
        const int newHp = hp(line).curHp;
        if (newHp < bestHp || (newHp == bestHp && line.potionCount <= terminal.potionCount) ||
            hp(line).maxHp < hp(terminal).maxHp || !keepsPlanGold(line, terminal) || !r11Guard(line, terminal) ||
            (terminal.player.hasRelic<RelicId::LIZARD_TAIL>() && !line.player.hasRelic<RelicId::LIZARD_TAIL>())) return false;
        for (int slot = 0; slot < terminal.potionCapacity; ++slot) {
            const auto kept = terminal.potions[slot];
            if (kept != Potion::EMPTY_POTION_SLOT && kept != line.potions[slot]) return false;
        }
        return true;
    };
    BattleContext prefix(initial);
    std::vector<Action> suffix;
    int checkpoints = 0, lastTurn = -1;
    bool inventoryJustChanged = false;
    for (std::size_t index = 0; index < actions.size() && checkpoints < 8 && !overlayInterrupted(); ++index) {
        if (prefix.turn != lastTurn || inventoryJustChanged) {
            lastTurn = prefix.turn;
            ++checkpoints;
            if (scoutByTurn(prefix, qualifies, 64, suffix, work)) {
                BattleContext verified(initial);
                std::vector<int> tape(actions.begin(), actions.begin() + index);
                for (const auto move : suffix) tape.push_back(static_cast<int>(move.bits));
                for (std::size_t step = 0; step < tape.size(); ++step) {
                    Action move(static_cast<std::uint32_t>(tape[step]));
                    if (verified.outcome != Outcome::UNDECIDED || !move.isValidAction(verified) ||
                        (step >= index && move.getActionType() == ActionType::POTION)) return false;
                    move.execute(verified);
                    ++work;
                    if (step >= index && verified.potions != prefix.potions) return false;
                }
                if (!qualifies(verified)) return false;
                actions = std::move(tape);
                terminal = std::move(verified);
                return true;
            }
        }
        Action next(static_cast<std::uint32_t>(actions[index]));
        if (prefix.outcome != Outcome::UNDECIDED || !next.isValidAction(prefix)) return false;
        const auto before = prefix.potions;
        next.execute(prefix);
        inventoryJustChanged = inventoryChanged && before != prefix.potions;
        ++work;
    }
    return false;
}

// Keep alternative turn-end states when the locally highest-scoring turn
// spends a card or loses a power needed later. The beam score only orders
// proposals. A real, replayed terminal must pass the usual resource checks.
static bool scoutTurnBeam(const BattleContext &battle, int ceiling, int passes,
                          std::vector<Action> &winner, std::int64_t &work) {
    struct Line {
        BattleContext state;
        std::vector<Action> path;
        std::int64_t score;
    };
    constexpr int width = 6;
    constexpr int samples = 16;
    std::minstd_rand rng(29);
    std::vector<Line> beam, next;
    beam.reserve(width);
    next.reserve(width + 1);
    std::vector<Action> choices, sample;
    for (int pass = 0; pass < passes && !overlayInterrupted(); ++pass) {
        const int hpWeight = 1 << (2 * (pass % 4));
        beam.clear();
        beam.push_back({battle, {}, 0});
        for (int turn = 0; !beam.empty() && turn < 16; ++turn) {
            next.clear();
            for (const auto &parent : beam) {
                for (int i = 0; i < samples; ++i) {
                    BattleContext line(parent.state);
                    sampleTurn(line, parent.state.turn, parent.path.size(), battle, i, rng, sample, choices, work);
                    if (sample.empty() || line.potions != battle.potions) continue;
                    if (perfectTerminal(battle, line, ceiling)) {
                        winner = parent.path;
                        winner.insert(winner.end(), sample.begin(), sample.end());
                        return true;
                    }
                    if (line.outcome != Outcome::UNDECIDED || line.turn == parent.state.turn ||
                        parent.path.size() + sample.size() == turnScoutActionLimit) continue;
                    const auto score = turnScoutScore(line, hpWeight);
                    if (next.size() == width && score <= next.back().score) continue;
                    auto at = std::lower_bound(next.begin(), next.end(), score,
                        [](const Line &entry, std::int64_t value) { return entry.score > value; });
                    // Keeping one plan per score prevents duplicate samples from
                    // a forced turn from filling the beam.
                    if (at != next.end() && at->score == score) continue;
                    auto &kept = *next.insert(at, {std::move(line), parent.path, score});
                    kept.path.insert(kept.path.end(), sample.begin(), sample.end());
                    if (next.size() > width) next.pop_back();
                }
            }
            beam.swap(next);
        }
    }
    return false;
}

bool scoutPerfectOpeningAtTarget(BattleContext &battle, std::vector<int> &actions, std::int64_t &work, int trials, int ceiling) {
    if (ceiling < 0) return false;
    struct Restore {
        BattleContext &live;
        ~Restore() { g_debug_bc = &live; }
    } restore{battle};
    std::minstd_rand choices(1);
    std::vector<Action> path, legal;
    const auto commit = [&] {
        if (!commitLine(battle, path.begin(), path.end(), ceiling, battle)) return false;
        actions.clear();
        for (const auto move : path) actions.push_back(static_cast<int>(move.bits));
        return true;
    };
    for (int trial = 0; trial < trials; ++trial) {
        if (overlayInterrupted()) return false;
        BattleContext line(battle);
        samplePotionFreeLine(line, choices, path, legal, 64, work);
        if (line.outcome == Outcome::PLAYER_VICTORY &&
            line.victoryHp().curHp == ceiling &&
            commit()) return true;
    }
    if (refineOpening(battle, ceiling, std::min(2048, trials), path, work) && commit()) return true;
    const auto accept = [&](const BattleContext &line) { return perfectTerminal(battle, line, ceiling); };
    if (scoutByTurn(battle, accept, std::min(768, trials), path, work) && commit()) return true;
    return scoutTurnBeam(battle, ceiling, std::min(16, trials / 64), path, work) && commit();
}
bool scoutPerfectOpening(BattleContext &battle, std::vector<int> &actions, std::int64_t &work, int trials) {
    return scoutPerfectOpeningAtTarget(battle, actions, work, trials, potionFreeOpeningTarget(battle));
}

// ---- CardPlanRepair.cpp
namespace {
struct RecordedMove {
    Action action;
    CardInstance card;
    Potion potion = Potion::INVALID;
};

// Removing one card shifts the hand slots. Recover the card named by the old
// instruction, preferring the same instance and otherwise an equivalent copy.
bool followRecordedCard(const RecordedMove &move, const BattleContext &state, Action &resolved) {
    resolved = move.action;
    if (resolved.getActionType() == ActionType::POTION) return false;
    if (resolved.getActionType() != ActionType::CARD) return resolved.isValidAction(state);
    if (state.inputState != InputState::PLAYER_NORMAL) return false;
    int fallback = -1;
    for (int i = 0; i < state.cards.cardsInHand; ++i) {
        const auto &card = state.cards.hand[i];
        if (card.getId() != move.card.getId()) continue;
        Action candidate(ActionType::CARD, i, move.action.getTargetIdx());
        if (!candidate.isValidAction(state)) continue;
        if (card.uniqueId == move.card.uniqueId) {
            resolved = candidate;
            return true;
        }
        if (fallback < 0 && card.getUpgradeCount() == move.card.getUpgradeCount() &&
            card.specialData == move.card.specialData && card.costForTurn == move.card.costForTurn)
            fallback = i;
    }
    if (fallback < 0) return false;
    resolved = Action(ActionType::CARD, fallback, move.action.getTargetIdx());
    return true;
}

bool improveCardPlan(const BattleContext &initial, BattleContext &terminal,
                     std::vector<int> &actions, std::int64_t &work) {
    if (actions.empty() || initial.outcome != Outcome::UNDECIDED ||
        terminal.outcome == Outcome::UNDECIDED) return false;
    for (int i = 0; i < terminal.potionCapacity; ++i) {
        const auto kept = terminal.potions[i];
        if (kept != Potion::INVALID && kept != Potion::EMPTY_POTION_SLOT && kept != initial.potions[i])
            return false;
    }
    auto hp = [](const BattleContext &state) {
        return state.victoryHp().curHp;
    };
    const bool alreadyWon = terminal.outcome == Outcome::PLAYER_VICTORY;
    bool preferTie = !alreadyWon || initial.potionCount > terminal.potionCount;
    int bestHp = terminal.outcome == Outcome::PLAYER_LOSS ? 0 : hp(terminal);
    const int ceiling = perfectVictoryHpCeiling(initial);
    if (alreadyWon && !preferTie && (bestHp == ceiling ||
        bestHp == terminal.victoryHpRelics.project(terminal.player.maxHp, terminal.player.maxHp).curHp)) return false;
    struct Restore {
        BattleContext &live;
        ~Restore() { g_debug_bc = &live; }
    } restore{terminal};

    BattleContext original(initial);
    std::vector<RecordedMove> tape;
    tape.reserve(actions.size());
    for (const int bits : actions) {
        Action action(static_cast<std::uint32_t>(bits));
        if (original.outcome != Outcome::UNDECIDED || !action.isValidAction(original)) return false;
        tape.push_back({action, action.getActionType() == ActionType::CARD
            ? original.cards.hand[action.getSourceIdx()] : CardInstance()});
        action.execute(original);
        ++work;
    }

    const auto qualifies = [&](const BattleContext &trial) {
        return trial.outcome == Outcome::PLAYER_VICTORY && trial.potions == initial.potions &&
            trial.player.maxHp >= terminal.player.maxHp && keepsPlanGold(trial, terminal) && r11Guard(trial, terminal) &&
            (!terminal.player.hasRelic<RelicId::LIZARD_TAIL>() || trial.player.hasRelic<RelicId::LIZARD_TAIL>());
    };

    BattleContext prefix(initial);
    std::vector<int> prefixLine, suffix, best;
    std::vector<Action> choices, sampled, sampleChoices;
    std::minstd_rand random(37);
    const auto consider = [&](const BattleContext &trial) {
        if (!qualifies(trial)) return;
        const int newHp = hp(trial);
        if (newHp < bestHp || (newHp == bestHp && !preferTie)) return;
        preferTie = false;
        bestHp = newHp;
        best = prefixLine;
        best.insert(best.end(), suffix.begin(), suffix.end());
    };

    // Cap replayed/sampled work even
    // for unusually long decks or fights.
    int remaining = 32768;
    for (std::size_t i = 0; i < tape.size() && remaining > 0 && !overlayInterrupted() &&
         prefix.outcome == Outcome::UNDECIDED && prefix.potions == initial.potions; ++i) {
        const auto tryEdit = [&](const Action *change) {
            BattleContext trial(prefix);
            suffix.clear();
            if (change) {
                change->execute(trial);
                ++work;
                --remaining;
                suffix.push_back(static_cast<int>(change->bits));
            }
            for (auto j = i + 1; j < tape.size() && remaining > 0 &&
                 trial.outcome == Outcome::UNDECIDED && trial.potions == initial.potions; ++j) {
                Action next;
                --remaining;
                if (!followRecordedCard(tape[j], trial, next)) continue;
                next.execute(trial);
                suffix.push_back(static_cast<int>(next.bits));
                ++work;
            }
            if (trial.potions != initial.potions) return;
            if (trial.outcome == Outcome::UNDECIDED && remaining > 0) {
                samplePotionFreeLine(trial, random, sampled, sampleChoices, std::min(remaining, 48), work);
                remaining -= static_cast<int>(sampled.size());
                for (const auto a : sampled) suffix.push_back(static_cast<int>(a.bits));
            }
            consider(trial);
        };

        Action originalMove;
        const bool playable = followRecordedCard(tape[i], prefix, originalMove);
        tryEdit(nullptr);
        potionFreeChoices(prefix, choices);
        if (prefix.inputState == InputState::PLAYER_NORMAL && !choices.empty() &&
            choices.front().getActionType() != ActionType::END_TURN)
            choices.emplace_back(ActionType::END_TURN);
        for (const auto change : choices) {
            if (remaining <= 0) break;
            if ((!playable || change != originalMove) && change.isValidAction(prefix)) tryEdit(&change);
        }
        if (!best.empty() && bestHp == ceiling) break;
        if (playable) {
            originalMove.execute(prefix);
            ++work;
            prefixLine.push_back(static_cast<int>(originalMove.bits));
        }
    }
    if (best.empty()) return false;
    BattleContext verified(initial);
    for (int bits : best) {
        Action move(static_cast<std::uint32_t>(bits));
        if (verified.outcome != Outcome::UNDECIDED || move.getActionType() == ActionType::POTION ||
            !move.isValidAction(verified)) return false;
        move.execute(verified);
        ++work;
        if (verified.potions != initial.potions) return false;
    }
    if (!qualifies(verified) || hp(verified) != bestHp) return false;
    terminal = std::move(verified);
    actions = std::move(best);
    return true;
}

} // namespace

// The caller can subsequently simplify a winning plan by deleting a drink and
// replaying all remaining raw actions to a victory. If even one such deletion
// can win, the unsimplified drink count is unsafe as an allowance.
bool mightRemoveDrink(const BattleContext &initial, const std::vector<int> &actions, std::int64_t &work) {
    for (std::size_t skip = 0; skip < actions.size(); ++skip) {
        Action omit(static_cast<std::uint32_t>(actions[skip]));
        if (omit.getActionType() != ActionType::POTION || omit.getTargetIdx() > 5) continue;
        BattleContext trial(initial);
        bool complete = true;
        for (std::size_t i = 0; i < actions.size(); ++i) {
            if (i == skip) continue;
            Action move(static_cast<std::uint32_t>(actions[i]));
            if (trial.outcome != Outcome::UNDECIDED || !move.isValidAction(trial)) {
                complete = false;
                break;
            }
            move.execute(trial);
            ++work;
        }
        if (complete && trial.outcome == Outcome::PLAYER_VICTORY) return true;
    }
    return false;
}

namespace {
bool improveAfterDrink(const BattleContext &initial, BattleContext &terminal,
                       std::vector<int> &actions, std::int64_t &work) {
    if (actions.empty() || initial.potionCount == 0 || initial.potions == terminal.potions)
        return false;
    struct Restore {
        BattleContext &live;
        ~Restore() { g_debug_bc = &live; }
    } restore{terminal};
    if (terminal.outcome == Outcome::PLAYER_VICTORY && mightRemoveDrink(initial, actions, work)) return false;
    BattleContext prefix(initial);
    for (std::size_t i = 0; i < actions.size(); ++i) {
        if (overlayInterrupted()) return false;
        const Action move(static_cast<std::uint32_t>(actions[i]));
        const auto inventory = prefix.potions;
        if (prefix.outcome != Outcome::UNDECIDED || !move.isValidAction(prefix)) return false;
        move.execute(prefix);
        ++work;
        // Keep an exact committed prefix (including drink targets, Fairies
        // and RNGs), then insist every slot survives the replacement suffix.
        if (prefix.outcome != Outcome::UNDECIDED || prefix.potions == inventory) continue;
        std::vector<int> suffix(actions.begin() + i + 1, actions.end());
        BattleContext improved(terminal);
        if (!improveCardPlan(prefix, improved, suffix, work)) continue;
        std::vector<int> candidate(actions.begin(), actions.begin() + i + 1);
        candidate.insert(candidate.end(), suffix.begin(), suffix.end());
        BattleContext verified(initial);
        for (int bits : candidate) {
            const Action action(static_cast<std::uint32_t>(bits));
            if (verified.outcome != Outcome::UNDECIDED || !action.isValidAction(verified)) return false;
            action.execute(verified);
            ++work;
        }
        if (verified.outcome != Outcome::PLAYER_VICTORY || verified.potions != improved.potions ||
            verified.player.curHp != improved.player.curHp || verified.player.maxHp != improved.player.maxHp ||
            verified.player.gold != improved.player.gold) return false;
        terminal = std::move(verified);
        actions = std::move(candidate);
        return true;
    }
    return false;
}
}

bool refineCardPlan(const BattleContext &initial, BattleContext &terminal,
                    std::vector<int> &actions, std::int64_t &work) {
    bool changed = false;
    for (int pass = 0; pass < 3; ++pass) {
        if (!improveCardPlan(initial, terminal, actions, work) &&
            !improveAfterDrink(initial, terminal, actions, work)) break;
        changed = true;
    }
    return changed;
}

// Insert a playable action at a decision and follow the remaining instructions
// by card or potion identity. The edited fight may end before the old tape.
static bool tryPlanInsertions(const BattleContext &initial, BattleContext &terminal,
                              std::vector<int> &actions, std::int64_t &work) {
    if (actions.size() < 2 || initial.outcome != Outcome::UNDECIDED ||
        terminal.outcome == Outcome::UNDECIDED) return false;
    const bool won = terminal.outcome == Outcome::PLAYER_VICTORY;
    const auto exitHp = [](const BattleContext &battle) {
        return battle.victoryHp();
    };
    const auto referenceHp = exitHp(terminal);
    int bestHp = terminal.outcome == Outcome::PLAYER_LOSS ? 0 : referenceHp.curHp;
    if (won && initial.potionCount == terminal.potionCount &&
        (bestHp == referenceHp.maxHp || bestHp == perfectVictoryHpCeiling(initial))) return false;
    struct Restore {
        BattleContext &live;
        ~Restore() { g_debug_bc = &live; }
    } restore{terminal};
    // The external simplifier can lower a winning plan's actual drink cost.
    if (won && mightRemoveDrink(initial, actions, work)) return false;

    std::vector<RecordedMove> tape, drinks;
    tape.reserve(actions.size());
    BattleContext original(initial);
    for (int bits : actions) {
        Action move(static_cast<std::uint32_t>(bits));
        if (original.outcome != Outcome::UNDECIDED || !move.isValidAction(original)) return false;
        const auto type = move.getActionType();
        tape.push_back({move,
            type == ActionType::CARD ? original.cards.hand[move.getSourceIdx()] : CardInstance(),
            type == ActionType::POTION ? original.potions[move.getSourceIdx()] : Potion::INVALID});
        if (type == ActionType::POTION && move.getTargetIdx() <= 5) drinks.push_back(tape.back());
        move.execute(original);
        ++work;
    }
    const auto resolve = [](const RecordedMove &step, const BattleContext &state, Action &next) {
        if (step.potion == Potion::INVALID) return followRecordedCard(step, state, next);
        next = step.action;
        return state.potions[next.getSourceIdx()] == step.potion && next.isValidAction(state);
    };
    BattleContext prefix(initial);
    std::vector<Action> insertions, sampled, choices;
    std::vector<int> trialActions, winner;
    std::minstd_rand random(43);
    int bestCost = -1;
    int remaining = 16384;
    const auto consider = [&](const BattleContext &trial) {
        if (trial.outcome != Outcome::PLAYER_VICTORY) return;
        const auto hp = exitHp(trial);
        if (hp.curHp < bestHp || hp.maxHp < referenceHp.maxHp ||
            trial.player.maxHp < terminal.player.maxHp || !keepsPlanGold(trial, terminal) || !r11Guard(trial, terminal) ||
            (terminal.player.hasRelic<RelicId::LIZARD_TAIL>() && !trial.player.hasRelic<RelicId::LIZARD_TAIL>())) return;
        for (int slot = 0; slot < terminal.potionCapacity; ++slot) {
            const auto kept = terminal.potions[slot];
            if (kept != Potion::INVALID && kept != Potion::EMPTY_POTION_SLOT && trial.potions[slot] != kept) return;
        }
        if (bestCost < 0) {
            BattleContext paid(initial);
            bestCost = replayPotionCost(actions, paid, &work);
            if (bestCost < 0) return;
        }
        const bool requireGain = won || !winner.empty();
        if (hp.curHp == bestHp && bestCost == 0 && requireGain) return;
        BattleContext verified(initial);
        const int used = replayPotionCost(trialActions, verified, &work);
        if (used < 0 || used > bestCost || verified.outcome != Outcome::PLAYER_VICTORY ||
            (hp.curHp == bestHp && used == bestCost && requireGain) ||
            (used && mightRemoveDrink(initial, trialActions, work))) return;
        bestHp = hp.curHp;
        bestCost = used;
        winner = trialActions;
    };
    for (std::size_t first = 0; first < tape.size() && remaining > 0 && !overlayInterrupted(); ++first) {
        const auto tryEdit = [&](const Action *insert) {
            BattleContext trial(prefix);
            trialActions.assign(actions.begin(), actions.begin() + first);
            if (insert) {
                insert->execute(trial);
                ++work;
                trialActions.push_back(static_cast<int>(insert->bits));
            }
            // A null insertion omits the current drink, preserving later drinks.
            const auto resume = insert ? first : first + 1;
            for (auto i = resume; i < tape.size() && remaining > 0 && trial.outcome == Outcome::UNDECIDED; ++i) {
                --remaining;
                Action next;
                if (!resolve(tape[i], trial, next)) continue;
                next.execute(trial);
                ++work;
                trialActions.push_back(static_cast<int>(next.bits));
            }
            if (trial.outcome == Outcome::UNDECIDED && remaining > 0) {
                samplePotionFreeLine(trial, random, sampled, choices, std::min(64, remaining), work);
                remaining -= static_cast<int>(sampled.size());
                for (const Action move : sampled) trialActions.push_back(static_cast<int>(move.bits));
            }
            consider(trial);
        };
        potionFreeChoices(prefix, insertions);
        for (const auto &drink : drinks) {
            Action move;
            if (resolve(drink, prefix, move) && std::find(insertions.begin(), insertions.end(), move) == insertions.end())
                insertions.push_back(move);
        }
        for (const auto move : insertions) {
            if (remaining <= 0) break;
            if (move != tape[first].action && move.isValidAction(prefix)) tryEdit(&move);
        }
        if (remaining > 0 && tape[first].action.getActionType() == ActionType::POTION) tryEdit(nullptr);
        tape[first].action.execute(prefix);
        ++work;
    }
    if (winner.empty()) return false;
    BattleContext verified(initial);
    if (replayPotionCost(winner, verified, &work) != bestCost || verified.outcome != Outcome::PLAYER_VICTORY ||
        exitHp(verified).curHp != bestHp) return false;
    terminal = std::move(verified);
    actions = std::move(winner);
    return true;
}

bool refinePlanWithInsertions(const BattleContext &initial, BattleContext &terminal,
                              std::vector<int> &actions, std::int64_t &work) {
    bool changed = false;
    for (int pass = 0; pass < 3; ++pass) {
        if (!tryPlanInsertions(initial, terminal, actions, work)) break;
        changed = true;
    }
    return changed;
}

// ---- Driver (CombatSearchReuse.h playoutReusing, with one switch per option)
enum : unsigned { LOSS_RESCUE = 1, FINISH = 2, PLAN_REPAIR = 4, POTION_FREE = 8 };
constexpr unsigned IMPLEMENTED = LOSS_RESCUE | FINISH | PLAN_REPAIR | POTION_FREE;

// Opening search with potions removed from the tree (upstream seekCardOnlyOpening, same checkpoints).
static bool seekCardOnlyOpening(BattleContext &battle, std::int64_t budget, int target, std::int64_t &sims,
                                std::vector<int> &actions) {
    if (battle.potionCount == 0) return false;
    struct Restore {
        BattleContext &live;
        search::BattleScumSearcher2 *previous = search::g_debug_scum_search;
        ~Restore() { g_debug_bc = &live; search::g_debug_scum_search = previous; r11OmitPotions = false; r11NoFastReady = false; }
    } restore{battle};
    r11OmitPotions = true; r11NoFastReady = true;  // a card-only win must reach the HP target, not end the plan early
    search::BattleScumSearcher2 tree(battle);
    tree.focusTargets = false;
    tree.combat4Enabled = tree.combat4qEnabled = tree.combat4rEnabled = tree.preservePotions = true;
    tree.combatInitialMaxHp = tree.rootState->player.maxHp;
    const auto limit = std::min<std::int64_t>(16384, budget / 2);
    bool complete = false;
    for (const int checkpoint : {256, 1024, 4096, 16384}) {
        const auto until = std::min<std::int64_t>(checkpoint, limit);
        tree.search(until - tree.root.simulationCount);
        complete = commitPerfectWin(tree, target, battle);
        if (complete || until == limit || overlayInterrupted()) break;
    }
    sims += tree.root.simulationCount;
    memoryTick(0);
    if (complete) {
        actions.clear();
        for (const auto action : tree.bestActionSequence) actions.push_back(static_cast<int>(action.bits));
    }
    return complete;
}

inline combat_search::ReuseResult playout(BattleContext &battle, int simulations) {
    const bool lossRescue = r11Mask & LOSS_RESCUE, finish = r11Mask & FINISH, repair = r11Mask & PLAN_REPAIR,
               potionFree = r11Mask & POTION_FREE;
    const BattleContext initial(battle);
    const double originalBudget = isBossEncounter(initial.encounter) ? simulations * 4.0 : simulations;
    const auto budget = static_cast<std::int64_t>(originalBudget);
    std::int64_t work = 0, extraSims = 0;
    combat_search::ReuseResult result;
    r11Events.clear();
    r11Work = 0;
    auto mark = [](std::string what) { r11Events.push_back(std::move(what)); };
    auto done = [&]() { r11Work = work; result.simulations += extraSims; return result; };
    if (potionFree && budget >= 256 && !overlayInterrupted()) {
        const int limit = static_cast<int>(std::min<std::int64_t>(8192, budget / 4));
        const int target = boundedOpeningTarget(battle, limit, work);
        const int trials = static_cast<int>(std::min<std::int64_t>(4096, budget / 32));
        if (target >= 0) {
            const bool scouted = scoutPerfectOpeningAtTarget(battle, result.actions, work, trials, target);
            if (scouted || seekCardOnlyOpening(battle, budget, target, extraSims, result.actions)) {
                mark(scouted ? "potion_free:opening_scout" : "potion_free:card_only_opening");
                result.bestHp = battle.player.curHp;
                return done();
            }
        }
    }
    fastReady = false;
    result = combat_search::playoutReusing(battle, simulations, 4.0, false, false, true, true, true);
    memoryTick(0);
    const auto retryRun = [&](BattleContext &candidate, int effort, bool newStream, bool rankDamage) {
        if (overlayInterrupted()) return std::vector<int>{};
        fastReady = false;  // an accepted-looking win in an earlier retry must not cut this one at its first simulation
        r11RankLoss = rankDamage;
        struct Reset { ~Reset() { r11RankLoss = false; } } reset;
        try {
            auto alternative = combat_search::playoutReusing(candidate, effort, 1.0, false, false, true, true, true, true, newStream);
            extraSims += alternative.simulations;
            memoryTick(0);
            return std::move(alternative.actions);
        } catch (const std::runtime_error &) {
            if (!overlayInterrupted()) throw;
            return std::vector<int>{};
        }
    };
    const auto refine = [&] {
        if (!repair || overlayInterrupted()) return;
        const bool repaired = improveRecordedPlan(initial, battle, result.actions, work);
        const bool refined = refineCardPlan(initial, battle, result.actions, work);
        if (repaired || refined) { result.bestHp = battle.player.curHp; mark(repaired ? "plan_repair:recorded_edit" : "plan_repair:card_edit"); }
    };
    if (lossRescue && battle.outcome == Outcome::PLAYER_LOSS) {
        const RescueReplay retry = [&](BattleContext &c, int e) { return retryRun(c, e, false, false); };
        const RescueReplay alternate = [&](BattleContext &c, int e) { return retryRun(c, e, true, false); };
        if (rescueLoss(initial, battle, result.actions, originalBudget, retry)) mark("loss_rescue:restart_or_checkpoint");
        else if (rescueAtTurnStarts(initial, battle, result.actions, originalBudget, retry, 8192, &work)) mark("loss_rescue:turn_start_8192");
        else if (rescueAtAlternateOpening(initial, battle, result.actions, originalBudget, alternate)) mark("loss_rescue:alternate_opening");
        if (battle.outcome == Outcome::PLAYER_VICTORY) result.bestHp = battle.player.curHp;
    }
    refine();
    if (lossRescue && battle.outcome == Outcome::PLAYER_LOSS) {
        const RescueReplay byDamage = [&](BattleContext &c, int e) { return retryRun(c, e, false, true); };
        for (int effort : {4096, 16384, 65536}) {
            if (rescueAtOpening(initial, battle, result.actions, originalBudget, effort, byDamage)) {
                result.bestHp = battle.player.curHp;
                mark("loss_rescue:opening_by_damage_" + std::to_string(effort));
                refine();
                break;
            }
        }
        if (battle.outcome == Outcome::PLAYER_LOSS &&
            rescueAfterOpeningPotion(initial, battle, result.actions, originalBudget, work, byDamage)) {
            result.bestHp = battle.player.curHp;
            mark("loss_rescue:after_opening_potion");
            refine();
        }
        for (int effort : {16384, 32768}) {
            if (battle.outcome != Outcome::PLAYER_LOSS) break;
            if (rescueAtTurnStarts(initial, battle, result.actions, originalBudget, byDamage, effort, &work)) {
                result.bestHp = battle.player.curHp;
                mark("loss_rescue:turn_start_by_damage_" + std::to_string(effort));
                refine();
                break;
            }
        }
    }
    if (finish && battle.outcome == Outcome::PLAYER_VICTORY && !overlayInterrupted() &&
        scoutHealthierFinish(initial, battle, result.actions, work)) {
        result.bestHp = battle.player.curHp;
        mark("finish:healthier");
    }
    if (repair && !overlayInterrupted() && refinePlanWithInsertions(initial, battle, result.actions, work)) {
        result.bestHp = battle.player.curHp;
        mark("plan_repair:insertion");
    }
    return done();
}
} // namespace r11
