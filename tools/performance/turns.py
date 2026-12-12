"""P5 worker-cycle sampling by action. No per-callback counters in this build."""
from common import lab, read, rep, write
from dispatch_sites import beam, native, tree

# Keep the same OS sampling mechanism and only substitute the tag dictionary.
observer = read(lab/'p5/observer.h')
start = observer.index('        const char *phases[]=')
stop = observer.index('        int n=0;', start)
observer = observer[:start] + '''        const char *phases[]={"beam","tree","random","other"};
        const char *parts[]={"outside","card","potion","single","multi","end"};
''' + observer[stop:]
observer = rep(observer, 'auto key=std::string(phases[i/Count])+"."+parts[i%Count];',
               'auto key=i==0 ? std::string("outside") : std::string(phases[i/Count])+"."+parts[i%Count];')
write('observer.h', observer)
native = rep(native, 'PYBIND11_MODULE(overlay_search, m) {', '''#include "observer.h"
PYBIND11_MODULE(overlay_search, m) {
    using Kind = sts::search::ActionType;
    static_assert(int(Kind::CARD)==0 && int(Kind::POTION)==1 && int(Kind::SINGLE_CARD_SELECT)==2
                  && int(Kind::MULTI_CARD_SELECT)==3 && int(Kind::END_TURN)==4);
    p5::rate = 500;
    m.def("_turn_tags", [](){
        std::vector<int> result{p5::current()};
        {
            flow::Scope first(flow::Random, unsigned(Kind::END_TURN));
            result.push_back(p5::current());
            { flow::Scope second(flow::Beam, unsigned(Kind::CARD)); result.push_back(p5::current()); }
            result.push_back(p5::current());
        }
        result.push_back(p5::current());
        return result;
    });''')
native = rep(native, 'progressIndex=index;', 'progressIndex=index; p5::Observer observe;')
native = rep(native, 'out["loop_beam_ran"]', 'out["_stats"]=observe.report();\n        out["loop_beam_ran"]')
header = '#include "probe.h"\n'
write('native.cpp', header + native)
write('loop_beam.h', beam)
write('BattleScumSearcher2.cpp', header + tree)
