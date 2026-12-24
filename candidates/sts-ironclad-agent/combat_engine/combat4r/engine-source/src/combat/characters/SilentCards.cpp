#include "combat/CharacterCards.h"
#include "combat/BattleContext.h"
#include "game/Game.h"

#include <algorithm>

namespace sts {

    namespace {
        // Applies Poison through the same artifact and Sadistic path as every other debuff.
        Action poison(int target, int amount) {
            return Actions::DebuffEnemy<MS::POISON>(target, amount, false);
        }

        // BouncingFlaskAction: poisons its target, then hops to a random living monster until
        // numTimes runs out. Both follow-ups go on top, so the poison lands before the next hop.
        Action bouncingFlask(int target, int amount, int numTimes) {
            return {[=] (BattleContext &bc) {
                if (target < 0) {
                    return;
                }
                if (bc.monsters.areMonstersBasicallyDead()) {
                    return;
                }
                if (numTimes > 1) {
                    const int next = bc.monsters.getRandomMonsterIdx(bc.cardRandomRng, true);
                    bc.addToTop(bouncingFlask(next, amount, numTimes - 1));
                }
                if (bc.monsters.arr[target].curHp > 0) {
                    bc.addToTop(poison(target, amount));
                }
            }};
        }

        // DiscardAction (manual, not random) for a hand no larger than the amount: the whole
        // hand goes, top card first, each with its own discard hook.
        void discardWholeHand(BattleContext &bc) {
            const auto firstNewDiscard = bc.cards.discardPile.size();
            while (bc.cards.cardsInHand > 0) {
                bc.chooseDiscardOneCard(bc.cards.cardsInHand - 1);
            }
            bc.landDiscardBatch(firstNewDiscard);
        }

        // DiscardAction(p, p, 1, false): a one-card hand goes without a screen.
        Action discardOne() {
            return {[] (BattleContext &bc) {
                if (bc.monsters.areMonstersBasicallyDead() || bc.cards.cardsInHand == 0) {
                    return;
                }
                if (bc.cards.cardsInHand == 1) {
                    discardWholeHand(bc);
                } else {
                    bc.openSimpleCardSelectScreen(CardSelectTask::DISCARD_ONE, 1);
                }
            }};
        }

        // DrawCardAction(1, EscapePlanAction(block)). The follow-up checks the card the draw
        // took, and a draw that does nothing (No Draw, empty piles, full hand) leaves the
        // draw history empty. An empty draw pile shuffles first, handing the follow-up to the
        // second draw, exactly as DrawCardAction.update does.
        Action escapePlanDraw(int block) {
            return {[=] (BattleContext &bc) {
                if (bc.player.hasStatus<PS::NO_DRAW>()
                        || bc.cards.drawPile.size() + bc.cards.discardPile.size() == 0
                        || bc.cards.cardsInHand == 10) {
                    return;
                }
                if (bc.cards.drawPile.empty()) {
                    bc.addToTop(escapePlanDraw(block));
                    bc.onShuffle();
                    bc.addToTop(Actions::EmptyDeckShuffle());
                    return;
                }
                const bool skill = bc.cards.drawPile.back().getType() == CardType::SKILL;
                bc.drawCards(1);
                bc.addToTop({[=] (BattleContext &bc) {
                    if (skill) {
                        bc.addToTop(Actions::GainBlock(block));
                    }
                }});
            }};
        }
    }

