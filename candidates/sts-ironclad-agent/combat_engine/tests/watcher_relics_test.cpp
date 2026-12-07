// W-mech: the Watcher class relics against their Java classes, now that stances, scry and Miracle are real.
// Violet Lotus and Golden Eye are new; Melange's scry and the stance hooks have their own tests
// (watcher_stance_hooks_test, watcher_scry_test) and are repeated here only for the relic ids.
#include "watcher_battle.h"
#include <iostream>

using namespace sts;

static void endTurn(WatcherBattle &b) {
    search::Action(search::ActionType::END_TURN).execute(b.battle);
}

static int handCount(const WatcherBattle &b, CardId id) {
    int n = 0;
    for (int i = 0; i < b.battle.cards.cardsInHand; ++i) n += b.battle.cards.hand[i].getId() == id;
    return n;
}

WATCHER_TEST_MAIN

int run() {
    {   // PureWater.atBattleStartPreDraw: one Miracle in the opening hand. HolyWater: three.
        WatcherBattle pure({R::PURE_WATER}, true);
        check(handCount(pure, CardId::MIRACLE) == 1, "Pure Water starts the fight with one Miracle");
        WatcherBattle holy({R::HOLY_WATER}, true);
        check(handCount(holy, CardId::MIRACLE) == 3, "Holy Water starts the fight with three Miracles");
        // The Miracles are playable and pay for themselves.
        const int energy = holy.battle.player.energy;
        for (int i = 0; i < holy.battle.cards.cardsInHand; ++i) {
            if (holy.battle.cards.hand[i].getId() == CardId::MIRACLE) {
                search::Action(search::ActionType::CARD, i, 0).execute(holy.battle);
                break;
            }
        }
        check(holy.battle.player.energy == energy + 1, "a Miracle from the relic gains 1 energy");
    }

    {   // TeardropLocket.atBattleStart: the fight starts in Calm, entered through the normal stance change.
        WatcherBattle teardrop({R::TEARDROP_LOCKET}, true);
        check(teardrop.battle.player.stance == Stance::CALM, "Teardrop Locket starts in Calm");
        // Leaving that Calm later pays its 2 energy like any other.
        const int energy = teardrop.battle.player.energy;
        teardrop.battle.addToBot(Actions::ChangeStance(Stance::WRATH));
        teardrop.drain();
        check(teardrop.battle.player.energy == energy + 2, "the Locket's Calm pays its exit energy");
    }

    {   // Damaru.atTurnStart: one Mantra at every turn start through MantraPower, including the first turn.
        WatcherBattle damaru({R::DAMARU}, true);
        check(damaru.battle.player.getStatus<PS::MANTRA>() == 1, "Damaru gives a Mantra on turn 1");
        // Battle start gives the first one and applyStartOfTurnRelics only runs from the second turn on, so
        // neither the Mantra nor the Mantra-gained count (Brilliance) is paid twice on turn 1.
        check(damaru.battle.player.mantraGainedThisCombat == 1, "and counts it once");
        endTurn(damaru);
        check(damaru.battle.player.getStatus<PS::MANTRA>() == 2, "and another each turn");
        check(damaru.battle.player.mantraGainedThisCombat == 2, "each counted once");

        WatcherBattle ten({R::DAMARU}, true);
        ten.battle.player.buff<PS::MANTRA>(8);   // 9 with the first turn's
        endTurn(ten);
        check(ten.battle.player.stance == Stance::DIVINITY, "the tenth Mantra enters Divinity");
        check(!ten.battle.player.hasStatus<PS::MANTRA>(), "and spends it all");
    }

    {   // Duality.onUseCard: attacks give 1 Dexterity until the end of the turn; Artifact stops the loss, not the gain.
        WatcherBattle b({R::DUALITY}, false);
        b.hit(CardId::VIGILANCE);
        check(b.battle.player.dexterity == 0, "a skill does not trigger Duality");
        b.hit(CardId::ERUPTION);
        check(b.battle.player.dexterity == 1 && b.battle.player.hasStatus<PS::LOSE_DEXTERITY>(), "an attack gives 1 Dexterity for the turn");
        endTurn(b);
        check(b.battle.player.dexterity == 0, "the Dexterity is gone next turn");

        WatcherBattle art({R::DUALITY}, false);
        art.battle.player.buff<PS::ARTIFACT>(1);
        art.hit(CardId::ERUPTION);
        endTurn(art);
        check(art.battle.player.dexterity == 1, "Artifact blocks the Dexterity loss, so the Dexterity stays");
    }

    {   // CloakClasp.onPlayerEndTurn: block equal to the cards still in hand. The same turn is played
    // with and without the relic (Barricade keeps the block), so the monster's hit cancels out.
        auto blockAfterTurn = [](bool relic, int cards) {
            WatcherBattle b(relic ? std::initializer_list<RelicId>{R::CLOAK_CLASP} : std::initializer_list<RelicId>{}, false);
            b.battle.player.buff<PS::BARRICADE>(1);
            for (int i = 0; i < cards; ++i) b.battle.cards.createTempCardInHand(CardInstance(CardId::STRIKE_PURPLE));
            const int before = b.battle.player.block;
            endTurn(b);
            return b.battle.player.block - before;
        };
        check(blockAfterTurn(true, 4) - blockAfterTurn(false, 4) == 4, "four cards in hand give four block");
        check(blockAfterTurn(true, 0) == blockAfterTurn(false, 0), "an empty hand gives none");
        // Java queues no GainBlockAction at all for an empty hand; count what end-of-turn leaves in the queue.
        auto queued = [](bool relic, int cards) {
            WatcherBattle b(relic ? std::initializer_list<RelicId>{R::CLOAK_CLASP} : std::initializer_list<RelicId>{}, false);
            for (int i = 0; i < cards; ++i) b.battle.cards.createTempCardInHand(CardInstance(CardId::STRIKE_PURPLE));
            b.battle.callEndOfTurnActions();
            return b.battle.actionQueue.size;
        };
        check(queued(true, 0) == queued(false, 0), "an empty hand queues no block action");
        check(queued(true, 3) == queued(false, 3) + 1, "a held hand queues one block action");
    }

    {   // GoldenEye and Melange feed the scry; the picker sizes are checked in watcher_scry_test.
        WatcherBattle b;
        b.battle.player.setHasRelic<R::GOLDEN_EYE>(true);
        b.battle.player.setHasRelic<R::MELANGE>(true);
        for (int i = 0; i < 8; ++i) b.battle.cards.createTempCardInDiscard(CardInstance(CardId::STRIKE_PURPLE));
        b.battle.addToBot(Actions::DrawCards(1));
        b.drain();
        check(b.battle.cardSelectInfo.cardSelectTask == CardSelectTask::SCRY && b.battle.cardSelectInfo.pickCount == 5,
              "Melange's scry 3 shows 3 + 2 cards with Golden Eye");
    }

    {   // VioletLotus: +1 energy when Calm is left (the stance test checks every exit).
        WatcherBattle b;
        b.battle.player.setHasRelic<R::VIOLET_LOTUS>(true);
        b.hit(CardId::VIGILANCE);
        const int energy = b.battle.player.energy;
        b.battle.addToBot(Actions::ChangeStance(Stance::NEUTRAL));
        b.drain();
        check(b.battle.player.energy == energy + 3, "Calm to Neutral with Violet Lotus pays 3");
    }

    std::cout << "watcher relics: Pure Water, Holy Water, Teardrop Locket, Damaru, Duality, Cloak Clasp, Golden Eye, Melange, Violet Lotus\n";
    return 0;
}
