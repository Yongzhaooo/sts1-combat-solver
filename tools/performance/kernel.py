"""K1. A compact, reversible representation for the beam's private set."""
def transform(beam,tree,bc,*,pack=True,word_hash=True):
    start=beam.index('inline std::string_view bucketView(')
    end=beam.index('inline std::string bucket(',start)
    old=beam[start:end]
    i=old.index('        const int key[5]')
    j=old.index('    };',i)
    new=old[:i]+'''        // Preserve exactly the low 49 bits read by P2's five-field decoder.
        scalar(k & ((std::uint64_t{1} << 49) - 1));
'''+old[j:]
    new=new.replace('+ 20 * (b.cards.cardsInHand','+ 8 * (b.cards.cardsInHand')
    # The original encoder is only reachable via the standalone differential check.
    if pack:
        beam=beam[:start]+old.replace('bucketView(', 'referenceView(')+new+beam[end:]
    if not word_hash:
        return beam,tree,bc
    needle='inline const std::string_view &bucketKey'
    assert beam.count(needle)==beam.count('std::hash<std::string_view>{}(n.key)')==1
    beam=beam.replace(needle,'''// Byte equality remains authoritative. memcpy handles unaligned keys.
inline std::size_t hashWords(std::string_view key) {
    constexpr std::uint64_t mul = 0x9e3779b185ebca87ULL;
    std::uint64_t h = key.size() * mul;
    const char *p = key.data();
    std::size_t remaining = key.size();
    for (; remaining >= 8; p += 8, remaining -= 8) {
        std::uint64_t word;
        std::memcpy(&word,p,8);
        h ^= word;
        h = ((h << 27) | (h >> 37)) * mul;
    }
    if (remaining) {
        std::uint64_t tail = 0;
        std::memcpy(&tail,p,remaining);
        h = (h ^ tail) * mul;
    }
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdULL;
    return h ^ (h >> 33);
}
'''+needle).replace('std::hash<std::string_view>{}(n.key)','hashWords(n.key)')
    return beam,tree,bc

def checks(native, *, pack=True):
    needle='PYBIND11_MODULE(overlay_search, m) {'
    assert native.count(needle)==1
    decode = '''
    m.def("_keys",[](const BattleContext& b){
        auto old=loop_beam::referenceView(b), now=loop_beam::bucketView(b);
        return py::make_tuple(py::bytes(old.data(),old.size()),py::bytes(now.data(),now.size()),
            b.cards.cardsInHand,b.cards.drawPile.size(),b.cards.discardPile.size());
    });''' if pack else ''
    return native.replace(needle,needle+decode+'''
    m.def("_collide",[](){
        std::array<std::string,256> data;
        loop_beam::KeySet set;
        for(int i=0;i<256;++i){
            data[i]=std::string(128,'x')+char(i);
            if(!set.insert({data[i],0}).second) return false;
        }
        for(auto& s:data)if(set.insert({s,0}).second)return false;
        if(set.size()!=256)return false;
        set.clear();
        return set.size()==0 && set.insert({data[0],0}).second;
    });''')
