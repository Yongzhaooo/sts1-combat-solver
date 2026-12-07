#include "combat/BattleContext.h"
#include "game/GameContext.h"
#include "sim/search/Action.h"
#include <iostream>
#include <stdexcept>

using namespace sts;
static void check(bool value, const char *why) {
    if (!value) throw std::runtime_error(why);
}

namespace {
    BattleContext freshBattle(std::initializer_list<RelicId> relics) {
        GameContext game(CharacterClass::SILENT, 123, 20);
        game.relics = RelicContainer{};
        for (RelicId r : relics) game.relics.add({r, 0});
        game.regainControlAction = [](GameContext&) {};
        BattleContext battle;
        battle.init(game, MonsterEncounter::CULTIST);
        battle.cards = CardManager{};
        battle.player.energy = 3;
        battle.monsters.arr[0].curHp = battle.monsters.arr[0].maxHp = 3000;
        battle.setState(InputState::PLAYER_NORMAL);
        return battle;
    }

    void play(BattleContext &bc, CardId id, bool upgraded = false) {
        bc.cards.createTempCardInHand(CardInstance(id, upgraded));
        search::Action action(search::ActionType::CARD, bc.cards.cardsInHand - 1, 0);
        check(action.isValidAction(bc), "card should be playable");
        action.execute(bc);
    }

    void pick(BattleContext &bc, int idx) {
        search::Action action(search::ActionType::SINGLE_CARD_SELECT, idx);
        check(action.isValidAction(bc), "pick should be valid");
        action.execute(bc);
    }

    void endTurn(BattleContext &bc) {
        search::Action end(search::ActionType::END_TURN, 0, 0);
        check(end.isValidAction(bc), "end turn should be legal");
        end.execute(bc);
    }

    void fillDraw(BattleContext &bc, CardId id, int n) {
        for (int i = 0; i < n; ++i) bc.cards.createTempCardInDrawPile(0, CardInstance(id));
    }

    void addHand(BattleContext &bc, CardId id, int n = 1, bool upgraded = false) {
        for (int i = 0; i < n; ++i) bc.cards.createTempCardInHand(CardInstance(id, upgraded));
    }

    int countInHand(const BattleContext &bc, CardId id) {
        int n = 0;
        for (int i = 0; i < bc.cards.cardsInHand; ++i) n += bc.cards.hand[i].getId() == id;
        return n;
    }
}

