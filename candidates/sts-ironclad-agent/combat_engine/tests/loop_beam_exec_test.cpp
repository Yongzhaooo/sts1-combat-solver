// Self-check for the rescue beam's execution shortcuts (overlay/loop_beam.h): bucket keys must preserve all fields, state recycling
// must be indistinguishable from a fresh copy, the shared score features must equal the one-shot score, and a pass must be
// repeatable and replayable.
#include <cassert>
#include <iostream>
#include "combat/BattleContext.h"
#include "combat/StateDigest.h"
#include "game/GameContext.h"
#include "sim/search/BattleScumSearcher2.h"

using namespace sts;
#include "../../../../overlay/growth_gate.h"
#include "../../../../overlay/loop_beam.h"

// Independent lexicographic order and five-field representation from v0.9.4, packed only after sorting.
static std::string referenceBucket(const BattleContext &b) {
    std::string s;
    s.reserve(128 + 20 * (b.cards.cardsInHand + b.cards.drawPile.size() + b.cards.discardPile.size()));
    const auto scalar = [&](auto value) { s.append(reinterpret_cast<const char *>(&value), sizeof(value)); };
    scalar(b.turn); scalar(b.player.curHp); scalar(b.player.block); scalar(b.player.energy);
    scalar(b.player.statusBits0); scalar(b.player.statusBits1); scalar(b.player.strength);
    scalar(int(b.player.sundialCounter)); scalar(b.player.cardsPlayedThisTurn);
    scalar(b.player.powerOrder.size());
    for (auto p : b.player.powerOrder) {
        scalar(int(p.status));
        scalar(b.player.statusMap.contains(p.status) ? b.player.statusMap.at(p.status) : 0);
    }
    scalar(b.monsters.monsterCount);
    for (int i = 0; i < b.monsters.monsterCount; ++i) {
        const auto &m = b.monsters.arr[i];
        scalar(m.curHp); scalar(m.block); scalar(int(m.moveHistory[0]));
        scalar(m.uniquePower0); scalar(m.uniquePower1); scalar(m.strength); scalar(m.vulnerable);
    }
    using CardKey = std::array<int,5>;
    const auto card = [](const CardInstance &c) -> CardKey {
        return {int(c.getId()), int(c.isUpgraded()), int(c.cost), int(c.costForTurn), int(c.specialData)};
    };
    const auto write = [&](const CardKey &c) {
        std::uint64_t key = static_cast<std::uint16_t>(c[0]);
        key = key * 2 + c[1];
        key = key * 256 + (c[2] + 128);
        key = key * 256 + (c[3] + 128);
        scalar(key * 65536 + (c[4] + 32768));
    };
    std::array<CardKey,10> hand;
    for (int i = 0; i < b.cards.cardsInHand; ++i) hand[i] = card(b.cards.hand[i]);
    std::sort(hand.begin(), hand.begin() + b.cards.cardsInHand);
    scalar(b.cards.cardsInHand);
    for (int i = 0; i < b.cards.cardsInHand; ++i) write(hand[i]);
    scalar(b.cards.drawPile.size());
    for (const auto &c : b.cards.drawPile) write(card(c));
    std::vector<CardKey> discard;
    for (const auto &c : b.cards.discardPile) discard.push_back(card(c));
    std::sort(discard.begin(), discard.end());
    scalar(discard.size());
    for (const auto &c : discard) write(c);
    return s;
}

static BattleContext fresh(MonsterEncounter encounter) {
    GameContext game(CharacterClass::IRONCLAD, 123, 0);
    BattleContext battle;
    battle.init(game, encounter);
    return battle;
}

// Plays legal actions (rotating through the edges) `steps` times; every state on the way goes into `trail`.
static BattleContext advanced(MonsterEncounter encounter, int steps, std::vector<BattleContext> &trail) {
    auto battle = fresh(encounter);
    battle.executeActions();
    search::BattleScumSearcher2 enumerator(battle);
    search::RolloutNode legal;
    for (int i = 0; i < steps && battle.outcome == Outcome::UNDECIDED && battle.inputState == InputState::PLAYER_NORMAL; ++i) {
        enumerator.enumerateActionsForNode(legal, battle);
        if (legal.edges.empty()) break;
        legal.edges[std::size_t(i) % legal.edges.size()].action.execute(battle);
        trail.push_back(battle);
    }
    return battle;
}

