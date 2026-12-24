//
// Created by gamerpuppy on 7/4/2021.
//

#include "combat/BattleContext.h"
#include "combat/CharacterCards.h"
#include "combat/WatcherSkillsMZ.h"
#include "game/GameContext.h"
#include "game/Game.h"
#include <sstream>
#include <algorithm>

using namespace sts;

namespace sts {
    thread_local BattleContext *g_debug_bc;
}


void BattleContext::init(const GameContext &gc) {
    init(gc, gc.info.encounter);
}

void BattleContext::init(const GameContext &gc, MonsterEncounter encounterToInit) {
    *this = BattleContext{};
    undefinedBehaviorEvoked = false;
    haveUsedDiscoveryAction = false;
    seed = gc.seed;
    floorNum = gc.floorNum;
    encounter = encounterToInit;

    auto startRandom = Random(gc.seed+gc.floorNum);
    aiRng = startRandom;
    monsterHpRng = startRandom;
    shuffleRng = startRandom;
    cardRandomRng = startRandom;
    // Colosseum's second fight stays in the same room. The original only
    // reseeds these streams on a room transition, not on battle entry.
    if (gc.curRoom == Room::EVENT && gc.curEvent == Event::COLOSSEUM &&
            encounterToInit == MonsterEncounter::COLOSSEUM_EVENT_NOBS) {
        aiRng = gc.aiRng;
        monsterHpRng = gc.monsterHpRng;
        shuffleRng = gc.shuffleRng;
        cardRandomRng = gc.cardRandomRng;
    }
    miscRng = gc.miscRng;
    potionRng = gc.potionRng;
    endTurnShuffle = gc.endTurnShuffle;

    ascension = gc.ascension;
    outcome = Outcome::UNDECIDED;
    inputState = InputState::EXECUTING_ACTIONS;
    miscBits.reset();

    monsterTurnIdx = 6;
    skipMonsterTurn = false;
    turnHasEnded = false;
    isBattleOver = false;

    actionQueue.clear();
    cardQueue.clear();

    potionCount = gc.potionCount;
    potionCapacity = gc.potionCapacity;
    potions = gc.potions;

    player.cc = gc.cc;
    player.curHp = gc.curHp;
    player.maxHp = gc.maxHp;
    victoryHpRelics = VictoryHpRelics(gc.relics);
    player.isBloodied = player.curHp <= player.maxHp / 2;
    player.redSkullActive = false;
    player.gold = gc.gold;

    monsters.init(*this, encounterToInit);
    if (gc.map->burningEliteX == gc.curMapNodeX && gc.map->burningEliteY == gc.curMapNodeY) {
        monsters.applyEmeraldEliteBuff(*this, gc.map->burningEliteBuff, gc.act);
    }

    player.cardDrawPerTurn = 5;
    if (player.cc == CharacterClass::DEFECT) {
        player.orbSlots = 3; // Defect.maxOrbs; imported snapshots carry their own value.
    }
    if (gc.hasRelic(R::SNECKO_EYE)) {
        player.cardDrawPerTurn += 2;
    }
    if (gc.relics.has(R::RING_OF_THE_SERPENT)) {
        player.cardDrawPerTurn += 1;
    }
    //addToBot(Actions::DrawCards(player.cardDrawPerTurn));

    const int extraOpeningDraw = cards.init(gc, *this);

    initRelics(gc, extraOpeningDraw);
    player.energy += player.energyPerTurn;

    executeActions();
}

// this doesnt apply powers in order, so if that matters in the future all relics will have to be sorted
void BattleContext::initRelics(const GameContext &gc, int extraOpeningDraw) {
    player.relicBits0 = gc.relics.relicBits0;
    player.relicBits1 = gc.relics.relicBits1;
    player.cardUseRelics.clear();
    player.hpLossDrawRelics.clear();
    player.endTurnBotRelics.clear();
    player.postDrawRelics.clear();

    fixed_list<RelicId, 4> atBattleStartPreDraw;
    fixed_list<RelicId, 8> atBattleStart;
    fixed_list<RelicId, 2> atTurnStartPostDraw;

    auto room = gc.curRoom;
    const bool eliteTrigger = room == Room::ELITE || encounter == MonsterEncounter::COLOSSEUM_EVENT_NOBS
        || (room == Room::EVENT && gc.curEvent == Event::DEAD_ADVENTURER);

    auto &p = player;

    for (const auto &r : gc.relics.relics) {
        player.updateCardUseRelic(r.id, true);
        player.updateHpLossDrawRelic(r.id, true);
        player.updateEndTurnBotRelic(r.id, true);
        player.updatePostDrawRelic(r.id, true);
        switch (r.id) {

            case R::HOLY_WATER:
            case R::NINJA_SCROLL:
            case R::PURE_WATER:
            case R::TOOLBOX:
                atBattleStartPreDraw.push_back(r.id);
                break;

            case R::BAG_OF_MARBLES:
            case R::BAG_OF_PREPARATION:
            case R::CLOCKWORK_SOUVENIR:
            case R::GREMLIN_VISAGE:
            case R::MUTAGENIC_STRENGTH:
            case R::RED_MASK:
            case R::RING_OF_THE_SNAKE:
            case R::TWISTED_FUNNEL:
                atBattleStart.push_back(r.id);
                break;

            case R::MARK_OF_PAIN:
                ++p.energyPerTurn;
                atBattleStart.push_back(r.id);
                break;

            case R::GAMBLING_CHIP:
            case R::WARPED_TONGS:
                atTurnStartPostDraw.push_back(r.id);
                break;

            case R::AKABEKO:
                p.buff<PS::VIGOR>(8);
                break;

            case R::BRIMSTONE:
                p.buff<PS::STRENGTH>(2);
                for (int i = 0; i < monsters.monsterCount; ++i) {
                    Monster &m = monsters.arr[i];
                    if (m.isTargetable()) {
                        m.buff<MS::STRENGTH>(1);
                    }
                }
                break;

            case R::ECTOPLASM:
                p.energyPerTurn++;
                break;

            case R::ENCHIRIDION: {
                const auto cardId = getTrulyRandomCardInCombat(cardRandomRng, p.cc, CardType::POWER);
                CardInstance c(cardId);
                c.setCostForTurn(0);
                addToBot( Actions::MakeTempCardInHand(c) );
                break;
            }

            case R::HAPPY_FLOWER:
                player.happyFlowerCounter = r.data == -1 ? 1 : r.data + 1;
                if (player.happyFlowerCounter == 3) {
                    ++player.energy;
                    player.happyFlowerCounter = 0;
                }
                break;

            case R::INCENSE_BURNER:
                p.incenseBurnerCounter = r.data == -1 ? 1 : r.data + 1;
                if (p.incenseBurnerCounter == 6) {
                    p.incenseBurnerCounter = 0;
                    p.buff<PS::INTANGIBLE>(1);
                }
                break;

            case R::INK_BOTTLE:
                p.inkBottleCounter = r.data;
                break;

            case R::INSERTER: {
                // Inserter.atTurnStart adds one counter per turn, but treats a counter of -1 as
                // "one short of firing" and then adds two, so the counter only reaches 2 on the
                // turn after an odd number of starts. Carrying the counter between fights keeps
                // that parity; a counter of 0 here means 1 on the next start.
                if (r.data) {
                    p.inserterCounter = 2;
                    p.increaseOrbSlots(1);
                } else {
                    p.inserterCounter = 0;
                }
                break;
            }

            case R::LIZARD_TAIL:
                p.setHasRelic<R::LIZARD_TAIL>(r.data == -1);
                break;

            case R::NUNCHAKU:
                p.nunchakuCounter = r.data;
                break;

            case R::OMAMORI:
                p.setHasRelic<R::OMAMORI>(r.data);
                break;

            case R::PEN_NIB:
                p.penNibCounter = r.data;
                if (r.data == 9) {
                    p.buff<PS::PEN_NIB>(1);
                }
                break;

            case R::PHILOSOPHERS_STONE:
                for (int i = 0; i < monsters.monsterCount; ++i) {
                    auto &m = monsters.arr[i];
                    m.buff<MS::STRENGTH>(1);
                }
                p.energyPerTurn++;
                break;

            case R::RUNIC_DOME:
                p.energyPerTurn++;
                break;

            case R::SNECKO_EYE:
                p.debuff<PS::CONFUSED>(1);
                break;

            case R::SOZU:
                p.energyPerTurn++;
                break;

            case R::SUNDIAL:
                p.sundialCounter = r.data;
                break;

            case R::VELVET_CHOKER:
                p.energyPerTurn++;
                break;

            case R::ANCHOR:
                p.block += 10;
                break;

            case R::ANCIENT_TEA_SET:
                if (r.data == -2) {
                    p.gainEnergy(2);
                }
                break;

            case R::BLOOD_VIAL:
                // Original opening heals run before Red Skull's queued
                // activation, so there is no active strength bonus to remove.
                p.heal(*this, 2, false);
                break;

            case R::BRONZE_SCALES:
                p.buff<PS::THORNS>(3);
                break;

            case R::BUSTED_CROWN:
                p.energyPerTurn++;
                break;

            case R::COFFEE_DRIPPER:
                p.energyPerTurn++;
                break;

            case R::CRACKED_CORE:
                p.channelOrb(Orb::LIGHTNING);
                break;

            case R::CURSED_KEY:
                p.energyPerTurn++;
                break;

            case R::DAMARU:
                p.buff<PS::MANTRA>(1);
                ++p.mantraGainedThisCombat; // MantraPower's constructor counts it, as at every later turn start
                break;

            case R::DATA_DISK:
                p.buff<PS::FOCUS>(1);
                break;

            case R::DU_VU_DOLL:
                p.buff<PS::STRENGTH>(gc.deck.cardTypeCounts[static_cast<int>(CardType::CURSE)]);
                break;

            case R::FOSSILIZED_HELIX:
                p.buff<PS::BUFFER>(1);
                break;

            case R::FUSION_HAMMER:
                p.energyPerTurn++;
                break;

            case R::GIRYA:
                p.buff<PS::STRENGTH>(r.data);
                break;

            case R::LANTERN:
                p.gainEnergy(1);
                break;

            case R::NEOWS_LAMENT: // remember to decrement somewhere else
                if (r.data > 0) {
                    for (int i = 0; i < monsters.monsterCount; ++i) {
                        Monster &m = monsters.arr[i];
                        m.curHp = 1;
                    }
                }
                break;

            case R::NUCLEAR_BATTERY:
                p.channelOrb(Orb::FUSION);
                break;

            case R::ODDLY_SMOOTH_STONE:
                p.buff<PS::DEXTERITY>(1);
                break;

            case R::PANTOGRAPH:
                if (isBossEncounter(encounter)) {
                    p.heal(*this, 25, false);
                }
                break;

            case R::PRESERVED_INSECT:
                if (eliteTrigger) {
                    for (int i = 0; i < monsters.monsterCount; ++i) {
                        Monster &m = monsters.arr[i];
                        // Earlier relics can leave the monster below this cap (Neow).
                        m.curHp = std::min(m.curHp, static_cast<int>(m.maxHp * .75));
                    }
                }
                break;

            case R::RING_OF_THE_SERPENT:
                // now handled in battlecontext init
//                p.cardDrawPerTurn++;
                break;

            case R::RUNIC_CAPACITOR:
                // RunicCapacitor.atTurnStart raises the slots on the first player turn only, but
                // nothing later in the fight reads that turn boundary, so applying them up front
                // gives the same fight. It must not stack per fight, so tools must not add this
                // relic to a battle that starts with it already counted.
                p.increaseOrbSlots(3);
                break;

            case R::SLAVERS_COLLAR:
                if (eliteTrigger || isBossEncounter(encounter)) {
                    p.energyPerTurn++;
                }
                break;

            case R::SLING_OF_COURAGE:
                if (eliteTrigger) {
                    p.buff<PS::STRENGTH>(2);
                }
                break;

            case R::SYMBIOTIC_VIRUS:
                p.channelOrb(Orb::DARK);
                break;

            case R::TEARDROP_LOCKET:
                // TeardropLocket.atBattleStart: addToTop(ChangeStanceAction("Calm")), through the same
                // action as every other stance change instead of a bare field write.
                addToTop(Actions::ChangeStance(Stance::CALM));
                break;

            case R::THREAD_AND_NEEDLE:
                p.buff<PS::PLATED_ARMOR>(4);
                break;

            case R::VAJRA:
                p.buff<PS::STRENGTH>(1);
                break;

            default:
                break;
        }
    }

    // initializeDeck's preTurnActions run after atPreBattle actions (including
    // Enchiridion), before the normal opening draw and atBattleStart actions.
    if (extraOpeningDraw > 0) addToBot(Actions::DrawCards(extraOpeningDraw));

    // todo maybe move this to proper place -nvm drawCards is added below this
    for (auto r : atBattleStartPreDraw) {
        switch (r) {
            case R::HOLY_WATER:
                addToBot(Actions::MakeTempCardInHand(CardId::MIRACLE, false, 3));
                break;

            case R::NINJA_SCROLL:
                addToBot(Actions::MakeTempCardInHand(CardId::SHIV, false, 3) );
                break;

            case R::PURE_WATER:
                addToBot(Actions::MakeTempCardInHand(CardId::MIRACLE, false, 1));
                break;

            case R::TOOLBOX:
                addToBot( Actions::ToolboxAction() );
                break;

            default:
                break;
        }
    }

    addToBot( Actions::DrawCards(p.cardDrawPerTurn) );

    for (auto r : atBattleStart) {
        switch (r) {
            case R::BAG_OF_MARBLES:
                addToBot( Actions::DebuffAllEnemy<MS::VULNERABLE>(1, false) );
                break;

            case R::BAG_OF_PREPARATION:
                addToBot( Actions::DrawCards(2) );
                break;

            case R::CLOCKWORK_SOUVENIR:
                addToTop( Actions::BuffPlayer<PS::ARTIFACT>(1) );
                break;

            case R::MUTAGENIC_STRENGTH:
                // Both relics push to the top in acquisition order. Whether
                // Clockwork blocks the debuff therefore depends on that order.
                addToTop(Actions::BuffPlayer<PS::STRENGTH>(3));
                addToTop(Actions::DebuffPlayer<PS::LOSE_STRENGTH>(3));
                break;

            case R::GREMLIN_VISAGE:
                addToBot( Actions::DebuffPlayer<PS::WEAK>(1, false) );
                break;

            case R::MARK_OF_PAIN:
                addToBot( Actions::MakeTempCardInDrawPile( {CardId::WOUND}, 2, true) );
                break;

            case R::RED_MASK:
                addToBot( Actions::DebuffAllEnemy<MS::WEAK>(1, false) );
                break;

            case R::RING_OF_THE_SNAKE:
                addToBot( Actions::DrawCards(2) );
                break;

            case R::TWISTED_FUNNEL:
                addToBot( Actions::DebuffAllEnemy<MS::POISON>(4) );
                break;

            default:
                break;
        }
    }

    if (gc.hasRelic(R::MERCURY_HOURGLASS)) {
        addToBot( Actions::DamageAllEnemy(3) );
    }

    if (gc.hasRelic(R::RED_SKULL) && p.isBloodied) {
        p.buff<PS::STRENGTH>(3);
        p.redSkullActive = true;
    }

    for (auto r : atTurnStartPostDraw) {
        switch (r) {
            case R::GAMBLING_CHIP:
                addToBot( Actions::GambleAction() );
                break;

            case R::WARPED_TONGS:
                addToBot( Actions::UpgradeRandomCardAction() );
                break;

            default:
                break;
        }
    }

    // ** OnStartOfTurn ** ORBS todo
    //RelicCables -> OnStartOfTurn again for orb 0
}

