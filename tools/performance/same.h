// Included in the two equality experiments only. Never copy a vector as raw bytes.
#include <algorithm>
#include <array>
#include <cstring>
#include <type_traits>
#include <vector>

namespace same {
#if SAME_AUDIT
struct Counts {
    unsigned long long visits=0, nonempty=0, length=0, identical=0, equal=0, elements=0, skipped=0;
};
inline thread_local std::array<std::array<Counts, 3>, 3> counts{};

// Test values independently of padding. Bindings fail to compile on a changed field count.
inline bool fields(const sts::CardInstance &x, const sts::CardInstance &y) {
    const auto &[id, upgraded, free, retain, uid, data, cost, turn, exhaust] = x;
    return id==y.id && upgraded==y.upgraded && free==y.freeToPlayOnce && retain==y.retain &&
        uid==y.uniqueId && data==y.specialData && cost==y.cost && turn==y.costForTurn &&
        exhaust==y.exhaust;
}
inline bool fields(const sts::Player::PowerRef &x, const sts::Player::PowerRef &y) {
    const auto &[status, id] = x;
    const auto &[other, bomb] = y;
    return status==other && id==bomb;
}
inline bool fields(const sts::Player::Bomb &x, const sts::Player::Bomb &y) {
    const auto &[id, turns, damage] = x;
    const auto &[other, time, amount] = y;
    return id==other && turns==time && damage==amount;
}
#endif

template<class T>
inline void assign(std::vector<T> &d, const std::vector<T> &s, int site, int field) {
    static_assert(std::is_trivially_copyable_v<T>);
    const bool length = d.size()==s.size();
    const bool identical = length && (s.empty() ||
        std::memcmp(d.data(), s.data(), s.size()*sizeof(T))==0);
#if SAME_AUDIT
    auto &c = counts[site][field];
    ++c.visits;
    if (!s.empty()) {
        ++c.nonempty;
        c.elements += s.size();
        c.length += length;
        c.identical += identical;
        c.skipped += identical ? s.size() : 0;
        // Recheck all accepted skips. A padding difference may only cost a missed skip.
        const bool equal = length && std::equal(s.begin(), s.end(), d.begin(),
            [](const T &a, const T &b){return fields(a,b);});
        if (identical && !equal) throw std::logic_error("false equality");
        c.equal += equal;
    }
#endif
    if (!identical) d = s;
}

#if SAME_AUDIT
template<class T, class Change>
inline bool check(Change change) {
    counts = {};
    std::vector<T> d(2), s(2);
    std::memcpy(d.data(), s.data(), s.size()*sizeof(T));
    assign(d,s,0,0);
    change(s.back());
    if (fields(d.back(),s.back())) return false;
    assign(d,s,0,0);
    if (!fields(d.back(),s.back())) return false;
    s.pop_back();
    assign(d,s,0,0);
    if (d.size()!=1) return false;
    s.clear();
    assign(d,s,0,0);
    assign(d,s,0,0);
    const auto &c = counts[0][0];
    return d.empty() && c.visits==5 && c.nonempty==3 && c.length==2 &&
        c.identical==1 && c.equal==1 && c.elements==5 && c.skipped==2;
}
inline bool selfTest() {
    return check<sts::CardInstance>([](auto &v){++v.uniqueId;}) &&
        check<sts::CardInstance>([](auto &v){v.exhaust=!v.exhaust;}) &&
        check<sts::Player::PowerRef>([](auto &v){++v.bombId;}) &&
        check<sts::Player::Bomb>([](auto &v){++v.turns;});
}
#endif
} // namespace same
#undef SAME_AUDIT
