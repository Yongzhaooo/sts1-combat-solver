#include "combat/CharacterCards.h"
#include "combat/BattleContext.h"

namespace sts {

    // Silent cards. To implement one, add its case here, queue its actions exactly as the original
    // game does, and end the case with "return true;". tools/coverage_manifest.py then counts it
    // as implemented. Do not approximate: leave a card out until it can match the original.
    bool useSilentCard(BattleContext &bc) {
        const auto &c = bc.curCardQueueItem.card;
        const auto t = bc.curCardQueueItem.target;
        const bool up = c.isUpgraded();
        switch (c.getId()) {
            case CardId::NEUTRALIZE:
                // Neutralize.java: damage, then WeakPower(m, magicNumber, false).
                // The false keeps the Weak player-sourced: it decays this round.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 4 : 3)));
                bc.addToBot(Actions::DebuffEnemy<MS::WEAK>(t, up ? 2 : 1, false));
                return true;

            case CardId::SURVIVOR:
                // Survivor.java: gain block, then DiscardAction(p, p, 1, false).
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(up ? 11 : 8)));
                bc.addToBot({[] (BattleContext &bc) {
                    // DiscardAction: a hand no larger than the amount is discarded whole
                    // (top card first) with no screen; otherwise pick exactly one.
                    if (bc.cards.cardsInHand == 0) {
                        return;
                    }
                    if (bc.cards.cardsInHand == 1) {
                        bc.chooseDiscardOneCard(0);
                    } else {
                        bc.openSimpleCardSelectScreen(CardSelectTask::DISCARD_ONE, 1);
                    }
                }});
                return true;

            case CardId::SHIV:
                // Shiv.java: damage, exhausts (Cards.h). Accuracy's bonus belongs to the
                // card's base damage in Java; the Accuracy power is not in the engine yet (M1b).
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 6 : 4)));
                return true;

            default:
                return false;
        }
    }

}
