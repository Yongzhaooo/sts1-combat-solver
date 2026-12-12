"""Diagnose cross-process prefix cache variance without changing cache placement."""
from common import src, lab, read, rep, write
import writes  # Generates the same physical dispatch counters.

write('counters.h', read(lab/'writes/counters.h') + '''
namespace replay {
struct Audit {
    unsigned long long skipped[5]{};
    unsigned long long hash = 14695981039346656037ULL;
    void append(unsigned long long value) {
        hash = (hash ^ value) * 1099511628211ULL;
    }
};
inline thread_local Audit audit;
}
''')
tree = read(src/'BattleScumSearcher2.cpp')
tree = rep(tree, '    std::size_t skipped = 0;', '''    std::size_t skipped = 0;
    bool createdFirst = false;''')
tree = rep(tree, '            cached = std::move(next);', '''            cached = std::move(next);
            createdFirst = true;''')
# A first-edge cache miss executes action zero while constructing the snapshot.
tree = rep(tree, '    state = *start;', '''    auto &trace = replay::audit;
    trace.append(actionStack.size());
    for (std::size_t i=0; i<actionStack.size(); ++i) {
        const auto &a = actionStack[i];
        trace.append(a.bits);
        if (i < skipped && !(createdFirst && i == 0)) {
            const auto k = unsigned(a.getActionType());
            if (k >= 5) throw std::logic_error("unknown skipped action");
            ++trace.skipped[k];
        }
    }
    state = *start;''')
tree = rep(tree, 'edge.action.executeEnumerated(state);',
           'trace.append(edge.action.bits); edge.action.executeEnumerated(state);')
write('BattleScumSearcher2.cpp', tree)
native = rep(read(src/'native.cpp'), 'flow::record = {};', 'flow::record = {}; replay::audit = {};')
native = rep(native, 'out["_stats"]=rows;', '''py::dict skipped;
        for (int i=0; i<5; ++i) skipped[py::str(kinds[i])] = replay::audit.skipped[i];
        rows["_skipped"]=skipped;
        rows["_hash"]=replay::audit.hash;
        out["_stats"]=rows;''')
write('native.cpp', native)
