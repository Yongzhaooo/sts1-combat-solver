#include "combat/BattleContext.h"
#include "game/GameContext.h"
#include "sim/search/Action.h"
#include <iostream>
#include <stdexcept>

using namespace sts;

static bool checkDraw(const char *step, BattleContext &battle, search::Action action, int expectedDraw,
                      bool expectedStatus) {
    if (!action.isValidAction(battle)) {
        throw std::runtime_error(std::string(step) + ": action is not legal");
    }
    const int drawPileBefore = static_cast<int>(battle.cards.drawPile.size());
    const int nextTurn = battle.turn + 1;
    action.execute(battle);

    const int drawn = drawPileBefore - static_cast<int>(battle.cards.drawPile.size());
    const int drawPerTurn = battle.player.cardDrawPerTurn;
    const bool hasStatus = battle.player.hasStatus<PS::DRAW_REDUCTION>();
    const bool justApplied = battle.player.wasJustApplied<PS::DRAW_REDUCTION>();
    std::cout << step << ": drew=" << drawn << ", hand=" << battle.cards.cardsInHand
              << ", cardDrawPerTurn=" << drawPerTurn << ", Draw Reduction=" << hasStatus
              << ", justApplied=" << justApplied << '\n';

    if (battle.turn != nextTurn || drawn != expectedDraw || battle.cards.cardsInHand != expectedDraw
        || drawPerTurn != expectedDraw || hasStatus != expectedStatus || justApplied) {
        std::cerr << step << ": expected turn=" << nextTurn << ", drew=" << expectedDraw
                  << ", hand=" << expectedDraw << ", cardDrawPerTurn=" << expectedDraw
                  << ", Draw Reduction=" << expectedStatus << ", justApplied=0\n";
        return false;
    }
    return true;
}

static bool checkHeadSlam(bool playVault) {
    GameContext game(CharacterClass::WATCHER, 123, 20);
    game.relics = RelicContainer{};
    BattleContext battle;
    battle.init(game, MonsterEncounter::TIME_EATER);
    battle.cards = CardManager{};
    auto &timeEater = battle.monsters.arr[0];
    timeEater.moveHistory[0] = MMID::TIME_EATER_HEAD_SLAM;
    // Leave enough cards for every draw without shuffling or hitting the hand cap.
    for (int i = 0; i < 16; ++i) {
        battle.cards.drawPile.push_back(CardInstance(CardId::DEFEND_PURPLE));
    }
    if (playVault) {
        battle.cards.drawPile.push_back(CardInstance(CardId::VAULT, true));
    }

    const search::Action endTurn(search::ActionType::END_TURN);
    const bool applied = checkDraw(playVault ? "Vault path after Head Slam" : "Normal path after Head Slam",
                                   battle, endTurn, 4, true);
    // Choose a follow-up that cannot reapply Draw Reduction while testing expiry.
    timeEater.moveHistory[0] = MMID::TIME_EATER_RIPPLE;
    if (!playVault) {
        const bool expired = checkDraw("Normal path after the next round", battle, endTurn, 5, false);
        return applied && expired;
    }

    if (battle.cards.hand[0].id != CardId::VAULT) {
        throw std::runtime_error("expected Vault in the first hand slot");
    }
    const search::Action vault(search::ActionType::CARD, 0, 0);
    const bool extraTurn = checkDraw("Vault extra turn", battle, vault, 4, true);
    const bool expired = checkDraw("Vault path after the next round", battle, endTurn, 5, false);
    return applied && extraTurn && expired;
}

int main() {
    const bool normal = checkHeadSlam(false);
    const bool vault = checkHeadSlam(true);
    return normal && vault ? 0 : 1;
}
