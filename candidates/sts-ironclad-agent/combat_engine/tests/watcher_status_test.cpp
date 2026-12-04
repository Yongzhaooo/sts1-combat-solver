// W-mech: the Watcher power hooks that cards will only have to apply. Each block reads one Java power:
// EstablishmentPower, StudyPower, BattleHymnPower, LikeWaterPower, DevaPower, MasterRealityPower,
// OmegaPower, EndTurnDeathPower (Blasphemy), FreeAttackPower and VigorPower. The stance and scry
// hooks (MentalFortress, Rushdown, Nirvana, CannotChangeStance, Foresight) are in the stance and scry tests.
#include "watcher_battle.h"
#include <iostream>

using namespace sts;

static void endTurn(WatcherBattle &b) {
    search::Action(search::ActionType::END_TURN).execute(b.battle);
}

static int count(const WatcherBattle &b, CardId id, bool upgradedOnly = false) {
    int n = 0;
    const auto &cm = b.battle.cards;
    auto see = [&](const CardInstance &c) { n += c.getId() == id && (!upgradedOnly || c.isUpgraded()); };
    for (int i = 0; i < cm.cardsInHand; ++i) see(cm.hand[i]);
    for (const auto &c : cm.drawPile) see(c);
    for (const auto &c : cm.discardPile) see(c);
    return n;
}

static const CardInstance *inHand(const WatcherBattle &b, int uniqueId) {
    for (int i = 0; i < b.battle.cards.cardsInHand; ++i) {
        if (b.battle.cards.hand[i].uniqueId == uniqueId) return &b.battle.cards.hand[i];
    }
    return nullptr;
}

WATCHER_TEST_MAIN

