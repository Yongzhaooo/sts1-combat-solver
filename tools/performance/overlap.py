"""Generate a read-only, per-request transition observer. Every action still runs."""
from common import read, write, rep, ov, lab
import active_key

native = rep(read(ov/'native.cpp'), '#include "loop_beam.h"', '''#include "combat/StateDigest.h"
#include "key.h"
#include <unordered_map>
#include <tuple>
#include "loop_beam.h"''')
marker = '// BattleContext objects owned by this thread'
beam = rep(read(ov/'loop_beam.h'), marker, read(lab/'overlap.inc') + '\n' + marker)
beam = rep(beam, '    StatePool pool(16 * std::size_t(width)',
           '''    auto &ledger = overlap::slots.at(progressIndex);
    const int observedWidth = playWeight ? -width : width;
    auto &tally = ledger.rows[observedWidth];
    StatePool pool(16 * std::size_t(width)''')
beam = rep(beam, '                for (auto edge : legal(*current.state)) {',
           '''                const auto &menu = legal(*current.state);
                for (auto edge : menu) {''')
beam = rep(beam, 'a.execute(*child.state); ++stats.transitions;',
           '''a.execute(*child.state); ++stats.transitions;
                    ledger.observe(tally, observedWidth, current, menu, a.bits, *child.state);''')
beam = rep(beam, '++stats.transitions; ++stats.macroActions; ++played;',
           '++stats.transitions; ++stats.macroActions; ++played; ++overlap::slots.at(progressIndex).macros;')
native = rep(native, 'PYBIND11_MODULE(overlay_search, m) {', '''PYBIND11_MODULE(overlay_search, m) {
    m.def("_new_batch", [](){for (auto &s:loop_beam::overlap::slots) s = {};});
    m.def("_overlap_test", &loop_beam::overlap::test);''')
native = rep(native, '        progressIndex=index;', '''        progressIndex=index;
        auto &ledger=loop_beam::overlap::slots.at(index);
        ledger.begin({&root,allowedMask,recovery,killThieves,generatedPotions,bossFast,
                      smokeOpening,bounded,lossThreshold}, simulations);''')
native = rep(native, '        out["loop_beam_ran"]', '''        py::dict observation, widths;
        for (auto &[width,c] : ledger.rows) {
            widths[py::str(std::to_string(width))] = py::make_tuple(
                c.all,c.blocked,c.sampled,c.unknown,c.fresh,c.budget,c.width,c.local,
                c.budgetOther,c.widthOther,c.localOther);
        }
        observation["widths"]=widths;
        observation["macros"]=ledger.macros;
        observation["ordinal"]=ledger.ordinal;
        observation["budget"]=ledger.budget;
        observation["bytes"]=ledger.bytes;
        observation["records"]=ledger.table.size();
        out["_stats"]=observation;
        out["loop_beam_ran"]''')
write('native.cpp',native)
write('loop_beam.h',beam)
