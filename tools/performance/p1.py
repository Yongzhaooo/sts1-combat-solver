"""Offline source generator for P1. Run via build.py."""
from common import read, write, rep, ov, gen, src, engine, lab
here=lab/'p1'
replace=rep
overlay=ov
native = (overlay/'native.cpp').read_text(encoding='utf8')
beam = (overlay/'loop_beam.h').read_text(encoding='utf8')
helper = """
// One immutable imported root per handle. Each live branch owns a distinct index.
// No concurrent access to the same slot. Reset only after the worker pool drains.
using Policy = std::tuple<const BattleContext*, unsigned, int, bool, bool, bool>;
struct SavedPass { Stats end; Best best; };
struct History { Policy policy{}; std::map<int,SavedPass> completed; };
inline std::array<History,32> history;
inline thread_local long long reused = 0;
inline thread_local int hits = 0;
"""
checkpoint = """
        // Only full, deterministic passes from a matching prefix may be reused.
        // Leave the caller's MCTS comparison, cap, growth gate and plateau test in place.
        auto &past = history.at(progressIndex).completed;
        const auto it = past.find(width);
        if (canReuse && it != past.end() && it->second.end.transitions < cap) {
            search_profile::Scope timing("reuse", width, &stats.transitions);
            reused += it->second.end.transitions - stats.transitions;
            ++hits;
            stats = it->second.end;
            best = it->second.best;
        } else {
            pass(root, width, cap, value, cancelled, best, macros);
            if (canReuse && stats.transitions < cap && !cancelled())
                past[width] = SavedPass{stats,best};
            canReuse = false; // avoid mixing later checkpoints with a different prefix
        }
"""
# A new prefix without any saved passes may record all widths on this first traversal.
checkpoint = checkpoint.replace('canReuse && stats.transitions < cap','canSave && stats.transitions < cap')
def replace(text, a, z):
    assert text.count(a)==1,a
    return text.replace(a,z)

marker = '// Widths 32, 128, 512, 2048'
beam = replace(beam,marker,helper+marker)
beam = replace(beam,'    stats = prior;',"""    stats = prior;
    const bool canSave = !cyclePotential(root) && !best.found && !prior.transitions && !r11Mask
        && !beamOnlyPerSim && !fastBoss && !heartFight && !smokeProbe;
    bool canReuse = canSave;""")
beam = replace(beam,'        pass(root, width, cap, value, cancelled, best, macros);',checkpoint)
native = replace(native,'PYBIND11_MODULE(overlay_search, m) {','''PYBIND11_MODULE(overlay_search, m) {
    m.def("_new_batch", [](){ for (auto &h:loop_beam::history) h = {}; });''')
native = replace(native,'        progressIndex=index;','''        progressIndex=index;
        loop_beam::reused=0; loop_beam::hits=0;
        auto &priorSlot=loop_beam::history.at(index);
        loop_beam::Policy signature{&root,allowedMask,recovery,killThieves,generatedPotions,bossFast};
        if(priorSlot.policy!=signature) { priorSlot.completed.clear(); priorSlot.policy=signature; }''')
native = replace(native,'        out["loop_beam_ran"]','''        out["saved_steps"]=loop_beam::reused;
        out["saved_passes"]=loop_beam::hits;
        out["loop_beam_ran"]''')
for k,v in [('native.cpp',native),('loop_beam.h',beam)]:
    (src/k).write_text(v,encoding='utf8')
