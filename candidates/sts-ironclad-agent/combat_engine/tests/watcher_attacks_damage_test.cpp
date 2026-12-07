// Watcher attacks that only deal damage and change stance, block or the hand: costs and flags, damage at both
// upgrade levels, hit counts, targets and order. Every number is read off the Java card class.
#include "watcher_attack_battle.h"

using namespace sts;

WATCHER_TEST_MAIN

int run() {
    // Costs, exhaust and retain the Java constructors and upgrade() methods state.
    struct Cost { CardId id; int cost; };
    for (const Cost &k : {Cost{CardId::BOWLING_BASH, 1}, {CardId::BRILLIANCE, 1}, {CardId::CARVE_REALITY, 1},
                          {CardId::CONCLUDE, 1}, {CardId::CONSECRATE, 0}, {CardId::CRUSH_JOINTS, 1},
                          {CardId::CUT_THROUGH_FATE, 1}, {CardId::EMPTY_FIST, 1}, {CardId::FEAR_NO_EVIL, 1},
                          {CardId::FLURRY_OF_BLOWS, 0}, {CardId::FLYING_SLEEVES, 1}, {CardId::FOLLOW_UP, 1},
                          {CardId::JUST_LUCKY, 0}, {CardId::LESSON_LEARNED, 2}, {CardId::RAGNAROK, 3},
                          {CardId::REACH_HEAVEN, 2}, {CardId::SANDS_OF_TIME, 4}, {CardId::SASH_WHIP, 1},
                          {CardId::SIGNATURE_MOVE, 2}, {CardId::TALK_TO_THE_HAND, 1}, {CardId::TANTRUM, 1},
                          {CardId::WALLOP, 2}, {CardId::WEAVE, 0}, {CardId::WHEEL_KICK, 2}, {CardId::WINDMILL_STRIKE, 2}}) {
        check(getEnergyCost(k.id, false) == k.cost && getEnergyCost(k.id, true) == k.cost, "attack cost");
    }
    for (const auto id : {CardId::LESSON_LEARNED, CardId::TALK_TO_THE_HAND}) check(doesCardExhaust(id, false), "exhausts");
    for (const auto id : {CardId::FLYING_SLEEVES, CardId::SANDS_OF_TIME, CardId::WINDMILL_STRIKE}) check(doesCardSelfRetain(id, false), "retains");
    for (const auto id : {CardId::CONSECRATE, CardId::CONCLUDE, CardId::RAGNAROK}) check(!cardTargetsEnemy(id, false), "targets all enemies");

    struct Hit { CardId id; int base; int up; };
    // Single-hit attacks with no rider that changes the number: base damage, upgraded damage.
    for (const Hit &k : {Hit{CardId::CARVE_REALITY, 6, 10}, {CardId::CRUSH_JOINTS, 8, 10}, {CardId::CUT_THROUGH_FATE, 7, 9},
                         {CardId::EMPTY_FIST, 9, 14}, {CardId::FEAR_NO_EVIL, 8, 11}, {CardId::FLURRY_OF_BLOWS, 4, 6},
                         {CardId::FOLLOW_UP, 7, 11}, {CardId::JUST_LUCKY, 3, 4}, {CardId::LESSON_LEARNED, 10, 13},
                         {CardId::REACH_HEAVEN, 10, 15}, {CardId::SANDS_OF_TIME, 20, 26}, {CardId::SASH_WHIP, 8, 10},
                         {CardId::SIGNATURE_MOVE, 30, 40}, {CardId::TALK_TO_THE_HAND, 5, 7}, {CardId::WALLOP, 9, 12},
                         {CardId::WEAVE, 4, 6}, {CardId::WHEEL_KICK, 15, 20}, {CardId::BRILLIANCE, 12, 16},
                         {CardId::WINDMILL_STRIKE, 7, 10}, {CardId::BOWLING_BASH, 7, 10}}) {
        for (const bool up : {false, true}) {
            AttackBattle b;
            check(b.hit(k.id, up) == (up ? k.up : k.base), "single hit damage");
        }
    }

    for (const bool up : {false, true}) {
        {   // Flying Sleeves: two hits of 4 / 6. Wrath doubles each.
            AttackBattle b;
            check(b.hit(CardId::FLYING_SLEEVES, up) == 2 * (up ? 6 : 4), "Flying Sleeves hits twice");
            b.battle.addToBot(Actions::ChangeStance(Stance::WRATH));
            b.drain();
            check(b.hit(CardId::FLYING_SLEEVES, up) == 4 * (up ? 6 : 4), "each hit doubled in Wrath");
        }
        {   // Tantrum: 3 hits of 3, 4 hits upgraded, damage calculated before Wrath; the card shuffles back into the draw pile.
            AttackBattle b;
            check(b.hit(CardId::TANTRUM, up) == 3 * (up ? 4 : 3), "Tantrum hits");
            check(b.battle.player.stance == Stance::WRATH, "Tantrum enters Wrath");
            check(AttackBattle::inPile(b.battle.cards.drawPile, CardId::TANTRUM) && !AttackBattle::inPile(b.battle.cards.discardPile, CardId::TANTRUM),
                  "Tantrum shuffles back into the draw pile");
        }
        {   // Empty Fist: damage in the stance being left, then Neutral; from Neutral nothing changes.
            AttackBattle b;
            b.battle.addToBot(Actions::ChangeStance(Stance::WRATH));
            b.drain();
            check(b.hit(CardId::EMPTY_FIST, up) == 2 * (up ? 14 : 9), "Empty Fist damage in Wrath");
            check(b.battle.player.stance == Stance::NEUTRAL, "Empty Fist leaves Wrath");
            AttackBattle c;
            c.hit(CardId::EMPTY_FIST, up);
            check(c.battle.player.stance == Stance::NEUTRAL, "from Neutral it stays Neutral");
        }
        {   // Fear No Evil: Calm after the hit when the target intends to attack, nothing for an idle target.
            AttackBattle b;
            b.battle.monsters.arr[0].setMove(MMID::CULTIST_DARK_STRIKE);
            check(b.hit(CardId::FEAR_NO_EVIL, up) == (up ? 11 : 8), "Fear No Evil damage");
            check(b.battle.player.stance == Stance::CALM, "an attacking target gives Calm");
            AttackBattle c;
            c.battle.monsters.arr[0].setMove(MMID::CULTIST_INCANTATION);
            c.hit(CardId::FEAR_NO_EVIL, up);
            check(c.battle.player.stance == Stance::NEUTRAL, "an idle target gives nothing");
        }
        {   // Wheel Kick: 2 cards drawn at both levels.
            AttackBattle b;
            for (int i = 0; i < 3; ++i) b.battle.cards.createTempCardInDrawPile(0, CardInstance(CardId::STRIKE_PURPLE));
            b.hit(CardId::WHEEL_KICK, up);
            check(b.battle.cards.cardsInHand == 2 && b.battle.cards.drawPile.size() == 1, "Wheel Kick draws 2");
        }
        {   // Wallop: block equal to the hit points lost, so block on the monster is not counted.
            AttackBattle b;
            const int dmg = up ? 12 : 9;
            check(b.hit(CardId::WALLOP, up) == dmg && b.battle.player.block == dmg, "Wallop gains the damage as block");
            AttackBattle c;
            c.battle.monsters.arr[0].block = 5;
            check(c.hit(CardId::WALLOP, up) == dmg - 5 && c.battle.player.block == dmg - 5, "blocked damage gives no block");
            AttackBattle d;
            d.battle.monsters.arr[0].block = 50;
            d.hit(CardId::WALLOP, up);
            check(d.battle.player.block == 0, "fully blocked gives nothing");
        }
        {   // Lesson Learned exhausts; Reach Heaven puts Through Violence into the draw pile; Carve Reality a Smite in hand.
            AttackBattle b;
            b.hit(CardId::LESSON_LEARNED, up);
            check(AttackBattle::inPile(b.battle.cards.exhaustPile, CardId::LESSON_LEARNED), "Lesson Learned exhausts");
            AttackBattle c;
            c.hit(CardId::REACH_HEAVEN, up);
            check(AttackBattle::inPile(c.battle.cards.drawPile, CardId::THROUGH_VIOLENCE) && c.battle.cards.drawPile.size() == 1, "Reach Heaven adds Through Violence");
            check(!c.battle.cards.drawPile[0].isUpgraded(), "the added card is not upgraded");
            AttackBattle d;
            d.hit(CardId::CARVE_REALITY, up);
            check(d.handHas(CardId::SMITE) && d.battle.cards.cardsInHand == 1 && !d.battle.cards.hand[0].isUpgraded(), "Carve Reality adds a Smite");
        }
        {   // Brilliance adds every Mantra gained this combat, stacked or not, before the usual damage maths.
            AttackBattle b;
            b.battle.addToBot(Actions::GainMantra(3));
            b.battle.addToBot(Actions::GainMantra(2));
            b.drain();
            check(b.battle.player.getStatus<PS::MANTRA>() == 5, "five Mantra held");
            check(b.hit(CardId::BRILLIANCE, up) == (up ? 16 : 12) + 5, "Brilliance adds the Mantra gained");
            AttackBattle c;
            c.battle.addToBot(Actions::GainMantra(3));
            c.drain();
            c.battle.addToBot(Actions::ChangeStance(Stance::WRATH));
            c.drain();
            check(c.hit(CardId::BRILLIANCE, up) == 2 * ((up ? 16 : 12) + 3), "and Wrath doubles the sum");
        }
    }

    {   // Bowling Bash: one hit at the chosen target per living monster.
        for (const bool up : {false, true}) {
            AttackBattle b(MonsterEncounter::THREE_CULTIST);
            check(b.hitAt(CardId::BOWLING_BASH, up, 1) == 3 * (up ? 10 : 7), "three living monsters, three hits");
            check(b.hp(0) == 3000 && b.hp(2) == 3000, "all of them at the target");
            AttackBattle c(MonsterEncounter::THREE_CULTIST);
            c.battle.monsters.arr[2].curHp = 0;
            check(c.hitAt(CardId::BOWLING_BASH, up, 0) == 2 * (up ? 10 : 7), "a dead monster adds no hit");
        }
    }

    {   // Consecrate and Conclude hit every enemy; Conclude then ends the turn.
        for (const bool up : {false, true}) {
            AttackBattle b(MonsterEncounter::THREE_CULTIST);
            b.hitAt(CardId::CONSECRATE, up, 0);
            for (int i = 0; i < 3; ++i) check(b.hp(i) == 3000 - (up ? 8 : 5), "Consecrate hits all");
            AttackBattle c(MonsterEncounter::THREE_CULTIST);
            const int turn = c.battle.turn;
            c.hitAt(CardId::CONCLUDE, up, 0);
            for (int i = 0; i < 3; ++i) check(c.hp(i) == 3000 - (up ? 16 : 12), "Conclude hits all");
            check(c.battle.turn == turn + 1, "Conclude ends the turn");
        }
    }

    {   // Ragnarok: 5 (6) hits of 5 (6) at random living monsters.
        for (const bool up : {false, true}) {
            AttackBattle b;
            check(b.hit(CardId::RAGNAROK, up) == (up ? 36 : 25), "single target takes every hit");
            AttackBattle c(MonsterEncounter::THREE_CULTIST);
            c.hitAt(CardId::RAGNAROK, up, 0);
            int total = 0;
            for (int i = 0; i < 3; ++i) total += 3000 - c.hp(i);
            check(total == (up ? 36 : 25), "three targets share the hits");
            check(c.battle.cardRandomRng.counter >= 5, "each hit rolls cardRandomRng with several targets alive");
        }
    }
    return 0;
}
