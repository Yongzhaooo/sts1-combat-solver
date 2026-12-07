#include "combat/CharacterCards.h"
#include "combat/BattleContext.h"

namespace sts {

    namespace {

        // Runs `then` at the front of the queue when the card played before the current one (cardsPlayedThisCombat,
        // size - 2) has this type. Crush Joints, Follow Up and Sash Whip test it inside an action that follows their
        // damage action, and add their effect with addToTop; nothing plays between use() and that action.
        Action ifPreviousCardWas(CardType type, Action then) {
            return {[type, then] (BattleContext &next) {
                if (next.player.previousCardTypePlayed == static_cast<std::int8_t>(type)) {
                    next.addToTop(then);
                }
            }};
        }

    }

    // Watcher attack cards. Same contract as useWatcherCard: queue the actions exactly as the original game
    // does, end the case with "return true;", and leave a card out until it can match the original.
    bool useWatcherAttackCard(BattleContext &bc) {
        const auto &c = bc.curCardQueueItem.card;
        const auto t = bc.curCardQueueItem.target;
        const bool up = c.isUpgraded();
        switch (c.getId()) {
            case CardId::BOWLING_BASH: {
                // BowlingBash.java: one DamageAction at the chosen target for every monster that is not
                // dead or escaped when use() runs. baseDamage 7, upgradeDamage(3).
                const int damage = bc.calculateCardDamage(c, t, up ? 10 : 7);
                for (int i = 0; i < bc.monsters.monsterCount; ++i) {
                    if (!bc.monsters.arr[i].isDeadOrEscaped()) {
                        bc.addToBot(Actions::AttackEnemy(t, damage));
                    }
                }
                return true;
            }

            case CardId::BRILLIANCE:
                // Brilliance.java: calculateCardDamage adds actionManager.mantraGained to baseDamage 12
                // (upgradeDamage(4)) before the usual stance, Strength and Vulnerable maths. use() adds
                // magicNumber to damage first, but the recalculation that follows overwrites it.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, (up ? 16 : 12) + bc.player.mantraGainedThisCombat)));
                return true;

            case CardId::CARVE_REALITY:
                // CarveReality.java: baseDamage 6, upgradeDamage(4); then a stat-equivalent copy of the Smite
                // that cardsToPreview holds (the preview is never upgraded) into the hand.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 10 : 6)));
                bc.addToBot(Actions::MakeTempCardInHand(CardInstance(CardId::SMITE), 1));
                return true;

            case CardId::CONCLUDE:
                // Conclude.java: DamageAllEnemiesAction (baseDamage 12, upgradeDamage(4)), then
                // PressEndTurnButtonAction, which runs callEndTurnEarlySequence after the damage.
                bc.addToBot(Actions::AttackAllEnemy(bc.calculateCardDamageMatrix(c, up ? 16 : 12)));
                bc.addToBot({[] (BattleContext &next) { next.callEndTurnEarlySequence(); }});
                return true;

            case CardId::CONSECRATE:
                // Consecrate.java: DamageAllEnemiesAction, baseDamage 5, upgradeDamage(3).
                bc.addToBot(Actions::AttackAllEnemy(bc.calculateCardDamageMatrix(c, up ? 8 : 5)));
                return true;

            case CardId::CRUSH_JOINTS:
                // CrushJoints.java: baseDamage 8, magicNumber 1, upgradeDamage(2) and upgradeMagicNumber(1).
                // CrushJointsAction adds Vulnerable on top when the card played before this one was a Skill.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 10 : 8)));
                bc.addToBot(ifPreviousCardWas(CardType::SKILL, Actions::DebuffEnemy<MS::VULNERABLE>(t, up ? 2 : 1, false)));
                return true;

            case CardId::CUT_THROUGH_FATE:
                // CutThroughFate.java: baseDamage 7, magicNumber 2; upgradeDamage(2), upgradeMagicNumber(1).
                // Damage, ScryAction(magicNumber), DrawCardAction(1).
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 9 : 7)));
                bc.addToBot(Actions::ScryAction(up ? 3 : 2));
                bc.addToBot(Actions::DrawCards(1));
                return true;

            case CardId::EMPTY_FIST:
                // EmptyFist.java: baseDamage 9, upgradeDamage(5). The NotStanceCheckAction only buffers an
                // effect, so the stance change is the single gameplay action after the damage.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 14 : 9)));
                bc.addToBot(Actions::ChangeStance(Stance::NEUTRAL));
                return true;

            case CardId::FEAR_NO_EVIL: {
                // FearNoEvil.java: baseDamage 8, upgradeDamage(3). FearNoEvilAction reads the monster's intent when
                // it runs, then tops Calm and tops the damage above it, so the hit resolves first.
                const int damage = bc.calculateCardDamage(c, t, up ? 11 : 8);
                bc.addToBot({[=] (BattleContext &next) {
                    if (t >= 0 && t < next.monsters.monsterCount && next.monsters.arr[t].isAttacking()) {
                        next.addToTop(Actions::ChangeStance(Stance::CALM));
                    }
                    next.addToTop(Actions::AttackEnemy(t, damage));
                }});
                return true;
            }

            case CardId::FLURRY_OF_BLOWS:
                // FlurryOfBlows.java: baseDamage 4, upgradeDamage(2). Its return from the discard pile is
                // watcherOnStanceChanged.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 6 : 4)));
                return true;

            case CardId::FLYING_SLEEVES: {
                // FlyingSleeves.java: two DamageActions of baseDamage 4, upgradeDamage(2). Retain is in the card tables.
                const int damage = bc.calculateCardDamage(c, t, up ? 6 : 4);
                bc.addToBot(Actions::AttackEnemy(t, damage));
                bc.addToBot(Actions::AttackEnemy(t, damage));
                return true;
            }

            case CardId::FOLLOW_UP:
                // FollowUp.java: baseDamage 7, upgradeDamage(4). FollowUpAction tops 1 energy when the card
                // played before this one was an Attack.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 11 : 7)));
                bc.addToBot(ifPreviousCardWas(CardType::ATTACK, Actions::GainEnergy(1)));
                return true;

            case CardId::JUST_LUCKY:
                // JustLucky.java: baseDamage 3, baseBlock 2, magicNumber 1, each raised by 1 on upgrade.
                // Scry first, then the block, then the damage.
                bc.addToBot(Actions::ScryAction(up ? 2 : 1));
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(up ? 3 : 2)));
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 4 : 3)));
                return true;

            case CardId::LESSON_LEARNED:
                // LessonLearned.java: LessonLearnedAction deals baseDamage 10 (upgradeDamage(3)) with target.damage, and
                // on a kill upgrades a random upgradable card of the master deck. The master deck is outside the
                // battle: only the miscRng draw is modelled (the snapshot's master_deck_upgradable_count); Exhaust is in the card tables.
                bc.addToBot(Actions::LessonLearnedAction(t, bc.calculateCardDamage(c, t, up ? 13 : 10)));
                return true;

            case CardId::RAGNAROK: {
                // Ragnarok.java: magicNumber 5 AttackDamageRandomEnemyActions, baseDamage 5; upgradeDamage(1) and
                // upgradeMagicNumber(1). Each action picks a living monster with cardRandomRng when it runs,
                // calculates the damage for that target and tops the DamageAction, so the next pick sees a kill.
                const CardInstance card = c;
                const int damage = up ? 6 : 5;
                for (int i = 0; i < (up ? 6 : 5); ++i) {
                    bc.addToBot({[=] (BattleContext &next) {
                        const int target = next.monsters.getRandomMonsterIdx(next.cardRandomRng, true);
                        if (target >= 0) {
                            next.addToTop(Actions::AttackEnemy(target, next.calculateCardDamage(card, target, damage)));
                        }
                    }});
                }
                return true;
            }

            case CardId::REACH_HEAVEN:
                // ReachHeaven.java: baseDamage 10, upgradeDamage(5); MakeTempCardInDrawPileAction(Through Violence,
                // 1, randomSpot, autoPosition). The preview is never upgraded.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 15 : 10)));
                bc.addToBot(Actions::MakeTempCardInDrawPile(CardInstance(CardId::THROUGH_VIOLENCE), 1, true));
                return true;

            case CardId::SANDS_OF_TIME:
                // SandsOfTime.java: baseDamage 20, upgradeDamage(6). Retain is in the card tables and the cost cut
                // is watcherOnRetained.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 26 : 20)));
                return true;

            case CardId::SASH_WHIP:
                // SashWhip.java: baseDamage 8, magicNumber 1, upgradeDamage(2) and upgradeMagicNumber(1).
                // HeadStompAction tops Weak when the card played before this one was an Attack.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 10 : 8)));
                bc.addToBot(ifPreviousCardWas(CardType::ATTACK, Actions::DebuffEnemy<MS::WEAK>(t, up ? 2 : 1, false)));
                return true;

            case CardId::SIGNATURE_MOVE:
                // SignatureMove.java: baseDamage 30, upgradeDamage(10). Its canUse (no other Attack in the hand)
                // is in HandPlayRules.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 40 : 30)));
                return true;

            case CardId::TALK_TO_THE_HAND:
                // TalkToTheHand.java: baseDamage 5, magicNumber 2, upgradeDamage(2), upgradeMagicNumber(1).
                // ApplyPowerAction(BlockReturnPower(magicNumber)) on the target, a debuff Artifact stops.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 7 : 5)));
                bc.addToBot(Actions::DebuffEnemy<MS::BLOCK_RETURN>(t, up ? 3 : 2, false));
                return true;

            case CardId::TANTRUM: {
                // Tantrum.java: magicNumber 3 DamageActions of baseDamage 3 (upgradeMagicNumber(1), the damage
                // does not change), then Wrath. The shuffle back into the draw pile is a card-table flag.
                const int damage = bc.calculateCardDamage(c, t, 3);
                for (int i = 0; i < (up ? 4 : 3); ++i) {
                    bc.addToBot(Actions::AttackEnemy(t, damage));
                }
                bc.addToBot(Actions::ChangeStance(Stance::WRATH));
                return true;
            }

            case CardId::WALLOP: {
                // Wallop.java: baseDamage 9, upgradeDamage(3). WallopAction skips a dead target, damages it and
                // tops a block gain equal to the hit points that were lost (lastDamageTaken).
                const int damage = bc.calculateCardDamage(c, t, up ? 12 : 9);
                bc.addToBot({[=] (BattleContext &next) {
                    if (t < 0 || t >= next.monsters.monsterCount || next.monsters.arr[t].isDeadOrEscaped()) {
                        return;
                    }
                    const int before = next.monsters.arr[t].curHp;
                    Actions::AttackEnemy(t, damage).actFunc(next);
                    const int lost = before - next.monsters.arr[t].curHp;
                    if (lost > 0) {
                        next.addToTop(Actions::GainBlock(lost));
                    }
                }});
                return true;
            }

            case CardId::WEAVE:
                // Weave.java: baseDamage 4, upgradeDamage(2). Its return from the discard pile is watcherOnScryResolved.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 6 : 4)));
                return true;

            case CardId::WHEEL_KICK:
                // WheelKick.java: baseDamage 15, magicNumber 2, upgradeDamage(5); the draw count stays 2.
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 20 : 15)));
                bc.addToBot(Actions::DrawCards(2));
                return true;

            case CardId::WINDMILL_STRIKE:
                // WindmillStrike.java: baseDamage 7, upgradeDamage(3). Every retain has added magicNumber to
                // baseDamage; that sum lives in specialData (watcherOnRetained).
                bc.addToBot(Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, (up ? 10 : 7) + c.specialData)));
                return true;

            default:
                return false;
        }
    }

    void watcherOnRetained(BattleContext &bc, CardInstance &c) {
        switch (c.getId()) {
            case CardId::SANDS_OF_TIME: {
                // SandsOfTime.onRetained: addToBot(ReduceCostAction(this)), one point off the cost for the rest of combat.
                const auto id = c.uniqueId;
                bc.addToBot({[id] (BattleContext &next) {
                    for (int i = 0; i < next.cards.cardsInHand; ++i) {
                        if (next.cards.hand[i].uniqueId == id) {
                            next.cards.hand[i].modifyCostForCombat(-1);
                            break;
                        }
                    }
                }});
                break;
            }
            case CardId::WINDMILL_STRIKE:
                // WindmillStrike.onRetained: upgradeDamage(magicNumber 4, 5 upgraded), at once.
                c.specialData = static_cast<std::int16_t>(c.specialData + (c.isUpgraded() ? 5 : 4));
                break;
            case CardId::PERSEVERANCE:
                // Perseverance.onRetained: upgradeBlock(magicNumber 2, 3 upgraded), at once; the sum lives in specialData.
                c.specialData = static_cast<std::int16_t>(c.specialData + (c.isUpgraded() ? 3 : 2));
                break;
            default:
                break;
        }
    }

}
