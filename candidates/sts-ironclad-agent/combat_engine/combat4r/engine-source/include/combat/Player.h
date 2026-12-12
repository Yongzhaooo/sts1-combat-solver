//
// Created by gamerpuppy on 7/4/2021.
//

#ifndef STS_LIGHTSPEED_PLAYER_H
#define STS_LIGHTSPEED_PLAYER_H

//
// Created by gamerpuppy on 4/21/2021.
//

#ifndef STS_AI_PLAYER_H
#define STS_AI_PLAYER_H

#include <iostream>
#include <algorithm>
#include <vector>
#include <cstdint>
#include <bitset>
#include <map>
#include "combat/PlayerStatusAmounts.h"

#include <constants/CharacterClasses.h>
#include <constants/Relics.h>
#include <constants/Cards.h>
#include <constants/PlayerStatusEffects.h>
#include <constants/Cards.h>
#include <data_structure/fixed_list.h>

// powers that use justApplied:
// Vulnerable, requires isSourceMonster and actionManager turn has ended
// Frail, requires isSourceMonster

namespace sts {

    struct BattleContext;

    struct Player {
        CharacterClass cc;

        int16_t gold = 0;
        int curHp = 80;
        int maxHp = 80;
        // Historical transitions, not predicates recomputed after max HP changes.
        bool isBloodied = false;
        bool redSkullActive = false;
        int energy = 0;
        int8_t energyPerTurn = 3;
        int8_t cardDrawPerTurn = 5; // AbstractPlayer gameHandSize

        Stance stance = Stance::NEUTRAL;
        int8_t orbSlots = 0;
        bool firstOrbSlotOnChannel = false;
        // Defect orb bar. Only orb identity and, for Dark, its accumulated counter are
        // stored; passive/evoke values are computed from the orb type and focus at
        // settlement time (same pattern as stance effects).
        // Inline storage is copied with each independent MCTS battle state.
        //
        // Vanilla caps orb slots at 10 (AbstractPlayer.MAX_ORBS); increaseOrbSlots
        // clamps to MAX_ORB_SLOTS. Mods can raise the cap (some go far beyond 10),
        // so the storage capacity is a separate constant: raising support for a
        // larger cap is a two-constant change. Past roughly 64 slots the per-state
        // copy cost of inline storage in MCTS demands a storage redesign instead
        // of a bigger constant; snapshot import rejects out-of-range slot counts
        // until that exists.
        static constexpr int MAX_ORB_SLOTS = 10;
        static constexpr int ORB_STORAGE_CAPACITY = 16;
        struct OrbState {
            Orb type = Orb::EMPTY;
            // Dark orbs accumulate their damage counter here (starts at 6 and
            // grows by max(0, 6 + focus) per end of turn). Other orbs keep it 0.
            // There is no per-orb evoke bonus: no card raises an orb's evoke amount,
            // so it is always max(0, base + focus).
            std::int16_t darkCounter = 0;
        };
        fixed_list<OrbState, ORB_STORAGE_CAPACITY> orbs;

        // for spire spear/shield
        std::int8_t lastTargetedMonster = 1;

        // todo rework all of the power data structures...
        int block = 0;
        int artifact = 0;
        int dexterity = 0;
        int focus = 0;
        int strength = 0;

        std::uint32_t justAppliedBits = 0;
        std::uint64_t statusBits0 = 0;
        std::uint64_t statusBits1 = 0; // statuses 64..127
        static_assert(static_cast<int>(PlayerStatus::STATUS_COUNT) <= 8 * (sizeof(statusBits0) + sizeof(statusBits1)),
                      "more PlayerStatus values than status bits; widen statusBits1");
        PlayerStatusAmounts statusMap;

        // Native powers use priority order, with acquisition order for ties.
        // A Bomb reference addresses one instance in this copied Player.
        struct PowerRef { PlayerStatus status; int bombId = -1; };
        std::vector<PowerRef> powerOrder;
        void updatePowerOrder(PlayerStatus status, bool present, int bombId = -1);