    // Silent cards. To implement one, add its case here, queue its actions exactly as the original
    // game does, and end the case with "return true;". tools/coverage_manifest.py then counts it
    // as implemented. Do not approximate: leave a card out until it can match the original.
    bool useSilentCard(BattleContext &bc) {
        const auto &c = bc.curCardQueueItem.card;
        const auto t = bc.curCardQueueItem.target;
        const bool up = c.isUpgraded();
        switch (c.getId()) {
            case CardId::PIERCING_WAIL:
                // Match the two original enqueue loops. Artifact is checked before
                // the queued Strength debuff consumes it, not after execution.
                for (int i = 0; i < bc.monsters.monsterCount; ++i) {
                    if (bc.monsters.arr[i].isTargetable())
                        bc.addToBot(Actions::DebuffEnemy<MS::STRENGTH>(i, up ? -8 : -6, false));
                }
                for (int i = 0; i < bc.monsters.monsterCount; ++i) {
                    if (bc.monsters.arr[i].isTargetable() && !bc.monsters.arr[i].hasStatus<MS::ARTIFACT>())
                        bc.addToBot(Actions::BuffEnemy<MS::SHACKLED>(i, up ? 8 : 6));
                }
                return true;

            case CardId::WRAITH_FORM:
                bc.addToBot( Actions::BuffPlayer<PS::INTANGIBLE>(up ? 3 : 2) );
                bc.addToBot( Actions::DebuffPlayer<PS::WRAITH_FORM>(1) );
                return true;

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
                bc.addToBot(Actions::DebuffEnemy<MS::POISON>(t, up ? 4 : 3, false));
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
            // ---- M1b group "skills": Silent skills and poison ----
            case CardId::DODGE_AND_ROLL: {
                // DodgeAndRoll.java: GainBlockAction(block), then NextTurnBlockPower(block).
                // Both read the card's modified block (Dexterity, Frail).
                const int block = bc.calculateCardBlock(up ? 6 : 4);
                bc.addToBot(Actions::GainBlock(block));
                bc.addToBot(Actions::BuffPlayer<PS::NEXT_TURN_BLOCK>(block));
                return true;
            }

            case CardId::OUTMANEUVER:
                // Outmaneuver.java: EnergizedPower(2), 3 upgraded.
                bc.addToBot(Actions::BuffPlayer<PS::ENERGIZED>(up ? 3 : 2));
                return true;

            case CardId::DEFLECT:
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(up ? 7 : 4)));
                return true;

