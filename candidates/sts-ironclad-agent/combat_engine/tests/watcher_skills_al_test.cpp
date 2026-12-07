// W-skills1: Watcher skills Alpha through Judgement. Every number and ordering below is read off the Java
// card, action and power classes (cards/purple, actions/watcher, powers/CollectPower), not off the engine's output.
#include "combat/CharacterCards.h"
#include "watcher_battle.h"
#include <array>
#include <iostream>

using namespace sts;

static void endTurn(WatcherBattle &b) {
    search::Action(search::ActionType::END_TURN).execute(b.battle);
}

static bool exhausted(const WatcherBattle &b, CardId id) {
    for (const auto &c : b.battle.cards.exhaustPile) if (c.getId() == id) return true;
    return false;
}

static int countIn(const CardManager &cm, CardId id) {
    int n = 0;
    for (int i = 0; i < cm.cardsInHand; ++i) n += cm.hand[i].getId() == id;
    for (const auto &c : cm.drawPile) n += c.getId() == id;
    for (const auto &c : cm.discardPile) n += c.getId() == id;
    return n;
}

static int inHand(const WatcherBattle &b, CardId id) {
    int n = 0;
    for (int i = 0; i < b.battle.cards.cardsInHand; ++i) n += b.battle.cards.hand[i].getId() == id;
    return n;
}

static void fillDraw(WatcherBattle &b, int n) {
    for (int i = 0; i < n; ++i) b.battle.cards.createTempCardInDrawPile(0, CardInstance(CardId::STRIKE_PURPLE));
}

static void setStance(WatcherBattle &b, Stance stance) {
    b.battle.addToBot(Actions::ChangeStance(stance));
    b.drain();
}

// Plays the card just added to the hand; the monster is the target when the card takes one.
static void play(WatcherBattle &b, CardId id, bool up = false) {
    b.battle.cards.createTempCardInHand(CardInstance(id, up));
    search::Action action(search::ActionType::CARD, b.battle.cards.cardsInHand - 1, 0);
    check(action.isValidAction(b.battle), "card is not playable");
    action.execute(b.battle);
}

WATCHER_TEST_MAIN

