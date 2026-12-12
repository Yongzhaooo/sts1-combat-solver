"""Offline source generator for K2. Run via build.py."""
from common import read, write, rep, ov, gen, src, engine, lab
here=lab/'k2'
replace=rep
import k1, active_key
old=src
b=read(old/'loop_beam.h')
b=b[:b.index('// BattleContext objects owned')] + b[b.index('// Root gate (layer 1)'):]
b=rep(b,'struct Node {\n    std::shared_ptr<BattleContext> state;',read(here/'pool.inc')+'\nstruct Node {\n    StatePool::State state;')
b=rep(b,'Node repeatCycle(const Node &start','Node repeatCycle(StatePool &pool, const Node &start')
b=rep(b,'repeatCycle(parent,','repeatCycle(pool,parent,')
for obj in ['start','out']:
    b=rep(b,f'std::make_shared<BattleContext>(*{obj}.state)',f'pool.clone(*{obj}.state)')
b=rep(b,'{true, v, child.state, actions(child.path)}','{true, v, std::make_shared<BattleContext>(*child.state), actions(child.path)}')
b=rep(b,'std::vector<Node> frontier{{std::make_shared<BattleContext>(root), nullptr, 0}};', '''std::vector<Node> frontier;
    frontier.push_back(Node{pool.clone(root),nullptr,0});
    std::vector<Node*> promoted;''')
i=b.index('            pending.push_back(parent);')
j=b.index('                    auto &b = *child.state;',i)
b=b[:i]+read(here/'batch.inc').rstrip()+'\n'+b[j:]
b=rep(b,'const auto advance = [&](Node &n) { materialize(n); next.push_back(Node{n.state, n.path, n.powers}); };','''// Later lanes and turn quotas still read the full candidate array.
        // seen admits each key just once. Transfer after every reader is done.
        promoted.clear();
        const auto advance = [&](Node &n) { promoted.push_back(&n); };''')
b=rep(b,'        frontier.swap(next);','''        for (auto* node : promoted) {
            if (!node->state) throw std::logic_error("duplicate promotion");
            materialize(*node);
            next.push_back(Node{std::move(node->state),std::move(node->path),node->powers});
#ifdef K2_AUDIT
            ++counters.selected;
#endif
        }
        promoted.clear();
        frontier.swap(next);''')
write('loop_beam.h',b)
n=read(old/'native.cpp')
n=rep(n,'#include "loop_beam.h"','''#ifdef K2_AUDIT
#include "combat/StateDigest.h"
#include "key.h"
#endif
#include "loop_beam.h"''')
n=rep(n,'PYBIND11_MODULE(overlay_search, m) {','PYBIND11_MODULE(overlay_search, m) {\n#ifdef K2_AUDIT\n'+read(here/'tests.inc')+'\n#endif')
n=rep(n,'progressIndex=index;', '''progressIndex=index;
#ifdef K2_AUDIT
        loop_beam::counters={};
#endif''')
fields='batches edges moved checked movedChecks menus deferred selected'.split()
n=rep(n,'        out["loop_beam_ran"]','''        if(loop_beam::poolStates)throw std::logic_error("state pool leak");
#ifdef K2_AUDIT
        py::dict counts;
'''+''.join(f'        counts["{k}"]=loop_beam::counters.{k};\n' for k in fields)+'''        out["_stats"]=counts;
#endif
        out["loop_beam_ran"]''')
write('native.cpp',n)
