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

namespace {
    BattleContext freshBattle(MonsterEncounter encounter = MonsterEncounter::CULTIST) {
        GameContext game(CharacterClass::SILENT, 123, 20);
        game.relics = RelicContainer{};
        game.regainControlAction = [](GameContext&) {};
        BattleContext battle;
        battle.init(game, encounter);
        battle.cards = CardManager{};
        battle.player.energy = 3;
        battle.monsters.arr[0].curHp = battle.monsters.arr[0].maxHp = 3000;
        battle.setState(InputState::PLAYER_NORMAL);
        return battle;
    }

    // Adds the card to the hand and plays it; the card must be legal to play.
    void play(BattleContext &bc, CardId id, bool upgraded, int target = 0) {
        bc.cards.createTempCardInHand(CardInstance(id, upgraded));
        search::Action action(search::ActionType::CARD, bc.cards.cardsInHand - 1, target);
        check(action.isValidAction(bc), "card should be playable");
        action.execute(bc);
    }

    void fillDraw(BattleContext &bc, CardId id, int n) {
        for (int i = 0; i < n; ++i) bc.cards.createTempCardInDrawPile(0, CardInstance(id));
    }

    int poisonOf(const BattleContext &bc, int i) { return bc.monsters.arr[i].getStatus<MS::POISON>(); }
}

