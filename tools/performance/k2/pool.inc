// The pass owns this pool. Individual states have exactly one writer.
// Only a detached copy of a win may outlive the pass.
inline thread_local std::size_t poolStates = 0;
class StatePool {
    std::vector<BattleContext*> free_;
    std::size_t live_ = 0;
public:
    struct Return {
        StatePool* owner;
        void operator()(BattleContext* p) const noexcept {
            --owner->live_;
            if (owner->free_.size() < owner->free_.capacity()) owner->free_.push_back(p);
            else { --poolStates; delete p; }
        }
    };
    using State = std::unique_ptr<BattleContext, Return>;
    explicit StatePool(std::size_t limit) { free_.reserve(limit); }
    StatePool(const StatePool&) = delete;
    StatePool& operator=(const StatePool&) = delete;
    ~StatePool() {
        assert(live_ == 0);
        poolStates -= free_.size();
        for (auto *p: free_) delete p;
    }
    State clone(const BattleContext& src) {
        if (free_.empty()) {
            State result(new BattleContext(src),Return{this});
            ++live_; ++poolStates;
            return result;
        }
        State result(free_.back(),Return{this});
        free_.pop_back();
        ++live_;
        *result = src;
        return result;
    }
};
#ifdef K2_AUDIT
struct Audit {
    long long batches=0, edges=0, moved=0, checked=0, movedChecks=0, menus=0, deferred=0, selected=0;
};
inline thread_local Audit counters;
inline std::string active(const BattleContext& b){
    sts::p4key::Walker w;
    sts::p4key::visitBattle(w,b);
    return std::move(w.bytes);
}
inline void requireSame(bool ok){
    if(!ok)throw std::logic_error("K2 sibling differential");
}
inline void auditState(const BattleContext& x, const BattleContext& y){
    requireSame(active(x)==active(y) && sts::digest::stateDigest(x)==sts::digest::stateDigest(y));
}
inline void auditMenu(const search::RolloutNode& x,const search::RolloutNode& y){
    requireSame(x.edges.size()==y.edges.size());
    for(size_t i=0;i<x.edges.size();++i)requireSame(x.edges[i].action.bits==y.edges[i].action.bits);
}
#endif