        std::uint64_t relicBits0 = 0;
        std::uint64_t relicBits1 = 0;
        // Only relics with an implemented onUseCard hook, in acquisition order.
        // Inline storage is copied with each independent MCTS battle state.
        fixed_list<RelicId, 12> cardUseRelics;
        void updateCardUseRelic(RelicId relic, bool present);
        // These two HP-loss callbacks push draws to the top in relic order.
        fixed_list<RelicId, 2> hpLossDrawRelics;
        void updateHpLossDrawRelic(RelicId relic, bool present);
        // onPlayerEndTurn relics that queue to the bottom, in acquisition order (Java relic list order).
        fixed_list<RelicId, 3> endTurnBotRelics;
        void updateEndTurnBotRelic(RelicId relic, bool present);
        // atTurnStartPostDraw relics after the first turn, in acquisition order.
        fixed_list<RelicId, 2> postDrawRelics;
        void updatePostDrawRelic(RelicId relic, bool present);

        // special info
        int8_t  happyFlowerCounter = 0;
        int8_t  incenseBurnerCounter = 0;
        int8_t  inkBottleCounter = 0;
        int8_t  inserterCounter = 0;
        int8_t  nunchakuCounter = 0;
        int8_t  penNibCounter = 0;
        int8_t  sundialCounter = 0;
        bool haveUsedNecronomiconThisTurn = false;
        // EmotionChip.wasHPLost arms the relic; atTurnStart consumes it once.
        bool emotionChipPulse = false;
        // ReboundPower.justEvoked: a new power skips the onAfterUseCard of the Rebound that applied it.
        bool reboundJustEvoked = false;

        int8_t  combustHpLoss = 0;
        int16_t  devaFormEnergyPerTurn = 0;
        int8_t  echoFormCardsDoubled = 0;
        int8_t  panacheCounter = 0;

        int16_t  cardsPlayedThisTurn = 0;
        int16_t attacksPlayedThisTurn = 0;
        int16_t skillsPlayedThisTurn = 0;
        int powersPlayedThisCombat = 0;
        // The types of the last two entries of GameActionManager.cardsPlayedThisCombat, which lasts the whole
        // combat. A card's use() sees itself last, so Crush Joints, Follow Up and Sash Whip read the second one.
        // A CardType value, or CardType::INVALID while fewer cards than that were played.
        std::int8_t lastCardTypePlayed = static_cast<std::int8_t>(CardType::INVALID);
        std::int8_t previousCardTypePlayed = static_cast<std::int8_t>(CardType::INVALID);
        // GameActionManager.mantraGained: every Mantra the combat has given, which Brilliance adds to its damage.
        int16_t mantraGainedThisCombat = 0;
        // Cards of the master deck that canUpgrade(): Lesson Learned's kill draws one miscRng number over them (LessonLearnedAction),
        // none when the list is empty. -1 means the snapshot did not carry it.
        // shortcut: -1 is read as "at least one" (a master deck almost always holds an upgradable card), so the counter advances
        // but the drawn index, which nothing in combat reads, is arbitrary.
        int16_t masterDeckUpgradable = -1;
        void notePlayedCardType(CardType type) {
            previousCardTypePlayed = lastCardTypePlayed;
            lastCardTypePlayed = static_cast<std::int8_t>(type);
        }
        std::bitset<3> orangePelletsCardTypesPlayed;
        int16_t cardsDiscardedThisTurn = 0;
        // HoveringKite.triggeredThisTurn: cleared by atTurnStart, set by the first manual discard.
        bool hoveringKiteTriggered = false;
        // NightmarePower.card: the stat-equivalent copy made when the power was first applied
        // (later stacks keep it). Kept as plain fields so Player stays free of CardInstance.
        std::uint16_t nightmareCardId = 0;
        bool nightmareCardUpgraded = false;
        std::int16_t nightmareCardSpecialData = 0;
        std::int8_t nightmareCardCost = 0;
        // GameActionManager.orbsChanneledThisCombat, split by orb type. Blizzard and
        // Thunder Strike scale with these counters; Recursion's rechannel counts too
        // because the game re-channels the evoked orb object.
        // Claw.java raises the damage of every Claw card for the rest of combat by
        // walking the hand/draw/discard piles; one shared bonus is equivalent.
        int16_t  lightningChanneledThisCombat = 0;
        int16_t  frostChanneledThisCombat = 0;

        // currently unused
        int16_t lastAttackUnblockedDamage = 0;
        int16_t timesDamagedThisCombat = 0;

