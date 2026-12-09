#include "combat/BattleContext.h"
#include "game/GameContext.h"
#include "sim/search/Action.h"
#include <iostream>
#include <stdexcept>

using namespace sts;

// Expected draws follow DrawReductionPower and GameActionManager.getNextAction: atEndOfRound runs only when the
// monster turn was not skipped, and the start-of-turn DrawCardAction takes gameHandSize before the queued
// ReducePowerAction restores it, so the turn on which the power expires still draws one card fewer.
static bool step(const char *name, BattleContext &battle, search::Action action, int drew, int perTurn, bool status) {
    if (!action.isValidAction(battle)) throw std::runtime_error(std::string(name) + ": action is not legal");
    const int before = static_cast<int>(battle.cards.drawPile.size());
    const int nextTurn = battle.turn + 1;
    action.execute(battle);
    const int actual = before - static_cast<int>(battle.cards.drawPile.size());
    const bool has = battle.player.hasStatus<PS::DRAW_REDUCTION>();
    std::cout << name << ": drew=" << actual << " hand=" << battle.cards.cardsInHand << " cardDrawPerTurn="
              << static_cast<int>(battle.player.cardDrawPerTurn) << " Draw Reduction=" << has << '\n';
    if (battle.turn != nextTurn || actual != drew || battle.cards.cardsInHand != drew
        || battle.player.cardDrawPerTurn != perTurn || has != status
        || battle.player.wasJustApplied<PS::DRAW_REDUCTION>()) {
        std::cerr << name << ": expected drew=" << drew << " cardDrawPerTurn=" << perTurn
                  << " Draw Reduction=" << status << '\n';
        return false;
    }
    return true;
}

static bool headSlam(bool playVault) {
    GameContext game(CharacterClass::WATCHER, 123, 20);
    game.relics = RelicContainer{};
    BattleContext battle;
    battle.init(game, MonsterEncounter::TIME_EATER);
    battle.cards = CardManager{};
    battle.player.curHp = battle.player.maxHp = 999; // survive every Time Eater turn below
    auto &timeEater = battle.monsters.arr[0];
    timeEater.moveHistory[0] = MMID::TIME_EATER_HEAD_SLAM;
    // Enough cards for every draw without a shuffle or the hand cap.
    for (int i = 0; i < 24; ++i) battle.cards.drawPile.push_back(CardInstance(CardId::DEFEND_PURPLE));
    if (playVault) battle.cards.drawPile.push_back(CardInstance(CardId::VAULT, true));

    const search::Action endTurn(search::ActionType::END_TURN);
    bool ok = step("after Head Slam", battle, endTurn, 4, 4, true);
    timeEater.moveHistory[0] = MMID::TIME_EATER_RIPPLE; // cannot reapply Draw Reduction
    if (playVault) {
        if (battle.cards.hand[0].id != CardId::VAULT) throw std::runtime_error("expected Vault in the first hand slot");
        ok &= step("Vault extra turn keeps it", battle, search::Action(search::ActionType::CARD, 0, 0), 4, 4, true);
    }
    ok &= step("expiring round", battle, endTurn, 4, 5, false);
    ok &= step("restored", battle, endTurn, 5, 5, false);
    return ok;
}

int main() {
    const bool normal = headSlam(false);
    const bool vault = headSlam(true);
    return normal && vault ? 0 : 1;
}