void BattleContext::exitBattle(GameContext &g) const {
    // do this first so that darkstone periapt is overridden by curHp and maxHp are set afterwards
    const auto &m = monsters.arr[0];
    if (m.id == MonsterId::WRITHING_MASS && m.miscInfo) {
        if (player.hasRelic<R::OMAMORI>()) {
            --g.relics.getRelicValueRef(RelicId::OMAMORI);
        } else {
            g.deck.obtain(g, CardId::PARASITE);

        }
    }

    g.potionCount = potionCount;
    g.potions = potions;

    // not sure its really necessary to sync these every time, (i believe colosseum is the only time two battles occur on the same floor)
    g.aiRng = aiRng;
    g.cardRandomRng = cardRandomRng;
    g.miscRng = miscRng;
    g.monsterHpRng = monsterHpRng;
    g.potionRng = potionRng;
    g.shuffleRng = shuffleRng;
    g.endTurnShuffle = endTurnShuffle;

    g.curHp = player.curHp;
    g.maxHp = player.maxHp;
    g.gold = player.gold;


    // todo lesson learned bitset

    // relic counters
    updateRelicsOnExit(g);

    // cards
    updateCardsOnExit(g.deck);

    g.info.stolenGold = 0;
    g.info.allMonstersEscaped = monsters.monsterCount > 0;
    for (int i = 0; i < monsters.monsterCount; ++i) {
        if (monsters.arr[i].id != MonsterId::INVALID) {
            g.info.allMonstersEscaped &= monsters.arr[i].isEscapingB;
        }
    }
    if (requiresStolenGoldCheck()) {
        for (int i = 0; i < monsters.monsterCount; ++i) {
            const auto &m = monsters.arr[i];

            const bool canHaveStolenGold = m.id == MonsterId::LOOTER || m.id == MonsterId::MUGGER;
            const bool escaped = m.curHp > 0 && (m.moveHistory[0] == MMID::LOOTER_ESCAPE ||
                                                 m.moveHistory[0] == MMID::MUGGER_ESCAPE);

            if (canHaveStolenGold && !escaped) {
                g.info.stolenGold += m.miscInfo;
            }
        }
    }

    if (outcome == Outcome::PLAYER_LOSS) {
        g.outcome = GameOutcome::PLAYER_LOSS;
    } else {
        g.resolvingEscape = outcome == Outcome::PLAYER_ESCAPE;
        g.regainControl();
        g.resolvingEscape = false;
    }

    BattleContext::sum += g.curHp + g.maxHp + g.gold + g.act
            + g.ascension + g.floorNum + potionRng.counter + cardRandomRng.counter;
}

void BattleContext::updateRelicsOnExit(GameContext &g) const {
    const bool survived = outcome == Outcome::PLAYER_VICTORY || outcome == Outcome::PLAYER_ESCAPE;
    if (survived) {
        // Keep real healing callbacks (including presentation RNG) on actual exit.
        VictoryHpRelics(g.relics).apply(g.curHp, g.maxHp, [&](int amount) {
            g.playerHeal(amount);
        });

        // SelfRepairPower: heal its stack amount once the combat is won.
        if (player.hasStatus<PS::SELF_REPAIR>()) {
            g.playerHeal(player.getStatus<PS::SELF_REPAIR>());
        }
    }
    for (auto &r : g.relics.relics) {
        switch (r.id) {
            case RelicId::ANCIENT_TEA_SET:
                r.data = -1;
                break;
            case RelicId::HAPPY_FLOWER:
                r.data = player.happyFlowerCounter;
                break;

            case RelicId::INCENSE_BURNER:
                r.data = player.incenseBurnerCounter;
                break;

            case RelicId::INK_BOTTLE:
                r.data = player.inkBottleCounter;
                break;

            case RelicId::INSERTER:
                r.data = player.inserterCounter;
                break;

            case RelicId::NEOWS_LAMENT:
                if (r.data > 0 && --r.data == 0) {
                    r.data = -2; // Original spent sentinel after the last charge.
                }
                break;

            case RelicId::NUNCHAKU:
                r.data = player.nunchakuCounter;
                break;

            case RelicId::PEN_NIB:
                r.data = player.penNibCounter;
                break;

            case RelicId::SUNDIAL:
                r.data = player.sundialCounter;
                break;

            case RelicId::LIZARD_TAIL:
                if (!player.hasRelic<R::LIZARD_TAIL>()) {
                    r.data = -2;
                }
                break;

            default:
                break;
        }

    }
}

void cardOnExit(const CardInstance &c, Deck &deck) {
    const auto isDeckCard = c.uniqueId >= 0 && c.uniqueId < deck.size();
    if (!isDeckCard) {
        return;
    }

    const auto deckIdx = c.uniqueId;
    auto &deckCard = deck.cards[deckIdx];

    if (c.getId() == CardId::RITUAL_DAGGER) {
        deckCard.misc = c.specialData;
    }

    if (c.getId() == CardId::GENETIC_ALGORITHM) {
        // GeneticAlgorithm.java persists its block growth in the master deck's misc.
        deckCard.misc = c.specialData;
    }
}

void BattleContext::updateCardsOnExit(Deck &deck) const {
    for (const auto &c : cards.drawPile) {
        cardOnExit(c, deck);
    }

    for (const auto &c : cards.discardPile) {
        cardOnExit(c, deck);
    }

    for (const auto &c : cards.exhaustPile) {
        cardOnExit(c, deck);
    }

    for (int i = 0; i < cards.cardsInHand; ++i) {
        cardOnExit(cards.hand[i], deck);
    }

//    if (curCardQueueItem)

}


void BattleContext::setRequiresStolenGoldCheck(bool value) {
    miscBits.set(0, value);
}

bool BattleContext::requiresStolenGoldCheck() const {
    return miscBits.test(0);
}

int BattleContext::getMonsterTurnNumber() const {
    // The turns the monsters took: Java's per-monster counters (Collector's turnsTaken, Hexaghost's) skip a Vault turn.
    return turn + 1 - skippedMonsterTurns;
}

void BattleContext::setState(InputState s) {
    inputState = s;
}

void BattleContext::addToTop(const Action &a) {
    actionQueue.pushFront(a);
}

void BattleContext::addToBot(const Action &a) {
    actionQueue.pushBack(a);
}

void BattleContext::addToTop(Action &&a) {
    actionQueue.pushFront(std::move(a));
}

void BattleContext::addToBot(Action &&a) {
    actionQueue.pushBack(std::move(a));
}

// todo remove or replace other method that does this
void BattleContext::addToTopCard(CardQueueItem item) {
    cardQueue.pushFront(item);
}

void BattleContext::addToBotCard(CardQueueItem item) {
    cardQueue.pushBack(item);
}

void BattleContext::checkCombat() {
    if (outcome == Outcome::PLAYER_VICTORY) {
        clearPostCombatActions();
    }
}

void BattleContext::clearPostCombatActions() {
    // todo?
    cleanCardQueue(); // this is actually done when monsters are damaged but we can do here?
//    actionQueue.clearOnCombatVictory();

    actionQueue.clearCombatActions();
}

void BattleContext::cleanCardQueue() {
    // todo
    // not sure where this matters, as we don't queue more than 1 item at a time in the hand
}

bool BattleContext::isCardPlayAllowed() const {
    if (player.hasRelic<R::VELVET_CHOKER>() && player.cardsPlayedThisTurn >= 6) {
        return false;
    }

    if (cards.handNormalityCount && player.cardsPlayedThisTurn >= 3) {
        return false;
    }

    return true;
}

void BattleContext::executeActions() {
    // todo find a place for checking where card queue is empty and player doesn't have control for calling onEndingTurn
    ++sum;
    g_debug_bc = this;
    int iterations = 0;

    while (true)
    {
        ++loopCount;
        // Queue liveness is local to this call; searches separately bound a copied trajectory.
        if (++iterations > ACTION_EXECUTION_LIMIT || monsters.monstersAlive < 0 || turn > 500) {
            std::ostringstream state;
            state << *this;
            throw std::runtime_error("battle execution limit or invalid monster count: seed=" + std::to_string(seed) +
                " floor=" + std::to_string(floorNum) + " turn=" + std::to_string(turn) + "\n" + state.str());
        }

        if (inputState != InputState::EXECUTING_ACTIONS) {
            break;
        }

        if (outcome == Outcome::PLAYER_VICTORY && killCurHp < 0) {
            killCurHp = player.curHp;
        }

        if (outcome == Outcome::PLAYER_LOSS) {
            break;
        }

        if (!actionQueue.isEmpty()) {
            // do a action
            actionQueue.executeFront(*this);
            continue;
        }

        // Poison at the start of the monsters' turn can end the fight with Darklings left half dead. Java queues
        // those monsters after the tick; the battle-end clear of the action queue lands after the first queued
        // monster's turn actions were added and before the next one's, so only the later half-dead Darklings
        // play out: a waiting reincarnation REVIVEs, and every one ends its turn with RollMove (an aiRng draw).
        // Truth, Silent acceptance A0 n=3 and n=1: exactly one draw, from the last of two half-dead Darklings.
        if (outcome == Outcome::PLAYER_VICTORY && turnHasEnded && monsterTurnIdx == 0) {
            bool first = true;
            for (int i = 0; i < monsters.monsterCount; ++i) {
                auto &m = monsters.arr[i];
                if (m.id != MonsterId::DARKLING || !m.isHalfDead()) continue;
                if (first) { first = false; continue; }
                if (m.moveHistory[0] == MonsterMoveId::DARKLING_REINCARNATE) m.halfDead = false;
                m.rollMove(*this);
            }
            monsterTurnIdx = monsters.monsterCount;
        }

        // Java keeps playing the card queue after the kill; only the end-turn card Time Warp queued on the killing card is modelled.
        if (outcome != Outcome::UNDECIDED && !(endTurnAfterVictory && outcome == Outcome::PLAYER_VICTORY && !cardQueue.isEmpty())) {
            break;
        }

        if (!cardQueue.isEmpty()) {
            // play a card queue item
            auto item = cardQueue.popFront();
            playCardQueueItem(item);
            continue;
        }

        // Empty card piles are not a loss: potions and delayed damage can
        // still win. Let normal actions and turn resolution decide the outcome.

        if (outcome != Outcome::UNDECIDED) {
            break;
        }

        if (monsterTurnIdx < monsters.monsterCount) {
            // do a monster turn
            monsters.doMonsterTurn(*this);
            continue;
        }
        monsters.skipTurn.reset();

        if (outcome != Outcome::UNDECIDED) {
            break;
        }

        if (turnHasEnded) {
            // after all monster turns
            afterMonsterTurns();
            continue;

        }

        if (endTurnQueued) {
            endTurnQueued = false;
            onTurnEnding();
            continue;

        }

        if (player.hasRelic<R::UNCEASING_TOP>()) {
            // turn cannot have ended here
#ifdef sts_asserts
            assert(!endTurnQueued);
            assert(actionQueue.isEmpty());
            assert(cardQueue.isEmpty());
#endif

            if (cards.cardsInHand == 0) {
                drawCards(1);
                // A refill or an on-draw power can enqueue follow-up actions.
                // Resolve them before exposing the next player decision.
                if (!actionQueue.isEmpty()) {
                    continue;
                }
            }
        }

        setState(InputState::PLAYER_NORMAL);
        break;
    }
}

void BattleContext::playCardQueueItem(CardQueueItem playItem) {
    // if c is null callEndOfTurnActions()
    // if cardQueueSize is 1 and carditem is endTurnAutoplay diable unceasing top

    curCardQueueItem = playItem;
    auto &item = curCardQueueItem;
    auto &c = item.card;
    const bool queuedWithoutUseTriggers = !item.triggerOnUse;

    if (item.isEndTurn) {
        // the game removes this card from limbo - don't think necessary
        callEndOfTurnActions();
        return;
    }


    // if cardQueueItem random target, assign a target
    if (item.randomTarget) {
        item.target = monsters.getRandomMonsterIdx(cardRandomRng);
    }

    // Java SpotWeakness targets SELF_AND_ENEMY. GameActionManager fades only an ENEMY card whose queued monster is
    // null or dead/escaped; this one is still used with that monster (or none) and SpotWeaknessAction then does nothing.
    const bool selfAndEnemy = c.getId() == CardId::SPOT_WEAKNESS;
    const bool untargeted = selfAndEnemy && !(item.target >= 0 && item.target < monsters.monsterCount
            && monsters.arr[item.target].isTargetable());

    // Java GameActionManager: canUse rejects only an isDying target. A queued card aimed at a
    // half-dead or escaping monster, or at none (a random target with only a reviving Awakened One
    // left: getRandomMonster returns null), still counts as played (onPlayCard, cardsPlayedThisTurn),
    // then leaves limbo without UseCardAction: no effect, no pile move and no exhaust hooks.
    if (item.triggerOnUse && c.requiresTarget() && !selfAndEnemy && item.target < monsters.monsterCount
            && (item.target < 0 || monsters.arr[item.target].isHalfDead() || monsters.arr[item.target].isEscaping())
            && !monsters.areMonstersBasicallyDead() && !turnHasEnded && isCardPlayAllowed()) {
        // Java cardPlayable treats a half-dead/escaping target as alive. The rest of AbstractCard.canUse is checked on
        // another targetable monster, or, with none left (Awakened One reviving alone), directly: energy, Entangled, Clash.
        const int other = monsters.getFirstTargetable();
        const bool playable = other >= 0 ? c.canUse(*this, other, item.autoplay)
                : (item.autoplay || player.energy >= c.costForTurn || c.isFreeToPlay(*this))
                  && !(c.getType() == CardType::ATTACK && player.hasStatus<PS::ENTANGLED>())
                  && (c.getId() != CardId::GRAND_FINALE || cards.drawPile.empty())
                  && (c.getId() != CardId::CLASH || std::all_of(cards.hand.begin(), cards.hand.begin() + cards.cardsInHand,
                          [](const CardInstance &h) { return h.getType() == CardType::ATTACK; }));
        if (playable) {
            ++player.cardsPlayedThisTurn;
            player.notePlayedCardType(c.getType());
            return;
        }
    }

//    bool canPlayCard = false; // not really sure what this is used for
    // A duplicated/autoplay card still passes the original canUse checks.
    // purgeOnUse controls its destination, not permission to bypass Choker,
    // Normality, Entangled, or card-specific play restrictions.
    // AbstractCard.canUse for an untargeted Spot Weakness: cardPlayable (no isDying target, not basically dead)
    // and hasEnoughEnergy. Native isDying is curHp <= 0, which also covers a half-dead monster; Java does not.
    const bool canUseCard = item.triggerOnUse && !turnHasEnded && isCardPlayAllowed()
            && (untargeted ? !monsters.areMonstersBasicallyDead() && !(item.target >= 0 && item.target < monsters.monsterCount
                                 && monsters.arr[item.target].isDying() && !monsters.arr[item.target].isHalfDead())
                             && (item.autoplay || player.energy >= c.costForTurn || c.isFreeToPlay(*this))
                           : c.canUse(*this, item.target, item.autoplay)
                             && (!c.requiresTarget() || monsters.arr[item.target].isTargetable()));
    if (canUseCard) { // not sure if this is correct,
//        canPlayCard = true; // what is this for......

        if (c.isFreeToPlay(*this)) { // what the fuck
            c.freeToPlayOnce = true;
        }

        if (c.requiresTarget() && !untargeted && !item.autoplay && !item.purgeOnUse) {
            player.lastTargetedMonster = item.target;
        }

        if (!c.requiresTarget() || untargeted || monsters.arr[item.target].isTargetable()) { // this is redundant right???? -> no i think echo form abilities can queue a card with invalid target
            useCard();
        }

    }

    if (queuedWithoutUseTriggers) {
        useNoTriggerCard(); // for burn, decay, doubt, regret and shame,
    } else if (!canUseCard && item.autoplay) {
        // The original game sends an unplayable autoplay card through
        // UseCardAction with dontTriggerOnUseCard set. This applies no card
        // effect, but still moves the card to discard/exhaust and runs exhaust
        // hooks. The card has already left the draw pile, so no hand removal is
        // needed here.
        item.triggerOnUse = false;
        // UseCardAction exhausts on card.exhaust even with dontTriggerOnUseCard (Distilled Chaos into Velvet Choker).
        item.exhaustOnUse |= c.doesExhaust();
        addToBot(Actions::OnAfterCardUsed());
    }
}

void BattleContext::useCard() {
    auto &item = curCardQueueItem;
    auto &c = item.card;

    item.exhaustOnUse |= c.doesExhaust();
    ++player.cardsPlayedThisTurn;
    player.notePlayedCardType(c.getType());

    // AbstractCard keeps the printed X cost at -1 for the whole time the card is
    // in play: use() reads it, and the printed cost is what RecycleAction tests.
    // A this-turn override (Madness, Mummified Hand) must survive: the game
    // spends energy when costForTurn > 0, exactly like any other card.
    if (c.isXCost()) {
        c.cost = -1;
    }

    switch (c.getType()) {
        case CardType::ATTACK:
            useAttackCard();
            onUseAttackCard();
            break;

        case CardType::SKILL:
            useSkillCard();
            onUseSkillCard();
            if (player.hasStatus<PS::CORRUPTION>()) {
                item.exhaustOnUse = true;
            }
            break;

        case CardType::POWER:
            // GameActionManager records accepted plays before use(), including purge-on-use copies.
            ++player.powersPlayedThisCombat;
            usePowerCard();
            onUsePowerCard();
            break;

        case CardType::STATUS:
        case CardType::CURSE:
            onUseStatusOrCurseCard();
            break;

        default:
            // unreachable
            break;
    }

    // ChokePower.onUseCard (monster power, any card type): each Choked monster loses HP equal to
    // its stack. The power is read now, so the Choke card's own application (queued) does not count.
    for (int i = 0; i < monsters.monsterCount; ++i) {
        if (monsters.arr[i].hasStatus<MS::CHOKED>()) {
            addToBot(Actions::ChokeLoseHpAction(i, monsters.arr[i].getStatus<MS::CHOKED>()));
        }
    }

    addToBot(Actions::OnAfterCardUsed());
    triggerOnOtherCardPlayed(c);

    if (!item.purgeOnUse) { // todo change to checking the card queue item
        cards.removeFromHandById(c.uniqueId);
        // A printed X cost (-1) never reaches the payment branch below, and a
        // positive this-turn override (Whirlwind after Madness) is paid exactly
        // like any other card.
        if (c.costForTurn > 0 && !c.isFreeToPlay(*this) && !item.autoplay && !(player.hasStatus<PS::CORRUPTION>() && c.getType() == CardType::SKILL)) {
            player.useEnergy(c.costForTurn);
        }
        // The unresolved X sentinel (-1) applies only while the card is in hand
        // or being played. AbstractCard clears it on use, so it must not leak
        // onto the played card, the hand copy held by the card queue item, or
        // the copy Echo Form keeps for the next play.
        if (c.costForTurn == -1) {
            for (int i = 0; i < cards.cardsInHand; ++i) {
                if (cards.hand[i].getUniqueId() == c.getUniqueId()) {
                    cards.hand[i].costForTurn = 0;
                }
            }
            curCardQueueItem.card.costForTurn = 0;
        }
    }
}

