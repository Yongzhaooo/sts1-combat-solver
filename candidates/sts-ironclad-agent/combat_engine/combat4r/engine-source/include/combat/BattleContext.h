//
// Created by gamerpuppy on 7/4/2021.
//

#ifndef STS_LIGHTSPEED_BATTLECONTEXT_H
#define STS_LIGHTSPEED_BATTLECONTEXT_H

#include <vector>
#include <array>

#include "sts_common.h"

#include "data_structure/fixed_list.h"
#include "constants/Potions.h"
#include "constants/MonsterEncounters.h"
#include "combat/InputState.h"
#include "combat/Player.h"
#include "combat/Monster.h"
#include "combat/MonsterGroup.h"
#include "combat/ActionQueue.h"
#include "combat/CardQueue.h"
#include "combat/Actions.h"
#include "combat/CardManager.h"
#include "combat/CardSelectInfo.h"
#include "combat/VictoryHp.h"


namespace sts {



    enum class Outcome {
        UNDECIDED=0,
        PLAYER_VICTORY,
        PLAYER_LOSS,
        PLAYER_ESCAPE,
    };

    static constexpr const char * battleOutcomeStrings[] {
            "UNDECIDED",
            "PLAYER_VICTORY",
            "PLAYER_LOSS",
            "PLAYER_ESCAPE",
    };

    struct GameContext;

    extern thread_local BattleContext *g_debug_bc;

    struct BattleContext {

        static constexpr int ACTION_EXECUTION_LIMIT = 1000000;

        // begin for debugging purposes
        inline static std::uint64_t sum = 0; // for preventing optimization in benchmarks
        bool haveUsedDiscoveryAction = false;
        // Replay profile: DiscoveryAction regenerates choices on animation updates.
        // Exact RNG parity assumes this fixed frame interval throughout the action.
        float actionFrameDelta = 1.0f / 60.0f;
        bool undefinedBehaviorEvoked = false; // some cards cause inconsistent outcomes in games
        std::uint64_t seed = 0;
        int floorNum = 0;
        MonsterEncounter encounter = MonsterEncounter::INVALID;
        int loopCount = 0;
        int energyWasted = 0;
        int cardsDrawn = 0;
        // end for debugging purposes

        Random aiRng;
        Random cardRandomRng;
        // AbstractDungeon.cardRng, the map-level card stream. Only the snapshot's "card" stream sets it; Foreign
        // Influence is the one combat card that draws from it (CardGroup.getRandomCard(true, rarity)).
        Random cardRng;
        bool cardRngKnown = false;
        Random miscRng;
        Random monsterHpRng;
        Random potionRng;
        Random shuffleRng;
        EndTurnShuffleState endTurnShuffle;

        int ascension = 0;
        Outcome outcome = Outcome::UNDECIDED;
        // Player HP when the last monster died. Actions queued behind the kill still run here; Java's endBattle() drops
        // whatever has not started when the death animations end, so a terminal HP check needs this point too.
        int killCurHp = -1;
        InputState inputState = InputState::EXECUTING_ACTIONS;
        CardSelectInfo cardSelectInfo;

        int monsterTurnIdx = 6;

        bool isBattleOver = false;
        bool endTurnQueued = false;
        bool endTurnAfterVictory = false; // Time Warp ended the turn on the killing card; Java still plays the queued end-turn card
        bool turnHasEnded = false;
        bool skipMonsterTurn = false;
        int skippedMonsterTurns = 0; // Vault turns the monsters sat out; their own turn counters did not advance

        ActionQueue<16> actionQueue;
        CardQueue cardQueue;

        int potionCount = 0;
        int potionCapacity = 3;
        // Slots at or beyond potionCapacity are never written by the snapshot importer; zero them so reads of the whole
        // array (card-only checks, inventory compares) cannot see stack garbage.
        std::array<Potion, 5> potions{};
        // Java potency is per potion instance: SacredBark.onEquip doubles held potions, nothing undoes it.
        // Bit i set: slot i's Sacred Bark doubling differs from the current relic (imported from truth).
        std::uint8_t potionBarkFlip = 0;

        int turn = 0;
        Player player;
        VictoryHpRelics victoryHpRelics;
        // Post-combat HP as the search must value it: the relic hooks and then
        // SelfRepairPower, in the order updateRelicsOnExit heals them. Projecting with
        // victoryHpRelics alone underrates every card that heals when the combat ends.
        [[nodiscard]] VictoryHp victoryHp() const {
            return victoryHpRelics.project(player.curHp, player.maxHp,
                    player.hasStatus<PS::SELF_REPAIR>() ? player.getStatus<PS::SELF_REPAIR>() : 0);
        }
        MonsterGroup monsters;
        CardManager cards;

