// W-mech: the eleven Watcher generated cards (cards/tempCards and cards/optionCards): numbers at both
// upgrade levels, cost, exhaust, retain, and the effect each one queues. Wish's three result cards cost -2
// and only run through the Wish choice (they never sit in a hand), so they are exercised through their option hook.
#include "combat/CharacterCards.h"
#include "watcher_battle.h"
#include <iostream>

using namespace sts;

static void endTurn(WatcherBattle &b) {
    search::Action(search::ActionType::END_TURN).execute(b.battle);
}

static bool exhausted(const WatcherBattle &b, CardId id) {
    for (const auto &c : b.battle.cards.exhaustPile) if (c.getId() == id) return true;
    return false;
}

static bool handHas(const WatcherBattle &b, CardId id) {
    for (int i = 0; i < b.battle.cards.cardsInHand; ++i) if (b.battle.cards.hand[i].getId() == id) return true;
    return false;
}

static void fillDraw(WatcherBattle &b, int n) {
    for (int i = 0; i < n; ++i) b.battle.cards.createTempCardInDrawPile(0, CardInstance(CardId::STRIKE_PURPLE));
}

WATCHER_TEST_MAIN

int run() {
    // Card table facts the Java constructors state.
    check(getEnergyCost(CardId::MIRACLE, false) == 0 && getEnergyCost(CardId::INSIGHT, false) == 0, "Miracle and Insight cost 0");
    check(getEnergyCost(CardId::THROUGH_VIOLENCE, false) == 0, "Through Violence costs 0");
    check(getEnergyCost(CardId::SMITE, false) == 1 && getEnergyCost(CardId::SAFETY, false) == 1 && getEnergyCost(CardId::EXPUNGER, false) == 1,
          "Smite, Safety and Expunger cost 1");
    check(getEnergyCost(CardId::BETA, false) == 2 && getEnergyCost(CardId::BETA, true) == 1, "Beta costs 2, 1 upgraded");
    check(getEnergyCost(CardId::OMEGA, false) == 3 && getEnergyCost(CardId::OMEGA, true) == 3, "Omega costs 3 at both levels");
    for (const auto id : {CardId::BECOME_ALMIGHTY, CardId::FAME_AND_FORTUNE, CardId::LIVE_FOREVER})
        check(getEnergyCost(id, false) == -2, "Wish's result cards cost -2");
    for (const auto id : {CardId::MIRACLE, CardId::SMITE, CardId::SAFETY, CardId::INSIGHT, CardId::THROUGH_VIOLENCE}) {
        check(doesCardExhaust(id, false) && doesCardSelfRetain(id, false), "the five temp cards exhaust and retain");
    }
    check(doesCardExhaust(CardId::BETA, false) && !doesCardSelfRetain(CardId::BETA, false), "Beta exhausts and does not retain");
    check(!doesCardExhaust(CardId::EXPUNGER, false) && !doesCardSelfRetain(CardId::EXPUNGER, false), "Expunger does neither");

    for (const bool up : {false, true}) {
        {   // Miracle: 1 energy, 2 upgraded; it costs nothing, so the pool grows by exactly that much.
            WatcherBattle b;
            b.hit(CardId::MIRACLE, up);
            check(b.battle.player.energy == 10 + (up ? 2 : 1), "Miracle gains its energy");
            check(exhausted(b, CardId::MIRACLE), "Miracle exhausts");
        }
        {   // Smite: 12 / 16, doubled by Wrath, retained at the end of the turn, exhausts.
            WatcherBattle b;
            check(b.hit(CardId::SMITE, up) == (up ? 16 : 12), "Smite damage");
            check(exhausted(b, CardId::SMITE), "Smite exhausts");
            b.battle.addToBot(Actions::ChangeStance(Stance::WRATH));
            b.drain();
            check(b.hit(CardId::SMITE, up) == 2 * (up ? 16 : 12), "Smite in Wrath");
            b.battle.cards.createTempCardInHand(CardInstance(CardId::SMITE, up));
            endTurn(b);
            check(handHas(b, CardId::SMITE), "Smite is retained");
        }
        {   // Safety: block 12 / 16 plus Dexterity.
            WatcherBattle b;
            b.battle.player.buff<PS::DEXTERITY>(2);
            b.hit(CardId::SAFETY, up);
            check(b.battle.player.block == (up ? 16 : 12) + 2, "Safety block");
            check(exhausted(b, CardId::SAFETY), "Safety exhausts");
        }
        {   // Insight: draw 2 / 3.
            WatcherBattle b;
            fillDraw(b, 6);
            b.hit(CardId::INSIGHT, up);
            check(b.battle.cards.cardsInHand == (up ? 3 : 2), "Insight draws");
            check(exhausted(b, CardId::INSIGHT), "Insight exhausts");
        }
        {   // Through Violence: 20 / 30 for free, retained, exhausts.
            WatcherBattle b;
            const int energy = b.battle.player.energy;
            check(b.hit(CardId::THROUGH_VIOLENCE, up) == (up ? 30 : 20), "Through Violence damage");
            check(b.battle.player.energy == energy, "Through Violence is free");
            check(exhausted(b, CardId::THROUGH_VIOLENCE), "Through Violence exhausts");
        }
        {   // Expunger: specialData (Conjure Blade's X) hits of 9 / 15, each its own DamageAction, no exhaust.
            WatcherBattle b;
            b.battle.player.buff<PS::VIGOR>(2);
            CardInstance expunger(CardId::EXPUNGER, up);
            expunger.specialData = 3;
            b.battle.cards.createTempCardInHand(expunger);
            search::Action play(search::ActionType::CARD, 0, 0);
            check(play.isValidAction(b.battle), "Expunger is playable");
            const int hp = b.battle.monsters.arr[0].curHp;
            play.execute(b.battle);
            check(hp - b.battle.monsters.arr[0].curHp == 3 * ((up ? 15 : 9) + 2), "three hits, Vigor on each");
            check(!exhausted(b, CardId::EXPUNGER) && b.battle.cards.discardPile.size() == 1, "Expunger goes to the discard pile");
            WatcherBattle zero;   // Conjure Blade with no energy makes a card with no hits
            CardInstance blank(CardId::EXPUNGER, up);
            zero.battle.cards.createTempCardInHand(blank);
            const int zeroHp = zero.battle.monsters.arr[0].curHp;
            search::Action(search::ActionType::CARD, 0, 0).execute(zero.battle);
            check(zero.battle.monsters.arr[0].curHp == zeroHp, "X = 0 deals nothing");
        }
        {   // Beta: an Omega shuffled into the draw pile, not upgraded by Beta's own upgrade.
            WatcherBattle b;
            fillDraw(b, 5);
            const int energy = b.battle.player.energy;
            b.hit(CardId::BETA, up);
            check(b.battle.player.energy == energy - (up ? 1 : 2), "Beta cost");
            check(b.battle.cards.drawPile.size() == 6, "one card was added to the draw pile");
            int omegas = 0;
            for (const auto &c : b.battle.cards.drawPile) { omegas += c.getId() == CardId::OMEGA; check(!c.isUpgraded(), "the Omega is plain"); }
            check(omegas == 1 && exhausted(b, CardId::BETA), "an Omega, and Beta exhausts");
        }
        {   // Omega: 50 / 60 damage to every enemy at the end of each turn, and the cast stacks.
            WatcherBattle b;
            const int energy = b.battle.player.energy;
            b.hit(CardId::OMEGA, up);
            check(b.battle.player.energy == energy - 3, "Omega cost");
            check(b.battle.player.getStatus<PS::OMEGA>() == (up ? 60 : 50), "Omega power amount");
            b.hit(CardId::OMEGA, up);
            check(b.battle.player.getStatus<PS::OMEGA>() == 2 * (up ? 60 : 50), "a second Omega stacks");
            const int hp = b.battle.monsters.arr[0].curHp;
            endTurn(b);
            check(hp - b.battle.monsters.arr[0].curHp == 2 * (up ? 60 : 50), "Omega hits at the end of the turn");
        }
        {   // Wish's results run their option hook through the card switch.
            WatcherBattle b;
            b.battle.curCardQueueItem = CardQueueItem(CardInstance(CardId::BECOME_ALMIGHTY, up), 0, 0);
            check(useWatcherCard(b.battle), "Become Almighty is dispatched");
            b.drain();
            check(b.battle.player.strength == (up ? 4 : 3), "Become Almighty strength");
            b.battle.curCardQueueItem = CardQueueItem(CardInstance(CardId::FAME_AND_FORTUNE, up), 0, 0);
            const int gold = b.battle.player.gold;
            check(useWatcherCard(b.battle), "Fame and Fortune is dispatched");
            b.drain();
            check(b.battle.player.gold == gold + (up ? 30 : 25), "Fame and Fortune gold");
            b.battle.curCardQueueItem = CardQueueItem(CardInstance(CardId::LIVE_FOREVER, up), 0, 0);
            check(useWatcherCard(b.battle), "Live Forever is dispatched");
            b.drain();
            check(b.battle.player.getStatus<PS::PLATED_ARMOR>() == (up ? 8 : 6), "Live Forever plated armor");
        }
    }

    {   // Master Reality upgrades the Omega Beta makes; Ectoplasm blocks Fame and Fortune's gold.
        WatcherBattle b;
        b.battle.player.buff<PS::MASTER_REALITY>(1);
        b.hit(CardId::BETA);
        bool upgraded = false;
        for (const auto &c : b.battle.cards.drawPile) upgraded |= c.getId() == CardId::OMEGA && c.isUpgraded();
        check(upgraded, "Master Reality upgrades the Omega");
        WatcherBattle e;
        e.battle.player.setHasRelic<R::ECTOPLASM>(true);
        const int gold = e.battle.player.gold;
        watcherChooseWishOption(e.battle, CardId::FAME_AND_FORTUNE, false);
        e.drain();
        check(e.battle.player.gold == gold, "Ectoplasm blocks the gold");
    }

    std::cout << "generated cards: Miracle, Smite, Safety, Insight, Through Violence, Expunger, Beta, Omega and Wish's three results\n";
    return 0;
}