int run() {
    // Card table facts the Java constructors and upgrade() methods state.
    {
        check(getEnergyCost(CardId::ALPHA, false) == 1 && getEnergyCost(CardId::BLASPHEMY, false) == 1, "Alpha and Blasphemy cost 1");
        check(getEnergyCost(CardId::COLLECT, false) == -1 && getEnergyCost(CardId::CONJURE_BLADE, true) == -1, "Collect and Conjure Blade cost X");
        check(isXCost(CardId::COLLECT) && isXCost(CardId::CONJURE_BLADE), "Collect and Conjure Blade are X-cost");
        check(getEnergyCost(CardId::VAULT, false) == 3 && getEnergyCost(CardId::VAULT, true) == 2, "Vault costs 3, 2 upgraded");
        check(getEnergyCost(CardId::CRESCENDO, false) == 1 && getEnergyCost(CardId::CRESCENDO, true) == 0, "Crescendo costs 1, 0 upgraded");
        check(getEnergyCost(CardId::DEUS_EX_MACHINA, false) == -2, "Deus Ex Machina is unplayable");
        check(getEnergyCost(CardId::FOREIGN_INFLUENCE, false) == 0 && getEnergyCost(CardId::HALT, true) == 0, "Foreign Influence and Halt cost 0");
        for (const auto id : {CardId::DECEIVE_REALITY, CardId::EMPTY_BODY, CardId::EMPTY_MIND, CardId::EVALUATE,
                              CardId::INDIGNATION, CardId::INNER_PEACE, CardId::JUDGMENT})
            check(getEnergyCost(id, false) == 1 && getEnergyCost(id, true) == 1, "the other skills cost 1 at both levels");
        for (const auto id : {CardId::ALPHA, CardId::BLASPHEMY, CardId::COLLECT, CardId::CONJURE_BLADE, CardId::CRESCENDO,
                              CardId::DEUS_EX_MACHINA, CardId::FOREIGN_INFLUENCE})
            check(doesCardExhaust(id, false) && doesCardExhaust(id, true), "these seven exhaust");
        for (const auto id : {CardId::DECEIVE_REALITY, CardId::EMPTY_BODY, CardId::EMPTY_MIND, CardId::EVALUATE, CardId::HALT,
                              CardId::INDIGNATION, CardId::INNER_PEACE, CardId::JUDGMENT})
            check(!doesCardExhaust(id, false), "the rest do not exhaust");
        check(doesCardSelfRetain(CardId::CRESCENDO, false), "Crescendo retains");
        check(!doesCardSelfRetain(CardId::BLASPHEMY, false) && doesCardSelfRetain(CardId::BLASPHEMY, true), "Blasphemy retains once upgraded");
        check(!isCardInnate(CardId::ALPHA, false) && isCardInnate(CardId::ALPHA, true), "Alpha is Innate once upgraded");
        check(cardTargetsEnemy(CardId::JUDGMENT, false) && !cardTargetsEnemy(CardId::INDIGNATION, false) &&
              !cardTargetsEnemy(CardId::FOREIGN_INFLUENCE, false), "only Judgement takes an enemy target");
    }

    for (const bool up : {false, true}) {
        {   // Alpha: a plain Beta shuffled into the draw pile, even when Alpha is upgraded.
            WatcherBattle b;
            fillDraw(b, 5);
            const int energy = b.battle.player.energy;
            play(b, CardId::ALPHA, up);
            check(b.battle.player.energy == energy - 1, "Alpha costs 1");
            check(b.battle.cards.drawPile.size() == 6 && countIn(b.battle.cards, CardId::BETA) == 1, "one Beta joined the draw pile");
            for (const auto &c : b.battle.cards.drawPile) check(c.getId() != CardId::BETA || !c.isUpgraded(), "the Beta is plain");
            check(exhausted(b, CardId::ALPHA), "Alpha exhausts");
        }
        {   // Blasphemy: Divinity (+3 energy on entry), then the end-turn death power; the next turn start is fatal.
            WatcherBattle b;
            const int energy = b.battle.player.energy;
            play(b, CardId::BLASPHEMY, up);
            check(b.battle.player.stance == Stance::DIVINITY, "Blasphemy enters Divinity");
            check(b.battle.player.energy == energy - 1 + 3, "Divinity's entry energy");
            check(b.battle.player.hasStatus<PS::BLASPHEMER>(), "Blasphemy applies EndTurnDeath");
            check(exhausted(b, CardId::BLASPHEMY), "Blasphemy exhausts");
            endTurn(b);
            check(b.battle.outcome == Outcome::PLAYER_LOSS, "the player dies at the start of the next turn");
        }
        {   // Collect: X (+1 upgraded) stacks; each recharge hands over an upgraded Miracle and spends one stack.
            WatcherBattle b;
            b.battle.player.energy = 3;
            play(b, CardId::COLLECT, up);
            check(b.battle.player.energy == 0, "Collect spends the whole pool");
            check(b.battle.player.getStatus<PS::COLLECT>() == (up ? 4 : 3), "Collect stacks X (+1 upgraded)");
            check(exhausted(b, CardId::COLLECT), "Collect exhausts");
            endTurn(b);
            check(b.battle.player.getStatus<PS::COLLECT>() == (up ? 3 : 2), "one stack is spent each turn");
            bool upgradedMiracle = false;
            for (int i = 0; i < b.battle.cards.cardsInHand; ++i) {
                upgradedMiracle |= b.battle.cards.hand[i].getId() == CardId::MIRACLE && b.battle.cards.hand[i].isUpgraded();
            }
            check(inHand(b, CardId::MIRACLE) == 1 && upgradedMiracle, "the Miracle is upgraded");
            endTurn(b);
            check(b.battle.player.getStatus<PS::COLLECT>() == (up ? 2 : 1) && inHand(b, CardId::MIRACLE) == 2,
                  "the unused Miracle is retained and a second one arrives");
        }
        {   // Lesson Learned draws one miscRng number over the upgradable master-deck cards when it kills, and none when the
            // list is empty or the target lives (LessonLearnedAction; found by the Watcher acceptance, truth counter 1 against 0)
            for (const int upgradable : {-1, 0, 1, 7}) {
                for (const bool kills : {true, false}) {
                    WatcherBattle b;
                    b.battle.player.energy = 3;
                    b.battle.player.masterDeckUpgradable = static_cast<std::int16_t>(upgradable);
                    b.battle.monsters.arr[0].curHp = kills ? 5 : 3000;
                    const int before = b.battle.miscRng.counter;
                    play(b, CardId::LESSON_LEARNED, up);
                    const int expected = kills && upgradable != 0 ? 1 : 0;
                    check(b.battle.miscRng.counter - before == expected, "Lesson Learned advances miscRng once per upgradable kill");
                    check(b.battle.player.masterDeckUpgradable == (expected && upgradable > 0 ? upgradable - 1 : upgradable),
                          "the picked master-deck card is no longer upgradable");
                }
            }
        }
        {   // Vault with an autoplay Power still queued (Mayhem): Vault is filed first, the queued card after it (found by the Watcher
            // acceptance: the engine filed Vault's UseCardAction as the emptied Power and aborted)
            WatcherBattle b;
            b.battle.player.energy = 3;
            CardQueueItem item(CardInstance(CardId::STUDY, false), 0, 3);
            item.autoplay = true;
            item.freeToPlay = true;
            b.battle.addToBotCard(item);
            play(b, CardId::VAULT, up);
            // Vault exhausts; the Study card was played and left no card in a pile
            check(b.battle.cards.exhaustPile.size() == 1 && b.battle.cards.exhaustPile[0].getId() == CardId::VAULT,
                  "Vault is exhausted, and the queued Power is not filed in its place");
        }
        {   // Vault: the extra turn is a turn the monsters sit out, so their own turn counters (Collector's turnsTaken, Hexaghost's)
            // stay where they were (found by the Watcher acceptance: the engine called the Collector's mega debuff a turn early).
            WatcherBattle b;
            b.battle.player.energy = 3;
            const int monsterTurn = b.battle.getMonsterTurnNumber();
            play(b, CardId::VAULT, up);
            check(b.battle.turn == 1 && b.battle.getMonsterTurnNumber() == monsterTurn, "a Vault turn is not a monster turn");
            endTurn(b);
            check(b.battle.turn == 2 && b.battle.getMonsterTurnNumber() == monsterTurn + 1, "the next turn the monsters take counts once");
        }
        {   // The recharge runs while DrawCardAction is built, so the Miracle reaches the hand before the drawn cards
            // (found by the Watcher acceptance: truth had it ahead of the draw, the engine behind it).
            WatcherBattle b;
            b.battle.player.energy = 3;
            play(b, CardId::COLLECT, up);
            fillDraw(b, 8);
            endTurn(b);
            check(b.battle.cards.cardsInHand > 1 && b.battle.cards.hand[0].getId() == CardId::MIRACLE &&
                  b.battle.cards.hand[0].isUpgraded(), "the Collect Miracle comes before the drawn cards");
        }
        {   // Collect with no energy: X = 0 does nothing for the base card, and 1 for the upgraded one.
            WatcherBattle b;
            b.battle.player.energy = 0;
            play(b, CardId::COLLECT, up);
            check(b.battle.player.getStatus<PS::COLLECT>() == (up ? 1 : 0), "X = 0 makes nothing; X + 1 = 1 upgraded");
        }
        {   // Collect with Chemical X: +2 on top of the energy.
            WatcherBattle b({RelicId::CHEMICAL_X}, false);
            b.battle.player.energy = 2;
            play(b, CardId::COLLECT, up);
            check(b.battle.player.getStatus<PS::COLLECT>() == 2 + 2 + (up ? 1 : 0), "Chemical X adds 2");
        }
        {   // Conjure Blade: an Expunger carrying X hits (X + 1 upgraded, Chemical X +2) goes to a random draw pile spot.
            WatcherBattle b;
            fillDraw(b, 5);
            b.battle.player.energy = 3;
            play(b, CardId::CONJURE_BLADE, up);
            check(b.battle.player.energy == 0, "Conjure Blade spends the whole pool");
            check(b.battle.cards.drawPile.size() == 6, "an Expunger joined the draw pile");
            int hits = -1;
            for (const auto &c : b.battle.cards.drawPile) {
                if (c.getId() == CardId::EXPUNGER) { hits = c.specialData; check(!c.isUpgraded(), "the Expunger is plain"); }
            }
            check(hits == (up ? 4 : 3), "the Expunger remembers X");
            check(exhausted(b, CardId::CONJURE_BLADE), "Conjure Blade exhausts");

            WatcherBattle zero;   // the card is made even for X = 0
            zero.battle.player.energy = 0;
            play(zero, CardId::CONJURE_BLADE, up);
            check(countIn(zero.battle.cards, CardId::EXPUNGER) == 1, "an Expunger even with no energy");

            WatcherBattle chem({RelicId::CHEMICAL_X}, false);
            chem.battle.player.energy = 1;
            play(chem, CardId::CONJURE_BLADE, up);
            int chemHits = -1;
            for (const auto &c : chem.battle.cards.drawPile) if (c.getId() == CardId::EXPUNGER) chemHits = c.specialData;
            check(chemHits == 1 + 2 + (up ? 1 : 0), "Chemical X adds 2");
        }
        {   // Crescendo: Wrath; retained, exhausts; 0 cost upgraded.
            WatcherBattle b;
            const int energy = b.battle.player.energy;
            play(b, CardId::CRESCENDO, up);
            check(b.battle.player.stance == Stance::WRATH, "Crescendo enters Wrath");
            check(b.battle.player.energy == energy - (up ? 0 : 1), "Crescendo cost");
            check(exhausted(b, CardId::CRESCENDO), "Crescendo exhausts");
            b.battle.cards.createTempCardInHand(CardInstance(CardId::CRESCENDO, up));
            endTurn(b);
            check(inHand(b, CardId::CRESCENDO) == 1, "Crescendo is retained");
        }
        {   // Deceive Reality: block 4 / 7 (Dexterity and Frail apply), then a plain Safety in hand.
            WatcherBattle b;
            b.battle.player.buff<PS::DEXTERITY>(2);
            play(b, CardId::DECEIVE_REALITY, up);
            check(b.battle.player.block == (up ? 7 : 4) + 2, "Deceive Reality block");
            check(inHand(b, CardId::SAFETY) == 1, "a Safety arrived");
            for (int i = 0; i < b.battle.cards.cardsInHand; ++i) check(!b.battle.cards.hand[i].isUpgraded(), "the Safety is plain");
            WatcherBattle frail;
            frail.battle.player.debuff<PS::FRAIL>(1, false);
            play(frail, CardId::DECEIVE_REALITY, up);
            check(frail.battle.player.block == (up ? 5 : 3), "Frail takes a quarter off");
        }
        {   // Empty Body: block 7 / 10, then Neutral, which leaves Wrath without a cost and Calm with +2 energy.
            WatcherBattle b;
            setStance(b, Stance::WRATH);
            const int energy = b.battle.player.energy;
            play(b, CardId::EMPTY_BODY, up);
            check(b.battle.player.block == (up ? 10 : 7) && b.battle.player.stance == Stance::NEUTRAL, "Empty Body from Wrath");
            check(b.battle.player.energy == energy - 1, "Empty Body costs 1");
            WatcherBattle calm;
            setStance(calm, Stance::CALM);
            const int calmEnergy = calm.battle.player.energy;
            play(calm, CardId::EMPTY_BODY, up);
            check(calm.battle.player.energy == calmEnergy - 1 + 2, "leaving Calm pays 2");
            WatcherBattle neutral;
            play(neutral, CardId::EMPTY_BODY, up);
            check(neutral.battle.player.block == (up ? 10 : 7) && neutral.battle.player.stance == Stance::NEUTRAL, "from Neutral nothing else happens");
        }
        {   // Empty Mind: draw 2 / 3, then Neutral.
            WatcherBattle b;
            fillDraw(b, 6);
            setStance(b, Stance::WRATH);
            play(b, CardId::EMPTY_MIND, up);
            check(b.battle.cards.cardsInHand == (up ? 3 : 2), "Empty Mind draws");
            check(b.battle.player.stance == Stance::NEUTRAL, "Empty Mind leaves the stance");
        }
        {   // Evaluate: block 6 / 10, then a plain Insight shuffled into the draw pile.
            WatcherBattle b;
            fillDraw(b, 5);
            play(b, CardId::EVALUATE, up);
            check(b.battle.player.block == (up ? 10 : 6), "Evaluate block");
            check(b.battle.cards.drawPile.size() == 6 && countIn(b.battle.cards, CardId::INSIGHT) == 1, "an Insight joined the draw pile");
            for (const auto &c : b.battle.cards.drawPile) check(c.getId() != CardId::INSIGHT || !c.isUpgraded(), "the Insight is plain");
            check(!exhausted(b, CardId::EVALUATE), "Evaluate does not exhaust");
        }
        {   // Halt: 3 / 4 block; in Wrath that plus the additional block, each worked out through Dexterity and Frail alone
            // (HaltAction adds this.block and this.magicNumber, which applyPowers computed from base 3 + 6 and 4 + 6 + 4).
            const int plain = up ? 4 : 3, extra = up ? 14 : 9;
            WatcherBattle b;
            const int energy = b.battle.player.energy;
            play(b, CardId::HALT, up);
            check(b.battle.player.block == plain && b.battle.player.energy == energy, "Halt in Neutral is free");
            WatcherBattle w;
            setStance(w, Stance::WRATH);
            play(w, CardId::HALT, up);
            check(w.battle.player.block == plain + extra, "Halt in Wrath");
            WatcherBattle d;
            d.battle.player.buff<PS::DEXTERITY>(2);
            setStance(d, Stance::WRATH);
            play(d, CardId::HALT, up);
            check(d.battle.player.block == (plain + 2) + (extra + 2), "Dexterity counts for both parts");
            WatcherBattle f;
            f.battle.player.buff<PS::DEXTERITY>(2);
            f.battle.player.debuff<PS::FRAIL>(1, false);
            setStance(f, Stance::WRATH);
            play(f, CardId::HALT, up);
            check(f.battle.player.block == (plain + 2) * 3 / 4 + (extra + 2) * 3 / 4, "Frail floors each part on its own");
        }
        {   // Inner Peace: Calm when not in Calm, otherwise draw 3 / 4. Nothing is both.
            WatcherBattle b;
            fillDraw(b, 8);
            play(b, CardId::INNER_PEACE, up);
            check(b.battle.player.stance == Stance::CALM && b.battle.cards.cardsInHand == 0, "Inner Peace from Neutral only changes stance");
            play(b, CardId::INNER_PEACE, up);
            check(b.battle.player.stance == Stance::CALM && b.battle.cards.cardsInHand == (up ? 4 : 3), "Inner Peace in Calm draws");
        }
        {   // Foreign Influence: three distinct attacks to pick from; the pick goes to the hand, free this turn when upgraded.
            WatcherBattle b;
            const auto before = b.battle.cardRandomRng.counter;
            play(b, CardId::FOREIGN_INFLUENCE, up);
            check(b.battle.inputState == InputState::CARD_SELECT && b.battle.cardSelectInfo.cardSelectTask == CardSelectTask::DISCOVERY,
                  "Foreign Influence opens a three-card pick");
            const auto &options = b.battle.cardSelectInfo.cards;
            for (int i = 0; i < 3; ++i) {
                check(getCardType(options[i]) == CardType::ATTACK, "every option is an attack");
                check(options[i] != CardId::FEED && options[i] != CardId::REAPER && options[i] != CardId::LESSON_LEARNED,
                      "healing attacks are left out");
                for (int j = i + 1; j < 3; ++j) check(options[i] != options[j], "the options are distinct");
            }
            const int used = b.battle.cardRandomRng.counter - before;
            check(used >= 6 && used % 2 == 0, "each try rolls the rarity and draws the shuffle seed from cardRandomRng");
            const CardId chosen = options[1];
            search::Action pick(search::ActionType::SINGLE_CARD_SELECT, 1);
            check(pick.isValidAction(b.battle), "the pick is a valid action");
            pick.execute(b.battle);
            check(b.battle.inputState == InputState::PLAYER_NORMAL, "the pick closes the screen");
            check(b.battle.cards.cardsInHand == 1 && b.battle.cards.hand[0].getId() == chosen, "the chosen attack is in hand");
            check(!b.battle.cards.hand[0].isUpgraded(), "the attack is plain");
            check(up ? b.battle.cards.hand[0].costForTurn == 0 : b.battle.cards.hand[0].costForTurn == b.battle.cards.hand[0].cost,
                  "only the upgraded card makes the pick free");
            check(exhausted(b, CardId::FOREIGN_INFLUENCE), "Foreign Influence exhausts");

            {   // With the map-level cardRng known the pick draws from it (CardGroup.getRandomCard(true, rarity)):
                // the stream advances once per try, the same seed gives the same options, another seed another ones.
                auto offered = [] (std::uint64_t seed, bool known, int &advanced) {
                    WatcherBattle w;
                    w.battle.cardRngKnown = known;
                    w.battle.cardRng = Random(seed);
                    const auto before = w.battle.cardRng.counter;
                    play(w, CardId::FOREIGN_INFLUENCE, false);
                    advanced = w.battle.cardRng.counter - before;
                    const auto &o = w.battle.cardSelectInfo.cards;
                    return std::array<CardId, 3>{o[0], o[1], o[2]};
                };
                int advanced = 0, none = 0, other = 0;
                const auto first = offered(1234, true, advanced);
                check(advanced >= 3, "every try draws its pick from cardRng");
                check(offered(1234, true, other) == first, "the same cardRng gives the same options");
                bool differs = false;
                for (std::uint64_t seed = 1; seed <= 20 && !differs; ++seed) differs = offered(seed, true, other) != first;
                check(differs, "a different cardRng gives other options");
                offered(1234, false, none);
                check(none == 0, "an unknown cardRng is left alone");
                // Java's pool leaves out every HEALING-tagged attack; Lesson Learned is the rare one the pool once kept
                // (found by the Watcher acceptance: truth offered Fiend Fire where the engine offered Unload).
                bool lesson = false;
                for (std::uint64_t seed = 1; seed <= 300; ++seed) {
                    for (const CardId id : offered(seed, true, other)) lesson = lesson || id == CardId::LESSON_LEARNED;
                }
                check(!lesson, "Lesson Learned is never offered");
            }

            {   // Nilry's Codex's pick is shuffled into the draw pile, also upgraded by Master Reality
                WatcherBattle c;
                c.battle.player.buff<PS::MASTER_REALITY>(1);
                c.battle.chooseCodexCard(CardId::EMPTY_BODY);
                check(c.battle.cards.drawPile.size() == 1 && c.battle.cards.drawPile[0].isUpgraded(), "Master Reality upgrades the Codex card");
            }
            {   // Master Reality upgrades the picked card, in hand or in the discard pile (found by the Watcher acceptance)
                WatcherBattle m;
                m.battle.player.buff<PS::MASTER_REALITY>(1);
                play(m, CardId::FOREIGN_INFLUENCE, up);
                search::Action(search::ActionType::SINGLE_CARD_SELECT, 0).execute(m.battle);
                check(m.battle.cards.cardsInHand == 1 && m.battle.cards.hand[0].isUpgraded(), "Master Reality upgrades the pick");
            }

            WatcherBattle full;   // a hand that is full when the pick resolves sends the card to the discard pile
            for (int i = 0; i < 8; ++i) full.battle.cards.createTempCardInHand(CardInstance(CardId::DEFEND_PURPLE));
            play(full, CardId::FOREIGN_INFLUENCE, up);
            full.battle.cards.createTempCardInHand(CardInstance(CardId::DEFEND_PURPLE));
            full.battle.cards.createTempCardInHand(CardInstance(CardId::DEFEND_PURPLE));
            check(full.battle.cards.cardsInHand == 10, "the hand is full");
            const CardId chosenFull = full.battle.cardSelectInfo.cards[0];
            search::Action(search::ActionType::SINGLE_CARD_SELECT, 0).execute(full.battle);
            check(full.battle.cards.cardsInHand == 10 && full.battle.cards.discardPile.size() == 1 &&
                  full.battle.cards.discardPile[0].getId() == chosenFull, "the pick goes to the discard pile");
        }
    }

    {   // Indignation: Wrath from any other stance; in Wrath 3 / 5 Vulnerable to every monster instead, and no stance change.
        for (const bool up : {false, true}) {
            WatcherBattle b;
            const int energy = b.battle.player.energy;
            play(b, CardId::INDIGNATION, up);
            check(b.battle.player.stance == Stance::WRATH && !b.battle.monsters.arr[0].hasStatus<MS::VULNERABLE>(),
                  "Indignation from Neutral only enters Wrath");
            check(b.battle.player.energy == energy - 1, "Indignation costs 1");
            play(b, CardId::INDIGNATION, up);
            check(b.battle.monsters.arr[0].getStatus<MS::VULNERABLE>() == (up ? 5 : 3), "Indignation in Wrath");
            check(b.battle.player.stance == Stance::WRATH, "and the stance stays");
        }
        for (const bool up : {false, true}) {   // every monster, each by its own queued ApplyPowerAction
            GameContext game(CharacterClass::WATCHER, 123, 20);
            game.relics = RelicContainer{};
            game.regainControlAction = [](GameContext &) {};
            BattleContext bc;
            bc.init(game, MonsterEncounter::TWO_LOUSE);
            bc.cards = CardManager{};
            bc.inputState = InputState::EXECUTING_ACTIONS; bc.executeActions();
            bc.player.energy = 10;
            check(bc.monsters.monsterCount == 2, "two lice");
            bc.addToBot(Actions::ChangeStance(Stance::WRATH));
            bc.inputState = InputState::EXECUTING_ACTIONS; bc.executeActions();
            bc.cards.createTempCardInHand(CardInstance(CardId::INDIGNATION, up));
            search::Action(search::ActionType::CARD, 0, 0).execute(bc);
            for (int i = 0; i < 2; ++i) {
                check(bc.monsters.arr[i].getStatus<MS::VULNERABLE>() == (up ? 5 : 3), "every monster is made Vulnerable");
            }
        }
    }

    {   // Judgement: a monster at or below 30 / 40 HP dies; block does not count; above the cutoff nothing happens.
        for (const bool up : {false, true}) {
            const int cutoff = up ? 40 : 30;
            for (const int delta : {0, 1}) {
                GameContext game(CharacterClass::WATCHER, 123, 20);
                game.relics = RelicContainer{};
                game.regainControlAction = [](GameContext &) {};
                BattleContext bc;
                bc.init(game, MonsterEncounter::TWO_LOUSE);
                bc.cards = CardManager{};
                bc.inputState = InputState::EXECUTING_ACTIONS; bc.executeActions();
                bc.player.energy = 10;
                bc.monsters.arr[0].curHp = bc.monsters.arr[0].maxHp = 500;
                bc.monsters.arr[1].maxHp = 500;
                bc.monsters.arr[1].curHp = cutoff + delta;
                bc.monsters.arr[1].block = 99;
                bc.cards.createTempCardInHand(CardInstance(CardId::JUDGMENT, up));
                search::Action play(search::ActionType::CARD, 0, 1);
                check(play.isValidAction(bc), "Judgement needs a target and has one");
                play.execute(bc);
                check(bc.player.energy == 9, "Judgement costs 1");
                check(bc.monsters.arr[1].isDeadOrEscaped() == (delta == 0), "the target dies at exactly the cutoff, not above it");
                check(bc.monsters.arr[0].curHp == 500 && !bc.monsters.arr[0].isDeadOrEscaped(), "the other monster is untouched");
                check(bc.outcome == Outcome::UNDECIDED, "the fight goes on");
            }
        }
        WatcherBattle last;   // the last monster falling ends the fight
        last.battle.monsters.arr[0].curHp = 30;
        play(last, CardId::JUDGMENT);
        check(last.battle.outcome == Outcome::PLAYER_VICTORY, "Judgement can win the fight");
    }

    {   // Deus Ex Machina: drawn, it exhausts itself first and then adds two (three upgraded) plain Miracles. The
        // order shows in a full hand: nine others plus Deus fill it, the exhaust frees one slot, one Miracle fits and
        // the next goes to the discard pile. Miracles first would send both to the discard pile.
        for (const bool up : {false, true}) {
            WatcherBattle b;
            for (int i = 0; i < 9; ++i) b.battle.cards.createTempCardInHand(CardInstance(CardId::DEFEND_PURPLE));
            b.battle.cards.createTempCardInDrawPile(0, CardInstance(CardId::DEUS_EX_MACHINA, up));
            b.battle.addToBot(Actions::DrawCards(1));
            b.drain();
            check(exhausted(b, CardId::DEUS_EX_MACHINA), "Deus Ex Machina exhausts itself when drawn");
            check(inHand(b, CardId::MIRACLE) == 1 && b.battle.cards.cardsInHand == 10, "one Miracle fits in the freed slot");
            int discardedMiracles = 0;
            for (const auto &c : b.battle.cards.discardPile) discardedMiracles += c.getId() == CardId::MIRACLE && !c.isUpgraded();
            check(discardedMiracles == (up ? 2 : 1), "the rest go to the discard pile, plain");

            WatcherBattle roomy;   // plenty of room: all the Miracles are in hand
            roomy.battle.cards.createTempCardInDrawPile(0, CardInstance(CardId::DEUS_EX_MACHINA, up));
            roomy.battle.addToBot(Actions::DrawCards(1));
            roomy.drain();
            check(inHand(roomy, CardId::MIRACLE) == (up ? 3 : 2) && roomy.battle.cards.cardsInHand == (up ? 3 : 2), "two Miracles, three upgraded");
        }
        WatcherBattle unplayable;
        unplayable.battle.cards.createTempCardInHand(CardInstance(CardId::DEUS_EX_MACHINA));
        check(!search::Action(search::ActionType::CARD, 0, 0).isValidAction(unplayable.battle), "Deus Ex Machina cannot be played");
    }

    std::cout << "watcher_skills_al: all checks passed\n";
    return 0;
}
