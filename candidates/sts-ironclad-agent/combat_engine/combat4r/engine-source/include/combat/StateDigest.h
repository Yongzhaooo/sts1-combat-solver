// Full-state digest of a BattleContext, for step-by-step differential checks between two builds.
//
// One walk lists every leaf (a named integer) of the live state: player, monsters, piles, hand,
// powers, relic counters, potions, RNG states, both queues and the card-select screen. The same
// walk serves three uses:
//   DIGEST  folds the leaves into one 64-bit FNV-1a value,
//   LEAVES  returns name -> raw value, so a checker can name the first field that differs,
//   FLIP    flips one bit of one leaf, so a self-test can prove the digest sees every bit.
// Leaf values are fixed-width integers (floats as their bits), so equal states give equal digests
// on every platform. Read-only: nothing here changes a search decision.
//
// Layout guard: tools/check_state_digest.py --check-layout parses the struct definitions and fails
// when a data member is neither read below (x.member or a LEAF macro) nor named in a
// "digest-skip: member" comment in its section. Add a field to a struct, then add it here.
//
// Live-range policy: only live entries are read (hand up to cardsInHand, monsters up to
// monsterCount, ring buffers from front for size, status amounts that are present). Stale slots
// and the two uninitialised CardSelectInfo fields outside a card-select screen are not state.
// Known limit: a queued Action is compared by position and clear flag only; its callable differs
// between builds and ring cursors are layout.
#ifndef STS_COMBAT_STATE_DIGEST_H
#define STS_COMBAT_STATE_DIGEST_H

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "combat/BattleContext.h"

namespace sts {
    // Reads the private ring of ActionQueue without widening its public interface.
    struct DigestAccess;
}

namespace sts::digest {

    enum class Mode { DIGEST, LEAVES, FLIP };

    struct LeafInfo { std::string name; std::uint64_t value; int width; bool readOnly; };

    template<class T> constexpr bool isBitset = false;
    template<std::size_t N> constexpr bool isBitset<std::bitset<N>> = true;

    struct Walker {
        Mode mode = Mode::DIGEST;
        std::uint64_t hash = 1469598103934665603ULL;
        std::vector<LeafInfo> *leaves = nullptr; // LEAVES
        long target = -1;                        // FLIP: ordinal of the leaf
        int bit = 0;                             // FLIP: bit to flip
        bool flipped = false;
        long ordinal = 0;
        std::vector<std::pair<const char *, int>> path;

        struct Scope {
            Walker &w;
            Scope(Walker &w, const char *label, int index) : w(w) { w.path.emplace_back(label, index); }
            ~Scope() { w.path.pop_back(); }
        };
        [[nodiscard]] Scope in(const char *label, int index = -1) { return Scope(*this, label, index); }

        void mix(std::uint64_t v) {
            for (int i = 0; i < 8; ++i) {
                hash ^= (v >> (8 * i)) & 0xff;
                hash *= 1099511628211ULL;
            }
        }

        std::string nameOf(const char *leaf) const {
            std::string out;
            for (const auto &[label, index] : path) {
                if (!out.empty()) out += '.';
                out += label;
                if (index >= 0) out += '[' + std::to_string(index) + ']';
            }
            if (!out.empty()) out += '.';
            return out + leaf;
        }

        template<class Set>
        void finish(const char *name, std::uint64_t raw, int width, bool readOnly, bool canSet, Set &&set) {
            const long k = ordinal++;
            switch (mode) {
                case Mode::DIGEST: mix(raw); break;
                case Mode::LEAVES: leaves->push_back({nameOf(name), raw, width, readOnly}); break;
                case Mode::FLIP:
                    if (k == target && !readOnly && canSet && bit < width) { set(raw ^ (1ULL << bit)); flipped = true; }
                    break;
            }
        }

