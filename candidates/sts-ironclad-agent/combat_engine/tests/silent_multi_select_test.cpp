// Silent M1c: the five cards that pick several hand cards (Concentrate, Prepared, Storm of Steel,
// Tools of the Trade, Well-Laid Plans) on the CARD_SELECT multi-pick path. Rules follow
// DiscardAction, BladeFuryAction, RetainCardsAction, ToolsOfTheTradePower and RetainCardPower in
// the truth engine: a hand no larger than the discard amount goes whole without a screen, otherwise
// exactly that many are picked; the retain screen takes up to N cards, none included.
#include "combat/BattleContext.h"
#include "game/GameContext.h"
#include "sim/search/Action.h"
#include "sim/search/BattleScumSearcher2.h"
#include <iostream>
#include <stdexcept>

using namespace sts;
static void check(bool value, const char *why) {
    if (!value) throw std::runtime_error(why);
}

namespace {
    BattleContext freshBattle() {
        GameContext game(CharacterClass::SILENT, 123, 20);
        game.relics = RelicContainer{};
        game.regainControlAction = [](GameContext&) {};
        BattleContext battle;
        battle.init(game, MonsterEncounter::CULTIST);
        battle.cards = CardManager{};
        battle.player.energy = 3;
        battle.monsters.arr[0].curHp = battle.monsters.arr[0].maxHp = 3000;
        battle.setState(InputState::PLAYER_NORMAL);
        return battle;
    }

    void give(BattleContext &bc, CardId id, int n = 1, bool upgraded = false) {
        for (int i = 0; i < n; ++i) bc.cards.createTempCardInHand(CardInstance(id, upgraded));
    }

    void fillDraw(BattleContext &bc, CardId id, int n) {
        for (int i = 0; i < n; ++i) bc.cards.createTempCardInDrawPile(0, CardInstance(id));
    }

    // Plays the card from the end of the hand.
    void play(BattleContext &bc, CardId id, bool upgraded) {
        give(bc, id, 1, upgraded);
        search::Action action(search::ActionType::CARD, bc.cards.cardsInHand - 1, 0);
        check(action.isValidAction(bc), "card should be playable");
        action.execute(bc);
    }

    bool picking(const BattleContext &bc, CardSelectTask task) {
        return bc.inputState == InputState::CARD_SELECT && bc.cardSelectInfo.cardSelectTask == task;
    }

    int count(const BattleContext &bc, CardId id) {
        int n = 0;
        for (int i = 0; i < bc.cards.cardsInHand; ++i) n += bc.cards.hand[i].getId() == id;
        return n;
    }

    int inDiscard(const BattleContext &bc, CardId id) {
        int n = 0;
        for (const auto &c : bc.cards.discardPile) n += c.getId() == id;
        return n;
    }
}

