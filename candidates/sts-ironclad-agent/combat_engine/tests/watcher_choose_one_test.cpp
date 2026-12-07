// W-mech2: the choose-one screen (Java ChooseOneAction -> CardRewardScreen.chooseOneOpen) shared by Stance Potion
// (Wrath or Calm) and Wish (Become Almighty, Fame and Fortune or Live Forever). One CardSelectTask::CHOOSE_ONE, one
// single-select action per option; the chosen option's onChoseThisOption actions run after the card that opened it.
#include "watcher_battle.h"
#include "sim/search/BattleScumSearcher2.h"
#include <iostream>

using namespace sts;

static void drink(WatcherBattle &b) {
    b.battle.potions[0] = Potion::STANCE_POTION;
    b.battle.potionCount = 1;
    search::Action potion(search::ActionType::POTION, 0, 0);
    check(potion.isValidAction(b.battle), "Stance Potion is drinkable");
    potion.execute(b.battle);
}

static void pick(WatcherBattle &b, int idx) {
    const search::Action action(search::ActionType::SINGLE_CARD_SELECT, idx);
    check(action.isValidAction(b.battle), "the option is a legal action");
    action.execute(b.battle);
}

static bool exhausted(const WatcherBattle &b, CardId id) {
    for (const auto &c : b.battle.cards.exhaustPile) if (c.getId() == id) return true;
    return false;
}

static void enter(WatcherBattle &b, Stance stance) {
    b.battle.addToBot(Actions::ChangeStance(stance));
    b.drain();
}

WATCHER_TEST_MAIN

int run() {
    check(getEnergyCost(CardId::WISH, false) == 3 && getEnergyCost(CardId::WISH, true) == 3, "Wish costs 3 at both levels");
    check(doesCardExhaust(CardId::WISH, false) && doesCardExhaust(CardId::WISH, true), "Wish exhausts");

    {   // Stance Potion opens a two-option choose-one.
        WatcherBattle b;
        drink(b);
        check(b.battle.inputState == InputState::CARD_SELECT && b.battle.cardSelectInfo.cardSelectTask == CardSelectTask::CHOOSE_ONE,
              "the potion opens the choose-one screen");
        const auto edges = search::Action::enumerateCardSelectActions(b.battle);
        check(edges.size() == 2, "Wrath and Calm are the two options");
        check(!search::Action(search::ActionType::SINGLE_CARD_SELECT, 2).isValidAction(b.battle), "there is no third option");
        pick(b, 0);
        check(b.battle.inputState == InputState::PLAYER_NORMAL, "the screen closes after the pick");
        check(b.battle.player.stance == Stance::WRATH, "option 0 is Wrath");
    }
    {
        WatcherBattle b;
        drink(b);
        pick(b, 1);
        check(b.battle.player.stance == Stance::CALM, "option 1 is Calm");
    }
    {   // Every starting stance: leaving Calm pays 2 energy, choosing the stance already held does nothing.
        WatcherBattle fromCalm;
        enter(fromCalm, Stance::CALM);
        const int energy = fromCalm.battle.player.energy;
        drink(fromCalm);
        pick(fromCalm, 0);
        check(fromCalm.battle.player.stance == Stance::WRATH && fromCalm.battle.player.energy == energy + 2, "Calm to Wrath pays the exit energy");

        WatcherBattle sameCalm;
        enter(sameCalm, Stance::CALM);
        const int calmEnergy = sameCalm.battle.player.energy;
        drink(sameCalm);
        pick(sameCalm, 1);
        check(sameCalm.battle.player.stance == Stance::CALM && sameCalm.battle.player.energy == calmEnergy, "Calm to Calm changes nothing");

        WatcherBattle fromWrath;
        enter(fromWrath, Stance::WRATH);
        drink(fromWrath);
        pick(fromWrath, 1);
        check(fromWrath.battle.player.stance == Stance::CALM, "Wrath to Calm");

        WatcherBattle sameWrath;
        enter(sameWrath, Stance::WRATH);
        drink(sameWrath);
        pick(sameWrath, 0);
        check(sameWrath.battle.player.stance == Stance::WRATH, "Wrath to Wrath stays in Wrath");
    }
    {   // The search picks the option that wins: one Strike and one energy kill a 12 HP monster only in Wrath.
        WatcherBattle b;
        b.battle.monsters.arr[0].curHp = b.battle.monsters.arr[0].maxHp = 12;
        b.battle.player.energy = 1;
        b.battle.cards.createTempCardInHand(CardInstance(CardId::STRIKE_PURPLE));
        drink(b);
        search::BattleScumSearcher2 searcher(b.battle);
        searcher.search(3000);
        check(!searcher.bestActionSequence.empty(), "the search found a line");
        const auto first = searcher.bestActionSequence.front();
        check(first.getActionType() == search::ActionType::SINGLE_CARD_SELECT && first.getSelectIdx() == 0, "the search chooses Wrath");
    }

    for (const bool up : {false, true}) {   // Wish: three options, upgraded together with the card.
        {
            WatcherBattle b;
            b.battle.cards.createTempCardInHand(CardInstance(CardId::WISH, up));
            const int energy = b.battle.player.energy;
            search::Action play(search::ActionType::CARD, 0, 0);
            check(play.isValidAction(b.battle), "Wish is playable");
            play.execute(b.battle);
            check(b.battle.player.energy == energy - 3, "Wish costs 3");
            check(b.battle.inputState == InputState::CARD_SELECT && b.battle.cardSelectInfo.cardSelectTask == CardSelectTask::CHOOSE_ONE,
                  "Wish opens the choose-one screen");
            check(search::Action::enumerateCardSelectActions(b.battle).size() == 3, "three options");
            check(b.battle.cardSelectInfo.cards[0] == CardId::BECOME_ALMIGHTY && b.battle.cardSelectInfo.cards[1] == CardId::FAME_AND_FORTUNE
                  && b.battle.cardSelectInfo.cards[2] == CardId::LIVE_FOREVER, "the options are Become Almighty, Fame and Fortune, Live Forever");
            check(!search::Action(search::ActionType::SINGLE_CARD_SELECT, 3).isValidAction(b.battle), "there is no fourth option");
            pick(b, 0);
            check(b.battle.player.strength == (up ? 4 : 3), "Become Almighty gives 3 Strength, 4 upgraded");
            check(exhausted(b, CardId::WISH), "Wish exhausts after the choice");
            check(b.battle.inputState == InputState::PLAYER_NORMAL, "the turn goes on");
        }
        {
            WatcherBattle b;
            b.battle.cards.createTempCardInHand(CardInstance(CardId::WISH, up));
            const int gold = b.battle.player.gold;
            search::Action(search::ActionType::CARD, 0, 0).execute(b.battle);
            pick(b, 1);
            check(b.battle.player.gold == gold + (up ? 30 : 25), "Fame and Fortune gives 25 gold, 30 upgraded");
        }
        {
            WatcherBattle b;
            b.battle.cards.createTempCardInHand(CardInstance(CardId::WISH, up));
            search::Action(search::ActionType::CARD, 0, 0).execute(b.battle);
            pick(b, 2);
            check(b.battle.player.getStatus<PS::PLATED_ARMOR>() == (up ? 8 : 6), "Live Forever gives 6 Plated Armor, 8 upgraded");
        }
    }

    std::cout << "choose-one: Stance Potion in both stances, Wish at both levels and the search all behave\n";
    return 0;
}
