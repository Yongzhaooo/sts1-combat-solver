#include "combat/CharacterCards.h"
#include "combat/BattleContext.h"
#include "combat/WatcherSkillsMZ.h"

namespace sts {

    // Watcher cards. To implement one, add its case here, queue its actions exactly as the original
    // game does, and end the case with "return true;". tools/coverage_manifest.py then counts it
    // as implemented. Do not approximate: leave a card out until it can match the original.
    bool useWatcherCard(BattleContext &bc) {
        const auto &c = bc.curCardQueueItem.card;
        const auto t = bc.curCardQueueItem.target;
        const bool up = c.isUpgraded();
        if (useWatcherAttackCard(bc)) return true;
        if (useWatcherSkillsALCard(bc)) return true;
        switch (c.getId()) {
            case CardId::VAULT:
                bc.skipMonsterTurn = true;
                // Vault.use queues SkipEnemiesTurnAction and PressEndTurnButtonAction; the latter calls callEndTurnEarlySequence, whose
                // UseCardActions for the queued autoplay cards go to the bottom, behind Vault's own UseCardAction. Doing it inline queued them
                // ahead of OnAfterCardUsed, which then filed the last of them (a Power, already emptied) as Vault.
                bc.addToBot({[](BattleContext &bc) { bc.callEndTurnEarlySequence(); }});
                return true;

            case CardId::ERUPTION:
                // Eruption.java: the attack is queued before the stance change, so its own damage is
                // still calculated in the stance the card is leaving. upgrade() only calls
                // upgradeBaseCost(1), so the damage is 9 at both levels and the cost drops to 1.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, 9)));
                bc.addToBot(Actions::ChangeStance(Stance::WRATH));
                return true;

            case CardId::VIGILANCE:
                // Vigilance.java: block first, then Calm. upgrade() calls upgradeBlock(4) -> 12;
                // the cost stays 2 at both levels.
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(up ? 12 : 8)));
                bc.addToBot(Actions::ChangeStance(Stance::CALM));
                return true;

            case CardId::WISH:
                // Wish.java: ChooseOneAction(BecomeAlmighty, FameAndFortune, LiveForever), each upgraded when Wish is.
                // Cost 3, exhaust; applyPowers and calculateCardDamage are overridden to nothing.
                bc.addToBot(Actions::ChooseOneAction(up ? 2 : 1));
                return true;

            // ---- Generated cards (cards/tempCards, cards/optionCards) ----

            case CardId::MIRACLE:
                // Miracle.java: GainEnergyAction(1), 2 upgraded. Exhaust and Retain come from the card tables.
                bc.addToBot(Actions::GainEnergy(up ? 2 : 1));
                return true;

            case CardId::SMITE:
                // Smite.java: baseDamage 12, upgradeDamage(4).
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 16 : 12)));
                return true;

            case CardId::SAFETY:
                // Safety.java: baseBlock 12, upgradeBlock(4).
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(up ? 16 : 12)));
                return true;

            case CardId::INSIGHT:
                // Insight.java: DrawCardAction(magicNumber 2, upgradeMagicNumber(1)).
                bc.addToBot(Actions::DrawCards(up ? 3 : 2));
                return true;

            case CardId::THROUGH_VIOLENCE:
                // ThroughViolence.java: baseDamage 20, upgradeDamage(10).
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 30 : 20)));
                return true;

            case CardId::EXPUNGER: {
                // Expunger.java: magicNumber hits of damage (9, upgradeDamage(6)). setX stored the count when
                // Conjure Blade made the card; it lives in specialData and an upgrade does not change it.
                // Each DamageAction is queued up front with the same damage.
                const int damage = bc.calculateCardDamage(c, t, up ? 15 : 9);
                for (int i = 0; i < c.specialData; ++i) {
                    bc.addToBot(Actions::AttackEnemy(t, damage));
                }
                return true;
            }

            case CardId::BETA:
                // Beta.java: MakeTempCardInDrawPileAction(Omega copy, 1, randomSpot). upgradeBaseCost(1).
                bc.addToBot(Actions::MakeTempCardInDrawPile(CardInstance(CardId::OMEGA), 1, true));
                return true;

            case CardId::OMEGA:
                // Omega.java: ApplyPowerAction(OmegaPower(magicNumber 50, upgradeMagicNumber(10))).
                bc.addToBot(Actions::BuffPlayer<PS::OMEGA>(up ? 60 : 50));
                return true;

            case CardId::BECOME_ALMIGHTY:
            case CardId::FAME_AND_FORTUNE:
            case CardId::LIVE_FOREVER:
                // use() is onChoseThisOption(); the cards cost -2 and only Wish's choice reaches them.
                watcherChooseWishOption(bc, c.getId(), up);
                return true;

            default:
                if (useWatcherPowerCard(bc)) return true;
                return useWatcherSkillsMZCard(bc);
        }
    }

    // AbstractCard.triggerExhaustedCardsOnStanceChange for every discard pile card, after a stance change.
    void watcherOnStanceChanged(BattleContext &bc) {
        for (const auto &c : bc.cards.discardPile) {
            switch (c.getId()) {
                case CardId::FLURRY_OF_BLOWS:
                    // FlurryOfBlows.java: addToBot(DiscardToHandAction(this)).
                    bc.addToBot(Actions::DiscardToHand(c.uniqueId));
                    break;
                default:
                    break;
            }
        }
    }

    // AbstractCard.triggerOnScry for every discard pile card, after the scry's picks were discarded.
    void watcherOnScryResolved(BattleContext &bc) {
        for (const auto &c : bc.cards.discardPile) {
            switch (c.getId()) {
                case CardId::WEAVE:
                    // Weave.java: addToBot(DiscardToHandAction(this)).
                    bc.addToBot(Actions::DiscardToHand(c.uniqueId));
                    break;
                default:
                    break;
            }
        }
    }

    void watcherChooseWishOption(BattleContext &bc, CardId id, bool upgraded) {
        switch (id) {
            case CardId::BECOME_ALMIGHTY:
                // BecomeAlmighty.java: StrengthPower(magicNumber 3, upgradeMagicNumber(1)).
                bc.addToBot(Actions::BuffPlayer<PS::STRENGTH>(upgraded ? 4 : 3));
                break;
            case CardId::FAME_AND_FORTUNE: {
                // FameAndFortune.java: GainGoldAction(magicNumber 25, upgradeMagicNumber(5)).
                const int gold = upgraded ? 30 : 25;
                bc.addToBot({[=] (BattleContext &next) { next.player.gainGold(next, gold); }});
                break;
            }
            case CardId::LIVE_FOREVER:
                // LiveForever.java: PlatedArmorPower(magicNumber 6, upgradeMagicNumber(2)).
                bc.addToBot(Actions::BuffPlayer<PS::PLATED_ARMOR>(upgraded ? 8 : 6));
                break;
            default:
                break;
        }
    }

}
