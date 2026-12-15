// Divergences the Silent whole-run acceptance found against the Java truth (A0 attempt 2, 2026-12-07).
#include "combat/BattleContext.h"
#include "game/GameContext.h"
#include "sim/search/Action.h"
#include <iostream>
#include <stdexcept>

using namespace sts;
static void check(bool value, const char *why) {
    if (!value) throw std::runtime_error(why);
}

namespace {
    BattleContext freshBattle(MonsterEncounter encounter) {
        GameContext game(CharacterClass::SILENT, 123, 0);
        game.relics = RelicContainer{};
        game.regainControlAction = [](GameContext&) {};
        BattleContext battle;
        battle.init(game, encounter);
        battle.cards = CardManager{};
        battle.player.energy = 3;
        battle.setState(InputState::PLAYER_NORMAL);
        return battle;
    }
}

int main() try {
    {
        // A Discovered Eviscerate ends the turn at its cost minus this turn's discards, not at 0.
        for (int discards : {0, 2}) {
            BattleContext bc = freshBattle(MonsterEncounter::CULTIST);
            bc.player.cardsDiscardedThisTurn = discards;
            bc.openDiscoveryScreen(std::array<CardId, 3>{CardId::EVISCERATE, CardId::SLICE, CardId::NEUTRALIZE}, 1);
            search::Action::enumerateCardSelectActions(bc).front().execute(bc);
            check(bc.cards.cardsInHand == 1 && bc.cards.hand[0].getId() == CardId::EVISCERATE, "Eviscerate discovered");
            check(bc.cards.hand[0].costForTurn == 3 - discards, "Discovered Eviscerate costs its cost minus discards");
            BattleContext other = freshBattle(MonsterEncounter::CULTIST);
            other.openDiscoveryScreen(std::array<CardId, 3>{CardId::SLICE, CardId::EVISCERATE, CardId::NEUTRALIZE}, 1);
            search::Action::enumerateCardSelectActions(other).front().execute(other);
            check(other.cards.hand[0].costForTurn == 0, "any other Discovered card is free this turn");
        }
    }
    {
        // Issue #187: three discards made Eviscerate free before it was played against Snake Plant.
        BattleContext bc = freshBattle(MonsterEncounter::SNAKE_PLANT);
        bc.player.energy = 0;
        bc.player.cardsDiscardedThisTurn = 3;
        bc.cards.createTempCardInHand(CardInstance(CardId::EVISCERATE));
        bc.cards.hand[0].setCostForTurn(0);
        search::Action(search::ActionType::CARD, 0, 0).execute(bc);
        check(bc.cards.discardPile.size() == 1 && bc.cards.discardPile[0].getId() == CardId::EVISCERATE,
              "played Eviscerate entered the discard pile");
        const int playedCost = bc.cards.discardPile[0].costForTurn;
        std::cout << "Played Eviscerate after three discards: costForTurn=" << playedCost << '\n';
        check(playedCost == 3, "played Eviscerate resets to cost 3 in the discard pile");
        BattleContext other = freshBattle(MonsterEncounter::CULTIST);
        other.monsters.arr[0].curHp = other.monsters.arr[0].maxHp = 3000;
        other.cards.createTempCardInHand(CardInstance(CardId::STRIKE_GREEN));
        other.cards.hand[0].setCostForTurn(0);
        search::Action(search::ActionType::CARD, 0, 0).execute(other);
        check(other.cards.discardPile[0].costForTurn == 1, "any other played card resets to its cost");
    }
    {
        // Issue #189: a discarded Eviscerate also resets when its discard-pile Soul lands.
        BattleContext bc = freshBattle(MonsterEncounter::CULTIST);
        bc.cards.createTempCardInHand(CardInstance(CardId::SURVIVOR));
        bc.cards.createTempCardInHand(CardInstance(CardId::EVISCERATE));
        const int beforeDiscard = bc.cards.hand[1].costForTurn;
        search::Action(search::ActionType::CARD, 0).execute(bc);
        check(bc.player.cardsDiscardedThisTurn == 1, "Survivor discarded one card");
        check(bc.cards.discardPile.size() == 2 && bc.cards.discardPile[0].getId() == CardId::EVISCERATE,
              "Survivor discarded Eviscerate");
        const int discardedCost = bc.cards.discardPile[0].costForTurn;
        std::cout << "Discarded Eviscerate: costForTurn=" << beforeDiscard << " -> " << discardedCost << '\n';
        check(discardedCost == beforeDiscard, "discarding Eviscerate resets it to its printed cost");
    }
    {
        BattleContext bc = freshBattle(MonsterEncounter::CULTIST);
        bc.player.cardsDiscardedThisTurn = 2;
        bc.cards.createTempCardInDrawPile(0, CardInstance(CardId::EVISCERATE));
        bc.drawCards(1);
        check(bc.cards.cardsInHand == 1 && bc.cards.hand[0].getId() == CardId::EVISCERATE, "Eviscerate drawn");
        const CardInstance &drawn = bc.cards.hand[0];
        std::cout << "Drew Eviscerate after two discards: costForTurn=" << static_cast<int>(drawn.costForTurn) << '\n';
        check(drawn.costForTurn == drawn.cost - bc.player.cardsDiscardedThisTurn,
              "drawing Eviscerate applies the current turn's discard count");
    }
    {
        // Setup keeps the Eviscerate's discounted cost on top of the draw pile (CardGroup.moveToDeck does not reset it).
        BattleContext bc = freshBattle(MonsterEncounter::CULTIST);
        bc.cards.createTempCardInHand(CardInstance(CardId::EVISCERATE));
        bc.cards.hand[0].setCostForTurn(1);
        bc.chooseSetupCard(0);
        check(bc.cards.drawPile.back().getId() == CardId::EVISCERATE && bc.cards.drawPile.back().costForTurn == 1, "Setup keeps the Eviscerate's discount in the draw pile");
        BattleContext other = freshBattle(MonsterEncounter::CULTIST);
        other.cards.createTempCardInHand(CardInstance(CardId::STRIKE_GREEN));
        other.cards.hand[0].setCostForTurn(0);
        other.chooseSetupCard(0);
        check(other.cards.drawPile.back().costForTurn == 1, "any other Setup card resets to its cost");
    }
    {
        BattleContext bc = freshBattle(MonsterEncounter::CULTIST);
        bc.player.cardsDiscardedThisTurn = 1;
        Actions::MakeTempCardInHand(CardId::EVISCERATE, false, 1).actFunc(bc);
        check(bc.cards.cardsInHand == 1 && bc.cards.hand[0].costForTurn == 2, "a generated Eviscerate costs its cost minus discards");
    }
    {
        // Poison finishes the last live Darkling at the start of the monsters' turn: the Darkling already
        // waiting to reincarnate takes its turn and rolls (one aiRng draw); the one half dead from this tick
        // does not.
        BattleContext bc = freshBattle(MonsterEncounter::THREE_DARKLINGS);
        auto &m = bc.monsters.arr;
        for (int i = 0; i < 2; ++i) {
            m[i].curHp = i == 0 ? 4 : 5;
            m[i].addDebuff<MS::POISON>(i == 0 ? 5 : 8, false);
            m[i].setMove(MonsterMoveId::DARKLING_NIP);
        }
        m[2].curHp = 0;
        m[2].halfDead = true;
        --bc.monsters.monstersAlive;
        m[2].setMove(MonsterMoveId::DARKLING_REINCARNATE);
        const auto before = bc.aiRng.counter;
        search::Action(search::ActionType::END_TURN).execute(bc);
        check(bc.outcome == Outcome::PLAYER_VICTORY, "poison finished the Darklings");
        check(bc.aiRng.counter == before + 1, "only the Darkling waiting to reincarnate rolled");
        check(!m[2].halfDead, "it revived before rolling");
    }
    {
        // Wrist Blade also adds 4 to a card played free through freeToPlayOnce (Setup), not only to cost 0.
        BattleContext bc = freshBattle(MonsterEncounter::CULTIST);
        bc.cards.createTempCardInHand(CardInstance(CardId::STRIKE_GREEN));
        bc.cards.hand[0].freeToPlayOnce = true;
        const int before = bc.calculateCardDamage(bc.cards.hand[0], 0, 6);
        bc.player.setHasRelic<RelicId::WRIST_BLADE>(true);
        check(bc.calculateCardDamage(bc.cards.hand[0], 0, 6) == before + 4, "Wrist Blade adds 4 to a free-to-play-once card");
    }
    {
        // The Specimen moves a dying monster's poison to a random living enemy, once.
        BattleContext bc = freshBattle(MonsterEncounter::TWO_LOUSE);
        bc.player.setHasRelic<RelicId::THE_SPECIMEN>(true);
        auto &m = bc.monsters.arr;
        m[0].curHp = 5;
        m[0].addDebuff<MS::POISON>(7, false);
        m[1].curHp = m[1].maxHp = 40;
        m[0].curHp = 0;
        m[0].die(bc);
        bc.inputState = InputState::EXECUTING_ACTIONS;
        bc.executeActions();
        check(m[1].hasStatus<MS::POISON>() && m[1].getStatus<MS::POISON>() == 7, "the Specimen passed 7 poison on");
    }
    {
        // Issue #205: poison sends a Darkling half dead. Darkling.damage calls onMonsterDeath before
        // powers.clear(), so The Specimen moves its 12 poison (13 with Snake Skull) to a living Darkling.
        BattleContext bc = freshBattle(MonsterEncounter::THREE_DARKLINGS);
        bc.player.setHasRelic<RelicId::THE_SPECIMEN>(true);
        bc.player.setHasRelic<RelicId::SNECKO_SKULL>(true);
        auto &m = bc.monsters.arr;
        const int hp[] = {7, 35, 35}, poison[] = {12, 8, 12};
        for (int i = 0; i < 3; ++i) {
            m[i].curHp = hp[i];
            m[i].addDebuff<MS::POISON>(poison[i], false);
            m[i].setMove(MonsterMoveId::DARKLING_NIP);
        }
        search::Action(search::ActionType::END_TURN).execute(bc);
        check(m[0].halfDead && !m[0].hasStatus<MS::POISON>(), "the left Darkling is half dead without poison");
        check(m[1].curHp == 27 && m[2].curHp == 23, "the others took their own poison");
        check(m[1].getStatus<MS::POISON>() + m[2].getStatus<MS::POISON>() == 7 + 11 + 13, "the Specimen passed 13 poison on");
    }
    std::cout << "Silent acceptance cases passed\n";
} catch (const std::exception &error) {
    std::cerr << "FAILED: " << error.what() << std::endl;
    return 1;
}