void BattleContext::useNoTriggerCard() {
    auto &item = curCardQueueItem;
    auto &c = item.card;

    switch (c.id) {
        case CardId::BURN:
            addToTop( Actions::DamagePlayer(c.isUpgraded() ? 4 : 2, true));
            break;

        case CardId::DECAY:
            addToTop( Actions::DamagePlayer(2, true));
            break;

        case CardId::DOUBT:
            player.debuff<PS::WEAK>(1, true);
            break;

        case CardId::REGRET:
            addToTop( Actions::PlayerLoseHp(item.regretCardCount, true));
            break;

        case CardId::SHAME:
            // todo this is fixed just test -> this and doubt are bugged if you are already weak i think. because the apply power action does not create a new power and justapplied is not set to true
            player.debuff<PS::FRAIL>(1, true);
            break;


        default:
            // this can actually be called on any card now because of time warp power

//#ifdef sts_asserts
//            assert(false);
//#endif // sts_asserts
            break;
    }

    cards.removeFromHandById(c.uniqueId);
    addToBot(Actions::DiscardNoTriggerCard()); // todo what if havoc plays one of these
}

void BattleContext::useAttackCard() {
    auto &item = curCardQueueItem;
    auto &c = item.card;

    const auto t = item.target;
    const bool up = c.isUpgraded();

    // todo test vigor with multi attacks and necro/double tap
    switch (c.getId()) {
        case CardId::STRIKE_RED:
        case CardId::STRIKE_BLUE:
        case CardId::STRIKE_GREEN:
        case CardId::STRIKE_PURPLE: {
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 9 : 6)) );
            break;
        }

        case CardId::ANGER:
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 8 : 6)) );
            addToBot( Actions::MakeTempCardInDiscard(c, 1) );
            break;

        case CardId::BASH:
            // technically calculate attack damage is called first, keep note if we optimize addToBot later
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 10 : 8)) );
            addToBot( Actions::DebuffEnemy<MS::VULNERABLE>(t, up ? 3 : 2, false) );
            break;

        case CardId::BITE:
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 8 : 7)) );
            addToBot( Actions::HealPlayer(up ? 3 : 2) );
            break;

        case CardId::BODY_SLAM:
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, player.block)) );
            break;

        case CardId::BLOOD_FOR_BLOOD:
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 22 : 18)) );
            break;

        case CardId::BLUDGEON:
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 42 : 32)) );
            break;

        case CardId::CARNAGE:
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 28 : 20)) );
            break;

        case CardId::CLASH:
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 18 : 14)) );
            break;

        case CardId::CLEAVE:  {
            addToBot(Actions::AttackAllEnemy(calculateCardDamageMatrix(c, up ? 11 : 8)));
            break;
        }

        case CardId::CLOTHESLINE:
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 14 : 12)) );
            addToBot( Actions::DebuffEnemy<MS::WEAK>(t, up ? 3 : 2, false) );
            break;

        case CardId::DRAMATIC_ENTRANCE: {
            addToBot(Actions::AttackAllEnemy(calculateCardDamageMatrix(c, up ? 12 : 8)));
            break;
        }

        case CardId::DROPKICK:
            // Original Dropkick captures DamageInfo before onUseCard consumes
            // Vigor. Only the vulnerable draw/energy condition is checked later.
            addToBot( Actions::DropkickAction(t, calculateCardDamage(c, t, up ? 8 : 5)) );
            break;

        case CardId::FEED:
            addToBot( Actions::FeedAction(t, calculateCardDamage(c, t, up ? 12 : 10), up) );
            break;

        case CardId::FIEND_FIRE:
            addToBot( Actions::FiendFireAction(t, calculateCardDamage(c, t, up ? 10 : 7)) );
            break;

        case CardId::FLASH_OF_STEEL:
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 6 : 3)) );
            addToBot( Actions::DrawCards(1) );
            break;

        case CardId::HAND_OF_GREED:
            addToBot( Actions::HandOfGreedAction(t, calculateCardDamage(c, t, up ? 25 : 20), up) );
            break;

        case CardId::HEADBUTT:
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 12 : 9)) );
            addToBot( Actions::HeadbuttAction() );
            break;

        case CardId::HEAVY_BLADE: {
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, 14)) );
            break;
        }

        case CardId::HEMOKINESIS:
            //  attack enemy should recalculate damage, because we can lose hp and therefore gain strength before the dmg, need to test
           // actually no i dont think that is true ^^
            addToBot( Actions::PlayerLoseHp(2, true) );
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 20 : 15)) );
            break;

        case CardId::IMMOLATE: {
            addToBot(Actions::AttackAllEnemy(calculateCardDamageMatrix(c, up ? 28 : 21)));
            addToBot( Actions::MakeTempCardInDiscard({CardId::BURN}, 1) );
            break;
        }

        case CardId::IRON_WAVE: {
            addToBot( Actions::GainBlock(calculateCardBlock(up ? 7 : 5)) );
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 7 : 5)) );
            break;
        }

        case CardId::MIND_BLAST: {
            // Java MindBlast sets baseDamage only in applyPowers; a card played from the draw top keeps the size seen
            // by PlayTopCardAction, before draws from the play that queued it (Havoc exhaust -> Dark Embrace).
            const auto damage = calculateCardDamage(c, t, item.playTopDrawSize >= 0 ? item.playTopDrawSize
                                                                                    : static_cast<int>(cards.drawPile.size()));
            addToBot( Actions::AttackEnemy(t, damage) );
            break;
        }

        case CardId::PERFECTED_STRIKE: {
            // Original counts the three piles, excluding cards in limbo.
            // Manual damage is calculated before removing the card from hand.
            int strikes = 0;
            for (int i = 0; i < cards.cardsInHand; ++i) strikes += cards.hand[i].isStrikeCard();
            for (const auto &card : cards.drawPile) strikes += card.isStrikeCard();
            for (const auto &card : cards.discardPile) strikes += card.isStrikeCard();
            const int strikeDmg = strikes * (up ? 3 : 2);
            const int baseDamage = 6 + strikeDmg;
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, baseDamage)) );
            break;
        }

        case CardId::POMMEL_STRIKE:
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 10 : 9)) );
            addToBot( Actions::DrawCards(up  ? 2 : 1) );
            break;

        case CardId::PUMMEL: {
            const auto attackCount = up ? 5 : 4;
            const auto damage = calculateCardDamage(c, t, 2);
            for (int i = 0; i < attackCount; ++i) {
                addToBot( Actions::AttackEnemy(t, damage) );
            }
            break;
        }

        case CardId::RAMPAGE: {
            const int damage = calculateCardDamage(c, t, 8+c.specialData);
            addToBot( Actions::AttackEnemy(t, damage) );

            if (item.purgeOnUse) {
                cards.findAndUpgradeSpecialData(c.uniqueId, up ? 8 : 5);
                // Copies share the original card's identity, including pending copies.
                for (int i = 0; i < cardQueue.size; ++i) {
                    auto &pending = cardQueue.arr[(cardQueue.frontIdx + i) % CardQueue::capacity];
                    if (!pending.isEndTurn && pending.card.uniqueId == c.uniqueId) {
                        pending.card.specialData += up ? 8 : 5;
                    }
                }
            }
            c.specialData += up ? 8 : 5;

            break;
        }

        case CardId::REAPER: {
            addToBot(Actions::ReaperAction(calculateCardDamageMatrix(c, up ? 5 : 4)));
            break;
        }

        case CardId::RECKLESS_CHARGE:
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 10 : 7)) );
            addToBot( Actions::MakeTempCardInDrawPile({CardId::DAZED}, 1, true) );
            break;

        case CardId::RITUAL_DAGGER:
            addToBot( Actions::RitualDaggerAction(t, calculateCardDamage(c, t, c.specialData)) );
            break;

        case CardId::SEARING_BLOW: {
            const int n = c.getUpgradeCount();
            const int baseDmg = n * (n+7) / 2 + 12;
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, baseDmg)) );
            break;
        }

        case CardId::SEVER_SOUL: // another example of damage being calculated after an action, maybe need a new action to calculate damage later...
            addToBot( Actions::SeverSoulExhaustAction() );
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 22 : 16)) );
            break;

        case CardId::SWIFT_STRIKE:
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 10 : 7)) );
            break;

        case CardId::SWORD_BOOMERANG:
            for (int i = 0; i < (up ? 4 : 3); ++i) {
                // Each hit's calculateCardDamage reads Vigor; its removal is queued after these.
                addToBot(Actions::SwordBoomerangAction(3));
            }
            break;

        case CardId::THUNDERCLAP: {
            addToBot(Actions::AttackAllEnemy(calculateCardDamageMatrix(c, up ? 7 : 4)));
            addToBot( Actions::DebuffAllEnemy<MS::VULNERABLE>(1, false) );
            break;
        }

        case CardId::TWIN_STRIKE: { // todo test with breaking block on first hit and drill relic
            const int dmg = calculateCardDamage(c, t, up ? 7 : 5);
            addToBot(Actions::AttackEnemy(t, dmg));
            addToBot(Actions::AttackEnemy(t, dmg));
            break;
        }

        case CardId::UPPERCUT:
            addToBot( Actions::AttackEnemy(t, calculateCardDamage(c, t, 13)) );
            addToBot( Actions::DebuffEnemy<MS::WEAK>(t, up ? 2 : 1, false) );
            addToBot( Actions::DebuffEnemy<MS::VULNERABLE>(t, up ? 2 : 1, false) );
            break;

        case CardId::WHIRLWIND: {
            if (!item.ignoreEnergyTotal && player.energy < item.energyOnUse) {
                item.energyOnUse = player.energy;
            }
            addToBot(Actions::WhirlwindAction(calculateCardDamageMatrix(c, up ? 8 : 5),
                    item.energyOnUse, item.freeToPlay || c.freeToPlayOnce));
            break;
        }

        case CardId::WILD_STRIKE:
            addToBot(Actions::AttackEnemy(t, calculateCardDamage(c, t, up ? 17 : 12)));
            addToBot( Actions::MakeTempCardInDrawPile( CardInstance(CardId::WOUND), 1, true) );
            break;


        default:
            if (useCharacterCard(*this)) break;
#ifdef sts_asserts
            std::cerr << "attempted to use unimplemented card: " << c.getName() << std::endl;
            throw std::runtime_error("attempted to use unimplemented card: " + std::string(c.getName()));
#endif
            break;
    }
}

