#include "combat/BattleContext.h"
#include "game/GameContext.h"
#include "sim/search/Action.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace sts;
static void check(bool value, const char *why) {
    if (!value) throw std::runtime_error(why);
}

namespace {
    BattleContext freshBattle(MonsterEncounter encounter = MonsterEncounter::CULTIST, RelicId relic = RelicId::INVALID) {
        GameContext game(CharacterClass::SILENT, 123, 20);
        game.relics = RelicContainer{};
        if (relic != RelicId::INVALID) game.relics.add({relic, 0});
        game.regainControlAction = [](GameContext&) {};
        BattleContext battle;
        battle.init(game, encounter);
        battle.cards = CardManager{};
        battle.player.energy = 3;
        battle.monsters.arr[0].curHp = battle.monsters.arr[0].maxHp = 3000;
        battle.setState(InputState::PLAYER_NORMAL);
        return battle;
    }

    // Puts the card last in the hand and plays it at monster 0.
    void play(BattleContext &bc, CardId id, bool up = false) {
        bc.cards.createTempCardInHand(CardInstance(id, up));
        search::Action a(search::ActionType::CARD, bc.cards.cardsInHand - 1, 0);
        check(a.isValidAction(bc), "card should be playable");
        a.execute(bc);
    }

    int dealt(const BattleContext &bc) { return 3000 - bc.monsters.arr[0].curHp; }
}

