#pragma once
#include <atomic>
#include <stdexcept>

namespace p5 {
// Slot zero also covers the initial plan frame and work between dispatches.
constexpr int Count = 6;
inline thread_local std::atomic<int> tag{0};
inline int current() { return tag.load(std::memory_order_relaxed); }
}

namespace flow {
enum Site { Beam, Tree, Random, Other };
struct Scope {
    int old = p5::current();
    Scope(Site site, unsigned kind) {
        if (kind >= 5) throw std::logic_error("unknown action type");
        p5::tag.store(site * p5::Count + kind + 1, std::memory_order_relaxed);
    }
    ~Scope() { p5::tag.store(old, std::memory_order_relaxed); }
};
}
