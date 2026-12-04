// W-mech: ScryAction on the shared multi-pick card select path (CardSelectTask::SCRY).
// Pick bit i is the i-th card from the top of the draw pile, so every subset is exactly one action.
// Covered: the picks and their order in the discard pile, Golden Eye (+2), Melange (3 on shuffle),
// Nirvana (block per scry, even with an empty pile), Weave's triggerOnScry, Foresight at the start of a turn,
// short and empty draw piles, and that the search enumerates and applies every subset.
#include "watcher_battle.h"
#include "sim/search/BattleScumSearcher2.h"
#include <iostream>

using namespace sts;

static int bits(int mask) {
    int n = 0;
    for (; mask; mask >>= 1) n += mask & 1;
    return n;
}

// Draw pile from the bottom up, so the last id is the top card.
static void setDrawPile(WatcherBattle &b, std::initializer_list<CardId> bottomToTop) {
    b.battle.cards.drawPile.clear();
    for (const auto id : bottomToTop) {
        b.battle.cards.createTempCardInDrawPile(static_cast<int>(b.battle.cards.drawPile.size()), CardInstance(id));
    }
}

static void scry(WatcherBattle &b, int amount) {
    b.battle.addToBot(Actions::ScryAction(amount));
    b.drain();
}

static void pick(WatcherBattle &b, int mask) {
    const search::Action action(search::ActionType::MULTI_CARD_SELECT, mask);
    check(action.isValidAction(b.battle), "the scry pick must be a legal action");
    action.execute(b.battle);
}

WATCHER_TEST_MAIN

