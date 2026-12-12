#pragma once
#include <stdexcept>

namespace flow {
enum Site { Beam, Tree, Random, Other };
using Count = unsigned long long;
struct Counts {
    Count actions = 0, callbacks = 0, front = 0, back = 0, simple = 0, grow = 0;
    Count cardPush = 0, draw = 0, discard = 0;
};
struct Record {
    Counts groups[4][5]{};
    Counts outside{};
};
inline thread_local Record record;
inline thread_local Counts *current = &record.outside;

struct Scope {
    Counts *previous = current;
    Scope(Site site, unsigned kind) {
        if (kind >= 5) throw std::logic_error("unknown action type");
        current = &record.groups[site][kind];
        ++current->actions;
    }
    ~Scope() { current = previous; }
};
}