int main() {
    std::vector<BattleContext> trail;
    const auto a = advanced(MonsterEncounter::CULTIST, 5, trail), b = advanced(MonsterEncounter::CULTIST, 9, trail);
    for (const auto &state : trail) assert(loop_beam::bucket(state) == referenceBucket(state));
    // Even forced hash collisions must retain distinct keys across table growth.
    loop_beam::KeySet keys;
    std::array<std::string, 128> values;
    for (std::size_t i = 0; i < values.size(); ++i) {
        values[i] = std::string(32, 'x') + char(i);
        assert(keys.insert({values[i], 0}).second);
    }
    for (const auto &v : values) assert(!keys.insert({v, 0}).second);
    keys.clear();
    assert(keys.insert({values[0], 0}).second);
    loop_beam::StatePool pool(8);
    // A recycled object (dirtied by a different state first) equals a plain copy.
    for (int round = 0; round < 3; ++round) {
        auto dirty = pool.clone(a);
        dirty->turn += 7;
        dirty->player.curHp -= 3;
        dirty->cards.drawPile.clear();
        dirty.reset();
        auto x = pool.clone(b), y = std::make_shared<BattleContext>(b);
        assert(loop_beam::bucket(*x) == loop_beam::bucket(*y));
        assert(x->turn == y->turn && x->player.curHp == y->player.curHp && x->cards.drawPile.size() == y->cards.drawPile.size());
        loop_beam::Node nx{x, nullptr, 1}, ny{y, nullptr, 1};
        for (int lane = 0; lane < 3; ++lane) assert(loop_beam::score(nx, lane) == loop_beam::score(ny, lane, loop_beam::features(*y)));
    }
    // A motif starts after the previous matching play and ends at the newest one.
    loop_beam::Node chain{std::make_shared<BattleContext>(a), nullptr, 0};
    const auto play = [&](int id) {
        chain.path = loop_beam::makePath(chain.path, {0, id, a.turn, CardId::STRIKE_RED});
    };
    for (int i = 0; i < 12; ++i) play(i);
    assert(loop_beam::cycle(chain).empty());
    play(1);
    const auto motif = loop_beam::cycle(chain);
    assert(motif.size() == 11 && motif.back() == chain.path.get());
    for (int i = 0; i < 10; ++i) assert(motif[i]->card == i + 2);
    play(0);
    assert(loop_beam::cycle(chain).empty());  // The earlier play is just outside the lookback.
    play(0);
    assert(loop_beam::cycle(chain).size() == 1);
    ++chain.state->turn;
    assert(loop_beam::cycle(chain).empty());
    // A pass is repeatable and its win replays on a fresh copy to the same outcome.
    const auto value = [](const BattleContext &s) { return double(s.player.curHp); };
    const auto never = [] { return false; };
    // Stop between siblings. A fresh pass must see the original root and no retained pool states.
    const auto initial = digest::stateDigest(a);
    const auto pooled = loop_beam::poolStates;
    loop_beam::Best interrupted;
    loop_beam::stats = {};
    loop_beam::pass(a, 32, 20000, value, [] { return loop_beam::stats.transitions == 3; }, interrupted);
    assert(loop_beam::stats.transitions == 3 && loop_beam::poolStates == pooled);
    assert(digest::stateDigest(a) == initial);
    loop_beam::Best first, second;
    loop_beam::stats = {};
    loop_beam::pass(a, 32, 20000, value, never, first);
    const auto transitions = loop_beam::stats.transitions;
    loop_beam::stats = {};
    loop_beam::pass(a, 32, 20000, value, never, second);
    assert(transitions == loop_beam::stats.transitions && transitions > 0);
    assert(digest::stateDigest(a) == initial && loop_beam::poolStates == pooled);
    assert(first.found == second.found && first.actions == second.actions);
    if (first.found) {
        BattleContext replay(a);
        for (int bits : first.actions) search::Action(static_cast<std::uint32_t>(bits)).execute(replay);
        assert(replay.outcome == Outcome::PLAYER_VICTORY && replay.player.curHp == first.state->player.curHp);
    }
    // A matching deck should still get a normal beam against Time Eater.
    auto eater = fresh(MonsterEncounter::TIME_EATER);
    eater.executeActions();
    auto control = fresh(MonsterEncounter::CULTIST);
    control.executeActions();
    for (auto *root : {&eater, &control}) {
        root->cards = CardManager{};
        for (int i = 0; i < 2; ++i) {
            auto &card = root->cards.hand[root->cards.cardsInHand++];
            card = CardInstance(CardId::FLASH_OF_STEEL);
            card.uniqueId = i;
        }
        assert(loop_gate::matches(*root) != 0);
    }
    assert(loop_beam::cyclePotential(control) && loop_gate::runnable(control));
    assert(loop_gate::timeWarp(eater));
    assert(!loop_beam::cyclePotential(eater) && !loop_gate::runnable(eater));
    const auto before = digest::stateDigest(eater);
    loop_beam::stats = {};
    loop_beam::Best ordinary;
    loop_beam::pass(eater, 8, 128, value, never, ordinary, true);
    assert(loop_beam::stats.transitions > 0 && loop_beam::stats.macroAttempts == 0);
    assert(loop_beam::poolStates == pooled && digest::stateDigest(eater) == before);
    loop_beam::Node node{std::make_shared<BattleContext>(eater), nullptr, 0};
    node.path = loop_beam::makePath(nullptr, {0, 0, eater.turn, CardId::FLASH_OF_STEEL});
    loop_beam::stats = {};
    auto repeated = loop_beam::repeatCycle(node, {node.path.get()}, 100, never,
                                           [](const loop_beam::Node &) { assert(false); });
    assert(repeated.state == node.state && repeated.path == node.path);
    assert(loop_beam::stats.macroAttempts == 0 && loop_beam::stats.transitions == 0);
    std::cout << "PASS: bucket bytes, state recycling, shared score features, repeatable replayable pass (" << trail.size() << " states)\n";
}