        // Each native TheBombPower has its own countdown and damage action.
        // IDs address deferred reductions within this copied battle, never
        // another MCTS branch or a process-global power instance.
        struct Bomb { int id; int turns; int damage; };
        std::vector<Bomb> bombs;
        int nextBombId = 0;
        void addBomb(int damage, int turns = 3) {
            const int id = nextBombId++;
            bombs.push_back({id, turns, damage});
            updatePowerOrder(PS::THE_BOMB, true, id);
        }

        template <RelicId r> void setHasRelic(bool value);
        template <PlayerStatus> void setHasStatus(bool value);
        template <PlayerStatus> void setStatusValueNoChecks(int value);

        template <PlayerStatus> void removeStatus();
        template <PlayerStatus> void decrementStatus(int amount=1);
        template <PlayerStatus> void decrementIfNotJustApplied();


        [[nodiscard]] bool hasStatusRuntime(PlayerStatus s) const;
        [[nodiscard]] int getStatusRuntime(PlayerStatus s) const; // for values that are stored in the map only

        // for statuses classified as debuff only
        template <PlayerStatus> [[nodiscard]] bool wasJustApplied() const;
        template<PlayerStatus> void setJustApplied(bool value);


        [[nodiscard]] bool hasRelicRuntime(RelicId r) const;
        template <RelicId> [[nodiscard]] bool hasRelic() const;
        template <PlayerStatus> [[nodiscard]] bool hasStatus() const;
        template <PlayerStatus> [[nodiscard]] int getStatus() const;

        template <PlayerStatus> void buff(int amount=1);
        template <PlayerStatus> void debuff(int amount, bool isSourceMonster=true);

        void removeDebuffs();
        void increaseMaxHp(BattleContext &bc, int amount);
        void heal(BattleContext &bc, int amount, bool triggerRedSkull = true);
        void damage(BattleContext &bc, int damage, bool selfDamage=false);
        void attacked(BattleContext &bc, int enemyIdx, int calculatedDamage);
        void loseHp(BattleContext &bc, int amount, bool selfDamage); // called by cards like offering, bloodletting
        void hpWasLost(BattleContext &bc, int amount, bool selfDamage=false); // called when
        void wouldDie(BattleContext &bc);

        void gainBlock(BattleContext &bc, int amount);
        void gainGold(BattleContext &bc, int amount);
        void useEnergy(int amount);
        void gainEnergy(int amount);
        void increaseOrbSlots(int amount);
        void channelOrb(Orb orb, std::int16_t darkCounter = -1);
        [[nodiscard]] bool hasEmptyOrb() const;

        void applyEndOfTurnPowers(BattleContext &bc);
        void applyAtEndOfRoundPowers();
        void applyStartOfTurnRelics(BattleContext &bc);
        void applyStartOfTurnPowers(BattleContext &bc);
        void applyStartOfTurnPostDrawRelics(BattleContext &bc);
        void applyStartOfTurnPostDrawPowers(BattleContext &bc);

        void rechargeEnergy(BattleContext &bc); // EnergyManager recharge - this is called by an effect in game...

        friend std::ostream& operator<<(std::ostream &os, const Player &p);
    };

    std::ostream& operator<<(std::ostream &os, const Player &p);

// to be used by:
// frail
// vulnerable
// weak
// double damage
// draw reduction
// intangible
    template <PlayerStatus s>
    void Player::setJustApplied(bool value) {
        if (value) {
            justAppliedBits |= (1ULL << static_cast<int>(s));
        } else {
            justAppliedBits &= ~(1ULL << static_cast<int>(s));
        }
    }

    template <PlayerStatus s>
    bool Player::wasJustApplied() const {
        return justAppliedBits & (1ULL << static_cast<int>(s));
    }

    template<PlayerStatus s>
    void Player::removeStatus() {
        setHasStatus<s>(false);
    }