        // An integer, bool, enum, float or small bitset. width 0 means the type's full width.
        template<class T>
        void leaf(const char *name, T &ref, int width = 0, bool readOnly = false) {
            using U = std::remove_cv_t<T>;
            std::uint64_t raw = 0;
            int w = 0;
            if constexpr (std::is_same_v<U, bool>) { raw = ref; w = 1; }
            else if constexpr (std::is_enum_v<U>) {
                using Under = std::underlying_type_t<U>;
                raw = static_cast<std::uint64_t>(static_cast<Under>(ref)) & mask(sizeof(U) * 8);
                w = sizeof(U) * 8;
            } else if constexpr (std::is_floating_point_v<U>) {
                static_assert(sizeof(U) == 4);
                std::uint32_t bits;
                std::memcpy(&bits, &ref, 4);
                raw = bits;
                w = 32;
            } else if constexpr (isBitset<U>) {
                raw = ref.to_ullong();
                w = static_cast<int>(ref.size());
            } else {
                static_assert(std::is_integral_v<U>);
                raw = static_cast<std::uint64_t>(ref) & mask(sizeof(U) * 8);
                w = sizeof(U) * 8;
            }
            if (width) w = std::min(w, width);
            finish(name, raw, w, readOnly, !std::is_const_v<T>, [&](std::uint64_t value) {
                if constexpr (!std::is_const_v<T>) {
                    if constexpr (std::is_same_v<U, bool>) ref = value & 1;
                    else if constexpr (std::is_enum_v<U>) ref = static_cast<U>(static_cast<std::underlying_type_t<U>>(value));
                    else if constexpr (std::is_floating_point_v<U>) { const auto bits = static_cast<std::uint32_t>(value); std::memcpy(&ref, &bits, 4); }
                    else if constexpr (isBitset<U>) ref = U(value);
                    else ref = static_cast<U>(value);
                }
            });
        }

        // A value with accessors (private fields, bitfields): get() reads it, set(raw) writes it.
        template<class Get, class Set>
        void leafVia(const char *name, Get &&get, Set &&set, int width, bool readOnly = false) {
            finish(name, static_cast<std::uint64_t>(get()) & mask(width), width, readOnly, true, set);
        }

        static constexpr std::uint64_t mask(int bits) { return bits >= 64 ? ~0ULL : ((1ULL << bits) - 1); }
    };

#define LEAF(m) v.leaf(#m, x.m)
#define LEAFW(m, w) v.leaf(#m, x.m, w)
#define LEAF_RO(m) v.leaf(#m, x.m, 0, true)

    // digest: Random
    template<class X> void visitRandom(Walker &v, X &x) {
        LEAF(counter); LEAF(seed0); LEAF(seed1);
    }

    // digest: CardInstance
    template<class X> void visitCard(Walker &v, X &x) {
        auto id = x.id; v.leaf("id", id, 13); if constexpr (!std::is_const_v<X>) x.id = id;
        auto upgraded = x.upgraded; v.leaf("upgraded", upgraded); if constexpr (!std::is_const_v<X>) x.upgraded = upgraded;
        auto freeToPlayOnce = x.freeToPlayOnce; v.leaf("freeToPlayOnce", freeToPlayOnce); if constexpr (!std::is_const_v<X>) x.freeToPlayOnce = freeToPlayOnce;
        auto retain = x.retain; v.leaf("retain", retain); if constexpr (!std::is_const_v<X>) x.retain = retain;
        LEAF(uniqueId); LEAF(specialData); LEAF(cost); LEAF(costForTurn); LEAF(exhaust);
    }

    template<class C> void cardList(Walker &v, const char *label, C &cards, int count) {
        auto scope = v.in(label);
        for (int i = 0; i < count; ++i) { auto s = v.in("", i); visitCard(v, cards[i]); }
    }

    // digest: Monster
    template<class X> void visitMonster(Walker &v, X &x) {
        LEAF(idx); LEAF(id); LEAF(curHp); LEAF(maxHp); LEAF(block);
        LEAF(isEscapingB); LEAF(halfDead); LEAF(escapeNext);
        { auto s = v.in("moveHistory", 0); v.leaf("v", x.moveHistory[0]); }
        { auto s = v.in("moveHistory", 1); v.leaf("v", x.moveHistory[1]); }
        LEAF(statusBits); LEAF(artifact); LEAF(blockReturn); LEAF(choked); LEAF(corpseExplosion);
        LEAF(lockOn); LEAF(mark); LEAF(metallicize); LEAF(platedArmor); LEAF(poison); LEAF(regen);
        LEAF(shackled); LEAF(strength); LEAF(vulnerable); LEAF(weak);
        LEAF(uniquePower0); LEAF(uniquePower1); LEAF(miscInfo);
    }

    // digest: MonsterGroup
    template<class X> void visitMonsterGroup(Walker &v, X &x) {
        LEAF(monstersAlive); LEAF(monsterCount);
        const int n = std::clamp(static_cast<int>(x.monsterCount), 0, 5);
        for (int i = 0; i < n; ++i) { auto s = v.in("arr", i); visitMonster(v, x.arr[i]); }
        v.leaf("extraRollMoveOnTurn", x.extraRollMoveOnTurn);
        v.leaf("skipTurn", x.skipTurn);
    }

