"""Split the existing exclusive cycle observer by beam pass without counting actions."""
import json
from common import read, rep, src, write
import breakdown

header = read(src/'probe.h')
# Keep tree and rollout indices unchanged. Beam scopes inherit the enclosing pass.
names = ('plan', 'cycle', 'tree', 'random', 'w32', 'w128', 'w512', 'w2048', 'shorten')
header = rep(header, '"plan","beam","tree","random"', ','.join(map(json.dumps, names)))
header = rep(header, 'Random=3*Count };', '''Random=3*Count, W32=4*Count, W128=5*Count,
    W512=6*Count, W2048=7*Count, Shorten=8*Count, Slots=9*Count };
inline Phase passPhase(int width, bool shorten) {
    if(shorten && width==128) return Shorten;
    if(!shorten) switch(width) {
        case 8: return Beam;
        case 32: return W32;
        case 128: return W128;
        case 512: return W512;
        case 2048: return W2048;
    }
    throw std::logic_error("unrecognized pass");
}''')
header = rep(header, 'site == Other ? 0 : (int(site)+1)*p5::Count',
             'site == Beam ? old-old%p5::Count : site == Other ? 0 : (int(site)+1)*p5::Count')
write('probe.h', header)
write('observer.h', rep(read(src/'observer.h'), '4*Count', 'Slots', 3))
write('loop_beam.h', rep(read(src/'loop_beam.h'), 'measureBeam(p5::Beam)',
                         'measureBeam(p5::passPhase(width, playWeight!=0))'))
write('native.cpp', rep(read(src/'native.cpp'), '    p5::rate=500;', '''    p5::rate=500;
    m.def("_width_scopes", [](){
        std::vector<std::string> result;
        auto mark=[&](){result.push_back(p5::label(p5::current()));};
        {
            p5::Frame phase(p5::passPhase(2048,false)), part(p5::Copy);
            mark();
            { flow::Scope action(flow::Beam,0); mark(); }
            mark();
        }
        {
            p5::Frame phase(p5::passPhase(128,true));
            flow::Scope action(flow::Beam,4); mark();
        }
        mark();
        return result;
    });'''))