// todo a lot of things can be done immediately
void BattleContext::useSkillCard() {
    auto &item = curCardQueueItem;
    auto &c = item.card;
    const auto t = item.target;
    const bool up = c.isUpgraded();

    switch (c.getId()) {
        case CardId::DEFEND_RED:
        case CardId::DEFEND_BLUE:
        case CardId::DEFEND_GREEN:
        case CardId::DEFEND_PURPLE:
            addToBot( Actions::GainBlock(calculateCardBlock(up ? 8 : 5)) );
            break;

        case CardId::ARMAMENTS:
            addToBot(Actions::GainBlock(calculateCardBlock(5)) );
            if (up) {
                addToBot(Actions::UpgradeAllCardsInHand());
            } else {
                addToBot(Actions::ArmamentsAction());
            }
            break;

        case CardId::APOTHEOSIS:
            addToBot( Actions::ApotheosisAction() );
            break;

        case CardId::APPARITION:
            addToBot( Actions::BuffPlayer<PS::INTANGIBLE>(1) );
            break;

        case CardId::BANDAGE_UP:
            addToBot( Actions::HealPlayer(up ? 6 : 4) );
            break;

        case CardId::BATTLE_TRANCE:
            addToBot( Actions::DrawCards(up ? 4 : 3) );
            addToBot( Actions::DebuffPlayer<PS::NO_DRAW>() );
            break;

        case CardId::BLIND:
            if (up) {
                addToBot( Actions::DebuffAllEnemy<MS::WEAK>(2, false) );
            } else {
                addToBot( Actions::DebuffEnemy<MS::WEAK>(t, 2, false) );
            }
            break;

        case CardId::BLOODLETTING:
            addToBot( Actions::PlayerLoseHp(3, true) );
            addToBot( Actions::GainEnergy(up ? 3 : 2) );
            break;

        case CardId::BURNING_PACT:
            addToBot( Actions::ChooseExhaustOne() );
            addToBot( Actions::DrawCards(up ? 3 : 2) );
            break;

        case CardId::CHRYSALIS:
            addToBot( Actions::PutRandomCardsInDrawPile(CardType::SKILL, up ? 5 : 3) );
            break;

        case CardId::DARK_SHACKLES:
            addToBot( Actions::DebuffEnemy<MS::STRENGTH>(t, up ? -15 : -9, false) );
            if (!monsters.arr[t].hasStatus<MS::ARTIFACT>()) {
                addToBot( Actions::BuffEnemy<MS::SHACKLED>(t, up ? 15 : 9) );
            }
            break;

        case CardId::DEEP_BREATH:
            if (!cards.discardPile.empty()) {
                onShuffle();
                addToBot( Actions::EmptyDeckShuffle() );
                addToBot( Actions::ShuffleDrawPile() );
            }
            addToBot( Actions::DrawCards(up ? 2 : 1) );
            break;

        case CardId::DISARM:
            addToBot( Actions::DebuffEnemy<MS::STRENGTH>(t, up ? -3 : -2, false) );
            break;

        case CardId::DISCOVERY:
            undefinedBehaviorEvoked = true;
            addToBot(Actions::DiscoveryAction(CardType::INVALID, 1));
            break;

        case CardId::DOUBLE_TAP:
            addToBot(Actions::BuffPlayer<PS::DOUBLE_TAP>(up ? 2 : 1));
            break;

        case CardId::DUAL_WIELD:
            addToBot( Actions::DualWieldAction(up ? 2 : 1) );
            break;

        case CardId::ENLIGHTENMENT:
            addToBot( Actions::EnlightenmentAction(up) );
            break;

        case CardId::ENTRENCH:
            addToBot(Actions::EntrenchAction());
            break;

        case CardId::EXHUME:
            addToBot( Actions::ExhumeAction() );
            break;

        case CardId::FINESSE:
            addToBot( Actions::GainBlock(calculateCardBlock(up ? 4 : 2)) );
            addToBot( Actions::DrawCards(1) );
            break;

        case CardId::FORETHOUGHT:
            addToBot( Actions::ForethoughtAction(up) );
            break;

        case CardId::FLAME_BARRIER:
            addToBot( Actions::GainBlock(calculateCardBlock(up ? 16 : 12)) );
            addToBot( Actions::BuffPlayer<PS::FLAME_BARRIER>(up ? 6 : 4) );
            break;

        case CardId::FLEX:
            addToBot( Actions::BuffPlayer<PS::STRENGTH>(up ? 4 : 2) );
            addToBot( Actions::DebuffPlayer<PS::LOSE_STRENGTH>(up ? 4 : 2) );
            break;

        case CardId::GHOSTLY_ARMOR:
            addToBot( Actions::GainBlock(calculateCardBlock(up  ?  13 : 10)) );
            break;

        case CardId::GOOD_INSTINCTS:
            addToBot( Actions::GainBlock(calculateCardBlock(up  ?  9 : 6)) );
            break;

        case CardId::HAVOC:
            addToBot( Actions::PlayTopCard(monsters.getRandomMonsterIdx(cardRandomRng, true), true) );
            break;

        case CardId::IMPATIENCE: {
            bool hasAttack = false;
            for (int i = 0; i < cards.cardsInHand; ++i) {
                if (cards.hand[i].getType() == CardType::ATTACK) {
                    hasAttack = true;
                    break;
                }
            }
            if (!hasAttack) {
                addToBot(Actions::DrawCards(up ? 3 : 2));
            }
            break;
        }

        case CardId::IMPERVIOUS:
            addToBot( Actions::GainBlock(calculateCardBlock(up  ?  40 : 30)) );
            break;

        case CardId::INFERNAL_BLADE:
            addToBot( Actions::InfernalBladeAction() );
            break;

        case CardId::INTIMIDATE:
            addToBot( Actions::DebuffAllEnemy<MS::WEAK>(up ? 2 : 1, false) ); // game justs adds one for each enemy in order
            break;

        case CardId::JACK_OF_ALL_TRADES: // the game decides the random cards here and adds maketempcardtobot
            addToBot(Actions::MakeTempCardInHand(sts::getTrulyRandomColorlessCardInCombat(cardRandomRng)));
            if (up) addToBot(Actions::MakeTempCardInHand(sts::getTrulyRandomColorlessCardInCombat(cardRandomRng)));
            break;

        case CardId::JAX:
            addToBot( Actions::PlayerLoseHp(3, true) );
            addToBot( Actions::BuffPlayer<PS::STRENGTH>(up ? 3 : 2) );
            break;

        case CardId::LIMIT_BREAK:
            addToBot( Actions::LimitBreakAction() );
            break;

        case CardId::MADNESS:
            addToBot( Actions::MadnessAction() );
            break;

        case CardId::MASTER_OF_STRATEGY:
            addToBot( Actions::DrawCards(up ? 4 : 3) );
            break;

        case CardId::METAMORPHOSIS:
            addToBot( Actions::PutRandomCardsInDrawPile(CardType::ATTACK, up ? 5 : 3) );
            break;

        case CardId::OFFERING:
            addToBot( Actions::PlayerLoseHp(6, true) );
            addToBot( Actions::GainEnergy(2) );
            addToBot( Actions::DrawCards(up ? 5 : 3) );
            break;

        case CardId::PANACEA:
            addToBot( Actions::BuffPlayer<PS::ARTIFACT>(up ? 2 : 1) );
            break;

        case CardId::PANIC_BUTTON:
            addToBot( Actions::GainBlock(calculateCardBlock(up ? 40 : 30)) );
            addToBot( Actions::DebuffPlayer<PS::NO_BLOCK>(2) );
            break;

        case CardId::POWER_THROUGH:
            addToBot( Actions::MakeTempCardInHand(CardId::WOUND, false, 2) );
            addToBot( Actions::GainBlock(calculateCardBlock(up ? 20 : 15)) );
            break;

        case CardId::PURITY:
            addToBot( Actions::ExhaustMany(up ? 5 : 3) );
            break;

        case CardId::RAGE:
            addToBot( Actions::BuffPlayer<PS::RAGE>(up ? 5 : 3) );
            break;

        case CardId::SECRET_TECHNIQUE:
            addToBot( Actions::DrawToHandAction(CardSelectTask::SECRET_TECHNIQUE, CardType::SKILL) );
            break;

        case CardId::SECRET_WEAPON:
            addToBot( Actions::DrawToHandAction(CardSelectTask::SECRET_WEAPON, CardType::ATTACK) );
            break;

        case CardId::SECOND_WIND:
            addToBot( Actions::SecondWindAction(calculateCardBlock(up ? 7 : 5)) );
            break;

        case CardId::SEEING_RED:
            addToBot( Actions::GainEnergy(2) );
            break;

        case CardId::SENTINEL:
            addToBot( Actions::GainBlock(calculateCardBlock(up ? 8 : 5)) );
            break;

        case CardId::SHOCKWAVE:
            addToBot( Actions::DebuffAllEnemy<MS::WEAK>(up ? 5 : 3, false) );
            addToBot( Actions::DebuffAllEnemy<MS::VULNERABLE>(up ? 5 : 3, false) );
            break;

        case CardId::SHRUG_IT_OFF:
            addToBot( Actions::GainBlock(calculateCardBlock(up ? 11 : 8)) );
            addToBot( Actions::DrawCards(1) );
            break;

        case CardId::SPOT_WEAKNESS:
            addToBot( Actions::SpotWeaknessAction(t, up ? 4 : 3) );
            break;

        case CardId::THE_BOMB:
            addToBot( Actions::BuffPlayer<PS::THE_BOMB>(up ? 50 : 40) );
            break;

        case CardId::THINKING_AHEAD: // same as upgraded warcry
            addToBot( Actions::DrawCards(2) );
            addToBot( Actions::WarcryAction() );
            break;

        case CardId::TRANSMUTATION:
            if (player.energy > item.energyOnUse) {
                item.energyOnUse = player.energy;
            }
            if (!item.ignoreEnergyTotal && player.energy < item.energyOnUse) {
                item.energyOnUse = player.energy;
            }

            addToBot( Actions::TransmutationAction(up, item.energyOnUse, item.freeToPlay || c.freeToPlayOnce) );
            break;

        case CardId::TRIP: // maybe fixed --- todo this doesn't work properly because it only requires a target when not upgraded, also the trip card doesn't uses its own implementation of debuff all enemy
            if (up) {
                addToBot( Actions::DebuffAllEnemy<MS::VULNERABLE>(2, false) );
            } else {
                addToBot( Actions::DebuffEnemy<MS::VULNERABLE>(t, 2, false) );
            }
            break;

        case CardId::TRUE_GRIT:
            addToBot( Actions::GainBlock(calculateCardBlock(up ? 9 : 7)) );
            if (up) {
                addToBot( Actions::ChooseExhaustOne() );
            } else {
                addToBot( Actions::ExhaustRandomCardInHand(1, false) );
            }
            break;

        case CardId::VIOLENCE:
            addToBot( Actions::ViolenceAction(up ? 4 : 3) );
            break;

        case CardId::WARCRY:
            addToBot( Actions::DrawCards(up ? 2 : 1) );
            addToBot( Actions::WarcryAction() );
            break;

        case CardId::VAULT:
            skipMonsterTurn = true;
            // Vault.use queues SkipEnemiesTurnAction and PressEndTurnButtonAction; the latter calls callEndTurnEarlySequence, whose
            // UseCardActions for the queued autoplay cards go to the bottom, behind Vault's own UseCardAction. Doing it inline queued them
            // ahead of OnAfterCardUsed, which then filed the last of them (a Power, already emptied) as Vault.
            addToBot({[](BattleContext &bc) { bc.callEndTurnEarlySequence(); }});
            break;

        default:
            if (useCharacterCard(*this)) break;
#ifdef sts_asserts
            std::cerr << "attempted to use unimplemented card: " << c.getName() << std::endl;
            throw std::runtime_error("attempted to use unimplemented card: " + std::string(c.getName()));
#endif
            break;
    }
}

void BattleContext::usePowerCard() {
    auto &item = curCardQueueItem;
    auto &c = item.card;

    const auto t = item.target;
    const bool up = c.isUpgraded();

    switch (c.getId()) {

        case CardId::BARRICADE:
            player.setHasStatus<PS::BARRICADE>(true);
            break;

        case CardId::BERSERK:
            ++player.energyPerTurn;
            addToBot( Actions::DebuffPlayer<PS::VULNERABLE>(up ? 1 : 2, false) );
            break;

        case CardId::BRUTALITY:
            addToBot( Actions::BuffPlayer<PS::BRUTALITY>(1) );
            break;

        case CardId::CORRUPTION:
            if (!player.hasStatus<PS::CORRUPTION>()) {
                // ApplyPowerAction's constructor changes skill costs before
                // UseCardAction invokes relic callbacks such as Mummified Hand.
                cards.onBuffCorruption();
                addToBot(Actions::BuffPlayer<PS::CORRUPTION>());
            }
            break;

        case CardId::COMBUST:
            addToBot( Actions::BuffPlayer<PS::COMBUST>(up ? 7 : 5) );
            break;

        case CardId::DEMON_FORM:
            addToBot( Actions::BuffPlayer<PS::DEMON_FORM>(up ? 3 : 2) );
            break;

        case CardId::DARK_EMBRACE:
            addToBot( Actions::BuffPlayer<PS::DARK_EMBRACE>(1) );
            break;

        case CardId::EVOLVE:
            addToBot( Actions::BuffPlayer<PS::EVOLVE>(up ? 2 : 1) );
            break;

        case CardId::FEEL_NO_PAIN:
            addToBot( Actions::BuffPlayer<PS::FEEL_NO_PAIN>(up ? 4 : 3) );
            break;

        case CardId::FIRE_BREATHING:
            addToBot( Actions::BuffPlayer<PS::FIRE_BREATHING>(up ? 10 : 6) );
            break;

        case CardId::INFLAME:
            addToBot( Actions::BuffPlayer<PS::STRENGTH>(up ? 3 : 2) );
            break;

        case CardId::JUGGERNAUT:
            addToBot( Actions::BuffPlayer<PS::JUGGERNAUT>(up ? 7 : 5) );
            break;

        case CardId::MAGNETISM:
            addToBot( Actions::BuffPlayer<PS::MAGNETISM>(1) );
            break;

        case CardId::MAYHEM:
            addToBot( Actions::BuffPlayer<PS::MAYHEM>(1) );
            break;

        case CardId::METALLICIZE:
            addToBot( Actions::BuffPlayer<PS::METALLICIZE>(up ? 4 : 3) );
            break;

        case CardId::PANACHE:
            addToBot( Actions::BuffPlayer<PS::PANACHE>(up ? 14 : 10) );
            break;

        case CardId::RUPTURE:
            addToBot(Actions::BuffPlayer<PS::RUPTURE>(up ? 2 : 1));
            break;

        case CardId::SADISTIC_NATURE:
            addToBot( Actions::BuffPlayer<PS::SADISTIC>(up ? 7 : 5) );
            break;

        case CardId::WRAITH_FORM:
            addToBot( Actions::BuffPlayer<PS::INTANGIBLE>(up ? 3 : 2) );
            addToBot( Actions::DebuffPlayer<PS::WRAITH_FORM>(1) );
            break;

        default:
            if (useCharacterCard(*this)) break;
#ifdef sts_asserts
            std::cerr << "attempted to use unimplemented card: " << c.getName() << std::endl;
            throw std::runtime_error("attempted to use unimplemented card: " + std::string(c.getName()));
#endif
            break;
    }

}


void BattleContext::onUseAttackCard() {
    auto &item = curCardQueueItem;
    auto &c = item.card;

    auto &p = player;
    ++p.attacksPlayedThisTurn;

    // ********* Powers onUseCard *********

    if (p.hasStatus<PS::AFTER_IMAGE>()) {
        addToBot(Actions::GainBlock(p.getStatus<PS::AFTER_IMAGE>()));
    }

    if (!item.purgeOnUse && p.hasStatus<PS::DOUBLE_TAP>()) {
        queuePurgeCard(c, item.target);
        p.decrementStatus<PS::DOUBLE_TAP>();
    }

    if (!item.purgeOnUse && p.hasStatus<PS::DUPLICATION>()) {
        queuePurgeCard(c, item.target);
        p.decrementStatus<PS::DUPLICATION>();
    }

    const auto echoForm = p.getStatus<PS::ECHO_FORM>();
    if (!item.purgeOnUse && echoForm) {
        // EchoFormPower: the first amount cards played each turn are played twice.
        // cardsPlayedThisTurn counts the queued duplicate as well, so subtracting
        // the duplicates recovers the game's cardsPlayedThisTurn.size() value.
        const bool echoFormActive = player.cardsPlayedThisTurn - player.echoFormCardsDoubled <= echoForm;
        if (echoFormActive) {
            ++player.echoFormCardsDoubled;
            queuePurgeCard(c, item.target);
        }
    }

    if (p.hasStatus<PS::PANACHE>() && --p.panacheCounter == 0) {
        p.panacheCounter = 5;
        addToBot( Actions::DamageAllEnemy(p.getStatus<PS::PANACHE>()) );
    }

    if (p.hasStatus<PS::RAGE>()) {
        addToBot( Actions::GainBlock(p.getStatus<PS::RAGE>()) );
    }

    if (p.hasStatus<PS::VIGOR>()) {
        // VigorPower.onUseCard queues RemoveSpecificPowerAction with addToBot, after
        // the card's own actions, so hits rolled later (Thunder Strike) still read it.
        addToBot( Actions::RemoveStatus<PS::VIGOR>() );
    }

    if (p.hasStatus<PS::FREE_ATTACK_POWER>()) {
        p.decrementStatus<PS::FREE_ATTACK_POWER>();
    }

    if (p.hasStatus<PS::PEN_NIB>()) {
        // todo does this need to be added to bot?
        addToBot( Actions::RemoveStatus<PS::PEN_NIB>() );
    }

    onUseCardRelics();

    /*
     *  for each card in hand : TriggerOnCardPlayed
     *  for each card in discardPile : TriggerOnCardPlayed
     *  for each card in drawPile : TriggerOnCardPlayed
     */

    // ********* Enemy Powers onUseCard *********

    // todo Choke Power

    auto &m = monsters.arr[0];
    if (m.hasStatus<MS::SHARP_HIDE>()) {
        addToBot( Actions::DamagePlayer(m.getStatus<MS::SHARP_HIDE>()));
    }

}

void BattleContext::onUseSkillCard() {
    auto &item = curCardQueueItem;
    auto &c = item.card;

    auto &p = player;
    ++p.skillsPlayedThisTurn;

    // ********* Powers onUseCard *********

    if (p.hasStatus<PS::AFTER_IMAGE>()) {
        addToBot(Actions::GainBlock(p.getStatus<PS::AFTER_IMAGE>()));
    }

    if (!item.purgeOnUse && p.hasStatus<PS::BURST>()) {
        queuePurgeCard(c, item.target);
        p.decrementStatus<PS::BURST>();
    }

    if (!item.purgeOnUse && p.hasStatus<PS::DUPLICATION>()) {
        queuePurgeCard(c, item.target);
        p.decrementStatus<PS::DUPLICATION>();
    }

    const auto echoForm = p.getStatus<PS::ECHO_FORM>();
    if (!item.purgeOnUse && echoForm) {
        // EchoFormPower: the first amount cards played each turn are played twice.
        // cardsPlayedThisTurn counts the queued duplicate as well, so subtracting
        // the duplicates recovers the game's cardsPlayedThisTurn.size() value.
        const bool echoFormActive = player.cardsPlayedThisTurn - player.echoFormCardsDoubled <= echoForm;
        if (echoFormActive) {
            ++player.echoFormCardsDoubled;
            queuePurgeCard(c, item.target);
        }
    }

    onUseNonAttackCardPowers(c.getType());

    // todo BirdFacedUrn

    onUseCardRelics();

    /*
     *  for each card in hand : TriggerOnCardPlayed
     *  for each card in discardPile : TriggerOnCardPlayed
     *  for each card in drawPile : TriggerOnCardPlayed
     */

    // ********* Enemy Powers onUseCard *********
    // todo Choke Power

    for (int i = 0; i < monsters.monsterCount; ++i) {
        const auto &m = monsters.arr[i];
        if (!m.hasStatus<MS::ENRAGE>()) continue;
        const int amount = m.getStatus<MS::ENRAGE>();
        addToTop({[i, amount](BattleContext &state) {
            auto &target = state.monsters.arr[i];
            if (target.isTargetable()) target.buff<MS::STRENGTH>(amount);
        }});
    }
}

void BattleContext::onUsePowerCard() {
    auto &item = curCardQueueItem;
    auto &c = item.card;
    auto &p = player;

    if (p.hasStatus<PS::AFTER_IMAGE>()) {
        addToBot(Actions::GainBlock(p.getStatus<PS::AFTER_IMAGE>()));
    }

    if (!item.purgeOnUse && p.hasStatus<PS::DUPLICATION>()) {
        queuePurgeCard(c, item.target);
        p.decrementStatus<PS::DUPLICATION>();
    }

    // AmplifyPower.onUseCard: the next Power card played this turn is played twice.
    if (!item.purgeOnUse && p.hasStatus<PS::AMPLIFY>()) {
        queuePurgeCard(c, item.target);
        p.decrementStatus<PS::AMPLIFY>();
    }

    const auto echoForm = p.getStatus<PS::ECHO_FORM>();
    if (!item.purgeOnUse && echoForm) {
        // EchoFormPower: the first amount cards played each turn are played twice.
        // cardsPlayedThisTurn counts the queued duplicate as well, so subtracting
        // the duplicates recovers the game's cardsPlayedThisTurn.size() value.
        const bool echoFormActive = player.cardsPlayedThisTurn - player.echoFormCardsDoubled <= echoForm;
        if (echoFormActive) {
            ++player.echoFormCardsDoubled;
            queuePurgeCard(c, item.target);
        }
    }

    onUseNonAttackCardPowers(c.getType());

    onUseCardRelics();

    for (int i = 0; i < monsters.monsterCount; ++i) {
        const auto &m = monsters.arr[i];
        if (m.isTargetable() && m.hasStatus<MS::CURIOSITY>()) {
            addToBot(Actions::BuffEnemy<MS::STRENGTH>(i, m.getStatus<MS::CURIOSITY>()));
        }
    }
}