    template <PlayerStatus s>
    void Player::decrementStatus(int amount) {
        switch (s) {
            case PS::ARTIFACT:
                artifact -= amount;
                updatePowerOrder(s, artifact != 0);
                break;

            case PS::DEXTERITY:
                dexterity = std::clamp(dexterity - amount, -999, 999);    // dexterity should not be used by "hasStatusInternal"
                updatePowerOrder(s, dexterity != 0);
                break;

            case PS::FOCUS:
                // Vanilla FocusPower sets canGoNegative=true (desktop-1.0.jar):
                // focus can drop below zero and orbs weaken accordingly.
                focus -= amount;
                updatePowerOrder(s, focus != 0);
                break;

            case PS::STRENGTH:
                strength = std::clamp(strength - amount, -999, 999);     // strength should not be used by "hasStatusInternal"
                updatePowerOrder(s, strength != 0);
                break;

            default:
                statusMap.at(s) -= amount;
                if (!statusMap.at(s)) {
                    setHasStatus<s>(false);
                }
        }
    }

    template <PlayerStatus s>
    void Player::decrementIfNotJustApplied() {
        if (wasJustApplied<s>()) {
            setJustApplied<s>(false);
        } else {
            decrementStatus<s>(1);
        }
    }


    template <PlayerStatus s>
    int Player::getStatus() const {
        switch (s) {
            case PS::ARTIFACT:
                return artifact;
            case PS::DEXTERITY:
                return dexterity;
            case PS::STRENGTH:
                return strength;
            default:
                if (hasStatus<s>()) {
                    return statusMap.at(s);
                } else {
                    return 0;
                }
        }
    }

    template <PlayerStatus s>
    void Player::setHasStatus(bool value) {
//        static_assert(s != PlayerStatus::THE_BOMB);

        switch (s) {
            case PS::ARTIFACT:
            case PS::DEXTERITY:
            case PS::STRENGTH:
            case PS::FOCUS:
                return;
            default:
                break;
        }

        updatePowerOrder(s, value);
        //static_assert(((int)s) < 64); // did we add too many status effects
        int idx = static_cast<int>(s);
        if (value) {
            if (idx < 64) {
                statusBits0 |= 1ULL << idx;
            } else {
                statusBits1 |= 1ULL << (idx-64);
            }
        } else {
            if (idx < 64) {
                statusBits0 &= ~(1ULL << idx);
            } else {
                statusBits1 &= ~(1ULL << (idx-64));
            }
        }
    }

    template <PlayerStatus s>
    bool Player::hasStatus() const {
//        static_assert(s != PlayerStatus::THE_BOMB);

        switch (s) {
            case PS::ARTIFACT:
                return artifact;

            case PS::DEXTERITY:
                return dexterity;

            case PS::FOCUS:
                return focus;

            case PS::STRENGTH:
                return strength;

            default:
                break;
        }

        int idx = static_cast<int>(s);
        if (idx < 64) {
            return statusBits0 & (1ULL << idx);
        } else {
            return statusBits1 & (1ULL << (idx-64));
        }
    }


// to be used by:
// frail
// vulnerable
// weak
// double damage
// draw reduction
// intangible

    template <PlayerStatus s>
    void Player::buff(int amount) {
        // corruption effects handled elsewhere

        if (amount == 0) {
            return;
        }

        switch (s) {
            case PS::ARTIFACT:
                artifact += amount;
                updatePowerOrder(s, artifact != 0);
                return;

            case PS::DEXTERITY:
                dexterity = std::clamp(dexterity + amount, -999, 999);
                updatePowerOrder(s, dexterity != 0);
                return;

            case PS::FOCUS:
                focus += amount;
                updatePowerOrder(s, focus != 0);
                return;

            case PS::STRENGTH:
                strength = std::clamp(strength + amount, -999, 999);
                updatePowerOrder(s, strength != 0);
                return;

            default:
                break;
        }

        if (s == PS::THE_BOMB) {
            addBomb(amount);
            return;
        }

        if (s == PS::BARRICADE ||
            s == PS::CORRUPTION ||
            s == PS::CONFUSED ||
            s == PS::PEN_NIB ||
            s == PS::SURROUNDED
            ) {
            setHasStatus<s>(true);
            return;
        }

        // DoubleDamagePower is justApplied only for a monster source (isSourceMonster); Phantasmal Killer's
        // player copy is not, so its first end of round already reduces it.
        if constexpr (s == PS::INTANGIBLE) { // todo this is definitely wrong
            setJustApplied<s>(true);
        }

        if (s == PS::COMBUST) {
            ++combustHpLoss;
        }

        // DevaPower: the first copy pays 1 energy; each further copy raises the next payment by 1.
        if (s == PS::DEVA) {
            devaFormEnergyPerTurn = hasStatus<s>() ? devaFormEnergyPerTurn + 1 : 1;
        }

        if (hasStatus<s>()) {
            statusMap[s] += amount;
        } else {
            if (s == PS::PANACHE) panacheCounter = 5;
            setHasStatus<s>(true);
            statusMap[s] = amount;
        }
    }

