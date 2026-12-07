// Sands of Time and Windmill Strike change when they are retained; Flurry of Blows and Weave return from the
// discard pile through the stance and scry hooks. Numbers follow SandsOfTime, WindmillStrike, FlurryOfBlows and Weave.
#include "watcher_attack_battle.h"

using namespace sts;

WATCHER_TEST_MAIN

int run() {
    for (const bool up : {false, true}) {
        {   // Sands of Time: each retain takes 1 off the cost for the rest of combat (4, 3, 2, ...).
            AttackBattle b;
            b.battle.cards.createTempCardInHand(CardInstance(CardId::SANDS_OF_TIME, up));
            check(b.battle.cards.hand[0].costForTurn == 4, "costs 4");
            b.endTurn();
            check(b.handHas(CardId::SANDS_OF_TIME), "retained");
            check(b.battle.cards.hand[0].costForTurn == 3 && b.battle.cards.hand[0].cost == 3, "costs 3 after one retain");
            b.endTurn();
            check(b.battle.cards.hand[0].costForTurn == 2, "costs 2 after two");
        }
        {   // Windmill Strike: each retain adds magicNumber (4, 5 upgraded) to its damage for good.
            AttackBattle b;
            b.battle.cards.createTempCardInHand(CardInstance(CardId::WINDMILL_STRIKE, up));
            const int step = up ? 5 : 4;
            const int base = up ? 10 : 7;
            b.endTurn();
            b.endTurn();
            check(b.handHas(CardId::WINDMILL_STRIKE), "retained twice");
            b.battle.player.energy = 10;
            search::Action play(search::ActionType::CARD, 0, 0);
            check(play.isValidAction(b.battle), "playable");
            const int before = b.hp();
            play.execute(b.battle);
            check(before - b.hp() == base + 2 * step, "damage grew with each retain");
        }
    }

    {   // Flurry of Blows returns from the discard pile to the hand on every stance change; a Weave on scry.
        AttackBattle b;
        b.battle.cards.createTempCardInDiscard(CardInstance(CardId::FLURRY_OF_BLOWS));
        b.battle.addToBot(Actions::ChangeStance(Stance::WRATH));
        b.drain();
        check(b.handHas(CardId::FLURRY_OF_BLOWS) && b.battle.cards.discardPile.empty(), "Flurry of Blows returns on a stance change");
        AttackBattle c;
        c.battle.cards.createTempCardInDiscard(CardInstance(CardId::WEAVE));
        c.battle.cards.createTempCardInDrawPile(0, CardInstance(CardId::STRIKE_PURPLE));
        c.battle.addToBot(Actions::ScryAction(1));
        c.drain();
        c.pick(0);
        check(c.handHas(CardId::WEAVE), "Weave returns when a scry resolves");
    }
    return 0;
}
