"""Offline source generator for P3. Run via build.py."""
from common import read, write, rep, ov, gen, src, engine, lab
here=lab/'p3'
replace=rep
# Direct typed assignment even for queues, callbacks and vectors. No copying raw BC bytes.
from members import members,cards
inc=[]
for field,names in [('',members),('cards.',cards),('monsters.','monstersAlive monsterCount arr extraRollMoveOnTurn skipTurn')]:
    target='d.'+field[:-1] if field else 'd'
    inc.append('{ auto& ['+','.join('x'+str(i) for i in range(len(names.split())))+']='+target+'; }')
    for name in names.split():
        k=field+name
        if k in ('cards','monsters'):
            continue
        if k=='monsters.arr':
            inc.append("""static_assert(std::is_trivially_copyable_v<sts::Monster>);
    for (size_t i=0;i<d.monsters.arr.size();++i) {
        auto &to=d.monsters.arr[i]; const auto &from=s.monsters.arr[i];
        if (std::memcmp(&to,&from,sizeof(to))) to=from;
        else ++c.skippedMonsters;
    }""")
        elif k.endswith('Pile'):
            inc.append(f'pile(d.{k},s.{k});')
        else:
            inc.append(f'd.{k}=s.{k};')
write('restore.inc','\n'.join(inc))
m=read(gen/'BattleScumSearcher2.cpp')
m=replace(m,'using namespace sts;', '#include "pilot.h"\nusing namespace sts;')
m=replace(m,'    state = *start;', '    ++p3::c.mcts; p3::c.rewound+=skipped; p3::restore(state,*start);')
write('BattleScumSearcher2.cpp',m)
beam=read(ov/'loop_beam.h')
beam=replace(beam,'    bool deferred = false;', '    bool deferred = false;\n    int prefix=-1;')
beam=replace(beam,'        *p = src;', '        p3::restore(*p,src);')
beam=replace(beam,'int winFloor = -1, SameVictory sameVictory = nullptr, NearVictory near = {}) {', 'int winFloor = -1, SameVictory sameVictory = nullptr, NearVictory near = {}, p3::Tree *tree=nullptr) {')
beam=replace(beam,'    // Buffers reused by every layer', '    if(tree) frontier.front().prefix=0;\n    // Buffers reused by every layer')
start=beam.index('            pending.push_back(parent);')
end=beam.index('                    auto &b = *child.state;',start)
beam=beam[:start]+read(here/'edge.inc').rstrip()+'\n'+beam[end:]
beam=replace(beam,'next.push_back(Node{n.state, n.path, n.powers});','next.push_back(Node{n.state, n.path, n.powers}); next.back().prefix=n.prefix;')
beam=replace(beam,'    stats = prior;',"""    struct ScopedTree : p3::Tree { ~ScopedTree() { poolStates-=entries.size(); } } shared;
    stats = prior;""")
beam=replace(beam,'        pass(root, width, cap, value, cancelled, best, macros);',
             '        pass(root,width,cap,value,cancelled,best,macros,0,-1,nullptr,{},(p3::mode&4)?&shared:nullptr);')
write('loop_beam.h',beam)
n=read(ov/'native.cpp')
n=replace(n,'#include "loop_beam.h"','#include "pilot.h"\n#include "loop_beam.h"')
n=replace(n,'PYBIND11_MODULE(overlay_search, m) {','''PYBIND11_MODULE(overlay_search, m) {
    m.def("_p3",[](int flags){ p3::config=flags; });''')
n=replace(n,'        progressIndex=index;', '''        progressIndex=index;
        p3::mode=p3::config.load(); p3::c={};''')
keys="edges moved copied mcts restored skippedMonsters skippedCards stored hit checked executed rewound".split()
n=replace(n,'        out["loop_beam_ran"]', '''        py::dict counters;
        counters["stateBytes"]=sizeof(BattleContext);
        '''+' '.join(f'counters["{k}"]=p3::c.{k};' for k in keys)+'''
        out["_stats"]=counters;
        out["loop_beam_ran"]''')
write('native.cpp',n)
