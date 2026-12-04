// Watcher skills Meditate to Wreath of Flame. Every number below is read from the Java card class
// (cards/purple/<Class>.java) and the action or power it queues, not from the engine's output.
#include "watcher_battle.h"
#include "combat/CharacterCards.h"

using namespace sts;

static void endTurn(WatcherBattle &b) { search::Action(search::ActionType::END_TURN).execute(b.battle); }

static void fillDraw(WatcherBattle &b, int n, CardId id = CardId::STRIKE_PURPLE) {
    for (int i = 0; i < n; ++i) b.battle.cards.createTempCardInDrawPile(0, CardInstance(id));
}

static bool inPile(const std::vector<CardInstance> &pile, CardId id) {
    for (const auto &c : pile) if (c.getId() == id) return true;
    return false;
}

static int handIdx(const WatcherBattle &b, CardId id) {
    for (int i = 0; i < b.battle.cards.cardsInHand; ++i) if (b.battle.cards.hand[i].getId() == id) return i;
    return -1;
}

// Plays the card in hand with the given id at monster 0.
static void play(WatcherBattle &b, CardId id, int target = 0) {
    const int i = handIdx(b, id);
    check(i >= 0, "card is in hand");
    search::Action a(search::ActionType::CARD, i, target);
    check(a.isValidAction(b.battle), "card is playable");
    a.execute(b.battle);
}

static void give(WatcherBattle &b, CardId id, bool up = false) { b.battle.cards.createTempCardInHand(CardInstance(id, up)); }

static void pick(WatcherBattle &b, int idx) {
    search::Action a(search::ActionType::SINGLE_CARD_SELECT, idx);
    check(a.isValidAction(b.battle), "the pick is legal");
    a.execute(b.battle);
}

static void setDiscard(WatcherBattle &b, std::initializer_list<CardId> ids) {
    b.battle.cards.discardPile.clear();
    for (const auto id : ids) b.battle.cards.discardPile.push_back(CardInstance(id));
}

struct Crowd {   // three lice: several targets for Wave of the Hand and Pressure Points
    GameContext game;
    BattleContext battle;
    Crowd() : game(CharacterClass::WATCHER, 123, 20) {
        game.relics = RelicContainer{};
        game.regainControlAction = [](GameContext &) {};
        battle.init(game, MonsterEncounter::THREE_LOUSE);
        battle.cards = CardManager{};
        for (int i = 0; i < battle.monsters.monsterCount; ++i) battle.monsters.arr[i].curHp = battle.monsters.arr[i].maxHp = 3000;
        battle.inputState = InputState::EXECUTING_ACTIONS;
        battle.executeActions();
        battle.player.energy = 10;
    }
};

WATCHER_TEST_MAIN