int run() {
    {
        // Top three of five shown; picking the top and the third from the top discards exactly those two.
        WatcherBattle b;
        setDrawPile(b, {CardId::BASH, CardId::ANGER, CardId::CLASH, CardId::WOUND, CardId::DAZED});
        // bottom BASH, ANGER, CLASH, WOUND, DAZED top
        scry(b, 3);
        check(b.battle.inputState == InputState::CARD_SELECT, "scry opens a card select");
        check(b.battle.cardSelectInfo.cardSelectTask == CardSelectTask::SCRY, "the task is SCRY");
        check(b.battle.cardSelectInfo.pickCount == 3 && b.battle.cardSelectInfo.canPickAnyNumber, "three shown, any number");
        const auto edges = search::Action::enumerateCardSelectActions(b.battle);
        check(edges.size() == 8, "three shown cards make eight subsets, each once");
        for (size_t i = 0; i < edges.size(); ++i) {
            check(edges[i].getActionType() == search::ActionType::MULTI_CARD_SELECT && edges[i].getSelectIdx() == (int)i,
                  "subsets come in canonical mask order");
            check(edges[i].isValidAction(b.battle), "every enumerated subset is legal");
        }
        check(!search::Action(search::ActionType::MULTI_CARD_SELECT, 8).isValidAction(b.battle),
              "a pick of a card that is not shown is illegal");
        pick(b, 0b101);
        check(b.battle.inputState == InputState::PLAYER_NORMAL, "the screen closes");
        check(b.battle.cards.drawPile.size() == 3, "two cards left the draw pile");
        check(b.battle.cards.drawPile.back().getId() == CardId::WOUND, "WOUND is now the top card");
        check(b.battle.cards.drawPile[1].getId() == CardId::ANGER, "ANGER is kept");
        check(b.battle.cards.drawPile[0].getId() == CardId::BASH, "BASH is kept");
        check(b.battle.cards.discardPile.size() == 2, "the picks are in the discard pile");
        check(b.battle.cards.discardPile[0].getId() == CardId::DAZED && b.battle.cards.discardPile[1].getId() == CardId::CLASH,
              "the picked cards reach the discard pile top first");
        check(b.battle.player.cardsDiscardedThisTurn == 0, "a scry discard is not a manual discard");
    }

    {
        // Picking nothing keeps the pile; picking everything shown discards every shown card.
        WatcherBattle b;
        setDrawPile(b, {CardId::BASH, CardId::ANGER, CardId::CLASH});
        scry(b, 2);
        pick(b, 0);
        check(b.battle.cards.drawPile.size() == 3 && b.battle.cards.discardPile.empty(), "no pick changes nothing");
        scry(b, 2);
        pick(b, 0b11);
        check(b.battle.cards.drawPile.size() == 1 && b.battle.cards.drawPile[0].getId() == CardId::BASH, "both shown cards leave");
        check(b.battle.cards.discardPile.size() == 2, "both shown cards are discarded");
    }

    {
        // Golden Eye adds 2 to every scry, and the picker can then show them.
        WatcherBattle b;
        b.battle.player.setHasRelic<R::GOLDEN_EYE>(true);
        setDrawPile(b, {CardId::BASH, CardId::ANGER, CardId::CLASH, CardId::WOUND, CardId::DAZED});
        scry(b, 2);
        check(b.battle.cardSelectInfo.pickCount == 4, "Golden Eye makes scry 2 show four cards");
        check(search::Action::enumerateCardSelectActions(b.battle).size() == 16, "sixteen subsets of four cards");
        pick(b, 0b1000);
        check(b.battle.cards.discardPile.size() == 1 && b.battle.cards.discardPile[0].getId() == CardId::ANGER,
              "the fourth card from the top is discardable");
    }

    {
        // Short pile: only what is there is shown, however large the scry is.
        WatcherBattle b;
        setDrawPile(b, {CardId::BASH, CardId::ANGER});
        scry(b, 5);
        check(b.battle.cardSelectInfo.pickCount == 2, "two cards in the pile, two shown");
        check(search::Action::enumerateCardSelectActions(b.battle).size() == 4, "four subsets");
        check(!search::Action(search::ActionType::MULTI_CARD_SELECT, 4).isValidAction(b.battle), "a third card does not exist");
        pick(b, 0b10);
        check(b.battle.cards.drawPile.size() == 1 && b.battle.cards.drawPile[0].getId() == CardId::ANGER, "the second card left");
    }

    {
        // Empty draw pile: no picker at all, nothing is shuffled in, but Nirvana still pays and Weave stays put.
        WatcherBattle b;
        b.battle.player.buff<PS::NIRVANA>(3);
        b.battle.cards.createTempCardInDiscard(CardInstance(CardId::WEAVE));
        check(b.battle.cards.drawPile.empty(), "setup: empty draw pile");
        scry(b, 3);
        check(b.battle.inputState == InputState::PLAYER_NORMAL, "an empty draw pile opens no picker");
        check(b.battle.player.block == 3, "Nirvana pays even when the draw pile is empty");
        check(b.battle.cards.cardsInHand == 0 && b.battle.cards.discardPile.size() == 1,
              "Weave's triggerOnScry is skipped when the scry has nothing to show");
        check(b.battle.cards.drawPile.empty(), "scry never shuffles the discard pile");
    }

    {
        // Nirvana pays once per scry, before the picks, and stacks.
        WatcherBattle b;
        b.battle.player.buff<PS::NIRVANA>(2);
        b.battle.player.buff<PS::NIRVANA>(1);
        setDrawPile(b, {CardId::BASH, CardId::ANGER});
        scry(b, 2);
        pick(b, 0b01);
        check(b.battle.player.block == 3, "Nirvana 3 pays 3 block for the scry");
        scry(b, 2);
        pick(b, 0);
        check(b.battle.player.block == 6, "and again for the next scry");
    }

    {
        // Weave in the discard pile returns on any scry that had cards to show, including one that picks
        // nothing, and a Weave the scry itself discarded returns too. A full hand keeps it in the pile.
        WatcherBattle b;
        b.battle.cards.createTempCardInDiscard(CardInstance(CardId::WEAVE));
        setDrawPile(b, {CardId::BASH, CardId::ANGER});
        scry(b, 2);
        pick(b, 0);
        check(b.battle.cards.cardsInHand == 1 && b.battle.cards.hand[0].getId() == CardId::WEAVE, "Weave returns without any pick");

        WatcherBattle c;
        setDrawPile(c, {CardId::BASH, CardId::WEAVE});
        scry(c, 1);
        pick(c, 1);
        check(c.battle.cards.cardsInHand == 1 && c.battle.cards.hand[0].getId() == CardId::WEAVE, "a scried Weave comes back");
        check(c.battle.cards.discardPile.empty() && c.battle.cards.drawPile.size() == 1, "and leaves the discard pile");

        WatcherBattle d;
        for (int i = 0; i < 10; ++i) d.battle.cards.createTempCardInHand(CardInstance(CardId::STRIKE_PURPLE));
        d.battle.cards.createTempCardInDiscard(CardInstance(CardId::WEAVE));
        setDrawPile(d, {CardId::BASH});
        scry(d, 1);
        pick(d, 0);
        check(d.battle.cards.cardsInHand == 10 && d.battle.cards.discardPile.size() == 1, "a full hand keeps Weave in the discard pile");
    }

    {
        // Melange: the shuffle that refills an empty draw pile queues Scry 3 behind the draw it started.
        WatcherBattle b;
        b.battle.player.setHasRelic<R::MELANGE>(true);
        for (int i = 0; i < 4; ++i) b.battle.cards.createTempCardInDiscard(CardInstance(CardId::STRIKE_PURPLE));
        b.battle.addToBot(Actions::DrawCards(1));
        b.drain();
        check(b.battle.cards.cardsInHand == 1, "the draw still happens");
        check(b.battle.inputState == InputState::CARD_SELECT && b.battle.cardSelectInfo.cardSelectTask == CardSelectTask::SCRY,
              "Melange opens a scry after the shuffle");
        check(b.battle.cardSelectInfo.pickCount == 3, "Melange scries 3 of the three cards left");
        pick(b, 0b111);
        check(b.battle.cards.discardPile.size() == 3 && b.battle.cards.drawPile.empty(), "the whole pile can go");

        WatcherBattle plain;   // without the relic the same draw opens nothing
        for (int i = 0; i < 4; ++i) plain.battle.cards.createTempCardInDiscard(CardInstance(CardId::STRIKE_PURPLE));
        plain.battle.addToBot(Actions::DrawCards(1));
        plain.drain();
        check(plain.battle.inputState == InputState::PLAYER_NORMAL, "no relic, no scry");
    }

    {
        // Foresight scries at the start of every turn, before the draw. An empty draw pile is refilled first.
        WatcherBattle b;
        b.battle.player.buff<PS::FORESIGHT>(2);
        setDrawPile(b, {CardId::BASH, CardId::ANGER, CardId::CLASH, CardId::WOUND, CardId::DAZED, CardId::STRIKE_PURPLE,
                        CardId::DEFEND_PURPLE});
        search::Action(search::ActionType::END_TURN).execute(b.battle);
        check(b.battle.inputState == InputState::CARD_SELECT && b.battle.cardSelectInfo.cardSelectTask == CardSelectTask::SCRY,
              "Foresight opens the scry at the start of the next turn");
        check(b.battle.cards.cardsInHand == 0, "the scry comes before the draw");
        pick(b, 0b01);   // drop the top card, DEFEND_PURPLE
        check(b.battle.inputState == InputState::PLAYER_NORMAL && b.battle.cards.cardsInHand == 5, "then the five cards are drawn");
        for (int i = 0; i < 5; ++i) check(b.battle.cards.hand[i].getId() != CardId::DEFEND_PURPLE, "the scried card is not drawn");

        WatcherBattle e;   // empty draw pile: the discard pile is shuffled in first
        e.battle.player.buff<PS::FORESIGHT>(3);
        for (int i = 0; i < 4; ++i) e.battle.cards.createTempCardInDiscard(CardInstance(CardId::STRIKE_PURPLE));
        search::Action(search::ActionType::END_TURN).execute(e.battle);
        check(e.battle.cardSelectInfo.cardSelectTask == CardSelectTask::SCRY && e.battle.cardSelectInfo.pickCount == 3,
              "Foresight with an empty draw pile shuffles first, then scries");
        check(e.battle.cards.drawPile.size() == 4 && e.battle.cards.discardPile.empty(), "the whole discard pile was shuffled in");
    }

    {
        // The search enumerates the scry subsets and applies the one it prefers. Three Through Violence
        // (cost 0, 20 damage) are worth more than two Wounds in the next hand: the monster dies in one turn
        // only if both Wounds are scried away.
        WatcherBattle b;
        setDrawPile(b, {CardId::THROUGH_VIOLENCE, CardId::THROUGH_VIOLENCE, CardId::THROUGH_VIOLENCE, CardId::THROUGH_VIOLENCE,
                        CardId::THROUGH_VIOLENCE, CardId::WOUND, CardId::WOUND});
        b.battle.monsters.arr[0].curHp = 95;   // four hits of 20 kill; three do not
        b.battle.player.energy = 3;
        scry(b, 2);
        check(b.battle.cardSelectInfo.cardSelectTask == CardSelectTask::SCRY, "setup: the scry is open");
        search::BattleScumSearcher2 searcher(b.battle);
        search::RolloutNode legal;
        searcher.enumerateActionsForNode(legal, b.battle);
        check(legal.edges.size() == 4, "the searcher enumerates all four subsets of two cards");
        for (const auto &edge : legal.edges) {
            BattleContext copy = b.battle;
            edge.action.execute(copy);
            check(copy.inputState == InputState::PLAYER_NORMAL, "each subset resolves");
            const int scried = bits(edge.action.getSelectIdx());
            check(static_cast<int>(copy.cards.discardPile.size()) == scried, "the subset's cards are discarded");
        }
        searcher.search(3000);
        check(!searcher.bestActionSequence.empty(), "the search found a line");
        const auto first = searcher.bestActionSequence.front();
        check(first.getActionType() == search::ActionType::MULTI_CARD_SELECT, "its first step is the scry pick");
        check(first.getSelectIdx() == 0b11, "the search scries both Wounds away");
    }

    std::cout << "scry: subsets, Golden Eye, Melange, Nirvana, Weave, Foresight, short and empty piles and the search all behave\n";
    return 0;
}
