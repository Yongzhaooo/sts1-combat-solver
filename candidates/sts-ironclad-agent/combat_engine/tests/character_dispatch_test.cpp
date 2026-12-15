#include "combat/BattleContext.h"
#include "combat/CharacterCards.h"
#include "game/GameContext.h"
#include "sim/search/Action.h"
#include <iostream>
#include <stdexcept>
#include <string>

using namespace sts;
static void check(bool value, const char *why) {
    if (!value) throw std::runtime_error(why);
}

static void run() {
    // A status has no playable card effect. Exercise the guard directly, outside
    // normal status handling, now that all playable cards have implementations.
    BattleContext unknown;
    unknown.curCardQueueItem.card = CardInstance(CardId::BURN);
    bool reported = false;
    try {
        useCardEffect(unknown);
    } catch (const std::runtime_error &e) {
        reported = std::string(e.what()).find("unimplemented card") != std::string::npos;
    }
    check(reported, "a missing effect must never be silently skipped");

    struct Case { CharacterClass cc; CardId card; };
    const Case implemented[] = {
        {CharacterClass::IRONCLAD, CardId::BASH},
        {CharacterClass::IRONCLAD, CardId::PIERCING_WAIL},
        {CharacterClass::DEFECT, CardId::RUPTURE},
        {CharacterClass::SILENT, CardId::STRIKE_PURPLE},
        {CharacterClass::WATCHER, CardId::SHIV},
        {CharacterClass::IRONCLAD, CardId::MIRACLE},
        {CharacterClass::SILENT, CardId::WRAITH_FORM},
        {CharacterClass::WATCHER, CardId::VAULT},
        {CharacterClass::SILENT, CardId::PREPARED},         // skill, draws then opens a discard screen
        {CharacterClass::SILENT, CardId::WELL_LAID_PLANS},  // power, retains through the end-of-turn screen
        {CharacterClass::SILENT, CardId::NIGHTMARE},        // skill, Night Terror picks a card through its own screen
        {CharacterClass::DEFECT, CardId::BALL_LIGHTNING},   // attack
        {CharacterClass::DEFECT, CardId::ZAP},              // skill
        {CharacterClass::DEFECT, CardId::DEFRAGMENT},       // power
        {CharacterClass::WATCHER, CardId::CRUSH_JOINTS},    // attack
        {CharacterClass::WATCHER, CardId::SANCTITY},        // skill
        {CharacterClass::WATCHER, CardId::DEVA_FORM},       // power
    };
    for (const auto &c : implemented) {
        GameContext game(c.cc, 123, 20);
        game.regainControlAction = [](GameContext&) {};
        BattleContext battle;
        battle.init(game, MonsterEncounter::CULTIST);
        battle.cards = CardManager{};
        battle.player.energy = 100;
        battle.cards.createTempCardInHand(CardInstance(c.card));
        search::Action action(search::ActionType::CARD, 0, 0);
        check(action.isValidAction(battle), "card is not playable");
        action.execute(battle);
        if (c.card == CardId::PIERCING_WAIL) {
            check(battle.monsters.arr[0].getStatus<MS::STRENGTH>() == -6, "Piercing Wail strength");
            check(battle.monsters.arr[0].getStatus<MS::SHACKLED>() == 6, "Piercing Wail restoration");
        }
    }
    std::cout << "four classes, foreign cards, generated cards and missing effects checked\n";
}

int main() {
    try {
        run();
    } catch (const std::exception &error) {
        std::cerr << "character_dispatch: " << error.what() << '\n';
        return 1;
    }
}
