#include "combat/BattleContext.h"
#include "game/GameContext.h"
#include "sim/search/Action.h"
#include <iostream>
#include <stdexcept>

using namespace sts;

static void check(bool value, const char *why) {
    if (!value) throw std::runtime_error(why);
}

static BattleContext fresh() {
    GameContext game(CharacterClass::DEFECT, 123, 0);
    game.regainControlAction = [](GameContext &) {};
    BattleContext battle;
    battle.init(game, MonsterEncounter::CULTIST);
    battle.cards = CardManager{};
    battle.setState(InputState::PLAYER_NORMAL);
    return battle;
}

static void playCard(BattleContext &battle, CardId id) {
    battle.cards.createTempCardInHand(CardInstance(id));
    search::Action play(search::ActionType::CARD, battle.cards.cardsInHand - 1, 0);
    check(play.isValidAction(battle), "test card should be playable");
    play.execute(battle);
}

static void checkCost(const CardInstance &card, int expected, const char *path) {
    check(card.getId() == CardId::FORCE_FIELD, "the generated card should be Force Field");
    std::cout << path << ": Force Field cost expected=" << expected
              << " actual=" << static_cast<int>(card.cost) << '\n';
    check(card.cost == expected, "Force Field should cost 4 minus the Powers played this combat, floored at 0");
}

int main() {
    try {
        {
            auto battle = fresh();
            playCard(battle, CardId::BIASED_COGNITION);
            battle.chooseCodexCard(CardId::FORCE_FIELD);
            check(battle.cards.drawPile.size() == 1, "Codex should shuffle the generated card into the draw pile");
            checkCost(battle.cards.drawPile.back(), 3, "Codex after one Power");
        }
        {
            auto battle = fresh();
            playCard(battle, CardId::DEFRAGMENT);
            playCard(battle, CardId::CAPACITOR);
            battle.cardSelectInfo.discovery_CopyCount() = 1;
            battle.chooseDiscoveryCard(CardId::FORCE_FIELD);
            check(battle.cards.cardsInHand == 1, "Discovery should put the generated card in hand");
            checkCost(battle.cards.hand[0], 2, "Discovery after two Powers");
            check(battle.cards.hand[0].costForTurn == 0, "Discovery should still make the card free this turn");
        }
        {
            auto battle = fresh();
            playCard(battle, CardId::DEFEND_BLUE);
            battle.chooseCodexCard(CardId::FORCE_FIELD);
            check(battle.cards.drawPile.size() == 1, "Codex should shuffle the generated card into the draw pile");
            checkCost(battle.cards.drawPile.back(), 4, "Codex after a Skill and no Powers");
        }
        {
            auto battle = fresh();
            battle.player.energy = 5;
            for (int i = 0; i < 5; ++i) playCard(battle, CardId::DEFRAGMENT);
            check(battle.player.powersPlayedThisCombat == 5, "all five Powers should count");
            battle.chooseCodexCard(CardId::FORCE_FIELD);
            check(battle.cards.drawPile.size() == 1, "Codex should shuffle the generated card into the draw pile");
            const auto &card = battle.cards.drawPile.back();
            checkCost(card, 0, "Codex after five Powers");
            std::cout << "Codex after five Powers: Force Field costForTurn expected=0 actual="
                      << static_cast<int>(card.costForTurn) << '\n';
            check(card.costForTurn == 0, "Force Field's turn cost should also be floored at 0");
        }
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
