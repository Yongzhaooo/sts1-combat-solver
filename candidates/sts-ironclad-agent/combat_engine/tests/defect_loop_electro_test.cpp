#include "combat/BattleContext.h"
#include "game/GameContext.h"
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
    battle.init(game, MonsterEncounter::TWO_LOUSE);
    battle.player.orbs.clear();
    battle.player.channelOrb(Orb::LIGHTNING);
    battle.player.buff<PS::ELECTRO>(1);
    battle.player.buff<PS::LOOP>(1);
    battle.player.focus = 0;

    auto &locked = battle.monsters.arr[0];
    auto &other = battle.monsters.arr[1];
    check(battle.monsters.monsterCount == 2 && !locked.isDeadOrEscaped()
          && !other.isDeadOrEscaped(), "expected two living monsters");
    check(!locked.hasStatus<MS::LOCK_ON>() && !other.hasStatus<MS::LOCK_ON>(),
          "neither monster should be locked when Loop triggers");
    const int lockedHp = locked.curHp;
    const int otherHp = other.curHp;
    const int rngCounter = battle.cardRandomRng.counter;

    // Loop triggers immediately, while the previously queued Lock-On is pending.
    battle.addToBot(Actions::DebuffEnemy<MS::LOCK_ON>(0, 2, false));
    battle.player.applyStartOfTurnPowers(battle);
    battle.addToBot({[&](BattleContext &bc) {
        const int lockedDamage = lockedHp - locked.curHp;
        const int otherDamage = otherHp - other.curHp;
        std::cout << "Loop + Electrodynamics: locked=" << lockedDamage << " (expected 4)"
                  << ", other=" << otherDamage << " (expected 3)"
                  << ", cardRandomRng rolls=" << bc.cardRandomRng.counter - rngCounter
                  << " (expected 0)" << std::endl;
        check(locked.hasStatus<MS::LOCK_ON>(), "queued Lock-On should have resolved");
        check(lockedDamage == 4 && otherDamage == 3,
              "Lightning should read Lock-On at execution and hit both monsters before the next action");
        check(bc.cardRandomRng.counter == rngCounter, "Electrodynamics should not roll a target");
    }});

    battle.setState(InputState::EXECUTING_ACTIONS);
    battle.executeActions();
    return 0;
}