int main() try {
    // Concentrate: exactly three picks (two upgraded), then 2 energy.
    for (bool up : {false, true}) {
        const int n = up ? 2 : 3;
        BattleContext bc = freshBattle();
        give(bc, CardId::STRIKE_GREEN, 2);
        give(bc, CardId::DEFEND_GREEN, 2);
        give(bc, CardId::NEUTRALIZE);
        play(bc, CardId::CONCENTRATE, up);
        check(picking(bc, CardSelectTask::DISCARD_MANY) && bc.cardSelectInfo.pickCount == n, "Concentrate opens an exact-N screen");
        check(bc.player.energy == 3, "Concentrate costs 0 and pays out after the discard");
        const auto actions = search::Action::enumerateCardSelectActions(bc);
        check(actions.size() == 10u, "C(5,N) subsets, each once");
        for (const auto &a : actions) {
            check(a.getActionType() == search::ActionType::MULTI_CARD_SELECT && a.isValidAction(bc), "enumerated pick is valid");
            check(a.getSelectedIdxs().size() == n, "every pick takes exactly N");
        }
        check(!search::Action(search::ActionType::MULTI_CARD_SELECT, 0).isValidAction(bc), "picking none is refused");
        check(!search::Action(search::ActionType::MULTI_CARD_SELECT, 0x1).isValidAction(bc), "picking too few is refused");
        const int mask = up ? 0b00110 : 0b10101;
        search::Action pick(search::ActionType::MULTI_CARD_SELECT, mask);
        check(pick.isValidAction(bc), "chosen pick is listed");
        pick.execute(bc);
        check(bc.inputState == InputState::PLAYER_NORMAL, "screen closes");
        check(bc.cards.cardsInHand == 5 - n && bc.cards.discardPile.size() == static_cast<size_t>(n) + 1,
              "picked cards left the hand");
        check(bc.player.cardsDiscardedThisTurn == n, "each pick counts as a discard");
        check(bc.player.energy == 5, "Concentrate gains 2 energy");
    }

    // Concentrate: a hand of at most N cards goes whole with no screen; an empty hand still pays.
    {
        BattleContext bc = freshBattle();
        give(bc, CardId::STRIKE_GREEN, 3);
        play(bc, CardId::CONCENTRATE, false);
        check(bc.inputState == InputState::PLAYER_NORMAL && bc.cards.cardsInHand == 0, "three cards go without a screen");
        check(bc.player.energy == 5, "energy follows");
        BattleContext empty = freshBattle();
        play(empty, CardId::CONCENTRATE, false);
        check(empty.inputState == InputState::PLAYER_NORMAL && empty.player.energy == 5, "empty hand still gains energy");
        BattleContext four = freshBattle();
        give(four, CardId::STRIKE_GREEN, 4);
        play(four, CardId::CONCENTRATE, false);
        check(picking(four, CardSelectTask::DISCARD_MANY), "one card over N opens the screen");
    }

    // Eviscerate discarded in a batch lands at its own cost; a copy already in the pile keeps
    // the discount from every card of the batch.
    {
        const auto checkBatch = [](const BattleContext &bc, int discards, const char *why) {
            const auto &pile = bc.cards.discardPile;
            check(pile[0].getId() == CardId::EVISCERATE && pile[0].costForTurn == 3 - discards, why);
            int landed = 0;
            for (std::size_t i = 1; i < pile.size(); ++i) {
                if (pile[i].getId() != CardId::EVISCERATE) continue;
                ++landed;
                check(pile[i].costForTurn == 3, why);
            }
            check(landed == 1 && bc.player.cardsDiscardedThisTurn == discards, why);
        };
        for (bool up : {false, true}) {
            // The Eviscerate must leave the hand first: pickers go left to right, whole hands and
            // Gambling Chip from the right.
            const auto withEviscerate = [&](int before, int after) {
                BattleContext bc = freshBattle();
                bc.cards.createTempCardInDiscard(CardInstance(CardId::EVISCERATE));
                fillDraw(bc, CardId::DEFEND_GREEN, 6);
                give(bc, CardId::STRIKE_GREEN, before);
                give(bc, CardId::EVISCERATE, 1, up);
                give(bc, CardId::STRIKE_GREEN, after);
                return bc;
            };
            BattleContext picked = withEviscerate(0, 3);
            play(picked, CardId::CONCENTRATE, false);
            search::Action(search::ActionType::MULTI_CARD_SELECT, 0b0111).execute(picked);
            checkBatch(picked, 3, "Concentrate picks land at full cost");

            BattleContext whole = withEviscerate(2, 0);
            play(whole, CardId::CONCENTRATE, false);
            check(whole.inputState == InputState::PLAYER_NORMAL, "Concentrate takes a three-card hand whole");
            checkBatch(whole, 3, "Concentrate whole hand lands at full cost");

            BattleContext prepared = withEviscerate(0, 1);
            play(prepared, CardId::PREPARED, true);
            search::Action(search::ActionType::MULTI_CARD_SELECT, 0b0011).execute(prepared);
            checkBatch(prepared, 2, "Prepared+ picks land at full cost");

            BattleContext gamble = withEviscerate(1, 0);
            fixed_list<int, 10> idxs;
            idxs.push_back(0);
            idxs.push_back(1);
            gamble.chooseGambleCards(idxs);
            checkBatch(gamble, 2, "Gambling Chip picks land at full cost");
        }
    }

    // Discard hooks: Reflex and Tactician fire for picked cards, in the picked order.
    {
        BattleContext bc = freshBattle();
        fillDraw(bc, CardId::DEFEND_GREEN, 6);
        give(bc, CardId::REFLEX);
        give(bc, CardId::TACTICIAN);
        give(bc, CardId::STRIKE_GREEN, 2);
        play(bc, CardId::CONCENTRATE, false);
        search::Action(search::ActionType::MULTI_CARD_SELECT, 0b00111).execute(bc);
        check(bc.cards.cardsInHand == 1 + 2, "one card left, Reflex draws 2");
        check(bc.player.energy == 3 + 1 + 2, "Tactician refunds 1, Concentrate pays 2");
    }

    // Prepared: draw N, then discard N (one card is the single screen, two the multi screen).
    {
        BattleContext bc = freshBattle();
        fillDraw(bc, CardId::DEFEND_GREEN, 4);
        give(bc, CardId::STRIKE_GREEN);
        play(bc, CardId::PREPARED, false);
        check(picking(bc, CardSelectTask::DISCARD_ONE) && bc.cards.cardsInHand == 2, "Prepared draws 1 then picks 1");
        search::Action(search::ActionType::SINGLE_CARD_SELECT, 0).execute(bc);
        check(bc.cards.cardsInHand == 1 && bc.inputState == InputState::PLAYER_NORMAL, "Prepared discarded one");

        BattleContext up = freshBattle();
        fillDraw(up, CardId::DEFEND_GREEN, 4);
        give(up, CardId::STRIKE_GREEN, 2);
        play(up, CardId::PREPARED, true);
        check(picking(up, CardSelectTask::DISCARD_MANY) && up.cardSelectInfo.pickCount == 2 && up.cards.cardsInHand == 4,
              "Prepared+ draws 2 then picks 2");
        search::Action(search::ActionType::MULTI_CARD_SELECT, 0b0101).execute(up);
        check(up.cards.cardsInHand == 2 && up.player.cardsDiscardedThisTurn == 2, "Prepared+ discarded two");

        BattleContext none = freshBattle();
        play(none, CardId::PREPARED, true);
        check(none.inputState == InputState::PLAYER_NORMAL && none.cards.cardsInHand == 0, "nothing to draw or discard");
        BattleContext one = freshBattle();
        give(one, CardId::STRIKE_GREEN);
        play(one, CardId::PREPARED, true);
        check(one.inputState == InputState::PLAYER_NORMAL && one.cards.cardsInHand == 0, "a hand of at most N goes whole");
    }

    // Storm of Steel: the whole hand is discarded (hooks fire), then as many Shivs as the hand held.
    for (bool up : {false, true}) {
        BattleContext bc = freshBattle();
        give(bc, CardId::STRIKE_GREEN, 3);
        give(bc, CardId::TACTICIAN);
        play(bc, CardId::STORM_OF_STEEL, up);
        check(bc.inputState == InputState::PLAYER_NORMAL, "Storm of Steel never opens a screen");
        check(bc.cards.cardsInHand == 4 && count(bc, CardId::SHIV) == 4, "four Shivs for a four-card hand");
        check(bc.cards.hand[0].isUpgraded() == up, "Shiv+ when upgraded");
        check(inDiscard(bc, CardId::STRIKE_GREEN) == 3 && inDiscard(bc, CardId::TACTICIAN) == 1, "hand moved to the discard pile");
        check(bc.player.energy == 3 - 1 + 1, "Tactician refunds 1 on the way out");
        check(bc.player.cardsDiscardedThisTurn == 4, "each card counts as discarded");

        BattleContext empty = freshBattle();
        play(empty, CardId::STORM_OF_STEEL, up);
        check(empty.cards.cardsInHand == 0, "empty hand makes no Shivs");
    }

    // Tools of the Trade: draw then discard at the start of each turn, through the pick screen.
    {
        BattleContext bc = freshBattle();
        play(bc, CardId::TOOLS_OF_THE_TRADE, false);
        check(bc.player.getStatus<PS::TOOLS_OF_THE_TRADE>() == 1 && bc.player.energy == 2, "Tools of the Trade costs 1");
        BattleContext cheap = freshBattle();
        play(cheap, CardId::TOOLS_OF_THE_TRADE, true);
        check(cheap.player.energy == 3, "Tools of the Trade+ costs 0");

        bc = freshBattle();
        fillDraw(bc, CardId::DEFEND_GREEN, 12);
        bc.player.buff<PS::TOOLS_OF_THE_TRADE>(1);
        search::Action(search::ActionType::END_TURN).execute(bc);
        check(picking(bc, CardSelectTask::DISCARD_ONE) && bc.cards.cardsInHand == 6, "turn start: 5 drawn + 1, then pick 1");
        search::Action(search::ActionType::SINGLE_CARD_SELECT, 0).execute(bc);
        check(bc.inputState == InputState::PLAYER_NORMAL && bc.cards.cardsInHand == 5 && bc.player.cardsDiscardedThisTurn == 1,
              "one card discarded at turn start");

        BattleContext two = freshBattle();
        fillDraw(two, CardId::DEFEND_GREEN, 12);
        two.player.buff<PS::TOOLS_OF_THE_TRADE>(2);
        search::Action(search::ActionType::END_TURN).execute(two);
        check(picking(two, CardSelectTask::DISCARD_MANY) && two.cardSelectInfo.pickCount == 2 && two.cards.cardsInHand == 7,
              "two stacks draw 2 and pick 2");
        search::Action(search::ActionType::MULTI_CARD_SELECT, 0b0000011).execute(two);
        check(two.cards.cardsInHand == 5, "two discarded");

        BattleContext tiny = freshBattle();
        tiny.player.buff<PS::TOOLS_OF_THE_TRADE>(1);
        search::Action(search::ActionType::END_TURN).execute(tiny);
        check(tiny.inputState == InputState::PLAYER_NORMAL && tiny.cards.cardsInHand == 0, "nothing to draw, nothing to pick");
    }

    // Well-Laid Plans: a retain screen at the end of the turn, up to N cards, none allowed.
    for (bool up : {false, true}) {
        const int n = up ? 2 : 1;
        BattleContext bc = freshBattle();
        fillDraw(bc, CardId::DEFEND_GREEN, 12);
        play(bc, CardId::WELL_LAID_PLANS, up);
        check(bc.player.getStatus<PS::RETAIN_CARDS>() == n, "Well-Laid Plans stacks");
        give(bc, CardId::NEUTRALIZE);
        give(bc, CardId::STRIKE_GREEN);
        give(bc, CardId::SURVIVOR);
        search::Action(search::ActionType::END_TURN).execute(bc);
        check(picking(bc, CardSelectTask::RETAIN_MANY) && bc.cardSelectInfo.pickCount == n && bc.cardSelectInfo.canPickZero,
              "end of turn opens the retain screen");
        const auto actions = search::Action::enumerateCardSelectActions(bc);
        check(actions.size() == (up ? 1u + 3u + 3u : 1u + 3u), "none plus every subset of size up to N, each once");
        check(search::Action(search::ActionType::MULTI_CARD_SELECT, 0).isValidAction(bc), "retaining nothing is allowed");
        check(!search::Action(search::ActionType::MULTI_CARD_SELECT, 0b111).isValidAction(bc), "more than N is refused");
        search::Action pick(search::ActionType::MULTI_CARD_SELECT, up ? 0b101 : 0b010);
        check(pick.isValidAction(bc), "chosen pick is listed");
        pick.execute(bc);
        check(bc.turn == 1 && bc.inputState == InputState::PLAYER_NORMAL, "next turn begins");
        if (up) {
            check(count(bc, CardId::NEUTRALIZE) == 1 && count(bc, CardId::SURVIVOR) == 1 && count(bc, CardId::STRIKE_GREEN) == 0,
                  "the two picked cards stay");
            check(bc.cards.hand[0].getId() == CardId::NEUTRALIZE
                  && bc.cards.hand[1].getId() == CardId::SURVIVOR, "retained cards come first in the new hand, in click order");
        } else {
            check(count(bc, CardId::STRIKE_GREEN) == 1 && count(bc, CardId::NEUTRALIZE) == 0, "the picked card stays");
        }
        for (int i = 0; i < bc.cards.cardsInHand; ++i) check(!bc.cards.hand[i].retain, "retain flag is cleared");
    }

    // Retaining nothing discards everything; an empty hand or Runic Pyramid-free Equilibrium skips the screen.
    {
        BattleContext bc = freshBattle();
        fillDraw(bc, CardId::DEFEND_GREEN, 12);
        bc.player.buff<PS::RETAIN_CARDS>(1);
        give(bc, CardId::STRIKE_GREEN, 2);
        search::Action(search::ActionType::END_TURN).execute(bc);
        check(picking(bc, CardSelectTask::RETAIN_MANY), "screen opens for a non-empty hand");
        search::Action(search::ActionType::MULTI_CARD_SELECT, 0).execute(bc);
        check(count(bc, CardId::STRIKE_GREEN) == 0 && bc.turn == 1, "nothing retained");

        BattleContext empty = freshBattle();
        empty.player.buff<PS::RETAIN_CARDS>(1);
        search::Action(search::ActionType::END_TURN).execute(empty);
        check(empty.inputState == InputState::PLAYER_NORMAL, "empty hand skips the screen");

        BattleContext eq = freshBattle();
        eq.player.buff<PS::RETAIN_CARDS>(1);
        eq.player.buff<PS::EQUILIBRIUM>(1);
        give(eq, CardId::STRIKE_GREEN, 2);
        search::Action(search::ActionType::END_TURN).execute(eq);
        check(eq.inputState == InputState::PLAYER_NORMAL, "Equilibrium retains everything, so no screen");
    }

    // The search plans through all of these screens and returns legal actions.
    {
        BattleContext bc = freshBattle();
        fillDraw(bc, CardId::DEFEND_GREEN, 10);
        give(bc, CardId::STRIKE_GREEN, 3);
        give(bc, CardId::CONCENTRATE);
        bc.player.buff<PS::RETAIN_CARDS>(1);
        bc.player.buff<PS::TOOLS_OF_THE_TRADE>(1);
        search::BattleScumSearcher2 searcher(bc);
        searcher.search(300);
        auto replay = bc;
        for (auto action : searcher.bestActionSequence) {
            check(action.isValidAction(replay), "search returned an illegal action");
            action.execute(replay);
        }
    }

    std::cout << "silent_multi_select ok\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "FAIL: " << e.what() << "\n";
    return 1;
}