        CardQueueItem curCardQueueItem;

        std::bitset<32> miscBits; // 0 stolen gold check,

        BattleContext() = default;
        BattleContext(const BattleContext &rhs) = default;

// ****************************************

        void init(const GameContext &gc);
        void init(const GameContext &gc, MonsterEncounter encounterToInit);

        void initRelics(const GameContext &gc, int extraOpeningDraw);

        void exitBattle(GameContext &g) const;
        void updateRelicsOnExit(GameContext &g) const;
        void updateCardsOnExit(Deck &d) const; // for cards like ritual dagger, and eventually lesson learned results

// ****************************************

        void setRequiresStolenGoldCheck(bool value);
        [[nodiscard]] bool requiresStolenGoldCheck() const;
        [[nodiscard]] int getMonsterTurnNumber() const;  // returns 1 for first turn, 2 for second, etc.

// ****************************************

        void executeActions();

        void playCardQueueItem(CardQueueItem);
        void useCard();
        void useNoTriggerCard();

        void useAttackCard();
        void useSkillCard();
        void usePowerCard();

        void onUseAttackCard();
        void onUseSkillCard();
        void onUsePowerCard();
        void onUseNonAttackCardPowers(CardType type);
        void onUseCardRelics();

        void onUseStatusOrCurseCard();
        void onAfterUseCard();

        void setState(InputState state);
        void addToTop(const Action &a);
        void addToBot(const Action &a);
        void addToTop(Action &&a);
        void addToBot(Action &&a);

        void addToTopCard(CardQueueItem item);
        void addToBotCard(CardQueueItem item);

        void checkCombat();
        void clearPostCombatActions();
        void cleanCardQueue();

        [[nodiscard]] bool isCardPlayAllowed() const;

        // **********************

        void endTurn(); // called when player clicks the end turn button
        void callEndOfTurnActions(); // GameActionManager.callEndTurnActions(), called when the end turn cardQueue item is reached.
        void onTurnEnding(); // AbstractRoom endTurn(), called when the turn actually ends.

        void callEndTurnEarlySequence(); // time eater

        void applyEndOfRoundPowers(); // game : MonsterGroup applyEndOfTurnPowers
        void afterMonsterTurns();

        void obtainPotion(Potion p);
        void discardPotion(int idx);
        [[nodiscard]] bool potionHasBark(int idx) const;
        void drinkPotion(int idx, int target=0);

        void drawCards(int count);
        void discardAtEndOfTurn();
        void discardAtEndOfTurnHelper();
        void onCardDrawOrDiscard();

        void playTopCardInDrawPile(int monsterTargetIdx, bool exhausts);

        void moveToHandHelper(CardInstance c);
        void exhaustSpecificCardInHand(int idx, std::int16_t uniqueId);
        void restoreRetainedCards(int count);
        void exhaustTopCardInHand();

        // this is
        void triggerOnEndOfTurnForPlayingCards();
        void triggerOnOtherCardPlayed(const CardInstance &usedCard);

        template <MonsterStatus s>
        void debuffEnemy(int idx, int amount, bool isSourceMonster=true);

        [[nodiscard]] int calculateCardDamage(const CardInstance &card, int targetIdx, int baseDamage) const;
        [[nodiscard]] DamageMatrix calculateCardDamageMatrix(const CardInstance &card, int baseDamage) const;
        [[nodiscard]] int calculateCardBlock(int baseBlock) const;

        void queuePurgeCard(const CardInstance &c, int target);
        void addPurgeCardToCardQueue(const CardQueueItem &item); // not really the front but hey
        void noOpRollMove(); // called by monsters to manipulate the aiRng counter when their rollMove function doesn't do anything

        void onManualDiscard(const CardInstance &c);
        void onShuffle();
        // Java ScryAction. Opens CardSelectTask::SCRY; pick indices count from the top of the draw pile.
        void scry(int amount);
        void chooseScryCards(const fixed_list<int,10> &idxs);
        // CardSelectTask::CHOOSE_ONE, data0 = kind (see Actions::ChooseOneAction). The option's onChoseThisOption
        // actions go to the bottom of the queue.
        void openChooseOne(int kind);
        static int chooseOneCount(int kind) { return kind == 0 ? 2 : 3; }
        void chooseOneOption(int idx);
        void triggerAndMoveToExhaustPile(CardInstance c);
        void mummifiedHandOnUsePower();

        // card select screens
        void openDiscoveryScreen(std::array<CardId, 3> discoveryCards, int copyCount);
        void openSimpleCardSelectScreen(CardSelectTask task, int count);

