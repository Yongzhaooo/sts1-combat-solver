// W-powers: the twelve Watcher power cards, read off cards/purple/*.java. The statuses and hooks they apply
// are covered by watcher_status, watcher_stance_hooks and watcher_scry; here every card is checked for its
// printed cost, Ethereal and Innate flags, the amount it applies at both levels, and one hook that proves the
// power reaches the next turn the way Java runs it.
#include "watcher_battle.h"
#include <iostream>
#include <string>

using namespace sts;

static void endTurn(WatcherBattle &b) {
    search::Action(search::ActionType::END_TURN).execute(b.battle);
}

static void fillDraw(WatcherBattle &b, int count) {
    for (int i = 0; i < count; ++i) {
        b.battle.cards.createTempCardInDrawPile(static_cast<int>(b.battle.cards.drawPile.size()), CardInstance(CardId::STRIKE_PURPLE));
    }
}

static int count(const WatcherBattle &b, CardId id) {
    int n = 0;
    const auto &cm = b.battle.cards;
    for (int i = 0; i < cm.cardsInHand; ++i) n += cm.hand[i].getId() == id;
    for (const auto &c : cm.drawPile) n += c.getId() == id;
    for (const auto &c : cm.discardPile) n += c.getId() == id;
    return n;
}

// Plays one card from an otherwise empty hand and returns the energy it cost.
static int play(WatcherBattle &b, CardId id, bool up) {
    const int energy = b.battle.player.energy;
    b.hit(id, up);
    return energy - b.battle.player.energy;
}

WATCHER_TEST_MAIN