// Silent M1d: Tingsha, Tough Bandages, Hovering Kite (AbstractRelic.onManualDiscard, called by
// GameActionManager.incrementDiscard(false)) and Night Terror (NightmareAction, NightmarePower).
int main() try {
    // Tingsha: 3 damage to a random enemy per manual discard, from cardRandomRng.
    {
        BattleContext bc = freshBattle({RelicId::TINGSHA});
        addHand(bc, CardId::STRIKE_GREEN);
        addHand(bc, CardId::DEFEND_GREEN);
        const int rng = bc.cardRandomRng.counter;
        play(bc, CardId::SURVIVOR);
        pick(bc, 0);
        check(bc.monsters.arr[0].curHp == 3000 - 3, "Tingsha deals 3 for the discard");
        check(bc.cardRandomRng.counter == rng + 1, "Tingsha rolls cardRandomRng once");
        check(bc.player.block == 8, "Tingsha does not add block");
    }
    // Tough Bandages: 3 block per manual discard (Dexterity does not apply, GainBlockAction).
    {
        BattleContext bc = freshBattle({RelicId::TOUGH_BANDAGES});
        bc.player.buff<PS::DEXTERITY>(2);
        addHand(bc, CardId::STRIKE_GREEN);
        addHand(bc, CardId::DEFEND_GREEN);
        play(bc, CardId::SURVIVOR);
        pick(bc, 0);
        check(bc.player.block == 10 + 3, "Survivor block with Dexterity plus 3 for the discard");
    }
    // A one-card hand discards without a screen and still counts; an empty hand does not.
    {
        BattleContext bc = freshBattle({RelicId::TINGSHA, RelicId::TOUGH_BANDAGES});
        addHand(bc, CardId::STRIKE_GREEN);
        play(bc, CardId::SURVIVOR);
        check(bc.monsters.arr[0].curHp == 3000 - 3 && bc.player.block == 8 + 3, "one-card hand discard triggers both");
        play(bc, CardId::SURVIVOR);
        check(bc.monsters.arr[0].curHp == 3000 - 3 && bc.player.block == 16 + 3, "empty hand discards nothing");
    }
    // Hovering Kite: 1 energy for the first manual discard of a turn only.
    {
        BattleContext bc = freshBattle({RelicId::HOVERING_KITE});
        fillDraw(bc, CardId::DEFEND_GREEN, 4);
        addHand(bc, CardId::STRIKE_GREEN, 4);
        play(bc, CardId::SURVIVOR);
        pick(bc, 0);
        check(bc.player.energy == 3, "first discard refunds the energy Survivor cost");
        play(bc, CardId::SURVIVOR);
        pick(bc, 0);
        check(bc.player.energy == 2, "second discard in the same turn gives nothing");
        fillDraw(bc, CardId::DEFEND_GREEN, 10);
        endTurn(bc);
        check(bc.player.energy == 3 && !bc.player.hoveringKiteTriggered, "next turn starts with the kite ready");
        play(bc, CardId::SURVIVOR);
        pick(bc, 0);
        check(bc.player.energy == 3, "kite fires again on the next turn");
    }
    // End-of-turn discards are not manual discards.
    {
        BattleContext bc = freshBattle({RelicId::TINGSHA, RelicId::HOVERING_KITE, RelicId::TOUGH_BANDAGES});
        fillDraw(bc, CardId::DEFEND_GREEN, 10);
        addHand(bc, CardId::STRIKE_GREEN, 3);
        endTurn(bc);
        check(bc.monsters.arr[0].curHp == 3000 && !bc.player.hoveringKiteTriggered && bc.player.energy == 3,
              "end-of-turn discard fires no relic");
    }

    // Night Terror: choose a hand card, three copies arrive next turn, the power goes away.
    for (bool up : {false, true}) {
        BattleContext bc = freshBattle({});
        addHand(bc, CardId::STRIKE_GREEN, 1, true);
        addHand(bc, CardId::DEFEND_GREEN);
        play(bc, CardId::NIGHTMARE, up);
        check(bc.player.energy == (up ? 1 : 0), "Night Terror costs 3 (2 upgraded)");
        check(bc.inputState == InputState::CARD_SELECT && bc.cardSelectInfo.cardSelectTask == CardSelectTask::NIGHTMARE,
              "two or more hand cards open the select screen");
        check(!bc.player.hasStatus<PS::NIGHTMARE>(), "no power before the pick");
        search::Action bad(search::ActionType::SINGLE_CARD_SELECT, 2);
        check(!bad.isValidAction(bc), "outside the hand is invalid");
        pick(bc, 0);
        check(bc.inputState == InputState::PLAYER_NORMAL, "screen closes");
        check(bc.player.getStatus<PS::NIGHTMARE>() == 3, "power amount is 3");
        check(bc.cards.cardsInHand == 2 && bc.cards.hand[1].getId() == CardId::STRIKE_GREEN
              && bc.cards.hand[0].getId() == CardId::DEFEND_GREEN, "the picked card returns to the end of the hand");
        check(bc.cards.exhaustPile.size() == 1, "Night Terror exhausts");
        fillDraw(bc, CardId::DEFEND_GREEN, 10);
        endTurn(bc);
        check(!bc.player.hasStatus<PS::NIGHTMARE>(), "the power removes itself");
        check(countInHand(bc, CardId::STRIKE_GREEN) == 3, "three copies of the chosen card");
        for (int i = 0; i < bc.cards.cardsInHand; ++i)
            if (bc.cards.hand[i].getId() == CardId::STRIKE_GREEN) check(bc.cards.hand[i].isUpgraded(), "copies keep the upgrade");
        check(bc.cards.cardsInHand == 8, "five draws plus three copies");
    }
    // One-card hand: no screen; empty hand: nothing.
    {
        BattleContext bc = freshBattle({});
        addHand(bc, CardId::DEFEND_GREEN);
        play(bc, CardId::NIGHTMARE);
        check(bc.inputState == InputState::PLAYER_NORMAL && bc.player.getStatus<PS::NIGHTMARE>() == 3,
              "a one-card hand copies it without a screen");
        bc = freshBattle({});
        play(bc, CardId::NIGHTMARE);
        check(!bc.player.hasStatus<PS::NIGHTMARE>(), "an empty hand does nothing");
    }
    // A second Night Terror stacks the amount and keeps the first card.
    {
        BattleContext bc = freshBattle({});
        bc.player.energy = 9;
        addHand(bc, CardId::STRIKE_GREEN, 2);
        addHand(bc, CardId::DEFEND_GREEN);
        play(bc, CardId::NIGHTMARE);
        pick(bc, 2);
        play(bc, CardId::NIGHTMARE);
        pick(bc, 0);
        check(bc.player.getStatus<PS::NIGHTMARE>() == 6, "amounts stack");
        fillDraw(bc, CardId::SLICE, 10);
        endTurn(bc);
        // The power acts before the draw (atStartOfTurn), so all six copies land and four draws fit under the 10-card hand limit.
        check(countInHand(bc, CardId::DEFEND_GREEN) == 6 && countInHand(bc, CardId::STRIKE_GREEN) == 0,
              "the first chosen card is the one copied");
    }
    // A snapshot of the power without its card (an old capture) copies nothing and does not crash.
    {
        BattleContext bc = freshBattle({});
        bc.player.buff<PS::NIGHTMARE>(3);
        fillDraw(bc, CardId::DEFEND_GREEN, 10);
        endTurn(bc);
        check(!bc.player.hasStatus<PS::NIGHTMARE>() && bc.cards.cardsInHand == 5, "a card-less power copies nothing");
    }
    std::cout << "PASS: silent relics and Night Terror" << std::endl;
    return 0;
} catch (const std::exception &e) {
    std::cerr << "FAIL: " << e.what() << std::endl;
    return 1;
}
