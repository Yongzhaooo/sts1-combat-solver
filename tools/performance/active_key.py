from common import read,write,rep,engine
# Use the engine's live-field traversal with a lossless binary writer. Status
# amounts are sparse, so include the membership bitmap and not just their values.
h=read(engine/'StateDigest.h')
body=h[h.index('#define LEAF(m)'):h.index('} // namespace sts::digest')]
body+=h[h.index('        // digest: BattleContext'):h.index('        inline std::uint64_t stateDigest')]
body=rep(body,'            for (int k = 0; k < 256; ++k) {','''            std::array<unsigned char,32> map{};
            for (int k=0;k<256;++k) if(x.statusMap.contains(static_cast<PlayerStatus>(k))) map[k/8]|=1u<<(k%8);
            v.bytes.append(reinterpret_cast<const char*>(map.data()),map.size());
            for (int k = 0; k < 256; ++k) {''')
# All variable sequences have explicit lengths. Include unused potion slots too.
body=rep(body,'i < std::clamp(static_cast<int>(x.potionCapacity), 0, 5)','i < 5')
write('key.h','''#pragma once
namespace sts::p4key {
struct Walker {
    std::string bytes;
    int in(const char*,int=-1) {return 0;}
    template<class T> void leaf(const char*,const T& x,int=0,bool=false) {
        if constexpr(sts::digest::isBitset<T>) leaf("",x.to_ullong());
        else {
            static_assert(std::is_arithmetic_v<T>||std::is_enum_v<T>);
            bytes.append(reinterpret_cast<const char*>(&x),sizeof(T));
        }
    }
    template<class Get,class Set> void leafVia(const char*,Get get,Set,int,bool) { leaf("",get()); }
};
'''+body+'''
#undef LEAF
#undef LEAFW
#undef LEAF_RO
}
''')