int run() {
    // ---- table facts from the Java constructors ----
    struct Cost { CardId id; int base; int up; };
    for (const Cost &c : {Cost{CardId::MEDITATE, 1, 1}, Cost{CardId::OMNISCIENCE, 4, 3}, Cost{CardId::PERSEVERANCE, 1, 1},
                          Cost{CardId::PRAY, 1, 1}, Cost{CardId::PRESSURE_POINTS, 1, 1}, Cost{CardId::PROSTRATE, 0, 0},
                          Cost{CardId::PROTECT, 2, 2}, Cost{CardId::SANCTITY, 1, 1}, Cost{CardId::SCRAWL, 1, 0},
                          Cost{CardId::SIMMERING_FURY, 1, 1}, Cost{CardId::SPIRIT_SHIELD, 2, 2}, Cost{CardId::SWIVEL, 2, 2},
                          Cost{CardId::THIRD_EYE, 1, 1}, Cost{CardId::TRANQUILITY, 1, 0}, Cost{CardId::WAVE_OF_THE_HAND, 1, 1},
                          Cost{CardId::WORSHIP, 2, 2}, Cost{CardId::WREATH_OF_FLAME, 1, 1}}) {
        check(getEnergyCost(c.id, false) == c.base && getEnergyCost(c.id, true) == c.up, "card cost");
    }
    check(doesCardExhaust(CardId::OMNISCIENCE, false) && doesCardExhaust(CardId::SCRAWL, false) &&
          doesCardExhaust(CardId::TRANQUILITY, false), "exhaust flags");
    check(!doesCardExhaust(CardId::MEDITATE, false) && !doesCardExhaust(CardId::PROTECT, false), "the rest do not exhaust");
    check(doesCardSelfRetain(CardId::PROTECT, false) && doesCardSelfRetain(CardId::PERSEVERANCE, false) &&
          doesCardSelfRetain(CardId::TRANQUILITY, false), "self retain");
    check(!doesCardSelfRetain(CardId::WORSHIP, false) && doesCardSelfRetain(CardId::WORSHIP, true), "Worship retains once upgraded");
    check(cardTargetsEnemy(CardId::PRESSURE_POINTS, false) && !cardTargetsEnemy(CardId::MEDITATE, false), "targets");

    for (const bool up : {false, true}) {
        {   // Meditate: MeditateAction(1 / 2), Calm, then the end of the turn; the picks come back retained.
            WatcherBattle b;
            fillDraw(b, 20);
            setDiscard(b, {CardId::ERUPTION, CardId::VIGILANCE, CardId::SMITE});
            give(b, CardId::MEDITATE, up);
            const int turn = b.battle.turn;
            play(b, CardId::MEDITATE);
            check(b.battle.inputState == InputState::CARD_SELECT && b.battle.cardSelectInfo.cardSelectTask == CardSelectTask::MEDITATE,
                  "three cards in the discard pile open the grid");
            check(b.battle.cardSelectInfo.pickCount == (up ? 2 : 1), "one pick, two upgraded");
            check(search::Action::enumerateCardSelectActions(b.battle).size() == 3, "every discard card is offered");
            pick(b, 1);   // Vigilance
            if (up) {
                check(b.battle.inputState == InputState::CARD_SELECT, "the second pick is still owed");
                check(!search::Action(search::ActionType::SINGLE_CARD_SELECT, 1).isValidAction(b.battle), "a card cannot be picked twice");
                check(search::Action::enumerateCardSelectActions(b.battle).size() == 2, "the other two are offered");
                pick(b, 0);   // Eruption
            }
            check(b.battle.turn == turn + 1, "Meditate ends the turn");
            check(b.battle.player.stance == Stance::CALM, "Meditate enters Calm");
            check(handIdx(b, CardId::VIGILANCE) >= 0, "the pick was retained through the end of turn");
            check((handIdx(b, CardId::ERUPTION) >= 0) == up, "the second pick exists only upgraded");
            check(inPile(b.battle.cards.discardPile, CardId::SMITE) || handIdx(b, CardId::SMITE) >= 0 ||
                  inPile(b.battle.cards.drawPile, CardId::SMITE), "the unpicked card was not lost");
        }
        {   // A discard pile no bigger than the pick count moves whole without a grid.
            WatcherBattle b;
            fillDraw(b, 20);
            setDiscard(b, {CardId::ERUPTION});
            give(b, CardId::MEDITATE, up);
            play(b, CardId::MEDITATE);
            check(b.battle.inputState != InputState::CARD_SELECT, "no grid for a single discard card");
            check(handIdx(b, CardId::ERUPTION) >= 0, "the card came back and was retained");
        }
        {   // Omniscience: the picked draw pile card is played twice for free and exhausted.
            WatcherBattle b;
            fillDraw(b, 3, CardId::DEFEND_PURPLE);
            b.battle.cards.createTempCardInDrawPile(1, CardInstance(CardId::STRIKE_PURPLE));
            give(b, CardId::OMNISCIENCE, up);
            const int energy = b.battle.player.energy;
            const int hp = b.battle.monsters.arr[0].curHp;
            play(b, CardId::OMNISCIENCE);
            check(b.battle.player.energy == energy - (up ? 3 : 4), "Omniscience cost");
            check(b.battle.cardSelectInfo.cardSelectTask == CardSelectTask::OMNISCIENCE && b.battle.inputState == InputState::CARD_SELECT,
                  "the whole draw pile is offered");
            check(search::Action::enumerateCardSelectActions(b.battle).size() == 4, "one pick per draw pile card");
            pick(b, 1);   // the Strike
            check(hp - b.battle.monsters.arr[0].curHp == 12, "Strike played twice, 6 each");
            check(b.battle.player.energy == energy - (up ? 3 : 4), "both plays are free");
            check(b.battle.cards.drawPile.size() == 3, "the pick left the draw pile");
            check(inPile(b.battle.cards.exhaustPile, CardId::OMNISCIENCE) && inPile(b.battle.cards.exhaustPile, CardId::STRIKE_PURPLE),
                  "Omniscience and the played card exhaust");
            check(b.battle.cards.exhaustPile.size() == 2 && !inPile(b.battle.cards.discardPile, CardId::STRIKE_PURPLE),
                  "the second play is a purged copy");
        }
        {   // Omniscience with an empty draw pile does nothing but exhaust.
            WatcherBattle b;
            give(b, CardId::OMNISCIENCE, up);
            play(b, CardId::OMNISCIENCE);
            check(b.battle.inputState != InputState::CARD_SELECT, "nothing to pick");
        }
        {   // Perseverance: block 5 / 7, and +2 / +3 for the rest of the combat each time it is retained.
            WatcherBattle b;
            fillDraw(b, 30);
            b.battle.player.buff<PS::DEXTERITY>(1);
            give(b, CardId::PERSEVERANCE, up);
            play(b, CardId::PERSEVERANCE);
            check(b.battle.player.block == (up ? 7 : 5) + 1, "Perseverance block");
            WatcherBattle r;
            fillDraw(r, 30);
            give(r, CardId::PERSEVERANCE, up);
            endTurn(r);
            endTurn(r);
            play(r, CardId::PERSEVERANCE);
            check(r.battle.player.block == (up ? 7 : 5) + 2 * (up ? 3 : 2), "two retains raise the block twice");
        }
        {   // Pray: Mantra 3 / 4, then an Insight at a random spot of the draw pile.
            WatcherBattle b;
            fillDraw(b, 5);
            give(b, CardId::PRAY, up);
            play(b, CardId::PRAY);
            check(b.battle.player.getStatus<PS::MANTRA>() == (up ? 4 : 3), "Pray Mantra");
            check(b.battle.cards.drawPile.size() == 6 && inPile(b.battle.cards.drawPile, CardId::INSIGHT), "an Insight joins the draw pile");
            WatcherBattle d;   // Mantra 8 + 3 crosses 10: Divinity, 1 left
            d.battle.player.buff<PS::MANTRA>(8);
            give(d, CardId::PRAY, up);
            play(d, CardId::PRAY);
            check(d.battle.player.stance == Stance::DIVINITY && d.battle.player.getStatus<PS::MANTRA>() == (up ? 2 : 1), "Pray reaches Divinity");
        }
        {   // Pressure Points: Mark 8 / 11 on the target, then every marked monster loses HP equal to its Mark, ignoring block.
            Crowd c;
            c.battle.monsters.arr[2].addDebuff<MS::MARK>(5, false);
            c.battle.monsters.arr[0].block = 100;
            c.battle.cards.createTempCardInHand(CardInstance(CardId::PRESSURE_POINTS, up));
            search::Action(search::ActionType::CARD, 0, 0).execute(c.battle);
            const int mark = up ? 11 : 8;
            check(c.battle.monsters.arr[0].getStatus<MS::MARK>() == mark, "Mark on the target");
            check(c.battle.monsters.arr[0].curHp == 3000 - mark && c.battle.monsters.arr[0].block == 100, "HP loss goes past block");
            check(c.battle.monsters.arr[2].curHp == 3000 - 5, "another marked monster loses its own Mark");
            check(c.battle.monsters.arr[1].curHp == 3000, "an unmarked monster is untouched");
            c.battle.cards.createTempCardInHand(CardInstance(CardId::PRESSURE_POINTS, up));
            search::Action(search::ActionType::CARD, 0, 0).execute(c.battle);
            check(c.battle.monsters.arr[0].curHp == 3000 - mark - 2 * mark, "Mark stacks and triggers again");
            Crowd a;   // Artifact negates the debuff
            a.battle.monsters.arr[0].buff<MS::ARTIFACT>(1);
            a.battle.cards.createTempCardInHand(CardInstance(CardId::PRESSURE_POINTS, up));
            search::Action(search::ActionType::CARD, 0, 0).execute(a.battle);
            check(a.battle.monsters.arr[0].curHp == 3000 && a.battle.monsters.arr[0].getStatus<MS::MARK>() == 0, "Artifact blocks Mark");
        }
        {   // Prostrate: Mantra 2 / 3, then 4 block (+Dexterity), free.
            WatcherBattle b;
            b.battle.player.buff<PS::DEXTERITY>(2);
            give(b, CardId::PROSTRATE, up);
            const int energy = b.battle.player.energy;
            play(b, CardId::PROSTRATE);
            check(b.battle.player.getStatus<PS::MANTRA>() == (up ? 3 : 2) && b.battle.player.block == 6 && b.battle.player.energy == energy, "Prostrate");
        }
        {   // Protect: 12 / 16 block, retained.
            WatcherBattle b;
            fillDraw(b, 10);
            give(b, CardId::PROTECT, up);
            const int energy = b.battle.player.energy;
            play(b, CardId::PROTECT);
            check(b.battle.player.block == (up ? 16 : 12) && b.battle.player.energy == energy - 2, "Protect");
            give(b, CardId::PROTECT, up);
            endTurn(b);
            check(handIdx(b, CardId::PROTECT) >= 0, "Protect is retained");
        }
        {   // Sanctity: 6 / 9 block, draws 2 only when the card before it was a Skill.
            const int block = up ? 9 : 6;
            WatcherBattle first;   // nothing played before it
            fillDraw(first, 10);
            give(first, CardId::SANCTITY, up);
            play(first, CardId::SANCTITY);
            check(first.battle.player.block == block && first.battle.cards.cardsInHand == 0, "first card of the combat: no draw");
            WatcherBattle skill;
            fillDraw(skill, 10);
            give(skill, CardId::DEFEND_PURPLE);
            give(skill, CardId::SANCTITY, up);
            play(skill, CardId::DEFEND_PURPLE);
            play(skill, CardId::SANCTITY);
            check(skill.battle.cards.cardsInHand == 2, "after a Skill: draw 2");
            WatcherBattle attack;
            fillDraw(attack, 10);
            give(attack, CardId::STRIKE_PURPLE);
            give(attack, CardId::SANCTITY, up);
            play(attack, CardId::STRIKE_PURPLE);
            play(attack, CardId::SANCTITY);
            check(attack.battle.cards.cardsInHand == 0, "after an Attack: no draw");
            WatcherBattle across;   // cardsPlayedThisCombat spans the turn boundary
            fillDraw(across, 20);
            give(across, CardId::DEFEND_PURPLE);
            play(across, CardId::DEFEND_PURPLE);
            endTurn(across);
            give(across, CardId::SANCTITY, up);
            const int before = across.battle.cards.cardsInHand;
            play(across, CardId::SANCTITY);
            check(across.battle.cards.cardsInHand == before - 1 + 2, "last turn's Skill counts");
        }
        {   // Scrawl: draw until the hand holds 10, free once upgraded, exhausts.
            WatcherBattle b;
            fillDraw(b, 20);
            for (int i = 0; i < 3; ++i) give(b, CardId::DEFEND_PURPLE);
            give(b, CardId::SCRAWL, up);
            const int energy = b.battle.player.energy;
            play(b, CardId::SCRAWL);
            check(b.battle.cards.cardsInHand == 10, "hand refilled to 10");
            check(b.battle.player.energy == energy - (up ? 0 : 1) && inPile(b.battle.cards.exhaustPile, CardId::SCRAWL), "Scrawl cost and exhaust");
        }
        {   // Simmering Fury: Wrath and 2 / 3 extra cards at the next turn start.
            WatcherBattle b;
            fillDraw(b, 30);
            give(b, CardId::SIMMERING_FURY, up);
            play(b, CardId::SIMMERING_FURY);
            check(b.battle.player.getStatus<PS::WRATH_NEXT_TURN>() == 1 && b.battle.player.getStatus<PS::DRAW_CARD_NEXT_TURN>() == (up ? 3 : 2),
                  "Simmering Fury powers");
            endTurn(b);
            check(b.battle.player.stance == Stance::WRATH, "Wrath at the next turn start");
            check(b.battle.cards.cardsInHand == 5 + (up ? 3 : 2), "extra draw");
        }
        {   // Spirit Shield: magic (3 / 4) block per other card in hand, Dexterity and Frail applied.
            WatcherBattle b;
            for (int i = 0; i < 3; ++i) give(b, CardId::STRIKE_PURPLE);
            give(b, CardId::SPIRIT_SHIELD, up);
            play(b, CardId::SPIRIT_SHIELD);
            check(b.battle.player.block == 3 * (up ? 4 : 3), "Spirit Shield counts the other cards");
            WatcherBattle e;   // empty hand: 0 base, Dexterity still adds
            e.battle.player.buff<PS::DEXTERITY>(2);
            give(e, CardId::SPIRIT_SHIELD, up);
            play(e, CardId::SPIRIT_SHIELD);
            check(e.battle.player.block == 2, "Dexterity on an empty hand");
        }
        {   // Swivel: 8 / 11 block and the next Attack is free.
            WatcherBattle b;
            give(b, CardId::SWIVEL, up);
            play(b, CardId::SWIVEL);
            check(b.battle.player.block == (up ? 11 : 8) && b.battle.player.getStatus<PS::FREE_ATTACK_POWER>() == 1, "Swivel");
            give(b, CardId::DEFEND_PURPLE);
            play(b, CardId::DEFEND_PURPLE);
            check(b.battle.player.getStatus<PS::FREE_ATTACK_POWER>() == 1, "a Skill does not use it");
            give(b, CardId::STRIKE_PURPLE);
            const int energy = b.battle.player.energy;
            play(b, CardId::STRIKE_PURPLE);
            check(b.battle.player.energy == energy && b.battle.player.getStatus<PS::FREE_ATTACK_POWER>() == 0, "the Attack was free");
        }
        {   // Third Eye: 7 / 9 block, then scry 3 / 5.
            WatcherBattle b;
            fillDraw(b, 10);
            give(b, CardId::THIRD_EYE, up);
            play(b, CardId::THIRD_EYE);
            check(b.battle.player.block == (up ? 9 : 7), "Third Eye block");
            check(b.battle.cardSelectInfo.cardSelectTask == CardSelectTask::SCRY && b.battle.cardSelectInfo.pickCount == (up ? 5 : 3), "scry amount");
        }
        {   // Tranquility: Calm, exhausts, retained.
            WatcherBattle b;
            b.battle.addToBot(Actions::ChangeStance(Stance::WRATH));
            b.drain();
            give(b, CardId::TRANQUILITY, up);
            play(b, CardId::TRANQUILITY);
            check(b.battle.player.stance == Stance::CALM && inPile(b.battle.cards.exhaustPile, CardId::TRANQUILITY), "Tranquility");
        }
        {   // Wave of the Hand: every block gain this turn weakens every enemy by 1 / 2; gone at the end of the round.
            Crowd c;
            c.battle.cards.createTempCardInHand(CardInstance(CardId::WAVE_OF_THE_HAND, up));
            search::Action(search::ActionType::CARD, 0, 0).execute(c.battle);
            check(c.battle.player.getStatus<PS::WAVE_OF_THE_HAND>() == (up ? 2 : 1), "Wave of the Hand amount");
            c.battle.cards.createTempCardInHand(CardInstance(CardId::DEFEND_PURPLE));
            search::Action(search::ActionType::CARD, 0, 0).execute(c.battle);
            for (int i = 0; i < c.battle.monsters.monsterCount; ++i)
                check(c.battle.monsters.arr[i].getStatus<MS::WEAK>() == (up ? 2 : 1), "every enemy is weakened");
            search::Action(search::ActionType::END_TURN).execute(c.battle);
            check(!c.battle.player.hasStatus<PS::WAVE_OF_THE_HAND>(), "the power ends with the round, whole stack");
        }
        {   // Worship: Mantra 5; retained only upgraded.
            WatcherBattle b;
            give(b, CardId::WORSHIP, up);
            play(b, CardId::WORSHIP);
            check(b.battle.player.getStatus<PS::MANTRA>() == 5, "Worship Mantra");
            check(up == doesCardSelfRetain(CardId::WORSHIP, up), "Worship retain");
        }
        {   // Wreath of Flame: Vigor 5 / 8 on the next Attack.
            WatcherBattle b;
            give(b, CardId::WREATH_OF_FLAME, up);
            play(b, CardId::WREATH_OF_FLAME);
            check(b.battle.player.getStatus<PS::VIGOR>() == (up ? 8 : 5), "Vigor");
            check(b.hit(CardId::STRIKE_PURPLE) == 6 + (up ? 8 : 5) && !b.battle.player.hasStatus<PS::VIGOR>(), "Vigor boosts one Attack");
        }
    }
    std::cout << "watcher_skills_mz ok" << std::endl;
    return 0;
}
