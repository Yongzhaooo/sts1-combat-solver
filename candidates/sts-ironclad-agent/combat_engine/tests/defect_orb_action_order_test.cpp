#include "combat/BattleContext.h"
#include "game/GameContext.h"
#include <iostream>
#include <stdexcept>

using namespace sts;

static void check(bool value, const char *why) {
    if (!value) throw std::runtime_error(why);
}

static BattleContext freshDefect(MonsterEncounter encounter, RelicId firstRelic = RelicId::INVALID) {
    GameContext game(CharacterClass::DEFECT, 123, 0);
    game.regainControlAction = [](GameContext&) {};
    if (firstRelic != RelicId::INVALID) game.relics.add(RelicInstance{firstRelic, 0});
    BattleContext battle;
    battle.init(game, encounter);
    battle.cards = CardManager{};
    battle.actionQueue.clear();
    return battle;
}

static void drain(BattleContext &battle) {
    battle.setState(InputState::EXECUTING_ACTIONS);
    for (int i = 0; i < 64 && !battle.actionQueue.isEmpty(); ++i) {
        battle.actionQueue.executeFront(battle);
    }
    check(battle.actionQueue.isEmpty(), "test fixture left actions queued");
}

static void startOfTurnPlasmaPrecedesDraw() {
    BattleContext battle = freshDefect(MonsterEncounter::CULTIST);
    battle.player.orbs.clear();
    battle.player.channelOrb(Orb::FUSION);
    battle.player.energy = 0;

    battle.afterMonsterTurns();
    check(battle.player.energy == battle.player.energyPerTurn,
          "recharge should happen before the start-of-turn queue runs");
    check(!battle.actionQueue.isEmpty(), "start of turn should queue an action");

    battle.actionQueue.executeFront(battle);
    check(battle.player.energy == battle.player.energyPerTurn + 1,
          "Plasma energy must resolve before DrawCards");
}

static void cablesSecondPassivePrecedesDeathHooks() {
    BattleContext battle = freshDefect(MonsterEncounter::TWO_LOUSE, RelicId::THE_SPECIMEN);
    battle.player.setHasRelic<R::GOLD_PLATED_CABLES>(true);
    battle.player.orbs.clear();
    battle.player.channelOrb(Orb::LIGHTNING);

    // Predict the first target without consuming the live RNG, then make that
    // target the poisoned one-hit kill. The second live target also dies to the
    // Cables repeat, which exposes whether The Specimen runs before or after it.
    auto preview = battle.cardRandomRng;
    const int firstTarget = battle.monsters.getRandomMonsterIdx(preview, true);
    check(firstTarget >= 0 && firstTarget < 2, "two-louse fixture should have two targets");
    const int secondTarget = 1 - firstTarget;
    battle.monsters.arr[firstTarget].curHp = 1;
    battle.monsters.arr[firstTarget].addDebuff<MS::POISON>(3, false);
    battle.monsters.arr[secondTarget].curHp = 1;

    Actions::TriggerEndOfTurnOrbsAction().actFunc(battle);
    drain(battle);

    check(battle.outcome == Outcome::PLAYER_VICTORY,
          "the two one-hit louse targets should both be defeated");
    check(battle.monsters.arr[secondTarget].getStatus<MS::POISON>() == 0,
          "Cables repeat must queue before the dead monster's The Specimen hook");
}

int main() {
    try {
        startOfTurnPlasmaPrecedesDraw();
        cablesSecondPassivePrecedesDeathHooks();
        std::cout << "Defect orb action ordering holds\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAILED: " << e.what() << '\n';
        return 1;
    }
}