int run() {
    {
        // EstablishmentPower.atEndOfTurn: every retained hand card gets one cheaper for the rest of the combat,
        // by self-retain or by a Retain effect; cards that are discarded keep their price.
        WatcherBattle b;
        b.battle.player.buff<PS::ESTABLISHMENT>(1);
        b.battle.cards.createTempCardInHand(CardInstance(CardId::SMITE));
        const int smite = b.battle.cards.hand[0].uniqueId;
        CardInstance flagged(CardId::STRIKE_PURPLE);
        flagged.retain = true;
        b.battle.cards.createTempCardInHand(flagged);
        const int strike = b.battle.cards.hand[1].uniqueId;
        b.battle.cards.createTempCardInHand(CardInstance(CardId::DEFEND_PURPLE));
        const int defend = b.battle.cards.hand[2].uniqueId;
        endTurn(b);
        const auto *s = inHand(b, smite), *r = inHand(b, strike);
        check(s && s->cost == 0 && s->costForTurn == 0, "a self-retaining Smite costs 0 after one Establishment");
        check(r && r->cost == 0, "a card retained by a Retain effect is discounted too");
        check(!inHand(b, defend) || inHand(b, defend)->cost == 1, "a card that is discarded keeps its cost");
        b.battle.player.buff<PS::ESTABLISHMENT>(1);
        check(b.battle.player.getStatus<PS::ESTABLISHMENT>() == 2, "Establishment stacks");
    }

    {
        // Establishment 2 cannot push a cost below 0, and it ranks after the default powers (priority 25).
        WatcherBattle b;
        b.battle.player.buff<PS::ESTABLISHMENT>(2);
        b.battle.player.buff<PS::STRENGTH>(1);
        b.battle.cards.createTempCardInHand(CardInstance(CardId::SMITE));
        const int smite = b.battle.cards.hand[0].uniqueId;
        endTurn(b);
        check(inHand(b, smite) && inHand(b, smite)->cost == 0, "the cost stops at zero");
        check(b.battle.player.powerOrder.back().status == PS::ESTABLISHMENT, "Establishment sorts last by priority");
    }

    {
        // StudyPower.atEndOfTurn: Insight shuffled into the draw pile, once per stack.
        WatcherBattle b;
        b.battle.player.buff<PS::STUDY>(2);
        for (int i = 0; i < 12; ++i) b.battle.cards.createTempCardInDrawPile(0, CardInstance(CardId::STRIKE_PURPLE));
        endTurn(b);
        check(count(b, CardId::INSIGHT) == 2, "two Study stacks add two Insights");

        WatcherBattle m;   // Master Reality upgrades what the action adds
        m.battle.player.buff<PS::STUDY>(1);
        m.battle.player.buff<PS::MASTER_REALITY>(1);
        for (int i = 0; i < 12; ++i) m.battle.cards.createTempCardInDrawPile(0, CardInstance(CardId::STRIKE_PURPLE));
        endTurn(m);
        check(count(m, CardId::INSIGHT, true) == 1, "Master Reality makes the new Insight upgraded");
    }

    {
        // BattleHymnPower.atStartOfTurn: a Smite per stack, none once the fight is over, upgraded under Master Reality.
        WatcherBattle b;
        b.battle.player.buff<PS::BATTLE_HYMN>(2);
        endTurn(b);
        check(count(b, CardId::SMITE) == 2, "two stacks make two Smites");

        WatcherBattle m;
        m.battle.player.buff<PS::BATTLE_HYMN>(1);
        m.battle.player.buff<PS::MASTER_REALITY>(1);
        endTurn(m);
        check(count(m, CardId::SMITE, true) == 1, "Master Reality upgrades the Smite");

        WatcherBattle dead;
        dead.battle.player.buff<PS::BATTLE_HYMN>(1);
        dead.battle.monsters.monstersAlive = 0;
        dead.battle.player.applyStartOfTurnPowers(dead.battle);
        check(dead.battle.actionQueue.isEmpty(), "no Smite is made once every monster is dead");
    }

    {
        // Master Reality reaches every temporary-card action but never upgrades curses or statuses.
        WatcherBattle b;
        b.battle.player.buff<PS::MASTER_REALITY>(1);
        Actions::MakeTempCardInHand(CardId::MIRACLE).actFunc(b.battle);
        Actions::MakeTempCardInHand(CardId::WRITHE).actFunc(b.battle);
        Actions::MakeTempCardInHand(CardId::DAZED).actFunc(b.battle);
        Actions::MakeTempCardInDiscard(CardInstance(CardId::SAFETY)).actFunc(b.battle);
        Actions::MakeTempCardInDrawPile(CardInstance(CardId::OMEGA), 1, false).actFunc(b.battle);
        check(b.battle.cards.hand[0].isUpgraded(), "Miracle is upgraded");
        check(!b.battle.cards.hand[1].isUpgraded() && !b.battle.cards.hand[2].isUpgraded(), "curses and statuses are not");
        check(b.battle.cards.discardPile[0].isUpgraded() && b.battle.cards.drawPile[0].isUpgraded(), "discard and draw pile cards too");

        WatcherBattle n;   // and without the power nothing changes
        Actions::MakeTempCardInHand(CardId::MIRACLE).actFunc(n.battle);
        check(!n.battle.cards.hand[0].isUpgraded(), "no Master Reality, no upgrade");
    }

    {
        // LikeWaterPower.atEndOfTurnPreEndTurnCards: block only while in Calm. The same turn is played with and
        // without the power (Barricade keeps the block past the reset), so the monster's hit cancels out.
        auto blockAfterTurn = [](int likeWater, bool calm) {
            WatcherBattle b;
            b.battle.player.buff<PS::BARRICADE>(1);
            if (likeWater) b.battle.player.buff<PS::LIKE_WATER>(likeWater);
            if (calm) b.hit(CardId::VIGILANCE);
            const int block = b.battle.player.block;
            endTurn(b);
            return b.battle.player.block - block;
        };
        check(blockAfterTurn(5, true) - blockAfterTurn(0, true) == 5, "Calm at the end of the turn pays 5");
        check(blockAfterTurn(5, false) == blockAfterTurn(0, false), "Neutral at the end of the turn pays nothing");
    }

    {
        // DevaPower: the first recharge pays 1, then each recharge pays the stack count more; a second copy
        // raises the next payment by one and the step by one.
        WatcherBattle b;
        b.battle.player.buff<PS::DEVA>(1);
        endTurn(b);
        check(b.battle.player.energy == 3 + 1, "first recharge: 3 + 1");
        endTurn(b);
        check(b.battle.player.energy == 3 + 2, "second recharge: 3 + 2");
        b.battle.player.buff<PS::DEVA>(1);   // amount 2, next payment 3 + 1
        endTurn(b);
        check(b.battle.player.energy == 3 + 4, "a second copy pays 4 on the next recharge");
        endTurn(b);
        check(b.battle.player.energy == 3 + 6, "and then steps by 2");
    }

    {
        // OmegaPower.atEndOfTurn: that much damage to every enemy, stacking across casts.
        WatcherBattle b;
        b.battle.player.buff<PS::OMEGA>(50);
        b.battle.player.buff<PS::OMEGA>(10);
        const int hp = b.battle.monsters.arr[0].curHp;
        endTurn(b);
        check(hp - b.battle.monsters.arr[0].curHp == 60, "Omega 60 hits for 60 at the end of the turn");
    }

    {
        // EndTurnDeathPower (Blasphemy): the next turn start kills the player.
        WatcherBattle b;
        b.battle.player.buff<PS::BLASPHEMER>(1);
        endTurn(b);
        check(b.battle.outcome == Outcome::PLAYER_LOSS, "Blasphemy's death arrives at the start of the next turn");
        check(!b.battle.player.hasStatus<PS::BLASPHEMER>(), "and the power is spent");

        WatcherBattle buffered;   // the self damage is HP loss, which a Buffer absorbs
        buffered.battle.player.buff<PS::BLASPHEMER>(1);
        buffered.battle.player.buff<PS::BUFFER>(1);
        endTurn(buffered);
        check(buffered.battle.outcome == Outcome::UNDECIDED, "Buffer absorbs the lethal HP loss");
    }

    {
        // VigorPower adds to Normal damage and is removed by any attack; FreeAttackPower makes attacks free
        // until its count is used up. Skills touch neither.
        WatcherBattle b;
        b.battle.player.buff<PS::VIGOR>(5);
        b.battle.player.buff<PS::FREE_ATTACK_POWER>(2);
        b.hit(CardId::VIGILANCE);
        check(b.battle.player.hasStatus<PS::VIGOR>() && b.battle.player.getStatus<PS::FREE_ATTACK_POWER>() == 2,
              "a skill uses neither Vigor nor Free Attack");
        const int energy = b.battle.player.energy;
        check(b.hit(CardId::ERUPTION) == 9 + 5, "the first attack carries the Vigor");
        check(!b.battle.player.hasStatus<PS::VIGOR>(), "one attack spends all the Vigor");
        check(b.battle.player.energy == energy + 2, "Eruption was free (only Calm's exit energy came in)");
        check(b.battle.player.getStatus<PS::FREE_ATTACK_POWER>() == 1, "one free attack is left");
        check(b.hit(CardId::ERUPTION) == 18, "the second attack is plain (Wrath doubles 9)");
        check(!b.battle.player.hasStatus<PS::FREE_ATTACK_POWER>(), "the last free attack removes the power");
        const int before = b.battle.player.energy;
        b.hit(CardId::ERUPTION);
        check(b.battle.player.energy == before - 2, "the third attack pays full price");
    }

    std::cout << "status hooks: Establishment, Study, Battle Hymn, Master Reality, Like Water, Deva, Omega, Blasphemy, Vigor, Free Attack\n";
    return 0;
}
