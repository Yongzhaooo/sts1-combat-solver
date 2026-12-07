#include "combat/WatcherSkillsMZ.h"
#include "combat/BattleContext.h"

#include <algorithm>

namespace sts {

    namespace {

        // MeditateAction.update, first tick. A discard pile no bigger than the pick count moves whole (every card is
        // marked Retain first, even one the full hand cannot take); otherwise the grid asks for exactly that many.
        Action meditateAction(int count) {
            return {[=] (BattleContext &bc) {
                if (bc.cards.discardPile.empty() || count <= 0) {
                    return;
                }
                if (static_cast<int>(bc.cards.discardPile.size()) <= count) {
                    for (auto &c : bc.cards.discardPile) c.retain = true;
                    const int size = static_cast<int>(bc.cards.discardPile.size());
                    for (int i = 0; i < size && bc.cards.cardsInHand < 10; ++i) {
                        bc.chooseDiscardToHandCard(0, false);
                    }
                    return;
                }
                bc.openSimpleCardSelectScreen(CardSelectTask::MEDITATE, count);
            }};
        }

        // OmniscienceAction.update, first tick: an empty draw pile ends the action, otherwise the grid shows the
        // whole pile and takes one card.
        Action omniscienceAction() {
            return {[] (BattleContext &bc) {
                if (bc.cards.drawPile.empty()) {
                    return;
                }
                bc.openSimpleCardSelectScreen(CardSelectTask::OMNISCIENCE, 1);
            }};
        }

        // NewQueueCardAction(card, randomTarget, immediate=false, autoplay=true): the card joins the end of the
        // card queue when the action runs, with the energy the player holds then.
        Action queueAutoplayCard(CardInstance card, bool purge) {
            return {[=] (BattleContext &bc) {
                CardQueueItem item(card, 0, bc.player.energy);
                item.randomTarget = true;
                item.autoplay = true;
                item.freeToPlay = true;
                item.purgeOnUse = purge;
                item.exhaustOnUse = !purge;
                bc.addToBotCard(item);
            }};
        }

        // Cards in hand other than the one being played (SpiritShield.applyPowers skips `this`).
        int otherCardsInHand(const BattleContext &bc, const CardInstance &self) {
            int count = 0;
            for (int i = 0; i < bc.cards.cardsInHand; ++i) {
                if (bc.cards.hand[i].uniqueId != self.uniqueId) ++count;
            }
            return count;
        }

    }

    bool useWatcherSkillsMZCard(BattleContext &bc) {
        const auto &c = bc.curCardQueueItem.card;
        const auto t = bc.curCardQueueItem.target;
        const bool up = c.isUpgraded();
        switch (c.getId()) {
            case CardId::MEDITATE:
                // Meditate.java: MeditateAction(magicNumber 1, upgradeMagicNumber(1)), Calm, then the end-turn button.
                bc.addToBot(meditateAction(up ? 2 : 1));
                bc.addToBot(Actions::ChangeStance(Stance::CALM));
                bc.addToBot({[] (BattleContext &next) { next.callEndTurnEarlySequence(); }});
                return true;

            case CardId::OMNISCIENCE:
                // Omniscience.java: OmniscienceAction(magicNumber 2); exhaust comes from the card tables, the cost
                // from upgradeBaseCost(3). The picked card is queued with c.exhaust = true.
                bc.addToBot(omniscienceAction());
                return true;

            case CardId::PERSEVERANCE:
                // Perseverance.java: baseBlock 5, upgradeBlock(2); onRetained adds magicNumber (2, 3 upgraded) to
                // baseBlock for the rest of the combat. specialData holds that growth.
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock((up ? 7 : 5) + c.specialData)));
                return true;

            case CardId::PRAY:
                // Pray.java: MantraPower(magicNumber 3, upgradeMagicNumber(1)), then an Insight shuffled into the draw pile
                // (MakeTempCardInDrawPileAction, random spot).
                bc.addToBot(Actions::GainMantra(up ? 4 : 3));
                bc.addToBot(Actions::MakeTempCardInDrawPile(CardInstance(CardId::INSIGHT), 1, true));
                return true;

            case CardId::PRESSURE_POINTS: {
                // PressurePoints.java (id PathToVictory): MarkPower(magicNumber 8, upgradeMagicNumber(3)) on the target,
                // then TriggerMarksAction. MarkPower.triggerMarks queues LoseHPAction(owner, null, amount) at the bottom
                // for every monster that holds the power, in monster order.
                bc.addToBot(Actions::DebuffEnemy<MS::MARK>(t, up ? 11 : 8, false));
                bc.addToBot({[] (BattleContext &next) {
                    for (int i = 0; i < next.monsters.monsterCount; ++i) {
                        const int mark = next.monsters.arr[i].getStatus<MS::MARK>();
                        if (mark > 0) next.addToBot(Actions::ChokeLoseHpAction(i, mark)); // HP_LOSS, ignores block
                    }
                }});
                return true;
            }

