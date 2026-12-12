#pragma once
#include <algorithm>
#include <stdexcept>

namespace flow {
using Count = unsigned long long;
enum Site { Beam, Tree, Random, Other, Sites };
constexpr int kinds = 5;
struct Counts {
    Count actions = 0, cards = 0, monsters = 0, depth[5]{};
    int peak = 0;
    void observe(int n) {
        if (n < 1) throw std::logic_error("empty callback queue");
        peak = std::max(peak, n);
        ++depth[n == 1 ? 0 : n <= 4 ? 1 : n <= 8 ? 2 : n <= 16 ? 3 : 4];
    }
};
struct Record {
    Counts groups[Sites][kinds]{};
    Counts outside{};
};
inline thread_local Record record;
inline thread_local Counts *current = &record.outside;

struct Scope {
    Counts *previous = current;
    Scope(Site site, unsigned kind) {
        if (kind >= kinds) throw std::logic_error("unknown native action");
        current = &record.groups[site][kind];
        ++current->actions;
    }
    ~Scope() { current = previous; }
};
}