// Silent M1b, group "skills". Values and queue placement follow the card classes in
// com/megacrit/cardcrawl/cards/green (checked with javap against desktop-1.0.jar).
int main() try {
    // Dodge and Roll: block, and the same modified block next turn.
    for (bool up : {false, true}) {
        BattleContext bc = freshBattle();
        bc.player.buff<PS::DEXTERITY>(1);
        play(bc, CardId::DODGE_AND_ROLL, up);
        const int block = (up ? 6 : 4) + 1;
        check(bc.player.block == block, "Dodge and Roll block includes Dexterity");
        check(bc.player.getStatus<PS::NEXT_TURN_BLOCK>() == block, "Dodge and Roll next-turn block equals the modified block");
        check(bc.player.energy == 2, "Dodge and Roll costs 1");
    }

    // Outmaneuver, Deflect, Backflip, Adrenaline, Burst, Phantasmal Killer.
    for (bool up : {false, true}) {
        BattleContext bc = freshBattle();
        play(bc, CardId::OUTMANEUVER, up);
        check(bc.player.getStatus<PS::ENERGIZED>() == (up ? 3 : 2), "Outmaneuver energized");

        bc = freshBattle();
        play(bc, CardId::DEFLECT, up);
        check(bc.player.block == (up ? 7 : 4) && bc.player.energy == 3, "Deflect is free block");

        bc = freshBattle();
        fillDraw(bc, CardId::DEFEND_GREEN, 5);
        play(bc, CardId::BACKFLIP, up);
        check(bc.player.block == (up ? 8 : 5) && bc.cards.cardsInHand == 2, "Backflip blocks and draws 2");

        bc = freshBattle();
        fillDraw(bc, CardId::DEFEND_GREEN, 5);
        play(bc, CardId::ADRENALINE, up);
        check(bc.player.energy == 3 + (up ? 2 : 1) && bc.cards.cardsInHand == 2, "Adrenaline gains energy and draws 2");
        check(bc.cards.exhaustPile.size() == 1, "Adrenaline exhausts");

        bc = freshBattle();
        play(bc, CardId::BURST, up);
        check(bc.player.getStatus<PS::BURST>() == (up ? 2 : 1), "Burst stacks");

        bc = freshBattle();
        play(bc, CardId::PHANTASMAL_KILLER, up);
        check(bc.player.getStatus<PS::PHANTASMAL>() == 1, "Phantasmal Killer power");
        check(bc.player.energy == (up ? 3 : 2), "Phantasmal Killer costs 1, 0 upgraded");
    }

    // Crippling Poison: poison then weak on every monster, exhausts, cost 2.
    for (bool up : {false, true}) {
        BattleContext bc = freshBattle(MonsterEncounter::CHOSEN_AND_BYRDS);
        play(bc, CardId::CRIPPLING_CLOUD, up);
        for (int i = 0; i < 2; ++i) {
            check(poisonOf(bc, i) == (up ? 7 : 4), "Crippling Poison poisons every monster");
            check(bc.monsters.arr[i].getStatus<MS::WEAK>() == 2, "Crippling Poison weakens every monster");
            check(!bc.monsters.arr[i].wasJustApplied<MS::WEAK>(), "Crippling Poison's Weak is player-sourced");
        }
        check(bc.player.energy == 1 && bc.cards.exhaustPile.size() == 1, "Crippling Poison costs 2 and exhausts");
    }

    // Deadly Poison, Corpse Explosion, Leg Sweep, Terror.
    for (bool up : {false, true}) {
        BattleContext bc = freshBattle();
        play(bc, CardId::DEADLY_POISON, up);
        check(poisonOf(bc, 0) == (up ? 7 : 5), "Deadly Poison");

        bc = freshBattle();
        play(bc, CardId::CORPSE_EXPLOSION, up);
        check(poisonOf(bc, 0) == (up ? 9 : 6), "Corpse Explosion poison");
        check(bc.monsters.arr[0].getStatus<MS::CORPSE_EXPLOSION>() == 1, "Corpse Explosion power");
        check(bc.player.energy == 1, "Corpse Explosion costs 2");

        bc = freshBattle();
        play(bc, CardId::LEG_SWEEP, up);
        check(bc.monsters.arr[0].getStatus<MS::WEAK>() == (up ? 3 : 2) && bc.player.block == (up ? 14 : 11), "Leg Sweep");
        check(bc.player.energy == 1, "Leg Sweep costs 2");

        bc = freshBattle();
        play(bc, CardId::TERROR, up);
        check(bc.monsters.arr[0].getStatus<MS::VULNERABLE>() == 99, "Terror applies 99 Vulnerable");
        check(bc.cards.exhaustPile.size() == 1 && bc.player.energy == (up ? 3 : 2), "Terror exhausts");
    }

    // Catalyst: doubles, or triples when upgraded; nothing without Poison.
    for (bool up : {false, true}) {
        BattleContext bc = freshBattle();
        bc.monsters.arr[0].addDebuff<MS::POISON>(5);
        play(bc, CardId::CATALYST, up);
        check(poisonOf(bc, 0) == (up ? 15 : 10), "Catalyst multiplies the current Poison");
        check(bc.cards.exhaustPile.size() == 1, "Catalyst exhausts");

        bc = freshBattle();
        play(bc, CardId::CATALYST, up);
        check(poisonOf(bc, 0) == 0, "Catalyst needs Poison");
    }

    // Bouncing Flask: three poison applications spread over the living monsters.
    {
        BattleContext bc = freshBattle();
        play(bc, CardId::BOUNCING_FLASK, false);
        check(poisonOf(bc, 0) == 9, "Bouncing Flask hits a lone monster three times");
        check(bc.player.energy == 1, "Bouncing Flask costs 2");
        BattleContext two = freshBattle(MonsterEncounter::CHOSEN_AND_BYRDS);
        two.monsters.arr[1].curHp = two.monsters.arr[1].maxHp = 3000;
        play(two, CardId::BOUNCING_FLASK, true);
        check(poisonOf(two, 0) + poisonOf(two, 1) == 12, "Bouncing Flask+ applies 3 poison four times");
    }

    // Malaise (X), Doppelganger (X).
    for (bool up : {false, true}) {
        for (int energy : {0, 2}) {
            BattleContext bc = freshBattle();
            bc.player.energy = energy;
            play(bc, CardId::MALAISE, up);
            const int x = energy + (up ? 1 : 0);
            check(bc.monsters.arr[0].getStatus<MS::WEAK>() == x, "Malaise weak");
            check(bc.monsters.arr[0].getStatus<MS::STRENGTH>() == -x, "Malaise strength");
            check(bc.player.energy == 0, "Malaise empties the pool");

            bc = freshBattle();
            bc.player.energy = energy;
            play(bc, CardId::DOPPELGANGER, up);
            check(bc.player.getStatus<PS::ENERGIZED>() == x, "Doppelganger energized");
            check(bc.player.getStatus<PS::DRAW_CARD_NEXT_TURN>() == x, "Doppelganger draw next turn");
            check(bc.player.energy == 0, "Doppelganger empties the pool");
        }
    }

    // Bullet Time: No Draw and every hand card costs 0 this turn.
    {
        BattleContext bc = freshBattle();
        bc.player.energy = 3;
        bc.cards.createTempCardInHand(CardInstance(CardId::BASH));
        play(bc, CardId::BULLET_TIME, false);
        check(bc.player.hasStatus<PS::NO_DRAW>(), "Bullet Time applies No Draw");
        check(bc.cards.hand[0].costForTurn == 0, "Bullet Time zeroes hand costs");
        check(bc.player.energy == 0, "Bullet Time costs 3");
    }

    // Acrobatics: draw, then a one-card discard screen.
    {
        BattleContext bc = freshBattle();
        fillDraw(bc, CardId::DEFEND_GREEN, 6);
        play(bc, CardId::ACROBATICS, false);
        check(bc.inputState == InputState::CARD_SELECT && bc.cardSelectInfo.cardSelectTask == CardSelectTask::DISCARD_ONE,
              "Acrobatics opens a discard screen");
        check(bc.cards.cardsInHand == 3, "Acrobatics drew 3");
        search::Action pick(search::ActionType::SINGLE_CARD_SELECT, 0);
        pick.execute(bc);
        check(bc.cards.cardsInHand == 2 && bc.player.cardsDiscardedThisTurn == 1, "Acrobatics discards one");
    }

    // Calculated Gamble: the whole hand goes, the same number is drawn. Reflex/Tactician hooks run.
    {
        BattleContext bc = freshBattle();
        fillDraw(bc, CardId::DEFEND_GREEN, 8);
        bc.cards.createTempCardInHand(CardInstance(CardId::STRIKE_GREEN));
        bc.cards.createTempCardInHand(CardInstance(CardId::TACTICIAN));
        bc.cards.createTempCardInHand(CardInstance(CardId::STRIKE_GREEN));
        play(bc, CardId::CALCULATED_GAMBLE, false);
        check(bc.cards.cardsInHand == 3, "Calculated Gamble redraws the hand size");
        check(bc.player.energy == 4, "Calculated Gamble is free and Tactician refunds 1");
        check(bc.cards.discardPile.size() == 3 && bc.cards.exhaustPile.size() == 1, "hand discarded, gamble exhausted");
        BattleContext empty = freshBattle();
        play(empty, CardId::CALCULATED_GAMBLE, false);
        check(empty.cards.cardsInHand == 0, "Calculated Gamble on an empty hand does nothing");
    }

    // Expertise: draw up to 6 (7).
    for (bool up : {false, true}) {
        BattleContext bc = freshBattle();
        fillDraw(bc, CardId::DEFEND_GREEN, 10);
        bc.cards.createTempCardInHand(CardInstance(CardId::STRIKE_GREEN));
        play(bc, CardId::EXPERTISE, up);
        check(bc.cards.cardsInHand == (up ? 7 : 6), "Expertise draws up to its target hand size");
    }

    // Escape Plan: block only when the drawn card is a Skill.
    for (bool up : {false, true}) {
        const int block = up ? 5 : 3;
        BattleContext bc = freshBattle();
        fillDraw(bc, CardId::DEFEND_GREEN, 3);
        play(bc, CardId::ESCAPE_PLAN, up);
        check(bc.player.block == block && bc.cards.cardsInHand == 1, "Escape Plan blocks after drawing a Skill");

        bc = freshBattle();
        fillDraw(bc, CardId::STRIKE_GREEN, 3);
        play(bc, CardId::ESCAPE_PLAN, up);
        check(bc.player.block == 0 && bc.cards.cardsInHand == 1, "Escape Plan does not block after an Attack");

        bc = freshBattle();
        play(bc, CardId::ESCAPE_PLAN, up);
        check(bc.player.block == 0, "Escape Plan with nothing to draw does not block");

        // Empty draw pile: the shuffle happens first and the follow-up still sees the card.
        bc = freshBattle();
        bc.cards.moveToDiscardPile(CardInstance(CardId::DEFEND_GREEN));
        play(bc, CardId::ESCAPE_PLAN, up);
        check(bc.player.block == block && bc.cards.cardsInHand == 1, "Escape Plan through a shuffle");
    }

    // Venomology (Alchemize): one random potion, exhausts; nothing when the slots are full.
    for (bool up : {false, true}) {
        BattleContext bc = freshBattle();
        bc.potionCapacity = 3;
        const int before = bc.potionCount;
        play(bc, CardId::ALCHEMIZE, up);
        check(bc.potionCount == before + 1, "Venomology grants a potion");
        check(bc.cards.exhaustPile.size() == 1 && bc.player.energy == (up ? 3 : 2), "Venomology exhausts, costs 1 (0 upgraded)");
        check(bc.potionRng.counter > 0, "Venomology rolls the potion RNG");
    }

    // Distraction: a free random skill.
    {
        BattleContext bc = freshBattle();
        play(bc, CardId::DISTRACTION, false);
        check(bc.cards.cardsInHand == 1 && bc.cards.hand[0].getType() == CardType::SKILL, "Distraction adds a skill");
        check(bc.cards.hand[0].costForTurn == 0 || bc.cards.hand[0].cost < 0, "Distraction's card costs 0 this turn");
    }

    // Setup: one card goes on top of the draw pile, free to play once.
    for (bool up : {false, true}) {
        BattleContext bc = freshBattle();
        bc.cards.createTempCardInHand(CardInstance(CardId::BASH));
        bc.cards.createTempCardInHand(CardInstance(CardId::STRIKE_GREEN));
        play(bc, CardId::SETUP, up);
        check(bc.inputState == InputState::CARD_SELECT && bc.cardSelectInfo.cardSelectTask == CardSelectTask::SETUP,
              "Setup opens its screen");
        search::Action pick(search::ActionType::SINGLE_CARD_SELECT, 0);
        check(pick.isValidAction(bc), "Setup pick is valid");
        pick.execute(bc);
        check(bc.cards.drawPile.size() == 1 && bc.cards.drawPile.back().getId() == CardId::BASH, "Setup puts the card on top");
        check(bc.cards.drawPile.back().freeToPlayOnce, "Setup makes a paid card free to play once");
        BattleContext single = freshBattle();
        play(single, CardId::SETUP, up);
        check(single.cards.cardsInHand == 0 && single.cards.drawPile.empty(), "Setup with an empty hand does nothing");
    }

    // Tactician and Reflex: unplayable, and the discard hooks queue where the original does.
    {
        BattleContext bc = freshBattle();
        bc.cards.createTempCardInHand(CardInstance(CardId::TACTICIAN));
        bc.cards.createTempCardInHand(CardInstance(CardId::REFLEX));
        check(!search::Action(search::ActionType::CARD, 0, 0).isValidAction(bc), "Tactician is unplayable");
        check(!search::Action(search::ActionType::CARD, 1, 0).isValidAction(bc), "Reflex is unplayable");
    }
    {
        // Tactician: addToTop, so the energy arrives before an action queued earlier at the bottom.
        BattleContext bc = freshBattle();
        int seen = -1;
        bc.addToBot({[&seen] (BattleContext &b) { seen = b.player.energy; }});
        bc.onManualDiscard(CardInstance(CardId::TACTICIAN, true));
        check(bc.player.energy == 3, "Tactician must not gain energy immediately");
        bc.setState(InputState::EXECUTING_ACTIONS);
        bc.executeActions();
        check(seen == 5 && bc.player.energy == 5, "Tactician+ gain runs ahead of queued actions");
    }
    {
        // Reflex: addToBot, so the draw waits behind actions already queued.
        BattleContext bc = freshBattle();
        fillDraw(bc, CardId::DEFEND_GREEN, 5);
        int seen = -1;
        bc.addToBot({[&seen] (BattleContext &b) { seen = b.cards.cardsInHand; }});
        bc.onManualDiscard(CardInstance(CardId::REFLEX, true));
        bc.setState(InputState::EXECUTING_ACTIONS);
        bc.executeActions();
        check(seen == 0 && bc.cards.cardsInHand == 3, "Reflex+ draws after queued actions");
    }

    {
        // Phantasmal Killer: Double Damage is applied at the next turn start and, with justApplied false
        // (isSourceMonster false), ReducePowerAction takes it off at the end of that same round.
        BattleContext bc = freshBattle();
        play(bc, CardId::PHANTASMAL_KILLER, false);
        search::Action(search::ActionType::END_TURN).execute(bc);
        check(bc.player.getStatus<PS::DOUBLE_DAMAGE>() == 1, "Double Damage applies at the next turn start");
        check(bc.player.getStatus<PS::PHANTASMAL>() == 0, "Phantasmal spent at that turn start");
        search::Action(search::ActionType::END_TURN).execute(bc);
        check(bc.player.getStatus<PS::DOUBLE_DAMAGE>() == 0, "Double Damage ends with the round it was applied");
    }

    std::cout << "Silent skills cases passed\n";
} catch (const std::exception &error) {
    std::cerr << "FAILED: " << error.what() << std::endl;
    return 1;
}
