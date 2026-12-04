// Watcher attacks that read the card played before them (Crush Joints, Follow Up, Sash Whip), Talk to the Hand's
// Block Return, Signature Move's hand condition, and the scry attacks (Cut Through Fate, Just Lucky).
#include "watcher_attack_battle.h"

using namespace sts;

WATCHER_TEST_MAIN

int run() {
    for (const bool up : {false, true}) {
        {   // Crush Joints: Vulnerable 1 (2) only when the previous card was a Skill. The history spans turns.
            AttackBattle none;
            none.hit(CardId::CRUSH_JOINTS, up);
            check(none.battle.monsters.arr[0].getStatus<MS::VULNERABLE>() == 0, "no earlier card: no Vulnerable");
            AttackBattle skill;
            skill.hit(CardId::DEFEND_PURPLE);
            skill.hit(CardId::CRUSH_JOINTS, up);
            check(skill.battle.monsters.arr[0].getStatus<MS::VULNERABLE>() == (up ? 2 : 1), "after a Skill");
            AttackBattle attack;
            attack.hit(CardId::STRIKE_PURPLE);
            attack.hit(CardId::CRUSH_JOINTS, up);
            check(attack.battle.monsters.arr[0].getStatus<MS::VULNERABLE>() == 0, "after an Attack: none");
            AttackBattle turns;
            turns.hit(CardId::DEFEND_PURPLE);
            turns.endTurn();
            turns.battle.cards.cardsInHand = 0; // the Defend that came back with the new hand is not under test
            turns.hit(CardId::CRUSH_JOINTS, up);
            check(turns.battle.monsters.arr[0].getStatus<MS::VULNERABLE>() == (up ? 2 : 1), "the Skill from the last turn counts");
        }
        {   // Follow Up: one energy when the previous card was an Attack. Costs 1, so the pool ends where it began.
            AttackBattle none;
            none.hit(CardId::FOLLOW_UP, up);
            check(none.battle.player.energy == 9, "no earlier card: no energy");
            AttackBattle attack;
            attack.hit(CardId::STRIKE_PURPLE);
            const int before = attack.battle.player.energy;
            attack.hit(CardId::FOLLOW_UP, up);
            check(attack.battle.player.energy == before, "after an Attack: the cost is repaid");
            AttackBattle skill;
            skill.hit(CardId::DEFEND_PURPLE);
            const int skillBefore = skill.battle.player.energy;
            skill.hit(CardId::FOLLOW_UP, up);
            check(skill.battle.player.energy == skillBefore - 1, "after a Skill: no energy");
        }
        {   // Sash Whip: Weak 1 (2) when the previous card was an Attack.
            AttackBattle none;
            none.hit(CardId::SASH_WHIP, up);
            check(none.battle.monsters.arr[0].getStatus<MS::WEAK>() == 0, "no earlier card: no Weak");
            AttackBattle attack;
            attack.hit(CardId::STRIKE_PURPLE);
            attack.hit(CardId::SASH_WHIP, up);
            check(attack.battle.monsters.arr[0].getStatus<MS::WEAK>() == (up ? 2 : 1), "after an Attack");
            AttackBattle skill;
            skill.hit(CardId::DEFEND_PURPLE);
            skill.hit(CardId::SASH_WHIP, up);
            check(skill.battle.monsters.arr[0].getStatus<MS::WEAK>() == 0, "after a Skill: none");
        }
        {   // Talk to the Hand: Block Return 2 (3) on the target; each later attack on it gives that much block, and Artifact stops it.
            AttackBattle b;
            b.hit(CardId::TALK_TO_THE_HAND, up);
            check(AttackBattle::inPile(b.battle.cards.exhaustPile, CardId::TALK_TO_THE_HAND), "it exhausts");
            check(b.battle.monsters.arr[0].getStatus<MS::BLOCK_RETURN>() == (up ? 3 : 2), "Block Return applied");
            b.battle.player.block = 0;
            b.hit(CardId::STRIKE_PURPLE);
            check(b.battle.player.block == (up ? 3 : 2), "the next attack gives block");
            b.battle.monsters.arr[0].block = 100;
            b.hit(CardId::STRIKE_PURPLE);
            check(b.battle.player.block == 2 * (up ? 3 : 2), "a fully blocked attack still gives block");
            AttackBattle art;
            art.battle.monsters.arr[0].buff<MS::ARTIFACT>(1);
            art.hit(CardId::TALK_TO_THE_HAND, up);
            check(art.battle.monsters.arr[0].getStatus<MS::BLOCK_RETURN>() == 0, "Artifact stops the debuff");
        }
        {   // Cut Through Fate: damage, scry 2 (3), then draw 1 once the picks are made.
            AttackBattle b;
            for (int i = 0; i < 5; ++i) b.battle.cards.createTempCardInDrawPile(0, CardInstance(CardId::STRIKE_PURPLE));
            b.hit(CardId::CUT_THROUGH_FATE, up);
            check(b.battle.inputState == InputState::CARD_SELECT && b.battle.cardSelectInfo.cardSelectTask == CardSelectTask::SCRY, "scry opens");
            check(b.battle.cardSelectInfo.pickCount == (up ? 3 : 2), "scry amount");
            check(b.battle.cards.cardsInHand == 0, "the draw waits for the scry");
            b.pick(0b1);
            check(b.battle.cards.cardsInHand == 1 && b.battle.cards.discardPile.size() == 2, "one card scried away (plus the played one), one drawn");
        }
        {   // Just Lucky: scry 1 (2), block 2 (3), damage 3 (4); the block lands at once, the damage after the picks.
            AttackBattle b;
            for (int i = 0; i < 3; ++i) b.battle.cards.createTempCardInDrawPile(0, CardInstance(CardId::STRIKE_PURPLE));
            b.battle.cards.createTempCardInHand(CardInstance(CardId::JUST_LUCKY, up));
            search::Action(search::ActionType::CARD, 0, 0).execute(b.battle);
            check(b.battle.cardSelectInfo.cardSelectTask == CardSelectTask::SCRY && b.battle.cardSelectInfo.pickCount == (up ? 2 : 1), "scry first");
            check(b.hp() == 3000 && b.battle.player.block == 0, "nothing else has resolved");
            b.pick(0);
            check(b.battle.player.block == (up ? 3 : 2) && b.hp() == 3000 - (up ? 4 : 3), "then block, then damage");
        }
    }

    {   // Signature Move is playable only when no other Attack is in the hand.
        AttackBattle b;
        check(b.playable(CardId::SIGNATURE_MOVE), "alone it plays");
        check(b.playable(CardId::DEFEND_PURPLE), "a Skill in hand");
        AttackBattle c;
        c.battle.cards.createTempCardInHand(CardInstance(CardId::SIGNATURE_MOVE));
        c.battle.cards.createTempCardInHand(CardInstance(CardId::DEFEND_PURPLE));
        check(search::Action(search::ActionType::CARD, 0, 0).isValidAction(c.battle), "with a Skill beside it");
        c.battle.cards.createTempCardInHand(CardInstance(CardId::STRIKE_PURPLE));
        check(!search::Action(search::ActionType::CARD, 0, 0).isValidAction(c.battle), "another Attack blocks it");
        AttackBattle d;
        d.battle.cards.createTempCardInHand(CardInstance(CardId::SIGNATURE_MOVE));
        d.battle.cards.createTempCardInHand(CardInstance(CardId::SIGNATURE_MOVE));
        check(!search::Action(search::ActionType::CARD, 0, 0).isValidAction(d.battle), "two Signature Moves block each other");
    }
    return 0;
}