            case CardId::BACKFLIP:
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(up ? 8 : 5)));
                bc.addToBot(Actions::DrawCards(2));
                return true;

            case CardId::CRIPPLING_CLOUD:
                // CripplingPoison.java: for every monster not dead or dying, Poison then Weak 2
                // (player-sourced), each its own bottom action. Skipped when the fight is decided.
                if (!bc.monsters.areMonstersBasicallyDead()) {
                    for (int i = 0; i < bc.monsters.monsterCount; ++i) {
                        if (bc.monsters.arr[i].isTargetable()) {
                            bc.addToBot(poison(i, up ? 7 : 4));
                            bc.addToBot(Actions::DebuffEnemy<MS::WEAK>(i, 2, false));
                        }
                    }
                }
                return true;

            case CardId::ACROBATICS:
                // Acrobatics.java: DrawCardAction(magic), then DiscardAction(p, p, 1, false).
                bc.addToBot(Actions::DrawCards(up ? 4 : 3));
                bc.addToBot(discardOne());
                return true;

            case CardId::DEADLY_POISON:
                bc.addToBot(poison(t, up ? 7 : 5));
                return true;

            case CardId::BOUNCING_FLASK: {
                // BouncingFlask.java: the first target is rolled now, the flask action is queued after.
                const int first = bc.monsters.getRandomMonsterIdx(bc.cardRandomRng, true);
                bc.addToBot(bouncingFlask(first, 3, up ? 4 : 3));
                return true;
            }

            case CardId::CATALYST:
                // DoublePoisonAction / TriplePoisonAction (upgraded): re-applies the current Poison
                // once (twice upgraded) on top of the queue; nothing happens without Poison.
                bc.addToBot({[=] (BattleContext &bc) {
                    if (t < 0 || t >= bc.monsters.monsterCount || !bc.monsters.arr[t].hasStatus<MS::POISON>()) {
                        return;
                    }
                    const int current = bc.monsters.arr[t].getStatus<MS::POISON>();
                    bc.addToTop(poison(t, up ? current * 2 : current));
                }});
                return true;

            case CardId::CORPSE_EXPLOSION:
                bc.addToBot(poison(t, up ? 9 : 6));
                bc.addToBot(Actions::DebuffEnemy<MS::CORPSE_EXPLOSION>(t, 1, false));
                return true;

            case CardId::ESCAPE_PLAN:
                bc.addToBot(escapePlanDraw(bc.calculateCardBlock(up ? 5 : 3)));
                return true;

            case CardId::LEG_SWEEP:
                // LegSweep.java: Weak (player-sourced) first, then the block.
                bc.addToBot(Actions::DebuffEnemy<MS::WEAK>(t, up ? 3 : 2, false));
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(up ? 14 : 11)));
                return true;

            case CardId::TERROR:
                bc.addToBot(Actions::DebuffEnemy<MS::VULNERABLE>(t, 99, false));
                return true;

            case CardId::MALAISE: {
                // MalaiseAction: X (+1 upgraded, +2 Chemical X) Strength down and Weak up, then the
                // pool is emptied unless the card was free. Nothing happens for X <= 0.
                auto &item = bc.curCardQueueItem;
                if (!item.ignoreEnergyTotal && bc.player.energy < item.energyOnUse) {
                    item.energyOnUse = bc.player.energy;
                }
                const int effect = item.energyOnUse + (up ? 1 : 0)
                    + (bc.player.hasRelic<R::CHEMICAL_X>() ? 2 : 0);
                const bool free = item.freeToPlay || c.freeToPlayOnce;
                bc.addToBot({[=] (BattleContext &bc) {
                    if (effect <= 0) {
                        return;
                    }
                    bc.addToBot(Actions::DebuffEnemy<MS::STRENGTH>(t, -effect, false));
                    bc.addToBot(Actions::DebuffEnemy<MS::WEAK>(t, effect, false));
                    if (!free) {
                        bc.player.useEnergy(bc.player.energy);
                    }
                }});
                return true;
            }

            case CardId::BURST:
                bc.addToBot(Actions::BuffPlayer<PS::BURST>(up ? 2 : 1));
                return true;

            case CardId::BULLET_TIME:
                // BulletTime.java: NoDrawPower, then ApplyBulletTimeAction sets every hand card's
                // turn cost to 0 (setCostForTurn leaves X and unplayable costs alone).
                bc.addToBot(Actions::DebuffPlayer<PS::NO_DRAW>()); // a debuff: Artifact absorbs it
                bc.addToBot({[] (BattleContext &bc) {
                    for (int i = 0; i < bc.cards.cardsInHand; ++i) {
                        bc.cards.hand[i].setCostForTurn(0);
                    }
                }});
                return true;

            case CardId::ADRENALINE:
                bc.addToBot(Actions::GainEnergy(up ? 2 : 1));
                bc.addToBot(Actions::DrawCards(2));
                return true;

            case CardId::PHANTASMAL_KILLER:
                bc.addToBot(Actions::BuffPlayer<PS::PHANTASMAL>(1));
                return true;

            case CardId::DOPPELGANGER: {
                // DoppelgangerAction: X (+1 upgraded, +2 Chemical X) Energized and Draw Card Next
                // Turn, then the pool is emptied unless free. Nothing for X <= 0.
                auto &item = bc.curCardQueueItem;
                if (!item.ignoreEnergyTotal && bc.player.energy < item.energyOnUse) {
                    item.energyOnUse = bc.player.energy;
                }
                const int effect = item.energyOnUse + (up ? 1 : 0)
                    + (bc.player.hasRelic<R::CHEMICAL_X>() ? 2 : 0);
                const bool free = item.freeToPlay || c.freeToPlayOnce;
                bc.addToBot({[=] (BattleContext &bc) {
                    if (effect <= 0) {
                        return;
                    }
                    bc.addToBot(Actions::BuffPlayer<PS::ENERGIZED>(effect));
                    bc.addToBot(Actions::BuffPlayer<PS::DRAW_CARD_NEXT_TURN>(effect));
                    if (!free) {
                        bc.player.useEnergy(bc.player.energy);
                    }
                }});
                return true;
            }

            case CardId::DISTRACTION:
                // Distraction.java: a random Silent skill (rolled now), cost 0 this turn.
                bc.addToBot(Actions::CreateRandomCardInHandAction(bc, CardType::SKILL, false, true));
                return true;

            case CardId::SETUP:
                // SetupAction: an empty hand does nothing; one card goes without a screen.
                bc.addToBot({[] (BattleContext &bc) {
                    if (bc.cards.cardsInHand == 0) {
                        return;
                    }
                    if (bc.cards.cardsInHand == 1) {
                        bc.chooseSetupCard(0);
                    } else {
                        bc.openSimpleCardSelectScreen(CardSelectTask::SETUP, 1);
                    }
                }});
                return true;

            case CardId::EXPERTISE:
                // ExpertiseAction: draws up to magic cards in hand, counted when the action runs.
                bc.addToBot({[=] (BattleContext &bc) {
                    const int missing = (up ? 7 : 6) - bc.cards.cardsInHand;
                    if (missing > 0) {
                        bc.addToTop(Actions::DrawCards(missing));
                    }
                }});
                return true;

            // M1c: multi-card hand selection (DISCARD_MANY / RETAIN_MANY)
            case CardId::CONCENTRATE:
                // Concentrate.java: DiscardAction(p, p, magic, false), then GainEnergyAction(2).
                bc.addToBot(Actions::DiscardCards(up ? 2 : 3));
                bc.addToBot(Actions::GainEnergy(2));
                return true;

            case CardId::PREPARED:
                // Prepared.java: DrawCardAction(magic), then DiscardAction(p, p, magic, false).
                bc.addToBot(Actions::DrawCards(up ? 2 : 1));
                bc.addToBot(Actions::DiscardCards(up ? 2 : 1));
                return true;

            case CardId::STORM_OF_STEEL:
                // StormOfSteel.java: BladeFuryAction. It reads the hand size when it runs, then puts
                // MakeTempCardInHand(Shiv, size) on top and DiscardAction(size) on top of that, so the
                // whole hand goes first (no screen, each card's discard hook) and the Shivs follow.
                bc.addToBot({[=] (BattleContext &bc) {
                    const int size = bc.cards.cardsInHand;
                    bc.addToTop(Actions::MakeTempCardInHand(CardId::SHIV, up, size));
                    bc.addToTop(Actions::DiscardCards(size));
                }});
                return true;

            case CardId::TOOLS_OF_THE_TRADE:
                bc.addToBot(Actions::BuffPlayer<PS::TOOLS_OF_THE_TRADE>(1));
                return true;

            case CardId::WELL_LAID_PLANS:
                bc.addToBot(Actions::BuffPlayer<PS::RETAIN_CARDS>(up ? 2 : 1));
                return true;

            case CardId::CALCULATED_GAMBLE:
                // CalculatedGambleAction(false): discard the hand, then draw that many. Both go
                // on top (the discard first); an empty hand queues nothing.
                bc.addToBot({[] (BattleContext &bc) {
                    const int count = bc.cards.cardsInHand;
                    if (count == 0) {
                        return;
                    }
                    bc.addToTop(Actions::DrawCards(count));
                    bc.addToTop({[] (BattleContext &bc) {
                        if (!bc.monsters.areMonstersBasicallyDead()) {
                            discardWholeHand(bc);
                        }
                    }});
                }});
                return true;

            case CardId::ALCHEMIZE: {
                // Alchemize.java (Venomology): AbstractDungeon.returnRandomPotion(true) is rolled in
                // use(); ObtainPotionAction then adds it, doing nothing for Sozu or full slots.
                const Potion potion = returnRandomPotion(bc.potionRng, bc.player.cc, true);
                bc.addToBot({[=] (BattleContext &bc) { bc.obtainPotion(potion); }});
                return true;
            }

            case CardId::NIGHTMARE:
                // Nightmare.java: NightmareAction(p, p, 3). An empty hand does nothing; a one-card
                // hand copies it without a screen (getBottomCard is hand[0]).
                bc.addToBot({[] (BattleContext &bc) {
                    if (bc.cards.cardsInHand == 0) {
                        return;
                    }
                    if (bc.cards.cardsInHand == 1) {
                        bc.applyNightmare(bc.cards.hand[0], 3);
                    } else {
                        bc.openSimpleCardSelectScreen(CardSelectTask::NIGHTMARE, 1);
                    }
                }});
                return true;

            case CardId::TACTICIAN:
            case CardId::REFLEX:
                // canUse() is false, so use() never runs; the work is in onManualDiscard.
                return true;

            default:
                return false;
        }
    }

}