// UseCardAction calls the player's onUseCard hooks in power-list order, before Pain and
// onAfterCardPlayed (Thousand Cuts); Hex's Dazed spot and Storm's Lightning both roll cardRandomRng.
void BattleContext::onUseNonAttackCardPowers(CardType type) {
    auto &p = player;
    for (const auto &power : p.powerOrder) {
        switch (power.status) {
            case PS::HEX:
                addToBot( Actions::MakeTempCardInDrawPile(CardInstance(CardId::DAZED), 1, true) );
                break;
            case PS::STORM:
                if (type == CardType::POWER) {
                    for (int i = 0; i < p.getStatus<PS::STORM>(); ++i) {
                        addToBot(Actions::ChannelOrb(Orb::LIGHTNING));
                    }
                }
                break;
            case PS::HEATSINKS:
                if (type == CardType::POWER) {
                    addToTop(Actions::DrawCards(p.getStatus<PS::HEATSINKS>())); // HeatsinkPower uses addToTop
                }
                break;
            case PS::PANACHE:
                if (--p.panacheCounter == 0) {
                    p.panacheCounter = 5;
                    addToBot( Actions::DamageAllEnemy(p.getStatus<PS::PANACHE>()) );
                }
                break;
            default:
                break;
        }
    }
}

void BattleContext::onUseCardRelics() {
    auto &p = player;
    const auto &item = curCardQueueItem;
    const auto &c = item.card;
    const auto type = c.getType();
    const bool attack = type == CardType::ATTACK;
    const bool skill = type == CardType::SKILL;
    const bool power = type == CardType::POWER;

    // UseCardAction dispatches relic callbacks in acquisition order. Queueing
    // draws before/after Orange Pellets changes card costs and RNG consumption.
    for (const auto relic : p.cardUseRelics) {
        switch (relic) {
            case R::INK_BOTTLE:
                if (++p.inkBottleCounter == 10) {
                    p.inkBottleCounter = 0;
                    addToBot(Actions::DrawCards(1));
                }
                break;
            case R::ORANGE_PELLETS:
                if (attack || skill || power) {
                    p.orangePelletsCardTypesPlayed.set(static_cast<int>(type), true);
                    if (p.orangePelletsCardTypesPlayed.all()) {
                        p.orangePelletsCardTypesPlayed.reset();
                        addToBot(Actions::RemovePlayerDebuffs());
                    }
                }
                break;
            case R::KUNAI:
                if (attack && p.attacksPlayedThisTurn % 3 == 0)
                    addToBot(Actions::BuffPlayer<PS::DEXTERITY>(1));
                break;
            case R::ORNAMENTAL_FAN:
                if (attack && p.attacksPlayedThisTurn % 3 == 0)
                    addToBot(Actions::GainBlock(4));
                break;
            case R::SHURIKEN:
                if (attack && p.attacksPlayedThisTurn % 3 == 0)
                    addToBot(Actions::BuffPlayer<PS::STRENGTH>(1));
                break;
            case R::NECRONOMICON:
                // Autoplay skips energy payment but does not set freeToPlayOnce.
                // The original X-cost branch checks energyOnUse independently.
                if (attack && !p.haveUsedNecronomiconThisTurn &&
                    ((c.costForTurn >= 2 && !c.freeToPlayOnce) ||
                     (c.isXCost() && item.energyOnUse >= 2))) {
                    queuePurgeCard(c, item.target);
                    p.haveUsedNecronomiconThisTurn = true;
                }
                break;
            case R::PEN_NIB:
                if (attack) {
                    // Keep the original 0..9 counter in both native starts and
                    // imported battles; 9 doubles the next attack, then wraps.
                    if (++p.penNibCounter == 10) p.penNibCounter = 0;
                    else if (p.penNibCounter == 9) addToBot(Actions::BuffPlayer<PS::PEN_NIB>(1));
                }
                break;
            case R::DUALITY:
                if (attack) addToBot(Actions::DualityAction());
                break;
            case R::NUNCHAKU:
                if (attack && ++p.nunchakuCounter >= 10) {
                    addToBot(Actions::GainEnergy(1));
                    p.nunchakuCounter = 0;
                }
                break;
            case R::LETTER_OPENER:
                if (skill && p.skillsPlayedThisTurn % 3 == 0)
                    addToBot(Actions::DamageAllEnemy(5));
                break;
            case R::BIRD_FACED_URN:
                if (power) addToTop(Actions::HealPlayer(2));
                break;
            case R::MUMMIFIED_HAND:
                if (power) mummifiedHandOnUsePower();
                break;
            default:
                break;
        }
    }
}

void BattleContext::onUseStatusOrCurseCard() {
    auto &item = curCardQueueItem;
    auto &c = item.card;
    auto &p = player;

    if (p.hasStatus<PS::AFTER_IMAGE>()) {
        addToBot(Actions::GainBlock(p.getStatus<PS::AFTER_IMAGE>()));
    }

    if (!item.purgeOnUse && p.hasStatus<PS::DUPLICATION>()) {
        queuePurgeCard(c, item.target);
        p.decrementStatus<PS::DUPLICATION>();
    }

    const auto echoForm = p.getStatus<PS::ECHO_FORM>();
    if (!item.purgeOnUse && echoForm) {
        // EchoFormPower: the first amount cards played each turn are played twice.
        // cardsPlayedThisTurn counts the queued duplicate as well, so subtracting
        // the duplicates recovers the game's cardsPlayedThisTurn.size() value.
        const bool echoFormActive = player.cardsPlayedThisTurn - player.echoFormCardsDoubled <= echoForm;
        if (echoFormActive) {
            ++player.echoFormCardsDoubled;
            queuePurgeCard(c, item.target);
        }
    }

    onUseNonAttackCardPowers(c.getType());

    if (c.getType() == CardType::CURSE) {
        if (p.hasRelic<R::BLUE_CANDLE>()) {
            addToBot( Actions::PlayerLoseHp(1, true) );
            item.exhaustOnUse = true;
            c.exhaust = true; // BlueCandle.onUseCard sets card.exhaust like Medical Kit
        }

    } else if (c.getType() == CardType::STATUS) {
        if (p.hasRelic<R::MEDICAL_KIT>()) {
            item.exhaustOnUse = true;
            c.exhaust = true; // MedicalKit.onUseCard: card.exhaust = true stays on a copy Strange Spoon saves
        }
    }

    onUseCardRelics();

}

void BattleContext::onAfterUseCard() {
    auto &item = curCardQueueItem;
    auto &c = item.card;

    if (item.triggerOnUse) {
        auto &m = monsters.arr[0];
        if (m.hasStatus<MS::TIME_WARP>()) {
            auto timeWarp = m.getStatus<MS::TIME_WARP>();
            if (timeWarp == 11) {
                m.setStatus<MS::TIME_WARP>(0);
                m.buff<MS::STRENGTH>(2);
                callEndTurnEarlySequence();

            } else {
                m.setStatus<MS::TIME_WARP>(timeWarp + 1);
                ++timeWarp;
            }
        }
        if (m.hasStatus<MS::SLOW>()) {
            m.buff<MS::SLOW>(1);
        }
        if (m.hasStatus<MS::BEAT_OF_DEATH>()) {
            addToBot( Actions::DamagePlayer(m.getStatus<MS::BEAT_OF_DEATH>()) );
        }
    }

    // Cards that rewrite themselves once played, which the game does inside
    // use(): ReduceCostAction / ModifyBlockAction / IncreaseMiscAction all take
    // the uuid and walk GetAllInBattleInstances, so every copy of the card is
    // raised, including the purgeOnUse copies Echo Form, Duplication, Burst and
    // Amplify queued. Those run use() again, so this branch has to run for them
    // too; Steam Barrier's own bump lives in DefectCards.cpp for the same reason.
    bool rebound = false;
    c.freeToPlayOnce = false;
    // These rewrites live in use(), which a card the queue could not play never runs.
    if (!item.triggerOnUse) {
    } else if (c.getId() == CardId::STREAMLINE) {
        c.updateCost(-1);
        if (item.purgeOnUse) {
            // The original is filed by now (discard, exhaust, Rebound's draw pile or hand),
            // and GetAllInBattleInstances finds it there.
            const auto lower = [&](CardInstance &x) { if (x.uniqueId == c.uniqueId) x.updateCost(-1); };
            for (int i = 0; i < cards.cardsInHand; ++i) lower(cards.hand[i]);
            for (auto &x : cards.drawPile) lower(x);
            for (auto &x : cards.discardPile) lower(x);
            for (auto &x : cards.exhaustPile) lower(x);
        }
    } else if (c.getId() == CardId::STEAM_BARRIER) {
        // Bumped in DefectCards.cpp, where use() reads it.
    } else if (c.getId() == CardId::GENETIC_ALGORITHM) {
        // GeneticAlgorithm.java: IncreaseMiscAction(uuid, misc, magicNumber).
        const std::int16_t growth = static_cast<std::int16_t>(c.isUpgraded() ? 3 : 2);
        if (item.purgeOnUse) {
            cards.findAndUpgradeSpecialData(c.uniqueId, growth);
        }
        // Copies still queued wait in limbo, which GetAllInBattleInstances also walks: the original's
        // growth reaches Echo Form's copy before it plays (F18/F22: the game's copy blocked 2 more).
        for (int i = 0; i < cardQueue.size; ++i) {
            auto &pending = cardQueue.arr[(cardQueue.frontIdx + i) % CardQueue::capacity];
            if (!pending.isEndTurn && pending.card.uniqueId == c.uniqueId) {
                pending.card.specialData = static_cast<std::int16_t>(pending.card.specialData + growth);
            }
        }
        c.specialData = static_cast<std::int16_t>(c.specialData + growth);
    }

    // ReboundPower.onAfterUseCard: UseCardAction.update notifies it before checking
    // purgeOnUse, so Echo Form's copy and Powers count too. The first call clears
    // justEvoked; later ones top a non-Power card and ReducePowerAction(1).
    if (item.triggerOnUse && player.hasStatus<PS::REBOUND>()) {
        if (player.reboundJustEvoked) {
            player.reboundJustEvoked = false;
        } else {
            rebound = c.getType() != CardType::POWER;
            const int left = player.getStatus<PS::REBOUND>() - 1;
            if (left > 0) player.setStatusValueNoChecks<PS::REBOUND>(left);
            else player.setHasStatus<PS::REBOUND>(false);
        }
    }

    // UseCardAction drops a purgeOnUse card instead of moving it to a pile. Its
    // self-rewrite above still applies, because the game runs it in use().
    if (item.purgeOnUse) {
        return;
    }

    if (c.getType() == CardType::POWER) {
        // ForceField.java: every Power played this combat lowers its cost by 1 in
        // whatever pile it is sitting in.
        auto lowerForceField = [](CardInstance &fc) {
            if (fc.getId() == CardId::FORCE_FIELD) {
                fc.updateCost(-1);
            }
        };
        for (int i = 0; i < cards.cardsInHand; ++i) lowerForceField(cards.hand[i]);
        for (auto &fc : cards.drawPile) lowerForceField(fc);
        for (auto &fc : cards.discardPile) lowerForceField(fc);
        c.id = CardId::INVALID;
        return;
    }

    bool spoonProc = false;
    if (item.exhaustOnUse && player.hasRelic<R::STRANGE_SPOON>()) {
        spoonProc = cardRandomRng.randomBoolean();
    }

    if (item.exhaustOnUse && !spoonProc) {
        triggerAndMoveToExhaustPile(c);

    } else {
        // targetCard.exhaustOnUseOnce = false;
        // targetCard.dontTriggerOnUseCard = false;
        // this.addToBot(new HandCheckAction());

        if (rebound) { // these methods all call resetCardBeforeMoving but it looks unnecessary
            cards.moveToDrawPileTop(c);

        } else if (c.id == CardId::TANTRUM) {
            cards.shuffleIntoDrawPile(cardRandomRng, c);

        } else {
            cards.moveToDiscardPile(c);
            onCardDrawOrDiscard(); // Java CardGroup.moveToDiscardPile, after moving the used card
        }
    }
    // TODO these must be done in the cards method itself
    // todo make Accuracy part of calculateBaseDamage

    // this.targetCard.exhaustOnUseOnce = false;
    //            this.targetCard.dontTriggerOnUseCard = false;
    //            this.addToBot(new HandCheckAction());
}

// **********************

void BattleContext::endTurn() {
#ifdef sts_assert
    assert(!endTurnQueued);
#endif //sts_assert
    // todo probably dont need a card queue item for this
    energyWasted += player.energy;
    cardQueue.pushBack(CardQueueItem::endTurnItem());
    endTurnQueued = true;
}

void BattleContext::callEndOfTurnActions() {

    // ********************* Player Relics OnPlayerEndTurn *********************

    if (player.hasRelic<R::FROZEN_CORE>()) {
        if (player.hasEmptyOrb()) {
            player.channelOrb(Orb::FROST);
        }
    }

    if (player.hasRelic<R::ORICHALCUM>()) {
        if (player.block <= 0) {
            addToTop(Actions::GainBlock(6));
        }
    }

    // Bottom-queued relic actions keep Java relic order: a Codex pick before or after Stone Calendar's damage.
    for (const auto relic : player.endTurnBotRelics) {
        if (relic == R::CLOAK_CLASP) {
            // CloakClasp.onPlayerEndTurn queues the block only when the hand is not empty.
            if (cards.cardsInHand > 0) {
                addToBot( Actions::GainBlock(cards.cardsInHand) );
            }
        } else if (relic == R::NILRYS_CODEX) {
            addToBot(Actions::CodexAction());
        } else if (relic == R::STONE_CALENDAR && turn == 6) {
            addToBot(Actions::DamageAllEnemy(52));
        }
    }

    // ********************* Player Powers AtEndOfTurnPreEndTurnCards *********************

    if (player.hasStatus<PS::METALLICIZE>()) {
        addToBot( Actions::GainBlock( player.getStatus<PS::METALLICIZE>()) );
    }

    if (player.hasStatus<PS::PLATED_ARMOR>()) {
        addToBot( Actions::GainBlock(player.getStatus<PS::PLATED_ARMOR>()) );
    }

    if (player.hasStatus<PS::LIKE_WATER>() && player.stance == Stance::CALM) {
        addToBot( Actions::GainBlock(player.getStatus<PS::LIKE_WATER>()) );
    }

    if (player.orbSlots) {
        addToBot(Actions::TriggerEndOfTurnOrbsAction());
    }

    // todo for cards in hand call triggerOnEndOfTurnForPlayingCard

    for (int i = 0; i < cards.cardsInHand; ++i) {

        const auto &c = cards.hand[i];

        switch (c.id) {
            case CardId::BURN:
            case CardId::DECAY:
            case CardId::DOUBT:
            case CardId::SHAME:
            case CardId::REGRET: {
                CardQueueItem item;
                item.triggerOnUse = false;
                item.regretCardCount = cards.cardsInHand;
                item.card = c;
                addToBotCard(item);
                break;
            }
            default:
                break;
        }
    }

    // todo stance onEndOfTurn
}

void BattleContext::onTurnEnding() {
    // AbstractRoom endTurn()

    // ********************* Player Powers atEndOfTurn *********************
    player.applyEndOfTurnPowers(*this);
    addToBot(Actions::ClearCardQueue());
    addToBot(Actions::DiscardAtEndOfTurn());

    // todo reset card attributes here in draw, discard and hand
    cards.resetAttributesAtEndOfTurn();

    addToBot(Actions::UnnamedEndOfTurnAction());
}

void BattleContext::callEndTurnEarlySequence() {
    while (!cardQueue.isEmpty()) {
        auto item = cardQueue.popFront();
        if (item.autoplay && !item.purgeOnUse) {
            addToBot( Actions::TimeEaterPlayCardQueueItem(item) );
        }
    }
    endTurnAfterVictory = outcome == Outcome::PLAYER_VICTORY;
    addToTopCard(CardQueueItem::endTurnItem());
    endTurnQueued = true;
}

void BattleContext::applyEndOfRoundPowers() {
    for (int i = 0; i < monsters.monsterCount; i++) {
        auto &m = monsters.arr[i];
        if (m.isDying() || m.isEscaping()) {
            continue;
        }
        m.applyEndOfTurnTriggers(*this);
    }

    player.applyAtEndOfRoundPowers();

    for (int i = 0; i < monsters.monsterCount; i++) {
        auto &m = monsters.arr[i];
        if (m.isDying() || m.isEscaping()) {
            continue;
        }
        m.applyEndOfRoundPowers(*this);
    }
}

