// Shared by the Watcher attack card tests: the quiet WatcherBattle on a chosen encounter, and small helpers.
// Expected numbers in the tests come from the Java card classes, never from the engine's output.
#pragma once
#include "watcher_battle.h"

struct AttackBattle : WatcherBattle {
    explicit AttackBattle(MonsterEncounter encounter = MonsterEncounter::CULTIST) {
        battle.init(game, encounter);
        battle.cards = CardManager{};
        for (int i = 0; i < battle.monsters.monsterCount; ++i) {
            battle.monsters.arr[i].curHp = battle.monsters.arr[i].maxHp = 3000;
        }
        drain();
        battle.player.energy = 10;
    }

    int hp(int idx = 0) const { return battle.monsters.arr[idx].curHp; }

    // Plays the card at the first hand slot against monster `target`; returns the damage it did to that monster.
    int hitAt(CardId card, bool upgraded, int target) {
        battle.cards.createTempCardInHand(CardInstance(card, upgraded));
        search::Action action(search::ActionType::CARD, 0, target);
        check(action.isValidAction(battle), "card is not playable");
        const int before = hp(target);
        action.execute(battle);
        return before - hp(target);
    }

    // Plays a card and expects it not to be playable.
    bool playable(CardId card, bool upgraded = false) {
        battle.cards.createTempCardInHand(CardInstance(card, upgraded));
        const int slot = battle.cards.cardsInHand - 1;
        return search::Action(search::ActionType::CARD, slot, 0).isValidAction(battle);
    }

    bool handHas(CardId id) const {
        for (int i = 0; i < battle.cards.cardsInHand; ++i) if (battle.cards.hand[i].getId() == id) return true;
        return false;
    }
    template <class Pile> static bool inPile(const Pile &pile, CardId id) {
        for (const auto &c : pile) if (c.getId() == id) return true;
        return false;
    }
    void endTurn() { search::Action(search::ActionType::END_TURN).execute(battle); }
    void pick(int mask) {
        const search::Action action(search::ActionType::MULTI_CARD_SELECT, mask);
        check(action.isValidAction(battle), "the scry pick must be legal");
        action.execute(battle);
    }
};
