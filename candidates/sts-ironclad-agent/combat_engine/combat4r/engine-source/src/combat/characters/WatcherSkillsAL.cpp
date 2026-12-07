#include "combat/CharacterCards.h"
#include "combat/BattleContext.h"
#include "constants/CardPools.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace sts {

    namespace {

        // CardLibrary.getAnyColorCard(ATTACK, rarity) keeps every attack of that rarity (all colors,
        // colorless included, nothing tagged HEALING), sorts them by card id string and takes one with
        // AbstractDungeon.cardRng. The pools are the any-color arrays filtered to attacks, in id order.
        const std::vector<CardId> &anyColorAttacks(CardRarity rarity) {
            static const std::array<std::vector<CardId>, 3> pools = [] {
                std::array<std::vector<CardId>, 3> out;
                auto add = [&out] (const CardId *cards, int size, int slot) {
                    for (int i = 0; i < size; ++i) {
                        const CardId id = cards[i];
                        // CardLibrary.getAnyColorCard leaves out every card tagged HEALING: the attacks are Feed, Reaper, Lesson Learned.
                        if (getCardType(id) != CardType::ATTACK || id == CardId::FEED || id == CardId::REAPER ||
                            id == CardId::LESSON_LEARNED) continue;
                        out[slot].push_back(id);
                    }
                };
                add(AnyColorTypeCardPool::commonCards, AnyColorTypeCardPool::commonPoolSize, 0);
                add(AnyColorTypeCardPool::uncommonCards, AnyColorTypeCardPool::uncommonPoolSize, 1);
                add(AnyColorTypeCardPool::rareCards, AnyColorTypeCardPool::rarePoolSize, 2);
                for (auto &pool : out) {
                    std::sort(pool.begin(), pool.end(), [] (CardId x, CardId y) {
                        return std::strcmp(getCardStringId(x), getCardStringId(y)) < 0;
                    });
                }
                return out;
            }();
            return pools[static_cast<int>(rarity)];
        }

        // ForeignInfluenceAction.generateCardChoices: three distinct attacks, rolled once when the screen opens.
        // Each try rolls the rarity (cardRandomRng.random(99): 55 common, 30 uncommon, 15 rare), and
        // getAnyColorCard shuffles with a seed drawn from cardRandomRng before picking with cardRng.
        // The pick uses the battle's cardRng when the snapshot carried that stream, so the three cards are the
        // game's. shortcut: without it the pick uses a copy of cardRandomRng that is discarded; cardRandomRng
        // still advances exactly as the game's does, but the options can differ.
        Action foreignInfluenceAction(bool upgraded) {
            return {[=] (BattleContext &bc) {
                std::array<CardId, 3> options{};
                int count = 0;
                while (count < 3) {
                    const int roll = bc.cardRandomRng.random(99);
                    const auto rarity = roll < 55 ? CardRarity::COMMON : (roll < 85 ? CardRarity::UNCOMMON : CardRarity::RARE);
                    bc.cardRandomRng.randomLong();
                    // The pick is cardRng's when the snapshot carried it, else a throwaway copy of cardRandomRng.
                    Random approximate = bc.cardRandomRng;
                    Random &pickRng = bc.cardRngKnown ? bc.cardRng : approximate;
                    const auto &pool = anyColorAttacks(rarity);
                    const CardId id = pool[pickRng.random(static_cast<int>(pool.size()) - 1)];
                    if (std::find(options.begin(), options.begin() + count, id) == options.begin() + count) {
                        options[count++] = id;
                    }
                }
                bc.openDiscoveryScreen(options, 1);
                // The chosen card is only made free for the turn when the card is upgraded, and the choices
                // are generated once, not on every frame like Discovery's.
                bc.cardSelectInfo.discoveryZeroCost = upgraded;
            }};
        }

        // The X an X-cost card sees: the energy it was played with (never more than is left), Chemical X's 2
        // and the upgrade's 1.
        int xCostEffect(BattleContext &bc, bool upgraded) {
            auto &item = bc.curCardQueueItem;
            if (!item.ignoreEnergyTotal && bc.player.energy < item.energyOnUse) {
                item.energyOnUse = bc.player.energy;
            }
            return item.energyOnUse + (upgraded ? 1 : 0) + (bc.player.hasRelic<R::CHEMICAL_X>() ? 2 : 0);
        }

    }

    // Watcher skills Collect through Judgement, dispatched from useWatcherCard. Same contract as the other
    // character functions: queue the actions the Java use() queues, in its order, and return true.
    bool useWatcherSkillsALCard(BattleContext &bc) {
        const auto &c = bc.curCardQueueItem.card;
        const auto t = bc.curCardQueueItem.target;
        const bool up = c.isUpgraded();
        switch (c.getId()) {
            case CardId::ALPHA:
                // Alpha.java: a plain Beta (the preview card, not upgraded with Alpha) shuffled into a random
                // spot of the draw pile. Exhaust and, upgraded, Innate come from the card tables.
                bc.addToBot(Actions::MakeTempCardInDrawPile(CardInstance(CardId::BETA), 1, true));
                return true;

            case CardId::BLASPHEMY:
                // Blasphemy.java: Divinity first, then EndTurnDeathPower, which kills the player at the start of the
                // next turn (Player::applyStartOfTurnPowers). Upgraded it retains; both flags are in the tables.
                bc.addToBot(Actions::ChangeStance(Stance::DIVINITY));
                bc.addToBot(Actions::BuffPlayer<PS::BLASPHEMER>(1));
                return true;

            case CardId::COLLECT: {
                // CollectAction: X (+1 upgraded, +2 Chemical X) Collect stacks, which hand out an upgraded Miracle
                // at the start of each of the next X turns. Nothing happens for X <= 0, energy included.
                const int effect = xCostEffect(bc, up);
                const bool free = bc.curCardQueueItem.freeToPlay || c.freeToPlayOnce;
                bc.addToBot({[=] (BattleContext &bc) {
                    if (effect <= 0) {
                        return;
                    }
                    bc.addToBot(Actions::BuffPlayer<PS::COLLECT>(effect));
                    if (!free) {
                        bc.player.useEnergy(bc.player.energy);
                    }
                }});
                return true;
            }

            case CardId::CONJURE_BLADE: {
                // ConjureBlade.java passes energyOnUse (+1 upgraded) to ConjureBladeAction, which adds Chemical X,
                // shuffles an Expunger carrying that X into the draw pile, then empties the pool unless free.
                // The card is made even for X = 0.
                const int effect = xCostEffect(bc, up);
                const bool free = bc.curCardQueueItem.freeToPlay || c.freeToPlayOnce;
                bc.addToBot({[=] (BattleContext &bc) {
                    CardInstance blade(CardId::EXPUNGER);
                    blade.specialData = static_cast<std::int16_t>(effect);
                    bc.addToBot(Actions::MakeTempCardInDrawPile(blade, 1, true));
                    if (!free) {
                        bc.player.useEnergy(bc.player.energy);
                    }
                }});
                return true;
            }

            case CardId::CRESCENDO:
                // Crescendo.java: Wrath. Exhaust and Retain are in the tables, the upgrade only drops the cost to 0.
                bc.addToBot(Actions::ChangeStance(Stance::WRATH));
                return true;

            case CardId::DECEIVE_REALITY:
                // DeceiveReality.java: block 4 (upgradeBlock(3) -> 7), then a plain Safety into the hand.
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(up ? 7 : 4)));
                bc.addToBot(Actions::MakeTempCardInHand(CardId::SAFETY));
                return true;

            case CardId::DEUS_EX_MACHINA:
                // DeusExMachina.java: use() is empty and canUse() is false. The effect is triggerWhenDrawn,
                // which CardManager::draw runs.
                return true;

            case CardId::EMPTY_BODY:
                // EmptyBody.java: block 7 (upgradeBlock(3) -> 10), then Neutral. NotStanceCheckAction only plays an effect.
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(up ? 10 : 7)));
                bc.addToBot(Actions::ChangeStance(Stance::NEUTRAL));
                return true;

            case CardId::EMPTY_MIND:
                // EmptyMind.java: draw 2 (upgradeMagicNumber(1) -> 3), then Neutral.
                bc.addToBot(Actions::DrawCards(up ? 3 : 2));
                bc.addToBot(Actions::ChangeStance(Stance::NEUTRAL));
                return true;

            case CardId::EVALUATE:
                // Evaluate.java: block 6 (upgradeBlock(4) -> 10), then a plain Insight shuffled into the draw pile.
                bc.addToBot(Actions::GainBlock(bc.calculateCardBlock(up ? 10 : 6)));
                bc.addToBot(Actions::MakeTempCardInDrawPile(CardInstance(CardId::INSIGHT), 1, true));
                return true;

            case CardId::FOREIGN_INFLUENCE:
                // ForeignInfluence.java: ForeignInfluenceAction opens a pick of three attacks of any color.
                bc.addToBot(foreignInfluenceAction(up));
                return true;

            case CardId::HALT: {
                // Halt.java: use() calls applyPowers(), which leaves block = 3 (upgraded 4) and magicNumber = the
                // same card's block with 6 + 4 per upgrade added (9, upgraded 14), each run through Dexterity and
                // Frail on its own. HaltAction then adds both while the stance is Wrath when it resolves, and the
                // block goes to the top of the queue.
                const int block = bc.calculateCardBlock(up ? 4 : 3);
                const int additional = bc.calculateCardBlock(up ? 14 : 9);
                bc.addToBot({[=] (BattleContext &bc) {
                    bc.addToTop(Actions::GainBlock(bc.player.stance == Stance::WRATH ? block + additional : block));
                }});
                return true;
            }

            case CardId::INDIGNATION: {
                // IndignationAction: in Wrath, Vulnerable (3, upgraded 5) to every monster, each its own queued
                // ApplyPowerAction; otherwise Wrath. The stance is read when the action resolves.
                const int amount = up ? 5 : 3;
                bc.addToBot({[=] (BattleContext &bc) {
                    if (bc.player.stance == Stance::WRATH) {
                        for (int i = 0; i < bc.monsters.monsterCount; ++i) {
                            bc.addToBot(Actions::DebuffEnemy<MS::VULNERABLE>(i, amount, false));
                        }
                    } else {
                        bc.addToBot(Actions::ChangeStance(Stance::WRATH));
                    }
                }});
                return true;
            }

            case CardId::INNER_PEACE: {
                // InnerPeaceAction: in Calm, draw 3 (upgraded 4); otherwise Calm. Both go to the top of the queue.
                const int amount = up ? 4 : 3;
                bc.addToBot({[=] (BattleContext &bc) {
                    if (bc.player.stance == Stance::CALM) {
                        bc.addToTop(Actions::DrawCards(amount));
                    } else {
                        bc.addToTop(Actions::ChangeStance(Stance::CALM));
                    }
                }});
                return true;
            }

            case CardId::JUDGMENT: {
                // Judgement.java: JudgementAction kills the target outright when its HP, block ignored, is at most
                // 30 (upgradeMagicNumber(10) -> 40). InstantKillAction sets the HP to 0 and deals 0 HP loss, so the
                // monster's death hooks run and nothing else does.
                const int cutoff = up ? 40 : 30;
                bc.addToBot({[=] (BattleContext &bc) {
                    if (t < 0) {
                        return;
                    }
                    auto &monster = bc.monsters.arr[t];
                    if (monster.isDeadOrEscaped() || monster.curHp > cutoff) {
                        return;
                    }
                    monster.curHp = 0;
                    monster.die(bc);
                    bc.checkCombat();
                }});
                return true;
            }

            default:
                return false;
        }
    }

}
