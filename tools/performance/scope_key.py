"""Select SIMD for all passes or just width 2048 in one offline binary."""
from common import lab, ov, read, rep, write
from kernel import checks, transform

header, marker, _ = read(lab/'stream_key.h').partition('// Only collect within one benchmark process.')
if not marker:
    raise ValueError('stream key header changed')
write('stream_key.h', header + '''
// Set during module initialization, before any worker can enter a pass.
inline bool all = false;
inline thread_local bool fused = false;
inline thread_local int scalarPasses = 0, fusedPasses = 0;
struct Scope {
    bool old = fused;
    explicit Scope(int width) {
        fused = all || width == 2048;
        if(fused) ++fusedPasses; else ++scalarPasses;
    }
    ~Scope() { fused = old; }
};
} // namespace stream_key
''')
beam, _, _ = transform(read(ov/'loop_beam.h'), None, None)
beam = rep(beam, '    StatePool pool(16 * std::size_t(width)',
           '''    stream_key::Scope keyScope(width);
    StatePool pool(16 * std::size_t(width)''')
beam = rep(beam, '''        std::memcpy(copy, view.data(), view.size());
        n.key = std::string_view(copy, view.size());
        n.keyHash = hashWords(n.key);''', '''        n.key = std::string_view(copy, view.size());
        if(stream_key::fused) n.keyHash = stream_key::store(copy,view);
        else {
            std::memcpy(copy, view.data(), view.size());
            n.keyHash = hashWords(n.key);
        }''')
native = rep(checks(read(ov/'native.cpp')), '#include "loop_beam.h"',
             '#include "stream_key.h"\n#include "loop_beam.h"')
marker = 'PYBIND11_MODULE(overlay_search, m) {'
native = rep(native, marker, marker + '''
    auto mode = py::module_::import("os").attr("environ").attr("get")("P5_KEY_SCOPE","").cast<std::string>();
    if(mode!="wide" && mode!="all") throw std::logic_error("set P5_KEY_SCOPE to wide or all");
    stream_key::all = mode=="all";
    m.attr("_key_scope") = mode;
    m.def("_stream_check", &stream_key::check);''')
native = rep(native, 'progressIndex=index;', '''progressIndex=index;
        stream_key::scalarPasses=stream_key::fusedPasses=0;''')
native = rep(native, '        out["loop_beam_ran"]', '''        py::dict counts;
        counts["scalar_passes"]=stream_key::scalarPasses;
        counts["fused_passes"]=stream_key::fusedPasses;
        out["_stats"]=counts;
        out["loop_beam_ran"]''')
write('native.cpp',native)
write('loop_beam.h',beam)