    // digest: Player
    template<class X> void visitPlayer(Walker &v, X &x) {
        LEAF(cc); LEAF(gold); LEAF(curHp); LEAF(maxHp); LEAF(isBloodied); LEAF(redSkullActive);
        LEAF(energy); LEAF(energyPerTurn); LEAF(cardDrawPerTurn); LEAF(stance); LEAF(orbSlots);
        LEAF(firstOrbSlotOnChannel);
        {
            auto s = v.in("orbs");
            const int n = x.orbs.size();
            v.leaf("size", n, 0, true);
            for (int i = 0; i < n && i < Player::ORB_STORAGE_CAPACITY; ++i) {
                auto e = v.in("", i);
                v.leaf("type", x.orbs[i].type); v.leaf("darkCounter", x.orbs[i].darkCounter);
            }
        }
        LEAF(lastTargetedMonster);
        LEAF(block); LEAF(artifact); LEAF(dexterity); LEAF(focus); LEAF(strength);
        LEAF(justAppliedBits); LEAF(statusBits0); LEAF(statusBits1);
        {
            auto s = v.in("statusMap");
            for (int k = 0; k < 256; ++k) {
                const auto status = static_cast<PlayerStatus>(k);
                if (!x.statusMap.contains(status)) continue;
                auto e = v.in("", k);
                v.leaf("amount", x.statusMap.at(status));
            }
        }
        {
            auto s = v.in("powerOrder");
            const int n = static_cast<int>(x.powerOrder.size());
            v.leaf("size", n, 0, true);
            for (int i = 0; i < n; ++i) {
                auto e = v.in("", i);
                v.leaf("status", x.powerOrder[i].status); v.leaf("bombId", x.powerOrder[i].bombId);
            }
        }
        LEAF(relicBits0); LEAF(relicBits1);
        const auto relicList = [&](const char *label, auto &list) {
            auto s = v.in(label);
            const int n = list.size();
            v.leaf("size", n, 0, true);
            for (int i = 0; i < n; ++i) { auto e = v.in("", i); v.leaf("id", list[i]); }
        };
        relicList("cardUseRelics", x.cardUseRelics);
        relicList("hpLossDrawRelics", x.hpLossDrawRelics);
        relicList("endTurnBotRelics", x.endTurnBotRelics);
        relicList("postDrawRelics", x.postDrawRelics);
        LEAF(happyFlowerCounter); LEAF(incenseBurnerCounter); LEAF(inkBottleCounter); LEAF(inserterCounter);
        LEAF(nunchakuCounter); LEAF(penNibCounter); LEAF(sundialCounter);
        LEAF(haveUsedNecronomiconThisTurn); LEAF(emotionChipPulse); LEAF(reboundJustEvoked);
        LEAF(combustHpLoss); LEAF(devaFormEnergyPerTurn); LEAF(echoFormCardsDoubled); LEAF(panacheCounter);
        LEAF(cardsPlayedThisTurn); LEAF(attacksPlayedThisTurn); LEAF(skillsPlayedThisTurn);
        LEAF(powersPlayedThisCombat); LEAF(lastCardTypePlayed); LEAF(previousCardTypePlayed); LEAF(mantraGainedThisCombat); LEAF(masterDeckUpgradable);
        LEAF(orangePelletsCardTypesPlayed); LEAF(cardsDiscardedThisTurn);
        LEAF(hoveringKiteTriggered); LEAF(nightmareCardId); LEAF(nightmareCardUpgraded);
        LEAF(nightmareCardSpecialData); LEAF(nightmareCardCost);
        LEAF(lightningChanneledThisCombat); LEAF(frostChanneledThisCombat);
        LEAF(lastAttackUnblockedDamage); LEAF(timesDamagedThisCombat);
        {
            auto s = v.in("bombs");
            const int n = static_cast<int>(x.bombs.size());
            v.leaf("size", n, 0, true);
            for (int i = 0; i < n; ++i) {
                auto e = v.in("", i);
                v.leaf("id", x.bombs[i].id); v.leaf("turns", x.bombs[i].turns); v.leaf("damage", x.bombs[i].damage);
            }
        }
        LEAF(nextBombId);
    }

    // digest: CardQueueItem
    template<class X> void visitCardQueueItem(Walker &v, X &x) {
        { auto s = v.in("card"); visitCard(v, x.card); }
        LEAF(target); LEAF(isEndTurn); LEAF(triggerOnUse); LEAF(ignoreEnergyTotal); LEAF(energyOnUse);
        LEAF(freeToPlay); LEAF(randomTarget); LEAF(autoplay); LEAF(regretCardCount); LEAF(playTopDrawSize);
        LEAF(stackDiscardSize); LEAF(purgeOnUse); LEAF(exhaustOnUse);
    }