    template <const PlayerStatus s>
    void Player::debuff(int amount, bool isSourceMonster) {
        if (amount == 0) {
            return;
        }

        // ApplyPowerAction rejects an existing No Draw before Artifact checks.
        if (s == PS::NO_DRAW && hasStatus<PS::NO_DRAW>()) {
            return;
        }

        if (s == PS::WEAK && hasRelic<RelicId::GINGER>()) {
            return;
        }

        if (s == PS::FRAIL && hasRelic<RelicId::TURNIP>()) {
            return;
        }

        if (hasStatus<PS::ARTIFACT>()) {
            decrementStatus<PS::ARTIFACT>(1);
            return;
        }

        if constexpr (s == PS::WEAK || s == PS::FRAIL || s == PS::VULNERABLE || s == PS::DRAW_REDUCTION) {
            if (isSourceMonster && !hasStatus<s>()) {
                setJustApplied<s>(true);
            }
        }

        if (s == PlayerStatus::DRAW_REDUCTION) {
            --cardDrawPerTurn;
            setJustApplied<PS::DRAW_REDUCTION>(true);
            setHasStatus<PS::DRAW_REDUCTION>(true);
            return;
        }

        if (s == PlayerStatus::STRENGTH) {
            strength = std::clamp(strength + amount, -999, 999);
            updatePowerOrder(s, strength != 0);
            return;
        }
        if (s == PlayerStatus::DEXTERITY) {
            dexterity = std::clamp(dexterity + amount, -999, 999);
            updatePowerOrder(s, dexterity != 0);
            return;
        }
        if (s == PlayerStatus::FOCUS) {
            // Vanilla FocusPower sets canGoNegative=true (desktop-1.0.jar): the
            // merged amount may go negative and orbs weaken accordingly.
            focus += amount;
            updatePowerOrder(s, focus != 0);
            return;
        }

        if (s == PS::CONFUSED || s == PS::HEX) {
            setHasStatus<s>(true);
            return;
        }

        if (hasStatus<s>()) {
            statusMap[s] += amount;
        } else {
            statusMap[s] = amount;
        }

        setHasStatus<s>(true);
    }

    template <PlayerStatus s>
    void Player::setStatusValueNoChecks(int value) {
        switch (s) {
            case PS::ARTIFACT:
                artifact = value;
                updatePowerOrder(s, artifact != 0);
                break;

            case PS::DEXTERITY:
                dexterity = value;
                updatePowerOrder(s, dexterity != 0);
                break;

            case PS::FOCUS:
                focus = value;
                updatePowerOrder(s, focus != 0);
                break;

            case PS::STRENGTH:
                strength = value;
                updatePowerOrder(s, strength != 0);
                break;

            default:
                statusMap[s] = value;
        }
    }

    template <RelicId r>
    void Player::setHasRelic(bool value) {
        updateCardUseRelic(r, value);
        updateHpLossDrawRelic(r, value);
        updateEndTurnBotRelic(r, value);
        updatePostDrawRelic(r, value);
        if (value) {
            if ((int) r < 64) {
                relicBits0 |= 1ULL << (int)r;
            } else {
                relicBits1 |= 1ULL << ((int)r-64);
            }
        } else {
            if ((int) r < 64) {
                relicBits0 &= ~(1ULL << (int)r);
            } else {
                relicBits1 &= ~(1ULL << ((int)r-64));
            }
        }
    }

    template <RelicId r>
    bool Player::hasRelic() const {
        if ((int) r < 64) {
            return relicBits0 & (1ULL << (int)r);
        } else {
            return relicBits1 & (1ULL << ((int)r-64));
        }
    }


}


#endif //STS_AI_PLAYER_H



#endif //STS_LIGHTSPEED_PLAYER_H