// Silent M1b attacks group: printed values, costs and the follow-up effects of each card.
static int run() {
    // Plain damage cards: id, base damage, upgraded damage, cost.
    struct Plain { CardId id; int dmg, upDmg, cost; };
    const Plain plain[] = {
        {CardId::SLICE, 6, 9, 0}, {CardId::BACKSTAB, 11, 15, 0}, {CardId::MASTERFUL_STAB, 12, 16, 0},
        {CardId::ENDLESS_AGONY, 4, 6, 0}, {CardId::QUICK_SLASH, 8, 12, 1}, {CardId::PREDATOR, 15, 20, 2},
        {CardId::SNEAKY_STRIKE, 12, 16, 2}, {CardId::DASH, 10, 13, 2}, {CardId::CHOKE, 12, 12, 2},
        {CardId::FLYING_KNEE, 8, 11, 1}, {CardId::SUCKER_PUNCH, 7, 9, 1}, {CardId::POISONED_STAB, 6, 8, 1},
        {CardId::HEEL_HOOK, 5, 8, 1}, {CardId::UNLOAD, 14, 18, 1}, {CardId::BANE, 7, 10, 1},
        {CardId::DAGGER_THROW, 9, 12, 1}, {CardId::GLASS_KNIFE, 8, 12, 1},
    };
    for (const auto &p : plain) {
        for (bool up : {false, true}) {
            BattleContext bc = freshBattle();
            bc.player.energy = 3;
            // A strike in hand is a discard target for Dagger Throw / an Unload non-target.
            bc.cards.createTempCardInHand(CardInstance(CardId::DEFEND_GREEN));
            bc.cards.createTempCardInHand(CardInstance(CardId::STRIKE_GREEN));
            for (int i = 0; i < 3; ++i) bc.cards.createTempCardInDrawPile(0, CardInstance(CardId::DEFEND_GREEN));
            const int hits = p.id == CardId::GLASS_KNIFE ? 2 : 1;
            play(bc, p.id, up);
            check(dealt(bc) == hits * (up ? p.upDmg : p.dmg), "printed damage");
            check(3 - bc.player.energy == p.cost, "printed cost");
        }
    }

    // Zero-damage side effects.
    {   // Predator: draw 2 more next turn.
        BattleContext bc = freshBattle(); play(bc, CardId::PREDATOR);
        check(bc.player.getStatus<PS::DRAW_CARD_NEXT_TURN>() == 2, "Predator draw next turn");
    }
    {   // Flying Knee: Energized 1.
        BattleContext bc = freshBattle(); play(bc, CardId::FLYING_KNEE);
        check(bc.player.getStatus<PS::ENERGIZED>() == 1, "Flying Knee Energized");
    }
    {   // Dash: block and damage.
        BattleContext bc = freshBattle(); play(bc, CardId::DASH, true);
        check(bc.player.block == 13, "Dash block");
    }
    {   // Sucker Punch weak, Poisoned Stab poison, Choke stack (player-sourced).
        BattleContext bc = freshBattle(); play(bc, CardId::SUCKER_PUNCH, true);
        check(bc.monsters.arr[0].getStatus<MS::WEAK>() == 2, "Sucker Punch+ weak");
        check(!bc.monsters.arr[0].wasJustApplied<MS::WEAK>(), "Sucker Punch weak not justApplied");
        BattleContext b2 = freshBattle(); play(b2, CardId::POISONED_STAB, true);
        check(b2.monsters.arr[0].getStatus<MS::POISON>() == 4, "Poisoned Stab+ poison");
        BattleContext bs = freshBattle(MonsterEncounter::CULTIST, RelicId::SNECKO_SKULL); play(bs, CardId::POISONED_STAB);
        check(bs.player.hasRelic<RelicId::SNECKO_SKULL>(), "relic present"); check(bs.monsters.arr[0].getStatus<MS::POISON>() == 4, ("Snecko Skull adds 1 Poison, got " + std::to_string(bs.monsters.arr[0].getStatus<MS::POISON>())).c_str());
        BattleContext bd = freshBattle(MonsterEncounter::CULTIST, RelicId::SNECKO_SKULL); play(bd, CardId::DEADLY_POISON);
        check(bd.monsters.arr[0].getStatus<MS::POISON>() == 6, "Snecko Skull applies to every player poison (Deadly Poison 5+1)");
        BattleContext b3 = freshBattle(); play(b3, CardId::CHOKE, true);
        check(b3.monsters.arr[0].getStatus<MS::CHOKED>() == 5, "Choke+ stack");
    }
    {   // Choke: every later card costs the monster HP; the Choke card itself does not.
        BattleContext bc = freshBattle();
        play(bc, CardId::CHOKE);
        check(dealt(bc) == 12, "Choke card itself triggers no HP loss");
        play(bc, CardId::SLICE);
        check(dealt(bc) == 12 + 6 + 3, "Slice then 3 Choke HP loss");
        bc.cards.createTempCardInHand(CardInstance(CardId::DEFEND_GREEN));
        // a skill also triggers it
        {
            search::Action a(search::ActionType::CARD, bc.cards.cardsInHand - 1, 0);
            a.execute(bc);
        }
        check(dealt(bc) == 12 + 6 + 3 + 3, "A skill triggers Choke too");
        // the monster's turn start clears the stack completely
        bc.monsters.arr[0].applyStartOfTurnPowers(bc);
        check(bc.monsters.arr[0].getStatus<MS::CHOKED>() == 0, "Choke cleared at monster turn start");
        bc.monsters.arr[0].addDebuff<MS::CHOKED>(3, false);
        check(bc.monsters.arr[0].getStatus<MS::CHOKED>() == 3, "Fresh Choke starts at its own stack");
    }

    // Area attacks and hit counts.
    {
        BattleContext bc = freshBattle(MonsterEncounter::TWO_FUNGI_BEASTS);
        bc.monsters.arr[0].curHp = bc.monsters.arr[0].maxHp = 3000;
        bc.monsters.arr[1].curHp = bc.monsters.arr[1].maxHp = 3000;
        bc.cards.createTempCardInHand(CardInstance(CardId::DAGGER_SPRAY));
        search::Action a(search::ActionType::CARD, 0, 0);
        a.execute(bc);
        check(3000 - bc.monsters.arr[0].curHp == 8 && 3000 - bc.monsters.arr[1].curHp == 8, "Dagger Spray 2x4 to all");
    }
    {   // Die Die Die exhausts.
        BattleContext bc = freshBattle(); play(bc, CardId::DIE_DIE_DIE);
        check(dealt(bc) == 13 && bc.cards.exhaustPile.size() == 1, "Die Die Die");
    }
    {   BattleContext bc = freshBattle(); bc.player.energy = 2; play(bc, CardId::RIDDLE_WITH_HOLES);
        check(dealt(bc) == 15 && bc.player.energy == 0, "Riddle with Holes 5x3 for 2");
    }
    {   BattleContext bc = freshBattle(); play(bc, CardId::EVISCERATE);
        check(dealt(bc) == 21 && bc.player.energy == 0, "Eviscerate 3x7 for 3");
    }
    // Eviscerate in the discard pile follows the Java discard-pile Soul landing: the card that
    // just moved there resets to its printed cost, while one already there still drops per discard.
    {
        BattleContext bc = freshBattle();
        bc.cards.createTempCardInHand(CardInstance(CardId::STRIKE_GREEN));
        bc.cards.createTempCardInHand(CardInstance(CardId::EVISCERATE));
        bc.chooseDiscardOneCard(0); // discard the Strike; the hand Eviscerate drops to 2
        check(bc.cards.hand[0].getId() == CardId::EVISCERATE && bc.cards.hand[0].costForTurn == 2,
              "one discard lowers the hand Eviscerate");
        search::Action playEvis(search::ActionType::CARD, 0, 0);
        check(playEvis.isValidAction(bc), "Eviscerate playable");
        playEvis.execute(bc);
        check(bc.cards.discardPile.back().getId() == CardId::EVISCERATE,
              "played Eviscerate is in the discard pile");
        check(bc.cards.discardPile.back().costForTurn == 3,
              "played Eviscerate resets to its printed cost");
    }
    {
        BattleContext bc = freshBattle();
        bc.cards.createTempCardInHand(CardInstance(CardId::STRIKE_GREEN));
        bc.cards.createTempCardInHand(CardInstance(CardId::EVISCERATE));
        bc.chooseDiscardOneCard(1); // discard the Eviscerate itself
        check(bc.cards.discardPile.back().getId() == CardId::EVISCERATE,
              "Eviscerate discarded");
        check(bc.cards.discardPile.back().costForTurn == 3,
              "discarded Eviscerate resets to its printed cost");
    }
    {
        BattleContext bc = freshBattle();
        CardInstance evis(CardId::EVISCERATE);
        evis.cost = evis.costForTurn = 2; // Confusion-style modified base cost
        bc.cards.createTempCardInHand(CardInstance(CardId::STRIKE_GREEN));
        bc.cards.createTempCardInHand(evis);
        bc.chooseDiscardOneCard(0);
        check(bc.cards.hand[0].costForTurn == 1, "Confused hand Eviscerate drops to 1");
        search::Action playEvis(search::ActionType::CARD, 0, 0);
        playEvis.execute(bc);
        check(bc.cards.discardPile.back().costForTurn == 2,
              "played Eviscerate resets to the Confused base cost");
    }
    {
        BattleContext bc = freshBattle();
        bc.cards.createTempCardInDiscard(CardInstance(CardId::EVISCERATE));
        bc.cards.createTempCardInHand(CardInstance(CardId::STRIKE_GREEN));
        bc.chooseDiscardOneCard(0);
        check(bc.cards.discardPile[0].getId() == CardId::EVISCERATE,
              "settled Eviscerate stays in the discard pile");
        check(bc.cards.discardPile[0].costForTurn == 2,
              "a settled Eviscerate still drops on a manual discard");
    }


    // F22: batch discards finish before the discarded cards land.
    {
        BattleContext bc = freshBattle();
        bc.cards.createTempCardInDiscard(CardInstance(CardId::EVISCERATE));
        for (int i = 0; i < 3; ++i) {
            bc.cards.createTempCardInHand(CardInstance(CardId::STRIKE_GREEN));
        }
        CardInstance eviscerate(CardId::EVISCERATE, true);
        eviscerate.setCostForTurn(2);
        bc.cards.createTempCardInHand(eviscerate);
        bc.player.cardsDiscardedThisTurn = 1;
        for (int i = 0; i < 4; ++i) {
            bc.cards.createTempCardInDrawPile(0, CardInstance(CardId::DEFEND_GREEN));
        }

        play(bc, CardId::CALCULATED_GAMBLE, true);

        check(bc.player.cardsDiscardedThisTurn == 5 && bc.cards.cardsInHand == 4,
              "Calculated Gamble discards and redraws four cards");
        const auto &newlyDiscarded = bc.cards.discardPile[1];
        check(newlyDiscarded.getId() == CardId::EVISCERATE && newlyDiscarded.isUpgraded(),
              "the upgraded Eviscerate is the first new discard");
        std::cout << "Calculated Gamble: discarded Eviscerate+ costForTurn="
                  << static_cast<int>(newlyDiscarded.costForTurn) << '\n';
        check(newlyDiscarded.costForTurn == 3,
              "Eviscerate discarded by Calculated Gamble resets when it lands");
        check(bc.cards.discardPile[0].costForTurn == 0,
              "Eviscerate already in the discard pile still discounts");
    }

    // Grand Finale: only with an empty draw pile.
    {
        BattleContext bc = freshBattle();
        bc.cards.createTempCardInDrawPile(0, CardInstance(CardId::DEFEND_GREEN));
        bc.cards.createTempCardInHand(CardInstance(CardId::GRAND_FINALE));
        search::Action a(search::ActionType::CARD, 0, 0);
        check(!a.isValidAction(bc), "Grand Finale needs an empty draw pile");
        BattleContext b2 = freshBattle();
        play(b2, CardId::GRAND_FINALE, true);
        check(dealt(b2) == 60 && b2.player.energy == 3, "Grand Finale+ 60 for 0");
    }

    // Heel Hook: weak target gives 1 energy and a card.
    for (bool weak : {false, true}) {
        BattleContext bc = freshBattle();
        if (weak) bc.monsters.arr[0].addDebuff<MS::WEAK>(1, false);
        for (int i = 0; i < 3; ++i) bc.cards.createTempCardInDrawPile(0, CardInstance(CardId::DEFEND_GREEN));
        play(bc, CardId::HEEL_HOOK);
        check(bc.player.energy == (weak ? 3 : 2), "Heel Hook energy");
        check(bc.cards.cardsInHand == (weak ? 1 : 0), "Heel Hook draw");
    }

    // Quick Slash draws; Dagger Throw draws then opens a discard pick.
    {
        BattleContext bc = freshBattle();
        for (int i = 0; i < 3; ++i) bc.cards.createTempCardInDrawPile(0, CardInstance(CardId::DEFEND_GREEN));
        play(bc, CardId::QUICK_SLASH);
        check(bc.cards.cardsInHand == 1, "Quick Slash draws 1");
        BattleContext b2 = freshBattle();
        b2.cards.createTempCardInHand(CardInstance(CardId::STRIKE_GREEN));
        for (int i = 0; i < 3; ++i) b2.cards.createTempCardInDrawPile(0, CardInstance(CardId::DEFEND_GREEN));
        play(b2, CardId::DAGGER_THROW);
        check(b2.inputState == InputState::CARD_SELECT && b2.cardSelectInfo.cardSelectTask == CardSelectTask::DISCARD_ONE,
              "Dagger Throw opens the discard pick");
        search::Action pick(search::ActionType::SINGLE_CARD_SELECT, 0);
        pick.execute(b2);
        check(b2.cards.cardsInHand == 1 && b2.player.cardsDiscardedThisTurn == 1, "one card discarded");
    }

    // Finisher: one hit per attack played earlier this turn.
    {
        BattleContext bc = freshBattle();
        play(bc, CardId::SLICE); play(bc, CardId::SLICE);
        const int before = dealt(bc);
        play(bc, CardId::FINISHER);
        check(dealt(bc) - before == 12, "Finisher hits twice after two attacks");
        BattleContext b2 = freshBattle(); play(b2, CardId::FINISHER);
        check(dealt(b2) == 0, "Finisher alone does nothing");
    }

    // Flechettes: one hit per Skill left in hand.
    {
        BattleContext bc = freshBattle();
        bc.cards.createTempCardInHand(CardInstance(CardId::DEFEND_GREEN));
        bc.cards.createTempCardInHand(CardInstance(CardId::DEFEND_GREEN));
        bc.cards.createTempCardInHand(CardInstance(CardId::STRIKE_GREEN));
        play(bc, CardId::FLECHETTES, true);
        check(dealt(bc) == 12, "Flechettes+ 2 skills x 6");
    }

    // Bane: second hit only on a Poisoned target.
    for (bool poisoned : {false, true}) {
        BattleContext bc = freshBattle();
        if (poisoned) bc.monsters.arr[0].addDebuff<MS::POISON>(2, false);
        play(bc, CardId::BANE);
        check(dealt(bc) == (poisoned ? 14 : 7), "Bane");
    }

    // Skewer: X hits, pool emptied; free play keeps it.
    for (int energy : {0, 2, 3}) {
        BattleContext bc = freshBattle();
        bc.player.energy = energy;
        bc.cards.createTempCardInHand(CardInstance(CardId::SKEWER));
        search::Action a(search::ActionType::CARD, 0, 0);
        a.execute(bc);
        check(dealt(bc) == 7 * energy && bc.player.energy == 0, "Skewer X hits");
    }

    // Glass Knife: -2 per play on every copy, floored at 0.
    {
        // Play the same instance through the discard pile each time.
        CardInstance knife(CardId::GLASS_KNIFE);
        for (int base : {8, 6, 4, 2, 0, 0}) {
            BattleContext b = freshBattle();
            knife.uniqueId = 1;
            b.cards.createTempCardInHand(knife);
            search::Action a(search::ActionType::CARD, 0, 0);
            a.execute(b);
            check(dealt(b) == 2 * base && b.cards.discardPile.back().specialData == std::min<int>(8, knife.specialData + 2), "Glass Knife damage shrinks");
            knife = b.cards.discardPile.back();
        }
    }

    // Unload discards every non-attack, keeps attacks; Tactician refunds.
    {
        BattleContext bc = freshBattle();
        bc.cards.createTempCardInHand(CardInstance(CardId::DEFEND_GREEN));
        bc.cards.createTempCardInHand(CardInstance(CardId::STRIKE_GREEN));
        bc.cards.createTempCardInHand(CardInstance(CardId::TACTICIAN));
        play(bc, CardId::UNLOAD);
        check(bc.cards.cardsInHand == 1 && bc.cards.hand[0].getId() == CardId::STRIKE_GREEN, "Unload keeps attacks");
        check(bc.player.cardsDiscardedThisTurn == 2, "Unload counts each discard");
        check(bc.player.energy == 3 - 1 + 1, "Tactician refund");
    }

    // All-Out Attack: a single card is discarded, a larger hand loses exactly one.
    for (int others : {0, 1, 3}) {
        BattleContext bc = freshBattle();
        for (int i = 0; i < others; ++i) bc.cards.createTempCardInHand(CardInstance(CardId::DEFEND_GREEN));
        play(bc, CardId::ALL_OUT_ATTACK);
        check(dealt(bc) == 10, "All-Out Attack damage");
        check(bc.cards.cardsInHand == (others == 0 ? 0 : others - 1), "All-Out Attack discards one");
    }

    // Underhanded Strike: +2 energy only after a discard this turn.
    {
        BattleContext bc = freshBattle(); play(bc, CardId::SNEAKY_STRIKE);
        check(bc.player.energy == 1, "Underhanded Strike without discard");
        BattleContext b2 = freshBattle();
        b2.cards.createTempCardInHand(CardInstance(CardId::DEFEND_GREEN));
        b2.cards.createTempCardInHand(CardInstance(CardId::STRIKE_GREEN));
        b2.chooseDiscardOneCard(0);
        play(b2, CardId::SNEAKY_STRIKE);
        check(b2.player.energy == 3 - 2 + 2, "Underhanded Strike after a discard");
    }

    std::cout << "Silent attacks cases passed\n";
    return 0;
}

int main() {
    try {
        return run();
    } catch (const std::exception &error) {
        std::cerr << "FAILED: " << error.what() << "\n";
        return 1;
    }
}
