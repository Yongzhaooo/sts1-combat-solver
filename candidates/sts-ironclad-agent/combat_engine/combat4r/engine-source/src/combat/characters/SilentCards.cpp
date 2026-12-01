#include "combat/CharacterCards.h"
#include "combat/BattleContext.h"
#include "game/Game.h"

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
            while (bc.cards.cardsInHand > 0) {
                bc.chooseDiscardOneCard(bc.cards.cardsInHand - 1);
            }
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

            case CardId::TACTICIAN:
            case CardId::REFLEX:
                // canUse() is false, so use() never runs; the work is in onManualDiscard.
                return true;

            default:
                return false;
        }
    }

}