        // single card select helpers
        void chooseArmamentsCard(int handIdx);
        CardInstance createGeneratedCard(CardId id, bool upgraded=false) const;
        void chooseCodexCard(CardId id);
        void chooseDiscardToHandCard(int discardIdx, bool forZeroCost);
        void chooseDiscoveryCard(CardId id);
        void chooseDualWieldCard(int handIdx);
        void chooseExhaustOneCard(int handIdx);
        void chooseExhumeCard(int exhaustIdx);
        void chooseForethoughtCard(int handIdx);
        void chooseHeadbuttCard(int discardIdx);
        void chooseRecycleCard(int handIdx);
        void chooseDiscardOneCard(int handIdx);
        void chooseNightmareCard(int handIdx);
        void applyNightmare(const CardInstance &card, int amount);
        void chooseWarcryCard(int handIdx);
        void chooseSetupCard(int handIdx);

        // multi card helpers
        void chooseDrawToHandCards(const int *idxs, int cardCount);
        void chooseExhaustCards(const fixed_list<int,10> &idxs);
        void landDiscardBatch(std::size_t firstNewDiscard);
        void chooseGambleCards(const fixed_list<int,10> &idxs);
        void chooseDiscardCards(const fixed_list<int,10> &idxs);  // DISCARD_MANY
        void chooseRetainCards(const fixed_list<int,10> &idxs);   // RETAIN_MANY

    };

    std::ostream& operator<<(std::ostream &os, const BattleContext &bc);

    template <PlayerStatus s>
    Action Actions::BuffPlayer(int amount) {
        return {[](BattleContext &bc, int amount, int) {
            bc.player.buff<s>(amount);
        }, amount, 0};
    }

    template <PlayerStatus s>
    Action Actions::DebuffPlayer(int amount, bool isSourceMonster) {
        return {[](BattleContext &bc, int amount, int isSourceMonster) {
            bc.player.debuff<s>(amount, isSourceMonster);
        }, amount, isSourceMonster};
    }

    template<PlayerStatus s>
    Action Actions::DecrementStatus(int amount) {
        return {[](BattleContext &bc, int amount, int) {
            bc.player.decrementStatus<s>(amount);
        }, amount, 0};
    }

    template <PlayerStatus s>
    Action Actions::RemoveStatus() {
        return {[](BattleContext &bc, int, int) {
            bc.player.setHasStatus<s>(false);
        }, 0, 0};
    }

    template<MonsterStatus s>
    Action Actions::BuffEnemy(int idx, int amount) {
        return {[](BattleContext &bc, int idx, int amount) {
            // todo check if alive?
            bc.monsters.arr[idx].buff<s>(amount);
        }, idx, amount};
    }

    template <MonsterStatus s>
    Action Actions::DebuffEnemy(int idx, int amount, bool isSourceMonster) {
        return {[=] (BattleContext &bc) {
            bc.debuffEnemy<s>(idx, amount, isSourceMonster);
        }};
    }

    template <MonsterStatus s>
    Action Actions::DebuffAllEnemy(int amount, bool isSourceMonster) {
        // todo this should just add all to bot immediately, not be called first
        // ^^ never mind i think adding to top is a workaround here

        return {[](BattleContext &bc, int amount, int isSourceMonster) {
            for (int i = bc.monsters.monsterCount-1; i >= 0; --i) {
                if (bc.monsters.arr[i].isTargetable()) {
                    bc.addToTop(Actions::DebuffEnemy<s>(i, amount, isSourceMonster));
                }
            }
        }, amount, isSourceMonster};
    }

    template <MonsterStatus s>
    void BattleContext::debuffEnemy(int idx, int amount, bool isSourceMonster) {
        // ApplyPowerAction: Snecko Skull adds 1 to every Poison the player applies (no monster poisons a monster).
        if (s == MS::POISON && player.hasRelic<RelicId::SNECKO_SKULL>()) ++amount;
        Monster &e = monsters.arr[idx];
        if (!e.isTargetable()) return;

        if (e.hasStatus<MS::ARTIFACT>()) {
            e.decrementStatus<MS::ARTIFACT>();
            return;
        }

        e.addDebuff<s>(amount, isSourceMonster);
        if (player.hasStatus<PS::SADISTIC>()) {
            addToBot( Actions::DamageEnemy(idx, player.getStatus<PS::SADISTIC>()) );
        }

        if (s == MS::VULNERABLE && player.hasRelic<RelicId::CHAMPION_BELT>()) {
            addToBot(Actions::DebuffEnemy<MS::WEAK>(idx, 1, false) );
        }
    }


}

#endif //STS_LIGHTSPEED_BATTLECONTEXT_H
