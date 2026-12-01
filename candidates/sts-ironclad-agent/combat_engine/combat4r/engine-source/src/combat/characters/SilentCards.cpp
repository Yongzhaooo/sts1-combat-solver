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
                // Shiv.java: damage, exhausts (Cards.h). AccuracyPower adds its amount to the
                // base damage of every Shiv, including ones already in hand or a pile, so
                // reading it at play time gives the same number.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, (up ? 6 : 4) + bc.player.getStatus<PS::ACCURACY>())));
                return true;

            // M1b powers group
            case CardId::ACCURACY:
                bc.addToBot(Actions::BuffPlayer<PS::ACCURACY>(up ? 6 : 4));
                return true;

            case CardId::BLADE_DANCE:
                bc.addToBot(Actions::MakeTempCardInHand(CardId::SHIV, false, up ? 4 : 3));
                return true;

            case CardId::CLOAK_AND_DAGGER:
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(6)));
                bc.addToBot(Actions::MakeTempCardInHand(CardId::SHIV, false, up ? 2 : 1));
                return true;

            case CardId::INFINITE_BLADES:
                bc.addToBot(Actions::BuffPlayer<PS::INFINITE_BLADES>(1));
                return true;

            case CardId::A_THOUSAND_CUTS:
                bc.addToBot(Actions::BuffPlayer<PS::THOUSAND_CUTS>(up ? 2 : 1));
                return true;

            case CardId::AFTER_IMAGE:
                bc.addToBot(Actions::BuffPlayer<PS::AFTER_IMAGE>(1));
                return true;

            case CardId::FOOTWORK:
                bc.addToBot(Actions::BuffPlayer<PS::DEXTERITY>(up ? 3 : 2));
                return true;

            case CardId::BLUR:
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(up ? 8 : 5)));
                bc.addToBot(Actions::BuffPlayer<PS::BLUR>(1));
                return true;

            case CardId::CALTROPS:
                bc.addToBot(Actions::BuffPlayer<PS::THORNS>(up ? 5 : 3));
                return true;

            case CardId::NOXIOUS_FUMES:
                bc.addToBot(Actions::BuffPlayer<PS::NOXIOUS_FUMES>(up ? 3 : 2));
                return true;

            case CardId::ENVENOM:
                bc.addToBot(Actions::BuffPlayer<PS::ENVENOM>(1));
                return true;

            default:
                return false;
        }
    }

}
