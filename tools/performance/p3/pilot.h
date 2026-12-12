#pragma once
#include "combat/StateDigest.h"
#include <atomic>
#include <unordered_map>
#include <memory>
#include <stdexcept>

namespace p3 {
using State=sts::BattleContext;
inline std::atomic<int> config{0};
inline thread_local int mode=0;
struct Counts {
    long long edges=0, moved=0, copied=0, mcts=0, restored=0, skippedMonsters=0;
    long long skippedCards=0, stored=0, hit=0, checked=0, executed=0, rewound=0;
};
inline thread_local Counts c;
inline void check(const State &actual, const State &expected) {
    ++c.checked;
    if (sts::digest::stateDigest(actual)!=sts::digest::stateDigest(expected))
        throw std::runtime_error("P3: differing live state");
}
inline void pile(std::vector<sts::CardInstance>& dst,const std::vector<sts::CardInstance>& src) {
    static_assert(std::is_trivially_copyable_v<sts::CardInstance>);
    if (src.size()==dst.size() && (src.empty() ||
        !std::memcmp(dst.data(),src.data(),src.size()*sizeof(sts::CardInstance)))) {
        c.skippedCards+=src.size();
    } else dst=src;
}
inline void restore(State& d,const State& s) {
    if (!(mode&2)) { d=s; return; }
    ++c.restored;
    // Generated field assignments. Compile fails on changed member counts.
    #include "restore.inc"
    if ((mode&8) && c.restored%127==1) check(d,s);
}
// Owned by a single portfolio call on one thread. Node zero is exactly this root.
// Missing, macro-derived or over-limit prefixes cannot become parents in the trie.
struct Entry { int id; std::shared_ptr<State> state; };
struct Tree {
    static constexpr int limit=1024;
    std::unordered_map<std::uint64_t,Entry> entries;
    static std::uint64_t key(int parent,unsigned bits) {
        return (std::uint64_t(parent)<<32)|bits;
    }
    void admit(std::uint64_t k, int &id, const State &b) {
        if (entries.size()>=limit || b.actionQueue.size || b.cardQueue.size ||
            b.inputState!=sts::InputState::PLAYER_NORMAL || b.outcome!=sts::Outcome::UNDECIDED) return;
        id=int(entries.size())+1;
        if (!entries.emplace(k,Entry{id,std::make_shared<State>(b)}).second)
            throw std::logic_error("duplicate admission");
        ++c.stored;
    }
};
}