    // digest: CardQueue
    template<class X> void visitCardQueue(Walker &v, X &x) {
        LEAF(size); LEAF(backIdx); LEAF(frontIdx);
        const int n = std::clamp(static_cast<int>(x.size), 0, CardQueue::capacity);
        for (int i = 0; i < n; ++i) {
            auto s = v.in("arr", i);
            const int idx = ((x.frontIdx % CardQueue::capacity) + CardQueue::capacity + i) % CardQueue::capacity;
            visitCardQueueItem(v, x.arr[idx]);
        }
    }

    // digest: CardManager
    template<class X> void visitCardManager(Walker &v, X &x) {
        LEAF(nextUniqueCardId); LEAF(cardsInHand);
        cardList(v, "hand", x.hand, std::clamp(static_cast<int>(x.cardsInHand), 0, CardManager::MAX_HAND_SIZE));
        cardList(v, "limbo", x.limbo, CardManager::MAX_HAND_SIZE);
        cardList(v, "stasisCards", x.stasisCards, 2);
        const auto pile = [&](const char *label, auto &cards) {
            auto s = v.in(label);
            const int n = static_cast<int>(cards.size());
            v.leaf("size", n, 0, true);
            for (int i = 0; i < n; ++i) { auto e = v.in("", i); visitCard(v, cards[i]); }
        };
        pile("drawPile", x.drawPile); pile("discardPile", x.discardPile); pile("exhaustPile", x.exhaustPile);
        LEAF(handNormalityCount); LEAF(handPainCount); LEAF(strikeCount); LEAF(handBloodCardCount);
        LEAF(drawPileBloodCardCount); LEAF(discardPileBloodCardCount);
    }

    // digest: CardSelectInfo
    template<class X> void visitCardSelectInfo(Walker &v, X &x, bool selecting) {
        // cards and cardSelectTask are never initialised. A card-select screen sets the task; only Codex
        // and Discovery fill cards (every other task leaves stale or uninitialised stack bytes there).
        if (selecting) {
            LEAF(cardSelectTask);
            if (x.cardSelectTask == CardSelectTask::CODEX || x.cardSelectTask == CardSelectTask::DISCOVERY ||
                x.cardSelectTask == CardSelectTask::CHOOSE_ONE)
                for (int i = 0; i < 3; ++i) { auto s = v.in("cards", i); v.leaf("v", x.cards[i]); }
        }
        LEAF(canPickZero); LEAF(canPickAnyNumber); LEAF(pickCount); LEAF(data0); LEAF(discoveryZeroCost);
        LEAF(discoveryFrameRng); LEAF(discoveryType);
        auto s = v.in("selectedIndices");
        const int n = static_cast<int>(x.selectedIndices.size());
        v.leaf("size", n, 0, true);
        for (int i = 0; i < n; ++i) { auto e = v.in("", i); v.leaf("v", x.selectedIndices[i]); }
    }

    // digest: VictoryHpRelics
    template<class X> void visitVictoryHpRelics(Walker &v, X &x) {
        LEAF(meatOnTheBone); LEAF(magicFlower); LEAF(healingBlocked);
        auto s = v.in("ordered");
        const int n = x.ordered.size();
        v.leaf("size", n, 0, true);
        for (int i = 0; i < n; ++i) { auto e = v.in("", i); v.leaf("v", x.ordered[i]); }
    }

    // digest: EndTurnShuffleState
    template<class X> void visitEndTurnShuffle(Walker &v, X &x) {
        LEAF(mode); LEAF(sharedRngInitialized);
        // java::Random keeps its 48-bit state private.
        v.leafVia("sharedRng", [&] { return x.sharedRng.rawSeed(); },
                  [&](std::uint64_t value) { if constexpr (!std::is_const_v<X>) x.sharedRng.setRawSeed(value); },
                  48, std::is_const_v<X>);
    }

} // namespace sts::digest

namespace sts {