void BattleContext::afterMonsterTurns() {
    // ********* Enemy powers atEndOfRound *********
    const bool roundEnded = !skipMonsterTurn;
    if (roundEnded) {
        applyEndOfRoundPowers();
    }

    ++turn;
    if (skipMonsterTurn) ++skippedMonsterTurns;
    skipMonsterTurn = false;
    turnHasEnded = false;

    // player stance atStartOfTurn
    if (player.stance == Stance::DIVINITY) {
        addToBot(Actions::ChangeStance(Stance::NEUTRAL));
    }

    player.applyStartOfTurnRelics(*this);

    // player applyStartOfTurnPreDrawCards() // no cards implement this
    // player.applyStartOfTurnCards() // only Eviscerate implements this

    player.applyStartOfTurnPowers(*(this));

    // player.applyStartOfTurnOrbs()
    //for each orb : OnStartOfTurn
    //if have relic cables: apply orb[0].OnStartOfTurn again
    if (player.cc == CharacterClass::DEFECT) { // Ironclad queues nothing here, as before.
        addToBot(Actions::TriggerStartOfTurnOrbsAction());
    }

    if (player.hasStatus<PS::BARRICADE>()) {

    } else if (player.hasStatus<PS::BLUR>()) {
        player.decrementStatus<PS::BLUR>();

    } else if (player.hasRelic<R::CALIPERS>()) {
        player.block = std::max(0, player.block-15);

    } else {
        player.block = 0;
    }

    if (isBattleOver) {
        return;
    }

    // DrawCardAction's constructor (endTurnDraw) builds the PlayerTurnEffect, whose constructor recharges the energy and
    // runs the onEnergyRecharge powers (Collect's Miracle) before the draw is queued, so what they queue comes first.
    player.rechargeEnergy(*this);
    addToBot(Actions::DrawCards(player.cardDrawPerTurn));

    // DrawReductionPower.atEndOfRound only runs when the monster turn was not skipped (Vault), and its
    // ReducePowerAction resolves after this draw's amount is fixed (DrawCardAction takes gameHandSize when queued).
    if (roundEnded && player.hasStatus<PS::DRAW_REDUCTION>()) {
        if (player.wasJustApplied<PS::DRAW_REDUCTION>()) {
            player.setJustApplied<PS::DRAW_REDUCTION>(false);
        } else {
            player.removeStatus<PS::DRAW_REDUCTION>();
            ++player.cardDrawPerTurn;
        }
    }

    player.applyStartOfTurnPostDrawRelics(*this);
    player.applyStartOfTurnPostDrawPowers(*this);

    // this has to be here because some relics check this info.
    player.cardsPlayedThisTurn = 0;
    player.attacksPlayedThisTurn = 0;
    player.skillsPlayedThisTurn = 0;
    player.cardsDiscardedThisTurn = 0;
}

void BattleContext::obtainPotion(Potion p) {
    if (potionCount == potionCapacity || player.hasRelic<R::SOZU>()) {
        return; // no empty potion slots
    }

    for (int i = 0; i < potionCapacity; ++i) {
        if (potions[i] == Potion::EMPTY_POTION_SLOT) {
            ++potionCount;
            potions[i] = p;
            return;
        }
    }

//  todo prevent this, do nothing for now
//    assert(false); // unreachable
}

bool BattleContext::potionHasBark(int idx) const {
    return player.hasRelic<R::SACRED_BARK>() != static_cast<bool>((potionBarkFlip >> idx) & 1u);
}

void BattleContext::discardPotion(int idx) {
    potions[idx] = Potion::EMPTY_POTION_SLOT;
    potionBarkFlip &= static_cast<std::uint8_t>(~(1u << idx));
    --potionCount;
}

void BattleContext::drinkPotion(int idx, int target) {
    const bool hasBark = potionHasBark(idx);
    const Potion p = potions[idx];
    // PotionPopUp turns the player toward a targeted potion's monster while
    // Surrounded, exactly like a targeted card; Back Attack follows the facing.
    if (potionRequiresTarget(p) && player.hasStatus<PS::SURROUNDED>()) {
        player.lastTargetedMonster = target;
    }
    discardPotion(idx);

    // todo - dont need to add to bot because always will have nothing in actionQueue?

    switch (p) {
        case Potion::AMBROSIA:
            addToBot(Actions::ChangeStance(Stance::DIVINITY));
            break;

        case Potion::ANCIENT_POTION:
            addToBot(Actions::BuffPlayer<PS::ARTIFACT>(hasBark ? 2 : 1));
            break;

        case Potion::ATTACK_POTION:
            addToBot(Actions::DiscoveryAction(CardType::ATTACK, hasBark ? 2 : 1));
            break;

        case Potion::BLESSING_OF_THE_FORGE:
            addToBot(Actions::UpgradeAllCardsInHand());
            break;

        case Potion::BLOCK_POTION:
            addToBot(Actions::GainBlock(hasBark ? 24 : 12));
            break;


        case Potion::BLOOD_POTION: {
            int healAmt = static_cast<int>((static_cast<float>(player.maxHp * (hasBark ? 40 : 20)) / 100.0f));
            addToBot(Actions::HealPlayer(healAmt));
            break;
        }

        case Potion::BOTTLED_MIRACLE:
            addToBot(Actions::MakeTempCardInHand(CardId::MIRACLE, false, hasBark ? 4 : 2));
            break;

        case Potion::COLORLESS_POTION:
            addToBot( Actions::DiscoveryAction(CardType::STATUS, hasBark ? 2 : 1) ); // status card type is being used to indicate colorless
            break;

        case Potion::CULTIST_POTION:
            addToBot(Actions::BuffPlayer<PS::RITUAL>(hasBark ? 2 : 1));
            break;

        case Potion::CUNNING_POTION:
            addToBot(Actions::MakeTempCardInHand(CardId::SHIV, true, hasBark ? 6 : 3));
            break;

        case Potion::DEXTERITY_POTION:
            addToBot(Actions::BuffPlayer<PS::DEXTERITY>(hasBark ? 4 : 2));
            break;

        case Potion::DISTILLED_CHAOS: {
            const auto cardsToPlay = hasBark ? 6 : 3;
            for (int i = 0; i < cardsToPlay; ++i) {
                addToBot( Actions::PlayTopCard(monsters.getRandomMonsterIdx(cardRandomRng), false) );
            }
            break;
        }

        case Potion::DUPLICATION_POTION:
            addToBot(Actions::BuffPlayer<PS::DUPLICATION>(hasBark ? 2 : 1));
            break;

        case Potion::ELIXIR_POTION:
            addToBot( Actions::ExhaustMany(10) );
            break;

        case Potion::ENERGY_POTION:
            addToBot(Actions::GainEnergy(hasBark ? 4 : 2));
            break;

        case Potion::ENTROPIC_BREW: {
            for (int i = 0; i < potionCapacity; ++i) {
                Potion randomPotion = returnRandomPotion(potionRng, player.cc, true);
                obtainPotion(randomPotion);
            }
            break;
        }

        case Potion::ESSENCE_OF_DARKNESS:
            addToBot( Actions::EssenceOfDarkness(hasBark ? 2 : 1) );
            break;

        case Potion::ESSENCE_OF_STEEL:
            addToBot( Actions::BuffPlayer<PS::PLATED_ARMOR>(hasBark ? 8 : 4) );
            break;

        case Potion::EXPLOSIVE_POTION: {
            const auto damage = hasBark ? 20 : 10;
            addToBot( Actions::DamageAllEnemy(damage) ); // todo does not having player be owner here matter?
            break;
        }

        case Potion::FEAR_POTION:
            addToBot( Actions::DebuffEnemy<MS::VULNERABLE>(target, hasBark ? 6 : 3, false) );
            break;

        case Potion::FIRE_POTION:
            addToBot( Actions::DamageEnemy(target, hasBark ? 40 : 20) );
            break;

        case Potion::FLEX_POTION:
            addToBot( Actions::BuffPlayer<PS::STRENGTH>(hasBark ? 10 : 5) );
            addToBot( Actions::DebuffPlayer<PS::LOSE_STRENGTH>(hasBark ? 10 : 5) );
            break;

        case Potion::FOCUS_POTION:
            addToBot(Actions::BuffPlayer<PS::FOCUS>(hasBark ? 4 : 2));
            break;

        case Potion::FRUIT_JUICE:
            player.increaseMaxHp(*this, hasBark ? 10 : 5);
            break;

        case Potion::GAMBLERS_BREW:
            addToBot( Actions::GambleAction() );
            break;

        case Potion::GHOST_IN_A_JAR:
            addToBot(Actions::BuffPlayer<PS::INTANGIBLE>(hasBark ? 2 : 1));
            break;

        case Potion::HEART_OF_IRON:
            addToBot(Actions::BuffPlayer<PS::METALLICIZE>(hasBark ? 12 : 6));
            break;

        case Potion::LIQUID_BRONZE:
            addToBot(Actions::BuffPlayer<PS::THORNS>(hasBark ? 6 : 3));
            break;

        case Potion::LIQUID_MEMORIES:
            addToBot( Actions::BetterDiscardPileToHandAction(hasBark ? 2 : 1, CardSelectTask::LIQUID_MEMORIES_POTION) );
            break;

        case Potion::POISON_POTION:
            addToBot( Actions::DebuffEnemy<MS::POISON>(target, hasBark ? 12 : 6) );
            break;

        case Potion::POTION_OF_CAPACITY:
            addToBot( Actions::IncreaseOrbSlots(hasBark ? 4 : 2) );
            break;

        case Potion::POWER_POTION:
            haveUsedDiscoveryAction = true;
            addToBot( Actions::DiscoveryAction(CardType::POWER, hasBark ? 2 : 1) );
            break;

        case Potion::REGEN_POTION:
            addToBot(Actions::BuffPlayer<PS::REGEN>(hasBark ? 10 : 5));
            break;

        case Potion::SKILL_POTION:
            addToBot(Actions::DiscoveryAction(CardType::SKILL, hasBark ? 2 : 1));
            break;

        case Potion::SMOKE_BOMB:
            isBattleOver = true;
            outcome = Outcome::PLAYER_ESCAPE;
            break;

        case Potion::SNECKO_OIL:
            addToBot(Actions::DrawCards(hasBark ? 10 : 5));
            addToBot(Actions::RandomizeHandCost());
            break;

        case Potion::SPEED_POTION:
            addToBot(Actions::BuffPlayer<PS::DEXTERITY>(hasBark ? 10 : 5));
            addToBot(Actions::DebuffPlayer<PS::LOSE_DEXTERITY>(hasBark ? 10 : 5));
            break;

        case Potion::STANCE_POTION:
            addToBot(Actions::ChooseOneAction(0)); // StancePotion.use: ChooseOneAction(ChooseWrath, ChooseCalm)
            break;

        case Potion::STRENGTH_POTION:
            addToBot(Actions::BuffPlayer<PS::STRENGTH>(hasBark ? 4 : 2));
            break;

        case Potion::SWIFT_POTION:
            addToBot(Actions::DrawCards(hasBark ? 6 : 3));
            break;

        case Potion::WEAK_POTION:
            addToBot(Actions::DebuffEnemy<MS::WEAK>(target, hasBark ? 6 : 3, false));
            break;

        case Potion::INVALID:
        case Potion::EMPTY_POTION_SLOT:
        case Potion::FAIRY_POTION:
        default:
            std::cerr << seed << "invalid drink potion: " << static_cast<int>(p) << std::endl;
            assert(false);
            break;
    }

    // PotionPopUp invokes relic onUsePotion callbacks after the potion effect.
    // Toy Ornithopter adds a separate 5 HP heal action in that callback.
    if (player.hasRelic<R::TOY_ORNITHOPTER>()) {
        addToBot(Actions::HealPlayer(5));
    }

}

void BattleContext::drawCards(int count) {
    if (count <= 0 ||
        player.hasStatus<PS::NO_DRAW>() ||
         cards.drawPile.size() + cards.discardPile.size() == 0 ||
         cards.cardsInHand == 10 ) {
        return;
    }

    int amountToDraw = std::min(10-cards.cardsInHand, count);

    if (cards.drawPile.size() < amountToDraw) {
        const auto temp = amountToDraw-static_cast<int>(cards.drawPile.size());
        addToTop( Actions::DrawCards(temp) );
        onShuffle();
        addToTop( Actions::EmptyDeckShuffle() );

        if (!cards.drawPile.empty()) {
            drawCards(static_cast<int>(cards.drawPile.size())); // the game adds this to top
        }
        return;
    }

    cardsDrawn += amountToDraw; // statistic for monte carlo search
    cards.draw(*this, amountToDraw);
}

void BattleContext::discardAtEndOfTurn() {
    if (endTurnShuffle.mode == EndTurnShuffleMode::JAVA_SHARED && !endTurnShuffle.sharedRngInitialized)
        throw std::runtime_error("shared Java end-turn shuffle requires observed RNG state");
    int retainCount = 0;
    for (int i = 0; i < cards.cardsInHand; ++i) {
        auto c = cards.hand[i];
        if (c.hasSelfRetain() || c.retain) {
            cards.limbo[retainCount++] = c;
        }
    }
    if (retainCount > 0) {
        addToTop(Actions::RestoreRetainedCards(retainCount));

        int placeIdx = 0;
        for (int i = 0; i < cards.cardsInHand; ++i) {
            auto c = cards.hand[i];
            if (c.hasSelfRetain() || c.retain) {
                continue;
            } else {
                cards.hand[placeIdx++] = cards.hand[i];
            }
        }
        cards.cardsInHand -= retainCount;
    }

    if (!player.hasRelic<R::RUNIC_PYRAMID>() && !player.hasStatus<PS::EQUILIBRIUM>()) {
        addToTop(Actions::DiscardAtEndOfTurnHelper());
    }

    // The Java action shuffles a copy of every non-retained card, not just
    // Ethereal cards. The hand itself keeps its order for ordinary discards.
    std::array<int, CardManager::MAX_HAND_SIZE> order{};
    for (int i = 0; i < cards.cardsInHand; ++i) order[i] = i;
    if (endTurnShuffle.mode == EndTurnShuffleMode::BASEMOD_SEEDED) {
        java::Collections::shuffle(order.begin(), order.begin() + cards.cardsInHand,
                java::Random(seed + static_cast<std::uint64_t>(floorNum) * 55ULL + turn + 1));
    } else {
        java::Collections::shuffleWithState(order.begin(), order.begin() + cards.cardsInHand,
                endTurnShuffle.sharedRng);
    }
    for (int j = 0; j < cards.cardsInHand; ++j) {
        const int i = order[j];
        const auto &c = cards.hand[i];
        if (c.id == CardId::ENTRENCH || c.id == CardId::GHOSTLY_ARMOR) {
            // These two Java cards override the generic Ethereal callback.
            // Inspect the executing branch's current hand when the action runs.
            addToTop(Action{[](BattleContext &ctx) {
                for (int idx = 0; idx < ctx.cards.cardsInHand; ++idx) {
                    const auto &card = ctx.cards.hand[idx];
                    if (card.isEthereal())
                        ctx.addToTop(Actions::ExhaustSpecificCardInHand(idx, card.uniqueId));
                }
            }});
        } else if (c.isEthereal()) {
            addToTop(Actions::ExhaustSpecificCardInHand(i, c.uniqueId)); // c.triggerOnEndOfPlayerTurn
        }
    }

}

void BattleContext::discardAtEndOfTurnHelper() {
    if (outcome != Outcome::UNDECIDED) {
        return;
    }

    int temp = cards.cardsInHand;
    for (int i = temp-1; i >= 0; --i) {
        cards.notifyRemoveFromHand(cards.hand[i]);
        cards.moveToDiscardPile(cards.hand[i]);
        ++player.cardsDiscardedThisTurn;
        cards.cardsInHand = i;
        onCardDrawOrDiscard(); // CardGroup.moveToDiscardPile, after the card left the hand
    }
}

// Java AbstractPlayer.onCardDrawOrDiscard: with Corruption, every hand skill
// whose turn cost is nonzero gets modifyCostForCombat(-9). Mid-turn this is a
// no-op, but the end-of-turn reset restores Snecko-randomized costs, so the
// next exhaust/discard/draw makes those skills permanently free.
void BattleContext::onCardDrawOrDiscard() {
    if (!player.hasStatus<PS::CORRUPTION>()) return;
    for (int i = 0; i < cards.cardsInHand; ++i) {
        auto &c = cards.hand[i];
        if (c.getType() == CardType::SKILL && c.costForTurn != 0 && (c.costForTurn > 0 || c.cost >= 0))
            c.cost = c.costForTurn = 0;
    }
}

