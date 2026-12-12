"""Member cost sampler and separate state-copy audit, both outside the installed runtime."""
from common import gen, lab, ov, read, rep, src, variant, write
from copy_layout import assignments

profile = variant == 'copy_members'
audit = variant == 'copy_audit'
same = variant in ('same_skip', 'same_audit')
if profile:
    import breakdown
    beam, tree, native = (read(src/name) for name in
                          ('loop_beam.h', 'BattleScumSearcher2.cpp', 'native.cpp'))
    beam = rep(beam, '++poolStates; p5::Frame measureCopy(p5::Copy);',
               '++poolStates; p5::Frame measureCopy(p5::Fresh);')
else:
    beam, tree, native = read(ov/'loop_beam.h'), read(gen/'BattleScumSearcher2.cpp'), read(ov/'native.cpp')

header = '''#pragma once
#include <stdexcept>
#include "combat/BattleContext.h"
'''
if profile:
    header += '#include "probe.h"\n'
elif audit:
    header += '#include "combat/StateDigest.h"\n'
elif same:
    header += '#define SAME_AUDIT ' + str(int(variant == 'same_audit')) + '\n'
    header += read(lab/'same.h') + '\n'
header += '''namespace copy_parts {
using State = sts::BattleContext;
enum Site { Beam, Restore, Save };
'''
if audit:
    header += '''struct Counts {
    unsigned long long assignments=0, checked=0, draw=0, discard=0, exhaust=0, grows=0;
    unsigned long long monsters=0, hand=0, callbacks=0, cardQueue=0;
};
inline thread_local Counts sites[3];
inline void check(const State &d, const State &s) {
    if (sts::digest::stateDigest(d)!=sts::digest::stateDigest(s))
        throw std::logic_error("live state mismatch after assignment");
}
'''
header += 'inline void assign(State &d, const State &s, Site site) {\n'
if audit:
    header += '''    auto &c=sites[site];
    ++c.assignments;
    c.grows += (d.cards.drawPile.capacity() < s.cards.drawPile.size())
             + (d.cards.discardPile.capacity() < s.cards.discardPile.size())
             + (d.cards.exhaustPile.capacity() < s.cards.exhaustPile.size());
    c.draw += s.cards.drawPile.size();
    c.discard += s.cards.discardPile.size();
    c.exhaust += s.cards.exhaustPile.size();
    c.monsters += s.monsters.monsterCount;
    c.hand += s.cards.cardsInHand;
    c.callbacks += s.actionQueue.size;
    c.cardQueue += s.cardQueue.size;
'''
body = assignments(profile)
if same:
    for i, field in enumerate(('cards.exhaustPile', 'player.powerOrder', 'player.bombs')):
        body = rep(body, f'd.{field} = s.{field};',
                   f'same::assign(d.{field}, s.{field}, site, {i});')
header += body + '\n'
if audit:
    header += '''    if ((c.assignments - 1) % 4093 == 0) {
        check(d,s);
        ++c.checked;
    }
'''
write('copy_fields.h', header + '}\n}\n')
native = rep(native, '#include "loop_beam.h"', '#include "copy_fields.h"\n#include "loop_beam.h"')
tree = rep(tree, 'using namespace sts;', '#include "copy_fields.h"\nusing namespace sts;')
beam = rep(beam, '*p = src;', 'copy_parts::assign(*p, src, copy_parts::Beam);')
tree = rep(tree, 'state = *start;', 'copy_parts::assign(state, *start, copy_parts::Restore);')
tree = rep(tree, '*saveSlot->state = state;', 'copy_parts::assign(*saveSlot->state, state, copy_parts::Save);')

if variant == 'same_audit':
    native = rep(native, 'PYBIND11_MODULE(overlay_search, m) {', '''PYBIND11_MODULE(overlay_search, m) {
    m.def("_same_test", &same::selfTest);''')
    native = rep(native, 'progressIndex=index;', 'progressIndex=index; same::counts = {};')
    native = rep(native, '        out["loop_beam_ran"]', '''        py::dict audit;
        const char *names[]={"beam","restore","save"};
        for (int i=0; i<3; ++i) {
            py::list rows;
            for (const auto &c : same::counts[i])
                rows.append(py::make_tuple(c.visits, c.nonempty, c.length, c.identical,
                                           c.equal, c.elements, c.skipped));
            audit[py::str(names[i])] = rows;
        }
        out["_stats"]=audit;
        out["loop_beam_ran"]''')
if audit:
    native = rep(native, 'PYBIND11_MODULE(overlay_search, m) {', '''PYBIND11_MODULE(overlay_search, m) {
    m.def("_copy_test", [](const BattleContext &s) {
        BattleContext d(s);
        copy_parts::check(d, s);
        d.player.curHp ^= 1;
        try { copy_parts::check(d, s); }
        catch (const std::logic_error &) { return true; }
        return false;
    });''')
    native = rep(native, 'progressIndex=index;',
                 'progressIndex=index; for (auto &c : copy_parts::sites) c={};')
    native = rep(native, '        out["loop_beam_ran"]', '''        py::dict audit;
        const char *names[]={"beam","restore","save"};
        for (int i=0; i<3; ++i) {
            const auto &c=copy_parts::sites[i];
            audit[py::str(names[i])]=py::make_tuple(c.assignments,c.checked,c.draw,c.discard,
                c.exhaust,c.grows,c.monsters,c.hand,c.callbacks,c.cardQueue);
        }
        audit["bytes"]=py::make_tuple(sizeof(BattleContext),sizeof(root.player),sizeof(root.player.statusMap),
            sizeof(root.monsters),sizeof(root.cards),sizeof(root.cards.hand[0]),
            sizeof(root.actionQueue),sizeof(root.cardQueue));
        out["_stats"]=audit;
        out["loop_beam_ran"]''')
write('native.cpp', native)
write('loop_beam.h', beam)
write('BattleScumSearcher2.cpp', tree)
