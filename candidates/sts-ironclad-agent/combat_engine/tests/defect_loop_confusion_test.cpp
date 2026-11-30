#include "combat/BattleContext.h"
#include "game/GameContext.h"
#include "sim/search/Action.h"
#include <iostream>
#include <stdexcept>

using namespace sts;

static void check(bool value, const char *why) {
    if (!value) throw std::runtime_error(why);
}

int main() {
    GameContext game(CharacterClass::DEFECT, 123, 0);
    game.regainControlAction = [](GameContext &) {};
    BattleContext battle;
    battle.init(game, MonsterEncounter::CULTIST);
    battle.cards = CardManager{};
    battle.cards.drawPile.push_back(CardInstance(CardId::STRIKE_BLUE));
    battle.setState(InputState::PLAYER_NORMAL);
    battle.player.orbs.clear();
    battle.player.channelOrb(Orb::LIGHTNING);
    battle.player.buff<PS::LOOP>(2);
    battle.player.debuff<PS::CONFUSED>(1);
    battle.cardRandomRng = Random(2);

    // One end-of-turn Lightning and both Loop hits roll a target before
    // Confusion rolls the drawn card's cost. Cultist is the only target.
    Random expected = battle.cardRandomRng;
    expected.random(0);
    const int costWithoutLoopRolls = Random(expected).random(3);
    expected.random(0);
    expected.random(0);
    const int expectedCost = expected.random(3);
    check(expectedCost != costWithoutLoopRolls, "seed must distinguish the two roll orders");

    search::Action end(search::ActionType::END_TURN, 0, 0);
    check(end.isValidAction(battle), "end turn should be legal");
    end.execute(battle);

    check(battle.cards.cardsInHand == 1, "next turn should draw one card");
    const int actualCost = battle.cards.hand[0].cost;
    std::cout << "Confusion cost: expected=" << expectedCost << " actual=" << actualCost
              << " cardRandomRng counter=" << battle.cardRandomRng.counter << std::endl;
    check(battle.cardRandomRng.counter == expected.counter, "should roll three targets and one cost");
    check(actualCost == expectedCost, "Loop's Lightning must roll both targets before Confusion");
    return 0;
}
