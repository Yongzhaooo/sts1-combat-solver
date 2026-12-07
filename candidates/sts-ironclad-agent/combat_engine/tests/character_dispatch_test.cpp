#include "combat/BattleContext.h"
#include "game/GameContext.h"
#include "sim/search/Action.h"
#include <iostream>
#include <stdexcept>
#include <string>

using namespace sts;
static void check(bool value, const char *why) {
    if (!value) throw std::runtime_error(why);
}

// Two things must hold at the per-character dispatch. A card the engine sources do not implement must be
// declined and reported by the shared switch, never skipped silently. A card that is implemented must run
// without that report. All four characters are implemented in full, so the first group holds Piercing
// Wail, which only overlay/build_native.py injects into the shared switch (the manifest counts it
// as implemented); this unit-test build has no injection, so it still reaches the report. No attack or
// power is left in that state, so those types are covered by the second group only.
static void run() {
    struct Case { CharacterClass cc; CardId card; };
    const Case unimplemented[] = {
        {CharacterClass::SILENT, CardId::PIERCING_WAIL},    // skill, injected by build_native.py
    };
    const Case implemented[] = {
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
    for (const auto &c : unimplemented) {
        GameContext game(c.cc, 123, 20);
        game.regainControlAction = [](GameContext&) {};
        BattleContext battle;
        battle.init(game, MonsterEncounter::CULTIST);
        battle.cards = CardManager{};
        battle.player.energy = 100;
        battle.cards.createTempCardInHand(CardInstance(c.card));
        search::Action action(search::ActionType::CARD, 0, 0);
        check(action.isValidAction(battle), "card is not playable");
        bool reported = false;
        try {
            action.execute(battle);
        } catch (const std::runtime_error &error) {
            reported = std::string(error.what()).find("unimplemented card") != std::string::npos;
        }
        check(reported, "an unimplemented card did not report an error");
    }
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
        bool reported = false;
        try {
            action.execute(battle);
        } catch (const std::runtime_error &error) {
            reported = std::string(error.what()).find("unimplemented card") != std::string::npos;
        }
        check(!reported, "an implemented card was reported as unimplemented");
    }
    std::cout << "cards the engine does not implement are still reported; implemented Silent, Defect and Watcher cards run\n";
}

int main() {
    try {
        run();
    } catch (const std::exception &error) {
        std::cerr << "character_dispatch: " << error.what() << '\n';
        return 1;
    }
}