int run() {
    {
        // Printed cost, Ethereal and Innate, base and upgraded (the card constructors and upgrade() methods).
        struct Row { CardId id; int cost; int upCost; bool ethereal; bool upEthereal; bool innate; bool upInnate; };
        const Row rows[] = {
            {CardId::BATTLE_HYMN,     1, 1, false, false, false, true},   // upgrade: isInnate
            {CardId::DEVA_FORM,       3, 3, true,  false, false, false},  // upgrade: isEthereal = false
            {CardId::DEVOTION,        1, 1, false, false, false, false},
            {CardId::ESTABLISHMENT,   1, 1, false, false, false, true},   // upgrade: isInnate
            {CardId::FASTING,         2, 2, false, false, false, false},
            {CardId::FORESIGHT,       1, 1, false, false, false, false},
            {CardId::LIKE_WATER,      1, 1, false, false, false, false},
            {CardId::MASTER_REALITY,  1, 0, false, false, false, false},  // upgradeBaseCost(0)
            {CardId::MENTAL_FORTRESS, 1, 1, false, false, false, false},
            {CardId::NIRVANA,         1, 1, false, false, false, false},
            {CardId::RUSHDOWN,        1, 0, false, false, false, false},  // upgradeBaseCost(0)
            {CardId::STUDY,           2, 1, false, false, false, false},  // upgradeBaseCost(1)
        };
        for (const auto &r : rows) {
            for (const bool up : {false, true}) {
                const std::string who = std::string(cardEnumStrings[static_cast<int>(r.id)]) + (up ? "+ " : " ");
                auto must = [&](bool value, const char *why) { check(value, (who + why).c_str()); };
                const CardInstance c(r.id, up);
                must(c.getType() == CardType::POWER, "is a Power");
                must(c.cost == (up ? r.upCost : r.cost), "printed cost");
                must(c.isEthereal() == (up ? r.upEthereal : r.ethereal), "Ethereal flag");
                must(isCardInnate(r.id, up) == (up ? r.upInnate : r.innate), "Innate flag");
                WatcherBattle b;
                must(play(b, r.id, up) == (up ? r.upCost : r.cost), "playing the card pays its cost");
            }
        }
    }

    {
        // Battle Hymn: BattleHymnPower(1) at both levels; the next turn start makes a Smite per stack.
        for (const bool up : {false, true}) {
            WatcherBattle b;
            play(b, CardId::BATTLE_HYMN, up);
            check(b.battle.player.getStatus<PS::BATTLE_HYMN>() == 1, "Battle Hymn applies 1");
            play(b, CardId::BATTLE_HYMN, up);
            check(b.battle.player.getStatus<PS::BATTLE_HYMN>() == 2, "and stacks");
            endTurn(b);
            check(count(b, CardId::SMITE) == 2, "two stacks make two Smites at the next turn start");
        }
    }

    {
        // Deva Form: DevaPower(1) at both levels; a second copy stacks. The recharge schedule belongs to
        // watcher_status; here the recharges confirm the card feeds it.
        for (const bool up : {false, true}) {
            WatcherBattle b;
            play(b, CardId::DEVA_FORM, up);
            check(b.battle.player.getStatus<PS::DEVA>() == 1, "Deva Form applies 1");
            endTurn(b);
            check(b.battle.player.energy == 3 + 1, "the first recharge pays 1");
            endTurn(b);
            check(b.battle.player.energy == 3 + 2, "the second pays 2");
            play(b, CardId::DEVA_FORM, up);
            check(b.battle.player.getStatus<PS::DEVA>() == 2, "a second copy stacks to 2");
            endTurn(b);
            check(b.battle.player.energy == 3 + 4, "and the next recharge pays 4");
        }
    }

    {
        // Devotion: DevotionPower(2), upgradeMagicNumber(1) -> 3. At turn start (post draw) it gives that much Mantra.
        for (const bool up : {false, true}) {
            const int amount = up ? 3 : 2;
            WatcherBattle b;
            play(b, CardId::DEVOTION, up);
            check(b.battle.player.getStatus<PS::DEVOTION>() == amount, "Devotion amount");
            endTurn(b);
            check(b.battle.player.getStatus<PS::MANTRA>() == amount, "one turn start gives that much Mantra");
            endTurn(b);
            check(b.battle.player.getStatus<PS::MANTRA>() == 2 * amount, "and so does the next");
        }
    }

    {
        // Establishment: EstablishmentPower(1) at both levels; a retained hand card is one cheaper from then on.
        for (const bool up : {false, true}) {
            WatcherBattle b;
            play(b, CardId::ESTABLISHMENT, up);
            check(b.battle.player.getStatus<PS::ESTABLISHMENT>() == 1, "Establishment applies 1");
            b.battle.cards.createTempCardInHand(CardInstance(CardId::SMITE));
            const int smite = b.battle.cards.hand[0].uniqueId;
            endTurn(b);
            bool found = false;
            for (int i = 0; i < b.battle.cards.cardsInHand; ++i) {
                const auto &c = b.battle.cards.hand[i];
                if (c.uniqueId == smite) {
                    found = true;
                    check(c.cost == 0, "the retained Smite costs 0");
                }
            }
            check(found, "Smite retains");
        }
    }

    {
        // Fasting (Java Fasting2): Strength and Dexterity (3, upgraded 4), then EnergyDownPower(1).
        for (const bool up : {false, true}) {
            const int amount = up ? 4 : 3;
            WatcherBattle b;
            play(b, CardId::FASTING, up);
            check(b.battle.player.getStatus<PS::STRENGTH>() == amount, "Strength");
            check(b.battle.player.getStatus<PS::DEXTERITY>() == amount, "Dexterity");
            check(b.battle.player.getStatus<PS::FASTING>() == 1, "EnergyDown 1");
            endTurn(b);
            check(b.battle.player.energy == 3 - 1, "the next turn starts with 1 less energy");
            endTurn(b);
            check(b.battle.player.energy == 3 - 1, "and so does every later turn");
        }
        {
            WatcherBattle b;   // two copies stack the energy loss
            play(b, CardId::FASTING, false);
            play(b, CardId::FASTING, false);
            check(b.battle.player.getStatus<PS::FASTING>() == 2, "EnergyDown stacks");
            endTurn(b);
            check(b.battle.player.energy == 3 - 2, "two stacks cost 2 energy a turn");
        }
        {
            WatcherBattle b;   // LoseEnergyAction floors the pool at 0
            b.battle.player.debuff<PS::FASTING>(5, false);
            endTurn(b);
            check(b.battle.player.energy == 0, "the loss stops at 0");
        }
        {
            WatcherBattle b;   // EnergyDownPower is a debuff: Artifact absorbs it, the two buffs still land
            b.battle.player.buff<PS::ARTIFACT>(1);
            play(b, CardId::FASTING, false);
            check(!b.battle.player.hasStatus<PS::FASTING>() && b.battle.player.getStatus<PS::ARTIFACT>() == 0,
                  "Artifact blocks EnergyDown and is used up");
            check(b.battle.player.getStatus<PS::STRENGTH>() == 3 && b.battle.player.getStatus<PS::DEXTERITY>() == 3,
                  "Strength and Dexterity are not debuffs");
            endTurn(b);
            check(b.battle.player.energy == 3, "so the next turn is full");
        }
    }

    {
        // Foresight (Java Wireheading): ForesightPower(3), upgradeMagicNumber(1) -> 4. The next turn opens a scry of that size.
        for (const bool up : {false, true}) {
            WatcherBattle b;
            play(b, CardId::FORESIGHT, up);
            check(b.battle.player.getStatus<PS::FORESIGHT>() == (up ? 4 : 3), "Foresight amount");
            fillDraw(b, 12);
            endTurn(b);
            check(b.battle.inputState == InputState::CARD_SELECT, "the turn start opens a card select");
            check(b.battle.cardSelectInfo.cardSelectTask == CardSelectTask::SCRY, "it is a scry");
            check(b.battle.cardSelectInfo.pickCount == (up ? 4 : 3), "of that many cards");
        }
    }

    {
        // Like Water: LikeWaterPower(5), upgradeMagicNumber(2) -> 7. Block at the end of the turn, Calm only.
        // The same turn is played with and without the card (Barricade keeps the block), so the monster cancels out.
        for (const bool up : {false, true}) {
            const int amount = up ? 7 : 5;
            auto blockAfterTurn = [&](bool withCard, bool calm) {
                WatcherBattle b;
                b.battle.player.buff<PS::BARRICADE>(1);
                if (withCard) {
                    play(b, CardId::LIKE_WATER, up);
                    check(b.battle.player.getStatus<PS::LIKE_WATER>() == amount, "Like Water amount");
                }
                if (calm) b.hit(CardId::VIGILANCE);
                const int block = b.battle.player.block;
                endTurn(b);
                return b.battle.player.block - block;
            };
            check(blockAfterTurn(true, true) - blockAfterTurn(false, true) == amount, "Calm at the end of the turn pays the amount");
            check(blockAfterTurn(true, false) == blockAfterTurn(false, false), "Neutral pays nothing");
        }
    }

    {
        // Master Reality: MasterRealityPower, no amount; cards the game then creates are upgraded.
        for (const bool up : {false, true}) {
            WatcherBattle b;
            play(b, CardId::MASTER_REALITY, up);
            check(b.battle.player.hasStatus<PS::MASTER_REALITY>(), "Master Reality is applied");
            Actions::MakeTempCardInHand(CardId::MIRACLE).actFunc(b.battle);
            check(b.battle.cards.hand[b.battle.cards.cardsInHand - 1].isUpgraded(), "a made card is upgraded");
        }
    }

    {
        // Mental Fortress: MentalFortressPower(4), upgradeMagicNumber(2) -> 6. Block on every real stance change.
        for (const bool up : {false, true}) {
            const int amount = up ? 6 : 4;
            WatcherBattle b;
            play(b, CardId::MENTAL_FORTRESS, up);
            check(b.battle.player.getStatus<PS::MENTAL_FORTRESS>() == amount, "Mental Fortress amount");
            b.hit(CardId::VIGILANCE);   // block 8, then Calm
            check(b.battle.player.block == 8 + amount, "Vigilance: its own block, then the stance change pays");
            b.hit(CardId::VIGILANCE);   // already Calm: no change, no payment
            check(b.battle.player.block == 8 + amount + 8, "staying in the same stance pays nothing");
        }
    }

    {
        // Nirvana: NirvanaPower(3), upgradeMagicNumber(1) -> 4. Block on every scry, even with nothing to show.
        for (const bool up : {false, true}) {
            WatcherBattle b;
            play(b, CardId::NIRVANA, up);
            check(b.battle.player.getStatus<PS::NIRVANA>() == (up ? 4 : 3), "Nirvana amount");
            b.battle.addToBot(Actions::ScryAction(2));
            b.drain();
            check(b.battle.player.block == (up ? 4 : 3), "a scry of an empty pile still pays");
        }
    }

    {
        // Rushdown (Java Adaptation): RushdownPower(2) at both levels; entering Wrath draws that many, other stances none.
        for (const bool up : {false, true}) {
            WatcherBattle b;
            play(b, CardId::RUSHDOWN, up);
            check(b.battle.player.getStatus<PS::RUSHDOWN>() == 2, "Rushdown applies 2");
            fillDraw(b, 6);
            b.hit(CardId::VIGILANCE);
            check(b.battle.cards.cardsInHand == 0, "entering Calm draws nothing");
            b.hit(CardId::ERUPTION);
            check(b.battle.cards.cardsInHand == 2, "Eruption into Wrath draws 2");
        }
    }

    {
        // Study: StudyPower(1) at both levels; each turn end shuffles an Insight into the draw pile.
        for (const bool up : {false, true}) {
            WatcherBattle b;
            play(b, CardId::STUDY, up);
            check(b.battle.player.getStatus<PS::STUDY>() == 1, "Study applies 1");
            fillDraw(b, 12);
            endTurn(b);
            check(count(b, CardId::INSIGHT) == 1, "one Insight after one turn end");
            endTurn(b);
            check(count(b, CardId::INSIGHT) == 2, "two after the next");
        }
    }

    std::cout << "watcher powers: Battle Hymn, Deva Form, Devotion, Establishment, Fasting, Foresight, Like Water, Master Reality, "
                 "Mental Fortress, Nirvana, Rushdown, Study\n";
    return 0;
}
