#include "combat/BattleContext.h"
#include "game/GameContext.h"
#include "sim/search/Action.h"
#include <iostream>
#include <stdexcept>

using namespace sts;

// AbstractPlayer.applyStartOfTurnPostDrawRelics walks the relic list, so Warped Tongs obtained before Pocketwatch
// upgrades a card from the normal draw only. The normal draw here cannot be upgraded; Pocketwatch draws Defends.
static int upgradedDefends(bool tongsFirst) {
    GameContext game(CharacterClass::IRONCLAD, 123, 20);
    game.relics = RelicContainer{};
    game.relics.add({tongsFirst ? RelicId::WARPED_TONGS : RelicId::POCKETWATCH, -1});
    game.relics.add({tongsFirst ? RelicId::POCKETWATCH : RelicId::WARPED_TONGS, -1});
    BattleContext battle;
    battle.init(game, MonsterEncounter::CULTIST);
    battle.cards = CardManager{};
    for (int i = 0; i < 3; ++i) battle.cards.drawPile.push_back(CardInstance(CardId::DEFEND_RED));
    for (int i = 0; i < 5; ++i) battle.cards.drawPile.push_back(CardInstance(CardId::STRIKE_RED, true));
    search::Action(search::ActionType::END_TURN).execute(battle);
    if (battle.cards.cardsInHand != 8) throw std::runtime_error("expected the normal draw plus Pocketwatch's three");
    int count = 0;
    for (int i = 0; i < battle.cards.cardsInHand; ++i) {
        const auto &c = battle.cards.hand[i];
        if (c.id == CardId::DEFEND_RED && c.isUpgraded()) ++count;
    }
    std::cout << (tongsFirst ? "Tongs first" : "Pocketwatch first") << ": upgraded Defends=" << count << '\n';
    return count;
}

int main() {
    const bool tongsFirst = upgradedDefends(true) == 0;
    const bool watchFirst = upgradedDefends(false) == 1;
    return tongsFirst && watchFirst ? 0 : 1;
}
