// Inside loop_beam. No lookup supplies a successor to the solver.
namespace overlap {
using State = sts::BattleContext;
using Policy = std::tuple<const State*,unsigned,int,bool,bool,bool,bool,bool,int>;
inline bool eligible(const State &s) {
    return s.inputState==InputState::PLAYER_NORMAL && s.outcome==Outcome::UNDECIDED &&
           s.actionQueue.isEmpty() && s.actionQueue.getCapacity()==16 && s.cardQueue.size==0;
}
inline std::string pack(const State &s) {
    sts::p4key::Walker w;
    w.bytes.reserve(1400);
    sts::p4key::visitBattle(w,s);
    return std::move(w.bytes);
}
// Select a stable subset so an identical state/action gets the same decision
// across budgets. Hot repeated states are sampled together, not independent draws.
inline bool sample(const State &s, unsigned bits) {
    std::uint64_t z=bits;
    auto add=[&](unsigned x){z=(z^x)*1099511628211ULL;};
    add(s.loopCount); add(s.turn); add(s.player.curHp); add(s.player.block);
    add(s.player.energy); add(s.shuffleRng.counter); add(s.cards.cardsInHand);
    for(int i=0;i<s.cards.cardsInHand;++i) add(s.cards.hand[i].uniqueId);
    for(int i=0;i<s.monsters.monsterCount;++i) add(s.monsters.arr[i].curHp);
    add(unsigned(s.cards.exhaustPile.size()));
    z=(z^(z>>30))*0xbf58476d1ce4e5b9ULL;
    z=(z^(z>>27))*0x94d049bb133111ebULL;
    return ((z^(z>>31)) & 1023)==0;
}
struct Counts {
    long long all=0,blocked=0,sampled=0,unknown=0,fresh=0,budget=0,width=0,local=0;
    long long budgetOther=0,widthOther=0,localOther=0;
};
struct Record {
    std::string result;
    std::vector<unsigned> menu, history;
    int budget, width;
};
struct Ledger {
    Policy policy{};
    int ordinal=0, budget=0;
    size_t bytes=0;
    long long macros=0;
    std::map<int,Counts> rows;
    std::unordered_map<std::string, Record> table;
    void begin(Policy p, int n) {
        if (ordinal && p!=policy) throw std::logic_error("changed root or branch policy");
        policy=p; ++ordinal; budget=n; rows.clear(); macros=0;
    }
    void compare(Counts &c, int width, std::string key, Record next) {
        auto it=table.find(key);
        if(it==table.end()) {
            bytes+=key.size()+next.result.size()+sizeof(unsigned)*(next.menu.size()+next.history.size());
            if(bytes>96u*1024*1024 || table.size()>=60000)
                throw std::logic_error("overlap record limit");
            table.emplace(std::move(key),std::move(next));
            ++c.fresh;
            return;
        }
        auto &last=it->second;
        if(last.menu!=next.menu || last.result!=next.result)
            throw std::logic_error("overlap menu or result mismatch");
        const bool other=last.history!=next.history;
        if(last.budget!=budget) {++c.budget; c.budgetOther+=other;}
        else if(last.width!=width) {++c.width; c.widthOther+=other;}
        else {++c.local; c.localOther+=other;}
        bytes-=sizeof(unsigned)*last.history.size();
        bytes+=sizeof(unsigned)*next.history.size();
        if(bytes>96u*1024*1024) throw std::logic_error("overlap payload limit");
        last=std::move(next);
    }
    template<class Menu>
    void observe(Counts &c, int width, const Node &parent, const Menu &menu, unsigned bits, const State &child) {
        ++c.all;
        if(width<=8 || !eligible(*parent.state)) {++c.blocked; return;}
        if(!sample(*parent.state,bits)) return;
        ++c.sampled;
        if(!eligible(child)) {++c.unknown; return;}
        auto key=pack(*parent.state);
        key.append(reinterpret_cast<const char*>(&bits),sizeof(bits));
        Record next{pack(child),{},{},budget,width};
        for(const auto &edge:menu) next.menu.push_back(edge.action.bits);
        for(auto p=parent.path.get();p;p=p->parent.get()) next.history.push_back(p->bits);
        compare(c,width,std::move(key),std::move(next));
    }
};
// The planner drains the pool before _new_batch. Each index has a single writer,
// even when the opening and refinement execute on different threads.
inline std::array<Ledger,32> slots;
inline bool test(const State &original) {
    State s(original);
    s.cards.cardsInHand=1;
    const auto key=pack(s);
    State q(s);
    q.shuffleRng.seed0^=1;
    if(pack(q)==key) return false;
    q=s; q.cards.hand[0].uniqueId^=1;
    if(pack(q)==key) return false;
    q=s; q.cardQueue.size=1;
    if(eligible(q)) return false;
    q=s; q.actionQueue.pushBack([](State&){});
    if(eligible(q)) return false;
    Ledger g; Counts c;
    g.begin({},1);
    Record first{"after",{1,2},{1},1,32};
    g.compare(c,32,"key",first);
    g.compare(c,32,"key",first);
    g.compare(c,128,"key",{"after",{1,2},{2},1,128});
    g.begin({},16);
    g.compare(c,128,"key",{"after",{1,2},{2},16,128});
    if(c.fresh!=1 || c.local!=1 || c.width!=1 || c.widthOther!=1 || c.budget!=1 || c.budgetOther) return false;
    try {g.compare(c,128,"key",{"after",{2,1},{2},16,128});return false;}
    catch(const std::logic_error &) {}
    try {g.compare(c,128,"key",{"wrong",{1,2},{2},16,128});return false;}
    catch(const std::logic_error &) {}
    return true;
}
} // namespace overlap
