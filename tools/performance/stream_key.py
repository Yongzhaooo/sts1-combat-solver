"""SSE2 copy and hash pilot against the compact K1 key on x64."""
from common import lab, ov, read, rep, variant, write
from kernel import checks, transform

beam, _, _ = transform(read(ov/'loop_beam.h'), None, None)
beam = rep(beam, '    StatePool pool(16 * std::size_t(width)',
           '    stream_key::Pass samplePass(width);\n    StatePool pool(16 * std::size_t(width)')
beam = rep(beam, '''        std::memcpy(copy, view.data(), view.size());
        n.key = std::string_view(copy, view.size());
        n.keyHash = hashWords(n.key);''', '''        n.keyHash = stream_key::store(copy,view);
        n.key = std::string_view(copy,view.size());
        if(stream_key::wide) stream_key::samples.at(progressIndex).take(view);''')
write('stream_key.h', read(lab/'stream_key.h'))
native = rep(checks(read(ov/'native.cpp')), '#include "loop_beam.h"',
             '#include "stream_key.h"\n#include "loop_beam.h"')
marker = 'PYBIND11_MODULE(overlay_search, m) {'
native = rep(native, marker, '''namespace stream_key {
using namespace loop_beam;
template<bool fused>
double replay(const std::vector<std::string_view> &keys, size_t bytes, int loops,
              std::vector<unsigned char> &decisions, bool verify) {
    std::vector<char> arena(bytes);
    KeySet seen;
    auto start=std::chrono::steady_clock::now();
    for(int i=0;i<loops;++i) {
        seen.clear();
        char *p=arena.data();
        size_t j=0;
        for(auto key:keys) {
            size_t h;
            if constexpr(fused) h=store(p,key);
            else {std::memcpy(p,key.data(),key.size()); h=hashWords({p,key.size()});}
            if(verify && (std::memcmp(p,key.data(),key.size()) || (fused && h!=scalar(key))))
                throw std::logic_error("copied key or hash differs");
            decisions[j++]=seen.insert({std::string_view(p,key.size()),h}).second;
            p+=key.size();
        }
    }
    return std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
}
}
''' + marker + '''
    m.def("_stream_check", &stream_key::check);
    m.def("_stream_bench", [](){
        using namespace stream_key;
        size_t bytes=0,calls=0;
        std::vector<std::string_view> keys;
        for(const auto &sample:samples) {
            calls+=sample.calls;
            bytes+=sample.bytes;
            for(auto &k:sample.keys) keys.push_back(k);
        }
        if(keys.empty()) throw std::logic_error("no width 2048 keys");
        std::vector<unsigned char> base(keys.size()), actual(keys.size());
        replay<false>(keys,bytes,1,base,true);
        replay<true>(keys,bytes,1,actual,true);
        if(base!=actual) throw std::logic_error("membership changed");
        py::list rounds;
        for(int i=0;i<6;++i) {
            double time[2];
            for(int slot=0;slot<2;++slot) {
                bool fused=(slot+i)%2;
                time[fused]=fused ? replay<true>(keys,bytes,24,actual,false)
                                  : replay<false>(keys,bytes,24,actual,false);
                if(base!=actual) throw std::logic_error("membership changed");
            }
            rounds.append(py::make_tuple(time[0],time[1]));
        }
        return py::make_tuple(calls,keys.size(),bytes,24,rounds);
    });''')
if variant == 'stream_fast':
    beam = rep(beam, '    stream_key::Pass samplePass(width);\n', '')
    beam = rep(beam, '\n        if(stream_key::wide) stream_key::samples.at(progressIndex).take(view);', '')
write('native.cpp',native)
write('loop_beam.h',beam)