void BattleContext::playTopCardInDrawPile(int monsterTargetIdx, bool exhausts) {
    if (cards.drawPile.empty()) {
        if (!cards.discardPile.empty()) {
            addToTop( Actions::PlayTopCard(monsterTargetIdx, exhausts) );
            onShuffle();
            addToTop( Actions::EmptyDeckShuffle() );
        }
        return;
    }

    CardQueueItem item(cards.popFromDrawPile(), monsterTargetIdx, player.energy);
    item.playTopDrawSize = static_cast<int>(cards.drawPile.size()); // Java PlayTopCardAction: card.applyPowers() here
    item.exhaustOnUse = exhausts;
    item.autoplay = true;
    item.freeToPlay = true; // todo remove the autoplay boolean? added this instead
    addToBotCard(item);
}

void BattleContext::moveToHandHelper(CardInstance c) {
    if (cards.cardsInHand < 10) {
        cards.moveToHand(c);
    } else {
        cards.moveToDiscardPile(c);
    }
}

void BattleContext::exhaustSpecificCardInHand(int idx, std::int16_t uniqueId) {

    int foundIdx = -1;

    if (idx >= 0 && idx < cards.cardsInHand && cards.hand[idx].uniqueId == uniqueId) {
        foundIdx = idx;
    } else {
        for (int i = 0; i < cards.cardsInHand; ++i) {
            if (cards.hand[i].uniqueId == uniqueId) {
               foundIdx = i;
               break;
            }
        }
    }

    if (foundIdx == -1) {
        // An earlier ExhaustAllEtherealAction may already have removed it.
        return;
    }

    cards.notifyRemoveFromHand(cards.hand[foundIdx]);
    triggerAndMoveToExhaustPile(cards.hand[foundIdx]);
    // ExhaustSpecificCardAction clears the target's one-use free flag after
    // its onExhaust hooks and movement, including after a bulk callback.
    cards.exhaustPile.back().freeToPlayOnce = false;
    --cards.cardsInHand;

    for (int i = foundIdx; i < cards.cardsInHand; ++i) {
        cards.hand[i] = cards.hand[i+1];
    } // todo fixed the cached variables in cardmanager
}

void BattleContext::restoreRetainedCards(int count) {
    for (int i = 0; i < count; ++i) {
        auto &c = cards.limbo[i];
        // check that c retained or self retained?
        watcherOnRetained(*this, c);
        c.retain = false;
        cards.hand[cards.cardsInHand++] = c;
    }
}

void BattleContext::exhaustTopCardInHand() {
    if (cards.cardsInHand <= 0) {
        std::cerr << "exhaustTopCardInHand: no cards in hand";
        return;
    }

    auto &c = cards.hand[--cards.cardsInHand];
    cards.notifyRemoveFromHand(c);
    triggerAndMoveToExhaustPile(c);
}

//void BattleContext::incrementDiscard() { // not for end of turn
//    player.cardsDiscardedThisTurn++;
//    if (!turnHasEnded) {
//        // todo
//    }
//
////    ++totalDiscardedThisTurn;
////    if (!AbstractDungeon.actionManager.turnHasEnded && !endOfTurn) {
////        AbstractDungeon.player.updateCardsOnDiscard();
////        Iterator var1 = AbstractDungeon.player.relics.iterator();
////
////        while(var1.hasNext()) {
////            AbstractRelic r = (AbstractRelic)var1.next();
////            r.onManualDiscard();
////        }
////    }
//}

void BattleContext::triggerOnEndOfTurnForPlayingCards() {
//
//    bool foundCurse;
//    do {
//        foundCurse = false;
//
//        for (int i = 0; i <= hand.size(); ++i) {
//            switch (hand[i].id) {
//                case CardId::DECAY:
//                    addToTop(Actions::DamagePlayer(2));
//                    foundCurse = true;
//                    break;
//
//                case CardId::DOUBT:
//                    addToTop( Actions::DebuffPlayer<PS::WEAK>(1) );
//                    foundCurse = true;
//                    break;
//
//                case CardId::SHAME:
//                    addToTop( Actions::DebuffPlayer<PS::FRAIL>(1) );
//                    foundCurse = true;
//                    break;
//
//                case CardId::REGRET:
//                    addToTop( Actions::PlayerLoseHp(hand.size(), true) );
//                    foundCurse = true;
//                    break;
//
//                case CardId::BURN:
//                    addToTop( Actions::DamagePlayer(hand[i].upgraded ? 4 : 2) );
//                    foundCurse = true;
//                    break;
//
//                default:
//                    break;
//            }
//
//            if (foundCurse) {
//                hand.removeCardAtIdx(i);
//            }
//
//        }
//
//    } while (foundCurse);

}

void BattleContext::triggerOnOtherCardPlayed(const CardInstance &usedCard) {
    int painCount = cards.handPainCount;
    if (usedCard.getId() == CardId::PAIN) {
        --painCount;
    }
    for (int i = 0; i < painCount; ++i) {
        addToTop(Actions::PlayerLoseHp(1, true));
    }

    const auto thousandCuts = player.getStatus<PS::THOUSAND_CUTS>();
    if (thousandCuts) {
        addToBot(Actions::DamageAllEnemy(thousandCuts));
    }
}

DamageMatrix BattleContext::calculateCardDamageMatrix(const CardInstance &card, int baseDamage) const {
    // AbstractPlayer.useCard captures multiDamage before on-use and Pain callbacks.
    DamageMatrix damage{};
    for (int i = 0; i < monsters.monsterCount; ++i) {
        if (!monsters.arr[i].isDeadOrEscaped()) {
            damage[i] = calculateCardDamage(card, i, baseDamage);
        }
    }
    return damage;
}

int BattleContext::calculateCardDamage(const CardInstance &card, int targetIdx, int baseDamage) const {

    auto damage = static_cast<float>(baseDamage);

    // ****** Player Relics AtDamageModify ******

    if (player.hasRelic<R::STRIKE_DUMMY>() && card.isStrikeCard()) {
        damage += 3;
    }

    // Java WristBlade.atDamageModify: costForTurn 0, or freeToPlayOnce on a non-X card.
    if (player.hasRelic<R::WRIST_BLADE>() && (card.costForTurn == 0 || (card.freeToPlayOnce && card.cost != -1))) {
        damage += 4;
    }


    // ****** Player Powers AtDamageGive ******

    // Java calculateCardDamage runs atDamageGive in player.powers order; RedSkull.addPower appends Strength
    // without Collections.sort, so it can follow Pen Nib / Double Damage (priority 6).
    const int strengthMultiplier = card.id == CardId::HEAVY_BLADE ? (card.isUpgraded() ? 5 : 3) : 1;
    for (const auto &power : player.powerOrder) {
        switch (power.status) {
            case PS::STRENGTH: damage += static_cast<float>(player.getStatus<PS::STRENGTH>()) * strengthMultiplier; break;
            case PS::VIGOR: damage += static_cast<float>(player.getStatus<PS::VIGOR>()); break;
            case PS::DOUBLE_DAMAGE:
            case PS::PEN_NIB: damage *= 2; break;
            default: break;
        }
    }

    if (player.hasStatus<PS::WEAK>()) {
        damage *= .75f;
    }

    // ****** Stance AtDamageGive ******

    if (player.stance == Stance::WRATH) {
        damage *= 2;
    } else if (player.stance == Stance::DIVINITY) {
        damage *= 3;
    }

    // ****** Enemy Powers AtDamageReceive ******
    const Monster &monster = monsters.arr[targetIdx];

    if (monster.hasStatus<MS::SLOW>()) {
        damage *= 1 + static_cast<float>(monster.getStatus<MS::SLOW>()) * 0.1f;
    }

    if (monster.hasStatus<MS::VULNERABLE>()) {
        if (player.hasRelic<R::PAPER_PHROG>()) {
            damage *= 1.75f;
        } else {
            damage *= 1.5f;
        }
    }


    // ****** Player Powers AtDamageGiveFinal ****** (none ?)
    // ****** Monster Powers AtDamageReceiveFinal ******

    if (monster.hasStatus<MS::FLIGHT>()) {
        damage *= .5;
    }

    if (monster.hasStatus<MS::INTANGIBLE>()) {
        damage = std::max(damage, 1.0f);
    }

    return std::max(0, static_cast<int>(damage));
}

int BattleContext::calculateCardBlock(int baseBlock) const {
    if (player.hasStatus<PS::NO_BLOCK>()) {
        return 0;
    }

    int block = baseBlock;
    if (player.hasStatus<PS::DEXTERITY>()) {
        block = std::max(0, block + player.getStatus<PS::DEXTERITY>());
    }

    if (player.hasStatus<PS::FRAIL>()) {
        return block * 3 / 4;
    }

    return block;
}

void BattleContext::queuePurgeCard(const CardInstance &c, int target) {
    CardQueueItem item;
    item.card = c;
    item.purgeOnUse = true;
    item.target = target;
    item.energyOnUse = curCardQueueItem.energyOnUse;
    item.stackDiscardSize = curCardQueueItem.stackDiscardSize;
    item.ignoreEnergyTotal = true;
    item.autoplay = true;
    item.freeToPlay = true;
    addPurgeCardToCardQueue(item);
}

void BattleContext::addPurgeCardToCardQueue(const CardQueueItem &item) {
    // The original queue still contains the current card at index 0 when it
    // inserts a duplicate at index 1. We have already popped the current card.
    cardQueue.pushFront(item);
}

void BattleContext::noOpRollMove() {
    aiRng.random(99);
}

void BattleContext::onManualDiscard(const CardInstance &c) {
    if (c.getId() == CardId::TACTICIAN) {
        // Tactician.triggerOnManualDiscard: addToTop(GainEnergyAction), not an immediate gain.
        addToTop( Actions::GainEnergy(c.isUpgraded() ? 2 : 1) );
    } else if (c.getId() == CardId::REFLEX) {
        addToBot( Actions::DrawCards(c.isUpgraded() ? 3 : 2) );
    }
    // GameActionManager.incrementDiscard(false): didDiscard on every hand, discard and draw card.
    // Eviscerate drops its turn cost by 1 (setCostForTurn clamps at 0).
    if (!turnHasEnded) {
        // GameActionManager.incrementDiscard walks the relics after the card's own hook. Tingsha's
        // random target is picked when its action runs, from cardRandomRng.
        if (player.hasRelic<R::TINGSHA>()) {
            addToBot(Actions::DamageRandomEnemy(3));
        }
        if (player.hasRelic<R::TOUGH_BANDAGES>()) {
            addToBot(Actions::GainBlock(3));
        }
        if (player.hasRelic<R::HOVERING_KITE>() && !player.hoveringKiteTriggered) {
            player.hoveringKiteTriggered = true;
            addToBot(Actions::GainEnergy(1));
        }
        const auto cheaper = [](CardInstance &x) {
            if (x.getId() == CardId::EVISCERATE) x.setCostForTurn(x.costForTurn - 1);
        };
        for (int i = 0; i < cards.cardsInHand; ++i) cheaper(cards.hand[i]);
        // The just-discarded card is already in the discard pile when didDiscard runs, but Java's
        // Soul.update (DISCARD_PILE landing) clearPowers resets its costForTurn to cost afterwards.
        for (auto &x : cards.discardPile) {
            if (x.uniqueId != c.uniqueId) cheaper(x);
        }
        for (auto &x : cards.drawPile) cheaper(x);
    }
}

void BattleContext::onShuffle() {
    if (player.hasRelic<R::THE_ABACUS>()) {
        addToBot( Actions::GainBlock(6) );
    }

    if (player.hasRelic<R::MELANGE>()) {
        addToBot(Actions::ScryAction(3));
    }

    if (player.hasRelic<R::SUNDIAL>()) {
        if (player.sundialCounter == 2) {
            player.sundialCounter = 0;
            addToBot( Actions::GainEnergy(2) );
        } else {
            ++player.sundialCounter;
        }
    }
}

void BattleContext::scry(int amount) {
    // ScryAction.update(): nothing happens once the monsters are all (basically) dead. Golden Eye adds 2
    // when the action is built. The onScry powers fire before the draw pile is looked at, so Nirvana pays
    // even for an empty draw pile; then an empty pile ends the action without running the discard
    // pile's triggerOnScry. Otherwise the grid shows the top cards (the card on top first) and the
    // player discards any subset. The grid cannot show more than the 10 cards a pick mask can address.
    if (monsters.areMonstersBasicallyDead()) {
        return;
    }
    if (player.hasRelic<R::GOLDEN_EYE>()) {
        amount += 2;
    }
    if (player.hasStatus<PS::NIRVANA>()) {
        addToBot(Actions::GainBlock(player.getStatus<PS::NIRVANA>()));
    }
    if (cards.drawPile.empty()) {
        return;
    }
    const int shown = std::min({amount, static_cast<int>(cards.drawPile.size()), 10});
    openSimpleCardSelectScreen(CardSelectTask::SCRY, shown);
    cardSelectInfo.canPickAnyNumber = true;
    cardSelectInfo.canPickZero = true;
}

void BattleContext::chooseScryCards(const fixed_list<int,10> &idxs) {
    // idxs count from the top of the draw pile. The game moves the picked cards to the discard pile in the
    // order they were clicked; the canonical order here is top first. Removing from the top down never
    // shifts a lower position, so every pick can be addressed against the original size.
    const int size = static_cast<int>(cards.drawPile.size());
    for (const int idx : idxs) {
        const CardInstance c = cards.drawPile[size - 1 - idx];
        cards.removeFromDrawPileAtIdx(size - 1 - idx);
        cards.moveToDiscardPile(c);
    }
    watcherOnScryResolved(*this);
}

void BattleContext::openChooseOne(int kind) {
    openSimpleCardSelectScreen(CardSelectTask::CHOOSE_ONE, 1);
    cardSelectInfo.data0 = kind;
    // Stance Potion offers ChooseWrath and ChooseCalm, which have no card ids; Wish offers its three result cards.
    cardSelectInfo.cards = kind == 0 ? std::array<CardId, 3>{CardId::INVALID, CardId::INVALID, CardId::INVALID}
        : std::array<CardId, 3>{CardId::BECOME_ALMIGHTY, CardId::FAME_AND_FORTUNE, CardId::LIVE_FOREVER};
}

void BattleContext::chooseOneOption(int idx) {
    const int kind = cardSelectInfo.data0;
    if (kind == 0) {
        // ChooseWrath / ChooseCalm.onChoseThisOption: addToBot(ChangeStanceAction).
        addToBot(Actions::ChangeStance(idx == 0 ? Stance::WRATH : Stance::CALM));
    } else {
        watcherChooseWishOption(*this, cardSelectInfo.cards[idx], kind == 2);
    }
}

void BattleContext::triggerAndMoveToExhaustPile(CardInstance c) {
    // player relics onExhaust
    // player powers onExhaust
    // (the card).triggerOnExhaust

    if (player.hasRelic<R::CHARONS_ASHES>()) {
        addToTop(Actions::DamageAllEnemy(3));
    }

    if (!monsters.areMonstersBasicallyDead() && player.hasRelic<R::DEAD_BRANCH>()) {
        CardId id = getTrulyRandomCardInCombat(cardRandomRng, player.cc);
        // Native Dead Branch makes the card before queued after-use HP loss.
        const CardInstance generated = createGeneratedCard(id);
        addToBot(Actions::MakeTempCardInHand(generated));
    }

    // Equal-priority powers trigger in acquisition order, as on the player.
    for (const auto &power : player.powerOrder) {
        switch (power.status) {
            case PS::DARK_EMBRACE:
                if (!monsters.areMonstersBasicallyDead()) {
                    addToBot(Actions::DrawCards(player.getStatus<PS::DARK_EMBRACE>()));
                }
                break;
            case PS::FEEL_NO_PAIN:
                addToBot(Actions::GainBlock(player.getStatus<PS::FEEL_NO_PAIN>()));
                break;
            default:
                break;
        }
    }

    if (c.getId() == CardId::NECRONOMICURSE) {
        addToBot(Actions::MakeTempCardInHand(CardId::NECRONOMICURSE));
    }

    if (c.getId() == CardId::SENTINEL) {
        player.gainEnergy(c.isUpgraded() ? 3 : 2); // the game adds to bot here
    }

    cards.moveToExhaustPile(c);
    onCardDrawOrDiscard(); // Java CardGroup.moveToExhaustPile, for every exhaust (also a used card under Corruption)
}

void BattleContext::mummifiedHandOnUsePower() {
    fixed_list<int,10> matchingIdxList;

    for (int i = 0; i < cards.cardsInHand; ++i) {
        const auto &c = cards.hand[i];
        bool canPick = c.cost > 0 && c.costForTurn > 0 && !c.freeToPlayOnce;
        if (canPick) {
            matchingIdxList.push_back(i);
        }
    }

    if (matchingIdxList.empty()) {
        return;
    }

    for (int i = matchingIdxList.size()-1; i >= 0; --i) {
        const auto uniqueId = cards.hand[matchingIdxList[i]].getUniqueId();
        if (uniqueId == curCardQueueItem.card.uniqueId || cardQueue.containsCardWithId(uniqueId)) {
            matchingIdxList.remove(i);
        }
    }

    if (matchingIdxList.empty()) {
        return;
    }

    const int selectedListIdx = cardRandomRng.random(0,matchingIdxList.size()-1);
    const int selectedHandIdx = matchingIdxList[selectedListIdx];
    cards.hand[selectedHandIdx].setCostForTurn(0);
}