    // Queued actions, by logical position: how many, and each one's clear-on-victory flag. Ring cursors,
    // capacity and storage are layout, not state, and differ between builds; the callables are not comparable.
    // digest: ActionQueue
    // digest-skip: front, back, actions, expanded, storage, capacity, clearFlags - ring layout, read through the flag accessors
    struct DigestAccess {
        template<class Q> static auto flag(const Q &q, int index, int) -> decltype(bool(q.at(index).clearOnCombatVictory)) {
            return q.at(index).clearOnCombatVictory;
        }
        template<class Q> static auto flag(const Q &q, int index, long) -> decltype(bool(q.clearAt(index))) {
            return q.clearAt(index);
        }
        template<int N, class V>
        static void actionQueue(V &v, const ActionQueue<N> &q) {
            v.leaf("size", q.size);
            const int capacity = q.getCapacity();
            int index = std::clamp(q.front, 0, std::max(0, capacity - 1));
            for (int i = 0; i < std::min(q.size, capacity); ++i) {
                auto s = v.in("actions", i);
                bool clear = flag(q, index, 0);
                v.leaf("clearOnCombatVictory", clear, 0, true);
                if (++index == capacity) index = 0;
            }
        }
    };

    namespace digest {

        // digest: BattleContext
        template<class X> void visitBattle(Walker &v, X &x) {
            LEAF(haveUsedDiscoveryAction); LEAF(actionFrameDelta); LEAF(undefinedBehaviorEvoked);
            LEAF(seed); LEAF(floorNum); LEAF(encounter); LEAF(loopCount); LEAF(energyWasted); LEAF(cardsDrawn);
            { auto s = v.in("aiRng"); visitRandom(v, x.aiRng); }
            { auto s = v.in("cardRandomRng"); visitRandom(v, x.cardRandomRng); }
            { auto s = v.in("cardRng"); visitRandom(v, x.cardRng); }
            LEAF(cardRngKnown);
            { auto s = v.in("miscRng"); visitRandom(v, x.miscRng); }
            { auto s = v.in("monsterHpRng"); visitRandom(v, x.monsterHpRng); }
            { auto s = v.in("potionRng"); visitRandom(v, x.potionRng); }
            { auto s = v.in("shuffleRng"); visitRandom(v, x.shuffleRng); }
            { auto s = v.in("endTurnShuffle"); visitEndTurnShuffle(v, x.endTurnShuffle); }
            LEAF(ascension); LEAF(outcome); LEAF(killCurHp); LEAF(inputState);
            { auto s = v.in("cardSelectInfo"); visitCardSelectInfo(v, x.cardSelectInfo, x.inputState == InputState::CARD_SELECT); }
            LEAF(monsterTurnIdx); LEAF(isBattleOver); LEAF(endTurnQueued); LEAF(endTurnAfterVictory);
            LEAF(turnHasEnded); LEAF(skipMonsterTurn); LEAF(skippedMonsterTurns);
            { auto s = v.in("actionQueue"); DigestAccess::actionQueue(v, x.actionQueue); }
            { auto s = v.in("cardQueue"); visitCardQueue(v, x.cardQueue); }
            LEAF(potionCount); LEAF(potionCapacity);
            for (int i = 0; i < std::clamp(static_cast<int>(x.potionCapacity), 0, 5); ++i) {
                auto s = v.in("potions", i); v.leaf("v", x.potions[i]);
            }
            LEAF(potionBarkFlip); LEAF(turn);
            { auto s = v.in("player"); visitPlayer(v, x.player); }
            { auto s = v.in("victoryHpRelics"); visitVictoryHpRelics(v, x.victoryHpRelics); }
            { auto s = v.in("monsters"); visitMonsterGroup(v, x.monsters); }
            { auto s = v.in("cards"); visitCardManager(v, x.cards); }
            { auto s = v.in("curCardQueueItem"); visitCardQueueItem(v, x.curCardQueueItem); }
            LEAF(miscBits);
        }

        inline std::uint64_t stateDigest(const BattleContext &bc) {
            Walker w;
            visitBattle(w, bc);
            return w.hash;
        }

        inline std::vector<LeafInfo> stateLeaves(const BattleContext &bc) {
            std::vector<LeafInfo> out;
            Walker w;
            w.mode = Mode::LEAVES;
            w.leaves = &out;
            visitBattle(w, bc);
            return out;
        }

        // The copy of bc with one bit of leaf `ordinal` flipped; ok is false when that leaf cannot flip.
        inline BattleContext flipLeaf(const BattleContext &bc, long ordinal, int bit, bool &ok) {
            BattleContext copy(bc);
            Walker w;
            w.mode = Mode::FLIP;
            w.target = ordinal;
            w.bit = bit;
            visitBattle(w, copy);
            ok = w.flipped;
            return copy;
        }

    } // namespace digest
} // namespace sts

#undef LEAF
#undef LEAFW
#undef LEAF_RO

#endif
