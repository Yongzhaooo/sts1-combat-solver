#include "combat/CharacterCards.h"
#include "combat/BattleContext.h"
#include "game/Game.h"

namespace sts {

    bool useIroncladCard(BattleContext &bc) {
        auto &item = bc.curCardQueueItem;
        auto &c = item.card;
        const auto t = item.target;
        const bool up = c.isUpgraded();

        switch (c.getId()) {
            case CardId::ANGER:
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 8 : 6)) );
                bc.addToBot( Actions::MakeTempCardInDiscard(c, 1) );
                return true;

            case CardId::BASH:
                // technically calculate attack damage is called first, keep note if we optimize addToBot later
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 10 : 8)) );
                bc.addToBot( Actions::DebuffEnemy<MS::VULNERABLE>(t, up ? 3 : 2, false) );
                return true;

            case CardId::BODY_SLAM:
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, bc.player.block)) );
                return true;

            case CardId::BLOOD_FOR_BLOOD:
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 22 : 18)) );
                return true;

            case CardId::BLUDGEON:
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 42 : 32)) );
                return true;

            case CardId::CARNAGE:
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 28 : 20)) );
                return true;

            case CardId::CLASH:
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 18 : 14)) );
                return true;

            case CardId::CLEAVE:  {
                bc.addToBot(Actions::AttackAllEnemy(bc.calculateCardDamageMatrix(c, up ? 11 : 8)));
                return true;
            }

            case CardId::CLOTHESLINE:
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 14 : 12)) );
                bc.addToBot( Actions::DebuffEnemy<MS::WEAK>(t, up ? 3 : 2, false) );
                return true;

            case CardId::DROPKICK:
                // Original Dropkick captures DamageInfo before onUseCard consumes
                // Vigor. Only the vulnerable draw/energy condition is checked later.
                bc.addToBot( Actions::DropkickAction(t, bc.calculateCardDamage(c, t, up ? 8 : 5)) );
                return true;

            case CardId::FEED:
                bc.addToBot( Actions::FeedAction(t, bc.calculateCardDamage(c, t, up ? 12 : 10), up) );
                return true;

            case CardId::FIEND_FIRE:
                bc.addToBot( Actions::FiendFireAction(t, bc.calculateCardDamage(c, t, up ? 10 : 7)) );
                return true;

            case CardId::HEADBUTT:
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 12 : 9)) );
                bc.addToBot( Actions::HeadbuttAction() );
                return true;

            case CardId::HEAVY_BLADE: {
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, 14)) );
                return true;
            }

            case CardId::HEMOKINESIS:
                //  attack enemy should recalculate damage, because we can lose hp and therefore gain strength before the dmg, need to test
               // actually no i dont think that is true ^^
                bc.addToBot( Actions::PlayerLoseHp(2, true) );
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 20 : 15)) );
                return true;

            case CardId::IMMOLATE: {
                bc.addToBot(Actions::AttackAllEnemy(bc.calculateCardDamageMatrix(c, up ? 28 : 21)));
                bc.addToBot( Actions::MakeTempCardInDiscard({CardId::BURN}, 1) );
                return true;
            }

            case CardId::IRON_WAVE: {
                bc.addToBot( Actions::GainBlock(bc.calculateCardBlock(up ? 7 : 5)) );
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 7 : 5)) );
                return true;
            }

            case CardId::PERFECTED_STRIKE: {
                // Original counts the three piles, excluding cards in limbo.
                // Manual damage is calculated before removing the card from hand.
                int strikes = 0;
                for (int i = 0; i < bc.cards.cardsInHand; ++i) strikes += bc.cards.hand[i].isStrikeCard();
                for (const auto &card : bc.cards.drawPile) strikes += card.isStrikeCard();
                for (const auto &card : bc.cards.discardPile) strikes += card.isStrikeCard();
                const int strikeDmg = strikes * (up ? 3 : 2);
                const int baseDamage = 6 + strikeDmg;
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, baseDamage)) );
                return true;
            }

            case CardId::POMMEL_STRIKE:
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 10 : 9)) );
                bc.addToBot( Actions::DrawCards(up  ? 2 : 1) );
                return true;

            case CardId::PUMMEL: {
                const auto attackCount = up ? 5 : 4;
                const auto damage = bc.calculateCardDamage(c, t, 2);
                for (int i = 0; i < attackCount; ++i) {
                    bc.addToBot( Actions::AttackEnemy(t, damage) );
                }
                return true;
            }

            case CardId::RAMPAGE: {
                const int damage = bc.calculateCardDamage(c, t, 8+c.specialData);
                bc.addToBot( Actions::AttackEnemy(t, damage) );

                if (item.purgeOnUse) {
                    bc.cards.findAndUpgradeSpecialData(c.uniqueId, up ? 8 : 5);
                    // Copies share the original card's identity, including pending copies.
                    for (int i = 0; i < bc.cardQueue.size; ++i) {
                        auto &pending = bc.cardQueue.arr[(bc.cardQueue.frontIdx + i) % CardQueue::capacity];
                        if (!pending.isEndTurn && pending.card.uniqueId == c.uniqueId) {
                            pending.card.specialData += up ? 8 : 5;
                        }
                    }
                }
                c.specialData += up ? 8 : 5;

                return true;
            }

            case CardId::REAPER: {
                bc.addToBot(Actions::ReaperAction(bc.calculateCardDamageMatrix(c, up ? 5 : 4)));
                return true;
            }

            case CardId::RECKLESS_CHARGE:
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 10 : 7)) );
                bc.addToBot( Actions::MakeTempCardInDrawPile({CardId::DAZED}, 1, true) );
                return true;

            case CardId::SEARING_BLOW: {
                const int n = c.getUpgradeCount();
                const int baseDmg = n * (n+7) / 2 + 12;
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, baseDmg)) );
                return true;
            }

            case CardId::SEVER_SOUL: // another example of damage being calculated after an action, maybe need a new action to calculate damage later...
                bc.addToBot( Actions::SeverSoulExhaustAction() );
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 22 : 16)) );
                return true;

            case CardId::SWORD_BOOMERANG:
                for (int i = 0; i < (up ? 4 : 3); ++i) {
                    // Each hit's calculateCardDamage reads Vigor; its removal is queued after these.
                    bc.addToBot(Actions::SwordBoomerangAction(3));
                }
                return true;

            case CardId::THUNDERCLAP: {
                bc.addToBot(Actions::AttackAllEnemy(bc.calculateCardDamageMatrix(c, up ? 7 : 4)));
                bc.addToBot( Actions::DebuffAllEnemy<MS::VULNERABLE>(1, false) );
                return true;
            }

            case CardId::TWIN_STRIKE: { // todo test with breaking block on first hit and drill relic
                const int dmg = bc.calculateCardDamage(c, t, up ? 7 : 5);
                bc.addToBot(Actions::AttackEnemy(t, dmg));
                bc.addToBot(Actions::AttackEnemy(t, dmg));
                return true;
            }

            case CardId::UPPERCUT:
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, 13)) );
                bc.addToBot( Actions::DebuffEnemy<MS::WEAK>(t, up ? 2 : 1, false) );
                bc.addToBot( Actions::DebuffEnemy<MS::VULNERABLE>(t, up ? 2 : 1, false) );
                return true;

            case CardId::WHIRLWIND: {
                if (!item.ignoreEnergyTotal && bc.player.energy < item.energyOnUse) {
                    item.energyOnUse = bc.player.energy;
                }
                bc.addToBot(Actions::WhirlwindAction(bc.calculateCardDamageMatrix(c, up ? 8 : 5),
                        item.energyOnUse, item.freeToPlay || c.freeToPlayOnce));
                return true;
            }

            case CardId::WILD_STRIKE:
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 17 : 12)));
                bc.addToBot( Actions::MakeTempCardInDrawPile( CardInstance(CardId::WOUND), 1, true) );
                return true;

            case CardId::ARMAMENTS:
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(5)) );
                if (up) {
                    bc.addToBot(Actions::UpgradeAllCardsInHand());
                } else {
                    bc.addToBot(Actions::ArmamentsAction());
                }
                return true;

            case CardId::BATTLE_TRANCE:
                bc.addToBot( Actions::DrawCards(up ? 4 : 3) );
                bc.addToBot( Actions::DebuffPlayer<PS::NO_DRAW>() );
                return true;

            case CardId::BLOODLETTING:
                bc.addToBot( Actions::PlayerLoseHp(3, true) );
                bc.addToBot( Actions::GainEnergy(up ? 3 : 2) );
                return true;

            case CardId::BURNING_PACT:
                bc.addToBot( Actions::ChooseExhaustOne() );
                bc.addToBot( Actions::DrawCards(up ? 3 : 2) );
                return true;

            case CardId::DISARM:
                bc.addToBot( Actions::DebuffEnemy<MS::STRENGTH>(t, up ? -3 : -2, false) );
                return true;

            case CardId::DOUBLE_TAP:
                bc.addToBot(Actions::BuffPlayer<PS::DOUBLE_TAP>(up ? 2 : 1));
                return true;

            case CardId::DUAL_WIELD:
                bc.addToBot( Actions::DualWieldAction(up ? 2 : 1) );
                return true;

            case CardId::ENTRENCH:
                bc.addToBot(Actions::EntrenchAction());
                return true;

            case CardId::EXHUME:
                bc.addToBot( Actions::ExhumeAction() );
                return true;

            case CardId::FLAME_BARRIER:
                bc.addToBot( Actions::GainBlock(bc.calculateCardBlock(up ? 16 : 12)) );
                bc.addToBot( Actions::BuffPlayer<PS::FLAME_BARRIER>(up ? 6 : 4) );
                return true;

            case CardId::FLEX:
                bc.addToBot( Actions::BuffPlayer<PS::STRENGTH>(up ? 4 : 2) );
                bc.addToBot( Actions::DebuffPlayer<PS::LOSE_STRENGTH>(up ? 4 : 2) );
                return true;

            case CardId::GHOSTLY_ARMOR:
                bc.addToBot( Actions::GainBlock(bc.calculateCardBlock(up  ?  13 : 10)) );
                return true;

            case CardId::HAVOC:
                bc.addToBot( Actions::PlayTopCard(bc.monsters.getRandomMonsterIdx(bc.cardRandomRng, true), true) );
                return true;

            case CardId::IMPERVIOUS:
                bc.addToBot( Actions::GainBlock(bc.calculateCardBlock(up  ?  40 : 30)) );
                return true;

            case CardId::INFERNAL_BLADE:
                bc.addToBot( Actions::InfernalBladeAction() );
                return true;

            case CardId::INTIMIDATE:
                bc.addToBot( Actions::DebuffAllEnemy<MS::WEAK>(up ? 2 : 1, false) ); // game justs adds one for each enemy in order
                return true;

            case CardId::LIMIT_BREAK:
                bc.addToBot( Actions::LimitBreakAction() );
                return true;

            case CardId::OFFERING:
                bc.addToBot( Actions::PlayerLoseHp(6, true) );
                bc.addToBot( Actions::GainEnergy(2) );
                bc.addToBot( Actions::DrawCards(up ? 5 : 3) );
                return true;

            case CardId::POWER_THROUGH:
                bc.addToBot( Actions::MakeTempCardInHand(CardId::WOUND, false, 2) );
                bc.addToBot( Actions::GainBlock(bc.calculateCardBlock(up ? 20 : 15)) );
                return true;

            case CardId::RAGE:
                bc.addToBot( Actions::BuffPlayer<PS::RAGE>(up ? 5 : 3) );
                return true;

            case CardId::SECOND_WIND:
                bc.addToBot( Actions::SecondWindAction(bc.calculateCardBlock(up ? 7 : 5)) );
                return true;

            case CardId::SEEING_RED:
                bc.addToBot( Actions::GainEnergy(2) );
                return true;

            case CardId::SENTINEL:
                bc.addToBot( Actions::GainBlock(bc.calculateCardBlock(up ? 8 : 5)) );
                return true;

            case CardId::SHOCKWAVE:
                bc.addToBot( Actions::DebuffAllEnemy<MS::WEAK>(up ? 5 : 3, false) );
                bc.addToBot( Actions::DebuffAllEnemy<MS::VULNERABLE>(up ? 5 : 3, false) );
                return true;

            case CardId::SHRUG_IT_OFF:
                bc.addToBot( Actions::GainBlock(bc.calculateCardBlock(up ? 11 : 8)) );
                bc.addToBot( Actions::DrawCards(1) );
                return true;

            case CardId::SPOT_WEAKNESS:
                bc.addToBot( Actions::SpotWeaknessAction(t, up ? 4 : 3) );
                return true;

            case CardId::TRUE_GRIT:
                bc.addToBot( Actions::GainBlock(bc.calculateCardBlock(up ? 9 : 7)) );
                if (up) {
                    bc.addToBot( Actions::ChooseExhaustOne() );
                } else {
                    bc.addToBot( Actions::ExhaustRandomCardInHand(1, false) );
                }
                return true;

            case CardId::WARCRY:
                bc.addToBot( Actions::DrawCards(up ? 2 : 1) );
                bc.addToBot( Actions::WarcryAction() );
                return true;

            case CardId::BARRICADE:
                bc.player.setHasStatus<PS::BARRICADE>(true);
                return true;

            case CardId::BERSERK:
                ++bc.player.energyPerTurn;
                bc.addToBot( Actions::DebuffPlayer<PS::VULNERABLE>(up ? 1 : 2, false) );
                return true;

            case CardId::BRUTALITY:
                bc.addToBot( Actions::BuffPlayer<PS::BRUTALITY>(1) );
                return true;

            case CardId::CORRUPTION:
                if (!bc.player.hasStatus<PS::CORRUPTION>()) {
                    // ApplyPowerAction's constructor changes skill costs before
                    // UseCardAction invokes relic callbacks such as Mummified Hand.
                    bc.cards.onBuffCorruption();
                    bc.addToBot(Actions::BuffPlayer<PS::CORRUPTION>());
                }
                return true;

            case CardId::COMBUST:
                bc.addToBot( Actions::BuffPlayer<PS::COMBUST>(up ? 7 : 5) );
                return true;

            case CardId::DEMON_FORM:
                bc.addToBot( Actions::BuffPlayer<PS::DEMON_FORM>(up ? 3 : 2) );
                return true;

            case CardId::DARK_EMBRACE:
                bc.addToBot( Actions::BuffPlayer<PS::DARK_EMBRACE>(1) );
                return true;

            case CardId::EVOLVE:
                bc.addToBot( Actions::BuffPlayer<PS::EVOLVE>(up ? 2 : 1) );
                return true;

            case CardId::FEEL_NO_PAIN:
                bc.addToBot( Actions::BuffPlayer<PS::FEEL_NO_PAIN>(up ? 4 : 3) );
                return true;

            case CardId::FIRE_BREATHING:
                bc.addToBot( Actions::BuffPlayer<PS::FIRE_BREATHING>(up ? 10 : 6) );
                return true;

            case CardId::INFLAME:
                bc.addToBot( Actions::BuffPlayer<PS::STRENGTH>(up ? 3 : 2) );
                return true;

            case CardId::JUGGERNAUT:
                bc.addToBot( Actions::BuffPlayer<PS::JUGGERNAUT>(up ? 7 : 5) );
                return true;

            case CardId::METALLICIZE:
                bc.addToBot( Actions::BuffPlayer<PS::METALLICIZE>(up ? 4 : 3) );
                return true;

            case CardId::RUPTURE:
                bc.addToBot(Actions::BuffPlayer<PS::RUPTURE>(up ? 2 : 1));
                return true;
            default:
                return false;
        }
    }
}