void BattleContext::openDiscoveryScreen(std::array<CardId, 3> discoveryCards, int copyCount) {
    inputState = InputState::CARD_SELECT;
    cardSelectInfo.cardSelectTask = CardSelectTask::DISCOVERY;
    cardSelectInfo.pickCount = 1;
    cardSelectInfo.canPickAnyNumber = false;
    cardSelectInfo.canPickZero = false;
    cardSelectInfo.cards = discoveryCards;
    cardSelectInfo.discovery_CopyCount() = copyCount;
    cardSelectInfo.discoveryZeroCost = true;
    cardSelectInfo.discoveryFrameRng = false;
}

void BattleContext::openSimpleCardSelectScreen(CardSelectTask task, int count) {
    cardSelectInfo.selectedIndices.clear();
    inputState = InputState::CARD_SELECT;
    cardSelectInfo.cardSelectTask = task;
    cardSelectInfo.pickCount = count;
    cardSelectInfo.canPickAnyNumber = false;
    cardSelectInfo.canPickZero = false;
}



void BattleContext::chooseArmamentsCard(int handIdx) {
    // todo cleaner solution

    fixed_list<CardInstance,10> validCards;
    fixed_list<CardInstance,10> invalidCards;
    for (int i = 0; i < cards.cardsInHand; ++i) {
        const auto &c = cards.hand[i];
        if (i == handIdx) {
            continue;
        }
        if (c.canUpgrade()) {
            validCards.push_back(c);
        } else {
            invalidCards.push_back(c);
        }
    }

    CardInstance cardToUpgrade = cards.hand[handIdx];
    cardToUpgrade.upgrade();

    int i = 0;
    for (auto c : validCards) {
        cards.hand[i++] = c;
    }
    cards.hand[i++] = cardToUpgrade;
    for (auto c : invalidCards) {
        cards.hand[i++] = c;
    }

}

CardInstance BattleContext::createGeneratedCard(CardId id, bool upgraded) const {
    CardInstance card(id, upgraded);
    if (id == CardId::BLOOD_FOR_BLOOD) card.updateCost(-player.timesDamagedThisCombat);
    if (id == CardId::FORCE_FIELD) card.updateCost(-player.powersPlayedThisCombat);
    return card;
}

void BattleContext::chooseCodexCard(CardId id) {
    CardInstance c = createGeneratedCard(id);
    // ShowCardAndAddToDrawPileEffect upgrades the card under MasterRealityPower.
    if (player.hasStatus<PS::MASTER_REALITY>() && !c.isUpgraded()) c.upgrade();
    c.uniqueId = static_cast<std::int16_t>(cards.nextUniqueCardId++);
    cards.notifyAddCardToCombat(c);
    cards.shuffleIntoDrawPile(cardRandomRng, c);
}

void BattleContext::chooseDualWieldCard(int handIdx) {

    // dual wield is so fucking buggy
    // if you dual wield a ritual dagger:
    // when there is no choice on which card to pick, the first one will change the card in the deck
    // when there **is** a choice on which card to pick, neither will change the card in the deck XDD

    const int copyCount = cardSelectInfo.dualWield_CopyCount();
    CardInstance dualWieldCard = cards.hand[handIdx];

    // todo cleaner solution

    fixed_list<CardInstance,10> validCards;
    fixed_list<CardInstance,10> invalidCards;
    for (int i = 0; i < cards.cardsInHand; ++i) {
        const auto &c = cards.hand[i];
        if (i == handIdx) {
            continue;
        }
        if (c.getType() == CardType::ATTACK || c.getType() == CardType::POWER) {
            validCards.push_back(c);
        } else {
            invalidCards.push_back(c);
        }
    }


    int i = 0;
    for (auto c : validCards) {
        cards.hand[i++] = c;
    }
    for (auto c : invalidCards) {
        cards.hand[i++] = c;
    }

    dualWieldCard.uniqueId = static_cast<std::int16_t>(cards.nextUniqueCardId++); // dual wield buggy
    cards.hand[i++] = dualWieldCard;

    for (int x = 0; x < copyCount; ++x) {
        if (cards.cardsInHand + 1 <= CardManager::MAX_HAND_SIZE) {
            cards.createTempCardInHand(dualWieldCard);

        } else {
            cards.createTempCardInDiscard(dualWieldCard);

        }
    }

}

void BattleContext::chooseDiscardToHandCard(int discardIdx, bool forZeroCost) {
    if (cards.cardsInHand >= 10) return;
    CardInstance c = cards.discardPile[discardIdx];
    cards.removeFromDiscard(discardIdx);
    if (forZeroCost) {
        c.setCostForTurn(0);
    }
    moveToHandHelper(c);
}

void BattleContext::chooseDiscoveryCard(CardId id) {
    const auto discoveryAmount = cardSelectInfo.data0;
    if (cardSelectInfo.discoveryFrameRng) {
        if (!(actionFrameDelta >= 0.000125f && actionFrameDelta <= 1.0f))
            throw std::invalid_argument("Discovery replay requires a finite frame interval in [0.000125, 1] seconds");
        // The first update generated the visible choices. Later updates throw
        // their choices away, but still advance the original card RNG.
        for (float duration = 0.25f-actionFrameDelta; duration >= 0; duration -= actionFrameDelta)
            generateDiscoveryCards(cardRandomRng, player.cc, cardSelectInfo.discoveryType);
    }
    CardInstance c = createGeneratedCard(id);
    // MasterRealityPower: DiscoveryAction upgrades the pick itself; Foreign Influence's ShowCardAndAddToHand / ToDiscard
    // effects do the same. Both go to the hand or the discard pile, so the upgrade comes first either way.
    if (player.hasStatus<PS::MASTER_REALITY>() && !c.isUpgraded()) c.upgrade();
    if (cardSelectInfo.discoveryZeroCost) c.setCostForTurn(0);
    // Truth (Silent acceptance A0 n=7, Attack Potion): a Discovered Eviscerate ends the turn at its cost minus the
    // cards discarded this turn, not at 0 -- Eviscerate.triggerWhenDrawn's setCostForTurn runs after Discovery's.
    if (c.getId() == CardId::EVISCERATE) c.setCostForTurn(c.cost - player.cardsDiscardedThisTurn);

    for (int i = 0; i < discoveryAmount; ++i) {
        if (cards.cardsInHand + 1 <= CardManager::MAX_HAND_SIZE) {
            cards.createTempCardInHand(c);
            onCardDrawOrDiscard(); // ShowCardAndAddToHandEffect, as in MakeTempCardInHand

        } else {
            cards.createTempCardInDiscard(c);
        }
    }
}

void BattleContext::chooseExhaustOneCard(int handIdx) {
    auto c = cards.hand[handIdx];
    cards.removeFromHandAtIdx(handIdx);
    triggerAndMoveToExhaustPile(c);
}


void BattleContext::chooseExhumeCard(int exhaustIdx) {
    auto c = cards.exhaustPile[exhaustIdx];
    cards.removeFromExhaustPile(exhaustIdx);
    cards.notifyAddCardToCombat(c);
    // Of the Java actions that move a card into hand, only ExhumeAction applies Corruption;
    // SkillFromDeckToHand and BetterDiscardPileToHand leave the turn cost alone.
    if (cards.cardsInHand < 10 && player.hasStatus<PS::CORRUPTION>() && c.getType() == CardType::SKILL) {
        c.setCostForTurn(-9);
    }

    moveToHandHelper(c);
}

void BattleContext::chooseForethoughtCard(int handIdx) {
    if (cards.hand[handIdx].cost > 0) {
        cards.hand[handIdx].freeToPlayOnce = true;
    }

    cards.insertToDrawPile(0, cards.hand[handIdx]);
    cards.removeFromHandAtIdx(handIdx);
}

void BattleContext::chooseHeadbuttCard(int discardIdx) {
#ifdef sts_asserts
    assert(discardIdx >= 0 && discardIdx < cards.discardPile.size());
#endif
    cards.moveToDrawPileTop(cards.discardPile[discardIdx]);
    cards.removeFromDiscard(discardIdx);
}

void BattleContext::chooseRecycleCard(int handIdx) {
#ifdef sts_asserts
    assert(handIdx >= 0 && handIdx < cards.cardsInHand);
#endif
    // RecycleAction: exhaust the chosen card and gain energy from its current
    // cost. Java inspects the number, so Confusion setting the cost to 0 grants
    // nothing, and the -1 X-cost sentinel grants everything currently available.
    const CardInstance chosen = cards.hand[handIdx];
    const int energyGain = chosen.recycleEnergyGain(player.energy);
    cards.moveToExhaustPile(chosen);
    cards.removeFromHandAtIdx(handIdx);
    if (energyGain > 0) {
        player.gainEnergy(energyGain);
    }
}

void BattleContext::chooseWarcryCard(int handIdx) {
#ifdef sts_asserts
    assert(handIdx >= 0 && handIdx < cards.cardsInHand);
#endif
    cards.moveToDrawPileTop(cards.hand[handIdx]);
    cards.removeFromHandAtIdx(handIdx);
}

void BattleContext::chooseSetupCard(int handIdx) {
    // SetupAction: a card with a printed cost above 0 becomes free to play once, then goes
    // on top of the draw pile (moveToDeck(card, false)).
    CardInstance chosen = cards.hand[handIdx];
    if (chosen.cost > 0) {
        chosen.freeToPlayOnce = true;
    }
    cards.removeFromHandAtIdx(handIdx);
    cards.moveToDrawPileTop(chosen);
    // Truth (combined acceptance, Silent A0 n=8): CardGroup.moveToDeck does not reset costForTurn, so a Setup'd
    // Eviscerate keeps its cost minus this turn's discards in the draw pile until the next turn start.
    if (chosen.getId() == CardId::EVISCERATE) cards.drawPile.back().setCostForTurn(chosen.costForTurn);
}

void BattleContext::chooseDrawToHandCards(const int *idxs, int cardCount) {
    for (int i = 0; i < cardCount; ++i) {
        const auto drawIdx = idxs[i];
        auto c = cards.drawPile[drawIdx];
        cards.removeFromDrawPileAtIdx(drawIdx);
        moveToHandHelper(c);
    }
}

void BattleContext::chooseExhaustCards(const fixed_list<int, 10> &idxs) {
    if (idxs.empty()) {
        return;
    }
    auto listCopy = idxs;
    std::sort(listCopy.begin(), listCopy.end(), [](auto a, auto b) { return b < a; });

    // assume idxs is sorted in descending order
    for (const auto handIdx : listCopy) {
        auto c = cards.hand[handIdx];
        cards.removeFromHandAtIdx(handIdx);
        triggerAndMoveToExhaustPile(c);
    }
}

void BattleContext::chooseDiscardOneCard(int handIdx) {
#ifdef sts_asserts
    assert(handIdx >= 0 && handIdx < cards.cardsInHand);
#endif
    // DiscardAction (manual): the card goes to the discard pile, then its own discard
    // hook (Reflex, Tactician) runs, then the per-turn discard count goes up.
    const CardInstance chosen = cards.hand[handIdx];
    cards.removeFromHandAtIdx(handIdx);
    cards.moveToDiscardPile(chosen);
    ++player.cardsDiscardedThisTurn;
    onManualDiscard(chosen);
}

void BattleContext::applyNightmare(const CardInstance &card, int amount) {
    // NightmareAction: addToTop(ApplyPowerAction(NightmarePower(card copy))). A second power
    // stacks its amount onto the first and keeps the first card.
    addToTop({[=] (BattleContext &bc) {
        Player &p = bc.player;
        if (!p.hasStatus<PS::NIGHTMARE>()) {
            p.nightmareCardId = static_cast<std::uint16_t>(card.getId());
            p.nightmareCardUpgraded = card.isUpgraded();
            p.nightmareCardSpecialData = card.specialData;
            p.nightmareCardCost = card.cost;
        }
        p.buff<PS::NIGHTMARE>(amount);
    }});
}

void BattleContext::chooseNightmareCard(int handIdx) {
    // The picked card leaves the hand for the select screen and NightmareAction adds it back
    // at the end of the hand, so the hand order changes.
    const CardInstance chosen = cards.hand[handIdx];
    cards.removeFromHandAtIdx(handIdx);
    cards.moveToHand(chosen);
    applyNightmare(chosen, 3);
}

void BattleContext::landDiscardBatch(std::size_t firstNewDiscard) {
    // DiscardAction and GamblingChipAction (manual discards) move the whole batch in one update, so every didDiscard
    // runs before any card lands. Soul.update then resets each new discard to its own cost.
    // Copies that were already in the pile (before firstNewDiscard) keep their discount.
    for (auto i = firstNewDiscard; i < cards.discardPile.size(); ++i) {
        auto &card = cards.discardPile[i];
        if (card.getId() == CardId::EVISCERATE) CardManager::resetCostForTurn(card);
    }
}

void BattleContext::chooseGambleCards(const fixed_list<int, 10> &idxs) {
    if (idxs.empty()) {
        return;
    }
    auto listCopy = idxs;
    std::sort(listCopy.begin(), listCopy.end(), [](auto a, auto b) { return b < a; });

    // assume idxs is sorted in descending order
    addToTop( Actions::DrawCards(listCopy.size()) );
    const auto firstNewDiscard = cards.discardPile.size();
    for (const auto handIdx : listCopy) {
        auto c = cards.hand[handIdx];
        cards.removeFromHandAtIdx(handIdx);
        cards.moveToDiscardPile(c);
        ++player.cardsDiscardedThisTurn;
        onManualDiscard(c);
    }
    landDiscardBatch(firstNewDiscard);
}


void BattleContext::chooseDiscardCards(const fixed_list<int, 10> &picked) {
    auto idxs = picked;
    std::sort(idxs.begin(), idxs.end());
    // DiscardAction (manual) with a hand picker: each selected card, in click order,
    // goes to the discard pile, then its own hook, then the per-turn discard count.
    // Picks come in ascending hand order (the mask), so the live transport clicks that order.
    const auto firstNewDiscard = cards.discardPile.size();
    int removedBefore = 0;
    for (const auto handIdx : idxs) {
        chooseDiscardOneCard(handIdx - removedBefore);
        ++removedBefore;
    }
    landDiscardBatch(firstNewDiscard);
}

void BattleContext::chooseRetainCards(const fixed_list<int, 10> &picked) {
    auto idxs = picked;
    std::sort(idxs.begin(), idxs.end());
    // RetainCardsAction: each selected card leaves the hand when clicked and comes back on top
    // of it (the end) when the screen closes, with retain set unless it is Ethereal.
    // DiscardAtEndOfTurn then keeps exactly those, restored after any self-retaining cards.
    int removedBefore = 0;
    for (const auto handIdx : idxs) {
        CardInstance c = cards.hand[handIdx - removedBefore];
        cards.removeFromHandAtIdx(handIdx - removedBefore);
        ++removedBefore;
        if (!c.isEthereal()) c.retain = true;
        cards.moveToHand(c);
    }
}

namespace sts {


    void printRngCounters(std::ostream &os, const BattleContext &bc) {
        const std::string separator = " ";
        os << '\t';

        os << "aiRng: " << bc.aiRng.counter << separator;
        os << "cardRandomRng: " << bc.cardRandomRng.counter << separator;
        os << "shuffleRng: " << bc.shuffleRng.counter << separator;
        os << "miscRng: " << bc.miscRng.counter << separator;
        os << "monsterHpRng: " << bc.monsterHpRng.counter << separator;
        os << "potionRng: " << bc.potionRng.counter << separator;

        os << '\n';
    }

    void printPotions(std::ostream &os, const BattleContext &bc) {
        const auto s = "\n\t";
        os << "\t" << "potionCount: " << bc.potionCount;
        os << s << "potionCapacity: " << bc.potionCapacity;

        os << s << "{ ";
        for (int i = 0; i < bc.potionCapacity; ++i) {
            os << getPotionName(bc.potions[i]) << ", ";
        }
        os << "}\n";
    }

    std::ostream& operator<<(std::ostream &os, const BattleContext &bc) {
        os << "BattleContext: {\n";
        printPotions(os, bc);
        printRngCounters(os, bc);

        os << "\tactionQueueSize: " << bc.actionQueue.size
            << ", cardQueueSize: " << bc.cardQueue.size
            << ", turn: " << bc.turn
            << ", ascension " << bc.ascension
            << ", loopCount: " << bc.loopCount
            << ", sum: " << bc.sum
            << ", seed: " << bc.seed
            << "\n";

        os << bc.monsters;
        os << bc.player;
        os << bc.cards;
        os << "}\n";
        return os;
    }


}