            case CardId::PROSTRATE:
                // Prostrate.java: MantraPower(magicNumber 2, upgradeMagicNumber(1)) first, then baseBlock 4.
                bc.addToBot(Actions::GainMantra(up ? 3 : 2));
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(4)));
                return true;

            case CardId::PROTECT:
                // Protect.java: baseBlock 12, upgradeBlock(4).
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(up ? 16 : 12)));
                return true;

            case CardId::SANCTITY: {
                // Sanctity.java: baseBlock 6, upgradeBlock(3), then SanctityAction(magicNumber 2), which draws when the
                // card played before this one (cardsPlayedThisCombat.get(size - 2)) was a Skill. Nothing can be played
                // between this use and that action, so the type is read now.
                const bool afterSkill = bc.player.previousCardTypePlayed == static_cast<int8_t>(CardType::SKILL);
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(up ? 9 : 6)));
                bc.addToBot({[=] (BattleContext &next) {
                    if (afterSkill) next.addToTop(Actions::DrawCards(2));
                }});
                return true;
            }

            case CardId::SCRAWL:
                // Scrawl.java: ExpertiseAction(p, 10) draws up to 10 cards in hand, DrawCardAction at the top.
                bc.addToBot({[] (BattleContext &next) {
                    const int toDraw = 10 - next.cards.cardsInHand;
                    if (toDraw > 0) next.addToTop(Actions::DrawCards(toDraw));
                }});
                return true;

            case CardId::SIMMERING_FURY:
                // SimmeringFury.java (id Vengeance): WrathNextTurnPower, then DrawCardNextTurnPower(magicNumber 2,
                // upgradeMagicNumber(1)).
                bc.addToBot(Actions::BuffPlayer<PS::WRATH_NEXT_TURN>(1));
                bc.addToBot(Actions::BuffPlayer<PS::DRAW_CARD_NEXT_TURN>(up ? 3 : 2));
                return true;

            case CardId::SPIRIT_SHIELD:
                // SpiritShield.java: use() calls applyPowers, which sets baseBlock to magicNumber (3,
                // upgradeMagicNumber(1)) per other card in hand; the block is then queued.
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(otherCardsInHand(bc, c) * (up ? 4 : 3))));
                return true;

            case CardId::SWIVEL:
                // Swivel.java: baseBlock 8, upgradeBlock(3), then FreeAttackPower(1).
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(up ? 11 : 8)));
                bc.addToBot(Actions::BuffPlayer<PS::FREE_ATTACK_POWER>(1));
                return true;

            case CardId::THIRD_EYE:
                // ThirdEye.java: baseBlock 7, upgradeBlock(2), then ScryAction(magicNumber 3, upgradeMagicNumber(2)).
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(up ? 9 : 7)));
                bc.addToBot(Actions::ScryAction(up ? 5 : 3));
                return true;

            case CardId::TRANQUILITY:
                // Tranquility.java (id ClearTheMind): Calm. Exhaust and Retain come from the card tables; upgradeBaseCost(0).
                bc.addToBot(Actions::ChangeStance(Stance::CALM));
                return true;

            case CardId::WAVE_OF_THE_HAND:
                // WaveOfTheHand.java: WaveOfTheHandPower(magicNumber 1, upgradeMagicNumber(1)).
                bc.addToBot(Actions::BuffPlayer<PS::WAVE_OF_THE_HAND>(up ? 2 : 1));
                return true;

            case CardId::WORSHIP:
                // Worship.java: MantraPower(5); the upgrade only adds Retain (card tables).
                bc.addToBot(Actions::GainMantra(5));
                return true;

            case CardId::WREATH_OF_FLAME:
                // WreathOfFlame.java: VigorPower(magicNumber 5, upgradeMagicNumber(3)).
                bc.addToBot(Actions::BuffPlayer<PS::VIGOR>(up ? 8 : 5));
                return true;

            default:
                return false;
        }
    }

    void watcherChooseMeditateCards(BattleContext &bc, const std::vector<int> &discardIdxs) {
        // The grid's selectedCards come back in click order and each one that fits goes to the hand with Retain;
        // a card the full hand cannot take stays in the discard pile. Each removal shifts the later indices.
        std::vector<int> removed;
        for (const int original : discardIdxs) {
            if (bc.cards.cardsInHand >= 10) {
                break;
            }
            const int idx = original - static_cast<int>(std::count_if(removed.begin(), removed.end(),
                    [=] (int x) { return x < original; }));
            bc.cards.discardPile[idx].retain = true;
            bc.chooseDiscardToHandCard(idx, false);
            removed.push_back(original);
        }
    }

    void watcherChooseOmniscienceCard(BattleContext &bc, int drawIdx) {
        // c.exhaust = true; the card leaves the draw pile and is queued as an autoplay card with a random target, then
        // once more as a purge copy made with makeStatEquivalentCopy (a new instance), all as bottom actions.
        CardInstance card = bc.cards.drawPile[drawIdx];
        bc.cards.removeFromDrawPileAtIdx(drawIdx);
        card.exhaust = true;
        CardInstance copy = card;
        copy.uniqueId = bc.cards.nextUniqueCardId++;
        copy.exhaust = false;
        bc.addToBot(queueAutoplayCard(card, false));
        bc.addToBot(queueAutoplayCard(copy, true));
    }

    void watcherSkillsMZOnRetained(BattleContext &, CardInstance &card) {
        // Perseverance.onRetained: upgradeBlock(magicNumber) on this card, 2 or 3 upgraded.
        if (card.getId() == CardId::PERSEVERANCE) {
            card.specialData = static_cast<std::int16_t>(card.specialData + (card.isUpgraded() ? 3 : 2));
        }
    }

}
