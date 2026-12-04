// W-mech: what happens around a stance change, in the order ChangeStanceAction.update() runs it.
// Powers' onChangeStance (MentalFortressPower block, RushdownPower draw into Wrath), relics' onChangeStance
// (VioletLotus +1 energy when Calm is left), Calm's onExitStance (+2 energy), Divinity's onEnterStance
// (+3 energy), CannotChangeStancePower, and every discard pile card's triggerExhaustedCardsOnStanceChange
// (Flurry of Blows returns to the hand). Divinity's atStartOfTurn leaves through the same action.
#include "watcher_battle.h"
#include <iostream>

using namespace sts;

static void endTurn(WatcherBattle &b) {
    search::Action(search::ActionType::END_TURN).execute(b.battle);
}

static void stackDraw(WatcherBattle &b, int count) {
    for (int i = 0; i < count; ++i) {
        b.battle.cards.createTempCardInDrawPile(static_cast<int>(b.battle.cards.drawPile.size()), CardInstance(CardId::STRIKE_PURPLE));
    }
}

WATCHER_TEST_MAIN

int run() {
    {
        // Violet Lotus pays 1 on top of Calm's 2, only when Calm is the stance being left.
        WatcherBattle b;
        b.battle.player.setHasRelic<R::VIOLET_LOTUS>(true);
        b.hit(CardId::VIGILANCE);   // Neutral -> Calm: nothing is left that pays
        check(b.battle.player.energy == 8, "entering Calm pays nothing, Vigilance costs 2");
        b.hit(CardId::ERUPTION);    // Calm -> Wrath: 2 for Eruption, +2 Calm, +1 Violet Lotus
        check(b.battle.player.stance == Stance::WRATH, "Eruption enters Wrath");
        check(b.battle.player.energy == 8 - 2 + 2 + 1, "leaving Calm with Violet Lotus must pay 3 energy");
        b.hit(CardId::VIGILANCE);   // Wrath -> Calm: Violet Lotus ignores every exit but Calm's
        check(b.battle.player.energy == 8 - 2 + 3 - 2, "leaving Wrath must pay nothing, with or without the Lotus");
    }

    {
        // Leaving Calm for Divinity: 1 (Lotus) + 2 (Calm exit) + 3 (Divinity enter).
        WatcherBattle b;
        b.battle.player.setHasRelic<R::VIOLET_LOTUS>(true);
        b.hit(CardId::VIGILANCE);
        b.battle.addToBot(Actions::ChangeStance(Stance::DIVINITY));
        b.drain();
        check(b.battle.player.stance == Stance::DIVINITY, "Calm to Divinity");
        check(b.battle.player.energy == 8 + 1 + 2 + 3, "Calm to Divinity pays Lotus, Calm exit and Divinity enter");
        // Divinity pays nothing when it is left, and the same stance requested again changes nothing.
        b.battle.addToBot(Actions::ChangeStance(Stance::DIVINITY));
        b.drain();
        check(b.battle.player.energy == 14, "requesting the current stance must be a no-op");
        b.battle.addToBot(Actions::ChangeStance(Stance::NEUTRAL));
        b.drain();
        check(b.battle.player.energy == 14, "leaving Divinity pays nothing");
    }

    {
        // Mental Fortress: its amount in block on every real change, none when the stance is unchanged.
        WatcherBattle b;
        b.battle.player.buff<PS::MENTAL_FORTRESS>(4);
        b.hit(CardId::VIGILANCE);
        check(b.battle.player.block == 8 + 4, "Vigilance block plus one Mental Fortress trigger");
        b.hit(CardId::VIGILANCE);   // Calm -> Calm
        check(b.battle.player.block == 8 + 4 + 8, "Calm to Calm is not a stance change");
        b.hit(CardId::ERUPTION);
        check(b.battle.player.block == 8 + 4 + 8 + 4, "Calm to Wrath triggers Mental Fortress again");
        b.battle.player.buff<PS::MENTAL_FORTRESS>(1);
        check(b.battle.player.getStatus<PS::MENTAL_FORTRESS>() == 5, "Mental Fortress stacks");
    }

    {
        // Rushdown draws its amount only on entering Wrath.
        WatcherBattle b;
        stackDraw(b, 6);
        b.battle.player.buff<PS::RUSHDOWN>(2);
        b.hit(CardId::VIGILANCE);
        check(b.battle.cards.cardsInHand == 0, "entering Calm must not draw");
        b.hit(CardId::ERUPTION);
        check(b.battle.cards.cardsInHand == 2, "entering Wrath must draw two");
        b.hit(CardId::VIGILANCE);
        check(b.battle.cards.cardsInHand == 2, "leaving Wrath must not draw");
        b.battle.addToBot(Actions::ChangeStance(Stance::DIVINITY));
        b.drain();
        check(b.battle.cards.cardsInHand == 2, "entering Divinity must not draw");
    }

    {
        // Both power hooks run before the old stance's exit, and Wrath is entered in one action.
        WatcherBattle b;
        stackDraw(b, 6);
        b.battle.player.buff<PS::RUSHDOWN>(1);
        b.battle.player.buff<PS::MENTAL_FORTRESS>(3);
        b.hit(CardId::ERUPTION);
        check(b.battle.cards.cardsInHand == 1 && b.battle.player.block == 3, "Rushdown and Mental Fortress both fire");
    }

    {
        // CannotChangeStancePower: the stance and its energy stay as they are, and the end of the
        // player's turn removes the power.
        WatcherBattle b;
        b.hit(CardId::VIGILANCE);
        b.battle.player.buff<PS::CANNOT_CHANGE_STANCE>(1);
        const int energy = b.battle.player.energy;
        b.hit(CardId::ERUPTION);
        check(b.battle.player.stance == Stance::CALM, "the stance cannot change");
        check(b.battle.player.energy == energy - 2, "no Calm exit energy when the change is refused");
        endTurn(b);
        check(!b.battle.player.hasStatus<PS::CANNOT_CHANGE_STANCE>(), "the power ends with the turn");
        b.battle.addToBot(Actions::ChangeStance(Stance::WRATH));
        b.drain();
        check(b.battle.player.stance == Stance::WRATH, "the next turn changes stance again");
    }

    {
        // Flurry of Blows in the discard pile returns on any real change, not on a request for the same stance.
        WatcherBattle b;
        b.battle.cards.createTempCardInDiscard(CardInstance(CardId::FLURRY_OF_BLOWS));
        b.battle.cards.createTempCardInDiscard(CardInstance(CardId::STRIKE_PURPLE));
        b.battle.addToBot(Actions::ChangeStance(Stance::NEUTRAL));
        b.drain();
        check(b.battle.cards.cardsInHand == 0 && b.battle.cards.discardPile.size() == 2, "no change, no trigger");
        b.hit(CardId::ERUPTION);   // the played Eruption joins the discard pile after the stance change
        check(b.battle.cards.cardsInHand == 1 && b.battle.cards.hand[0].getId() == CardId::FLURRY_OF_BLOWS,
              "Flurry of Blows must return when the stance changes");
        check(b.battle.cards.discardPile.size() == 2, "only Flurry of Blows leaves the discard pile");
    }

    {
        // A full hand keeps Flurry of Blows where it is (DiscardToHandAction checks hand.size() < 10).
        WatcherBattle b;
        b.battle.cards.createTempCardInDiscard(CardInstance(CardId::FLURRY_OF_BLOWS));
        for (int i = 0; i < 10; ++i) b.battle.cards.createTempCardInHand(CardInstance(CardId::STRIKE_PURPLE));
        b.battle.addToBot(Actions::ChangeStance(Stance::WRATH));
        b.drain();
        check(b.battle.cards.cardsInHand == 10, "the hand stays full");
        bool still = false;
        for (const auto &c : b.battle.cards.discardPile) still |= c.getId() == CardId::FLURRY_OF_BLOWS;
        check(still, "Flurry of Blows stays in the discard pile when the hand is full");
    }

    {
        // Divinity's atStartOfTurn is a stance change like any other: Mental Fortress pays, Flurry returns,
        // and the block survives because it is queued after the new turn's block reset.
        WatcherBattle b;
        b.battle.player.buff<PS::MENTAL_FORTRESS>(5);
        b.battle.addToBot(Actions::ChangeStance(Stance::DIVINITY));
        b.drain();
        b.battle.cards.createTempCardInDiscard(CardInstance(CardId::FLURRY_OF_BLOWS));
        stackDraw(b, 6);   // a draw pile that outlasts the next draw, so Flurry cannot be shuffled back by it
        b.battle.player.block = 0;
        endTurn(b);
        check(b.battle.player.stance == Stance::NEUTRAL, "Divinity ends with the turn");
        check(b.battle.player.block == 5, "Mental Fortress pays for the start-of-turn exit");
        bool inHand = false;
        for (int i = 0; i < b.battle.cards.cardsInHand; ++i) inHand |= b.battle.cards.hand[i].getId() == CardId::FLURRY_OF_BLOWS;
        check(inHand, "Flurry of Blows returns on the start-of-turn exit too");
    }

    std::cout << "stance hooks: Lotus, Mental Fortress, Rushdown, Cannot Change Stance and Flurry follow ChangeStanceAction\n";
    return 0;
}
