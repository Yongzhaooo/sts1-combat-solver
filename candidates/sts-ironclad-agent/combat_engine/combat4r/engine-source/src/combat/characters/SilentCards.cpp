#include "combat/CharacterCards.h"
#include "combat/BattleContext.h"

#include <algorithm>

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

            // ---- M1b attacks group (Silent attacks) ----
            case CardId::PREDATOR:
                // Predator.java: damage, then DrawCardNextTurnPower(p, 2).
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 20 : 15)));
                bc.addToBot(Actions::BuffPlayer<PS::DRAW_CARD_NEXT_TURN>(2));
                return true;

            case CardId::SLICE:
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 9 : 6)));
                return true;

            case CardId::DASH:
                // Dash.java: block first, then damage.
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(up ? 13 : 10)));
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 13 : 10)));
                return true;

            case CardId::GLASS_KNIFE: {
                // GlassKnife.java: two hits, then ModifyDamageAction(uuid, -2), floored at 0. specialData
                // holds the total taken off (2 per play); every instance with the uuid shrinks, like
                // Steam Barrier's block. The game keeps this in baseDamage, which importers convert.
                const int base = std::max(0, (up ? 12 : 8) - static_cast<int>(c.specialData));
                const int damage = bc.calculateCardDamage(c, t, base);
                bc.addToBot(Actions::AttackEnemy(t, damage));
                bc.addToBot(Actions::AttackEnemy(t, damage));
                // baseDamage cannot go below 0, so the stored total stops at the printed base.
                const auto shrink = [id = c.uniqueId](CardInstance &x) {
                    if (x.uniqueId == id) {
                        x.specialData = static_cast<std::int16_t>(std::min<int>(x.isUpgraded() ? 12 : 8, x.specialData + 2));
                    }
                };
                if (bc.curCardQueueItem.purgeOnUse) {
                    // The original is already filed (discard, exhaust, Rebound's draw pile or hand).
                    for (int i = 0; i < bc.cards.cardsInHand; ++i) shrink(bc.cards.hand[i]);
                    for (auto &x : bc.cards.drawPile) shrink(x);
                    for (auto &x : bc.cards.discardPile) shrink(x);
                    for (auto &x : bc.cards.exhaustPile) shrink(x);
                }
                for (int i = 0; i < bc.cardQueue.size; ++i) {
                    auto &pending = bc.cardQueue.arr[(bc.cardQueue.frontIdx + i) % CardQueue::capacity];
                    if (!pending.isEndTurn) shrink(pending.card);
                }
                shrink(bc.curCardQueueItem.card);
                return true;
            }

            case CardId::SNEAKY_STRIKE: // Underhanded Strike
                // SneakyStrike.java: damage, then GainEnergyIfDiscardAction(2), checked when it resolves.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 16 : 12)));
                bc.addToBot({[] (BattleContext &bc) {
                    if (bc.player.cardsDiscardedThisTurn > 0) {
                        bc.player.gainEnergy(2);
                    }
                }});
                return true;

            case CardId::DAGGER_SPRAY: {
                // DaggerSpray.java: two DamageAllEnemiesAction, same multiDamage.
                const auto matrix = bc.calculateCardDamageMatrix(c, up ? 6 : 4);
                bc.addToBot(Actions::AttackAllEnemy(matrix));
                bc.addToBot(Actions::AttackAllEnemy(matrix));
                return true;
            }

            case CardId::GRAND_FINALE:
                // Playable only with an empty draw pile (HandPlayRules, CardInstance.cpp).
                bc.addToBot(Actions::AttackAllEnemy(bc.calculateCardDamageMatrix(c, up ? 60 : 50)));
                return true;

            case CardId::DAGGER_THROW:
                // DaggerThrow.java: damage, draw 1, DiscardAction(1) (as Survivor).
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 12 : 9)));
                bc.addToBot(Actions::DrawCards(1));
                bc.addToBot({[] (BattleContext &bc) {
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

            case CardId::SKEWER: {
                // Skewer.java -> SkewerAction: X hits queued at the bottom, then the pool is emptied
                // unless the card was free. Same energyOnUse handling as Whirlwind.
                auto &item = bc.curCardQueueItem;
                if (!item.ignoreEnergyTotal && bc.player.energy < item.energyOnUse) {
                    item.energyOnUse = bc.player.energy;
                }
                const int damage = bc.calculateCardDamage(c, t, up ? 10 : 7);
                const int energy = item.energyOnUse;
                const bool free = item.freeToPlay || c.freeToPlayOnce;
                bc.addToBot({[=] (BattleContext &bc) {
                    const int hits = energy + (bc.player.hasRelic<RelicId::CHEMICAL_X>() ? 2 : 0);
                    if (hits > 0) {
                        for (int i = 0; i < hits; ++i) {
                            bc.addToBot(Actions::AttackEnemy(t, damage));
                        }
                        if (!free) {
                            bc.player.useEnergy(bc.player.energy);
                        }
                    }
                }});
                return true;
            }

            case CardId::DIE_DIE_DIE:
                bc.addToBot(Actions::AttackAllEnemy(bc.calculateCardDamageMatrix(c, up ? 17 : 13)));
                return true;

            case CardId::HEEL_HOOK: {
                // HeelHook.java: damage, then (if the target is Weak) gain 1 energy and draw 1.
                const bool weak = bc.monsters.arr[t].hasStatus<MS::WEAK>();
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 8 : 5)));
                if (weak) {
                    bc.addToBot(Actions::GainEnergy(1));
                    bc.addToBot(Actions::DrawCards(1));
                }
                return true;
            }

            case CardId::FLYING_KNEE:
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 11 : 8)));
                bc.addToBot(Actions::BuffPlayer<PS::ENERGIZED>(1));
                return true;

            case CardId::FINISHER: {
                // FinisherAction (DamagePerAttackPlayedAction): one top-queued hit per attack played this
                // turn, not counting Finisher itself (already counted by onUseAttackCard).
                const int damage = bc.calculateCardDamage(c, t, up ? 8 : 6);
                bc.addToBot({[=] (BattleContext &bc) {
                    if (bc.monsters.arr[t].curHp <= 0) {
                        return;
                    }
                    const int hits = bc.player.attacksPlayedThisTurn - 1;
                    for (int i = 0; i < hits; ++i) {
                        bc.addToTop(Actions::AttackEnemy(t, damage));
                    }
                }});
                return true;
            }

            case CardId::BACKSTAB:
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 15 : 11)));
                return true;

            case CardId::BANE: {
                // Bane.java: damage, then BaneAction: a second hit if the target is Poisoned when it resolves.
                const int damage = bc.calculateCardDamage(c, t, up ? 10 : 7);
                bc.addToBot(Actions::AttackEnemy(t, damage));
                bc.addToBot({[=] (BattleContext &bc) {
                    if (bc.monsters.arr[t].hasStatus<MS::POISON>()) {
                        bc.addToTop(Actions::AttackEnemy(t, damage));
                    }
                }});
                return true;
            }

            case CardId::FLECHETTES: {
                // FlechetteAction: one top-queued hit per Skill in hand when it resolves.
                const int damage = bc.calculateCardDamage(c, t, up ? 6 : 4);
                bc.addToBot({[=] (BattleContext &bc) {
                    for (int i = 0; i < bc.cards.cardsInHand; ++i) {
                        if (bc.cards.hand[i].getType() == CardType::SKILL) {
                            bc.addToTop(Actions::AttackEnemy(t, damage));
                        }
                    }
                }});
                return true;
            }

            case CardId::MASTERFUL_STAB:
                // Cost rises 1 per HP lost (CardInstance::tookDamage, base cost 0 in Cards.h).
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 16 : 12)));
                return true;

            case CardId::EVISCERATE: {
                // Cost drop per discard: BattleContext::onManualDiscard and CardManager::draw.
                const int damage = bc.calculateCardDamage(c, t, up ? 9 : 7);
                for (int i = 0; i < 3; ++i) {
                    bc.addToBot(Actions::AttackEnemy(t, damage));
                }
                return true;
            }

            case CardId::RIDDLE_WITH_HOLES: {
                const int damage = bc.calculateCardDamage(c, t, up ? 4 : 3);
                for (int i = 0; i < 5; ++i) {
                    bc.addToBot(Actions::AttackEnemy(t, damage));
                }
                return true;
            }

            case CardId::UNLOAD:
                // Unload.java: damage, then UnloadAction: DiscardSpecificCardAction (top-queued, in hand
                // order) for every non-Attack card in hand when it resolves.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 18 : 14)));
                bc.addToBot({[] (BattleContext &bc) {
                    for (int i = 0; i < bc.cards.cardsInHand; ++i) {
                        const auto id = bc.cards.hand[i].uniqueId;
                        if (bc.cards.hand[i].getType() == CardType::ATTACK) {
                            continue;
                        }
                        bc.addToTop({[id] (BattleContext &bc) {
                            for (int j = 0; j < bc.cards.cardsInHand; ++j) {
                                if (bc.cards.hand[j].uniqueId == id) {
                                    bc.chooseDiscardOneCard(j);
                                    bc.onCardDrawOrDiscard();
                                    return;
                                }
                            }
                        }});
                    }
                }});
                return true;

            case CardId::ALL_OUT_ATTACK:
                // AllOutAttack.java: damage all, then DiscardAction(1, random): a 1-card hand is discarded
                // with no RNG, otherwise cardRandomRng picks.
                bc.addToBot(Actions::AttackAllEnemy(bc.calculateCardDamageMatrix(c, up ? 14 : 10)));
                bc.addToBot({[] (BattleContext &bc) {
                    const int n = bc.cards.cardsInHand;
                    if (n == 0) {
                        return;
                    }
                    bc.chooseDiscardOneCard(n == 1 ? 0 : bc.cards.getRandomCardIdxInHand(bc.cardRandomRng));
                    bc.onCardDrawOrDiscard();
                }});
                return true;

            case CardId::POISONED_STAB:
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 8 : 6)));
                // ApplyPowerAction: Snecko Skull adds 1 to a Poison the player applies.
                bc.addToBot(Actions::DebuffEnemy<MS::POISON>(t, (up ? 4 : 3) + (bc.player.hasRelic<RelicId::SNECKO_SKULL>() ? 1 : 0), false));
                return true;

            case CardId::SUCKER_PUNCH:
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 9 : 7)));
                bc.addToBot(Actions::DebuffEnemy<MS::WEAK>(t, up ? 2 : 1, false));
                return true;

            case CardId::QUICK_SLASH:
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 12 : 8)));
                bc.addToBot(Actions::DrawCards(1));
                return true;

            case CardId::ENDLESS_AGONY:
                // Exhausts (Cards.h); the copy made on draw lives in CardManager::draw.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 6 : 4)));
                return true;

            case CardId::CHOKE:
                // Choke.java: damage, then ChokePower(m, 3 (5)); its HP loss is in BattleContext::useCard.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, 12)));
                bc.addToBot(Actions::DebuffEnemy<MS::CHOKED>(t, up ? 5 : 3, false));
                return true;
            // ---- end M1b attacks group ----

            default:
                return false;
        }
    }

}
