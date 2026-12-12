// Included within loop_beam after Node. Hash collisions only trigger full comparisons.
namespace graph_impl {
using namespace p4;
struct Edge {
    std::shared_ptr<State> snapshot;
    std::unique_ptr<Delta> delta;
};
struct Vertex {
    std::string key;
    std::vector<std::vector<unsigned>> histories;
    std::vector<unsigned> legal;
    std::unordered_map<unsigned,Edge> children;
    bool cross=false;
};
struct Graph {
    std::unordered_map<std::uint64_t,std::vector<std::unique_ptr<Vertex>>> buckets;
    size_t vertices=0,records=0,snapshots=0;
    ~Graph(){poolStates-=snapshots;}
    static std::uint64_t hint(const State& s) {
        std::uint64_t z=s.turn;
        auto mix=[&](unsigned v){ z=(z^v)*1099511628211ull; };
        mix(s.loopCount); mix(s.player.curHp); mix(s.player.block); mix(s.player.energy);
        mix(s.shuffleRng.counter); mix(s.cards.cardsInHand);
        for(int i=0;i<s.cards.cardsInHand;++i) mix(s.cards.hand[i].uniqueId);
        for(int i=0;i<s.monsters.monsterCount;++i) mix(s.monsters.arr[i].curHp);
        for(const auto& a:s.cards.discardPile) mix(a.uniqueId);
        return z;
    }
    Vertex* find(const State& s,const Path* path,bool force=false) {
        ++c.parents;
        if(!eligible(s))return nullptr;
        ++c.eligibleParents;
        const auto h=force?0:hint(s);
        const auto limit=(mode&16)?550000u:1024u;
        auto it=buckets.find(h);
        if (it==buckets.end() && vertices>=limit) {++c.overflow;return nullptr;}
        auto key=pack(s);
        auto& bucket=buckets[h];
        Vertex* v=nullptr;
        for (auto& item:bucket) {
            if(item->key==key) {v=item.get();break;}
            ++c.filtered;
        }
        bool fresh=!v;
        if (fresh) {
            if(vertices>=limit) {++c.overflow;return nullptr;}
            bucket.emplace_back(std::make_unique<Vertex>());
            v=bucket.back().get();
            v->key=std::move(key);
            ++vertices; ++c.admitted;
        }
        std::vector<unsigned> actions;
        if(path) actions.reserve(path->length);
        for(auto *p=path;p;p=p->parent.get()) actions.push_back(p->bits);
        const bool known=std::find(v->histories.begin(),v->histories.end(),actions)!=v->histories.end();
        // 'cross' counts a new history linking to a state that already has a parent path.
        v->cross=!fresh&&!known;
        if(known) ++c.same;
        if(v->cross) ++c.other;
        if(!known) v->histories.push_back(std::move(actions));
        return v;
    }
    template<class Edges>
    Vertex* lookup(const Node& n,const Edges& choices) {
        auto count=vertices;
        auto *v=find(*n.state,n.path.get());
        if(!v)return nullptr;
        if(vertices!=count) {
            for(const auto& e:choices) v->legal.push_back(e.action.bits);
        } else {
            require(v->legal.size()==choices.size(),"menu length changed");
            for(size_t i=0;i<choices.size();++i)
                require(v->legal[i]==choices[i].action.bits,"menu order changed");
        }
        return v;
    }
    void admit(Vertex &v,unsigned bits,const State& src,const State& end) {
        if(records>=4096)return;
        if(!eligible(end)) {++c.barriers;return;}
        auto &edge=v.children[bits];
        if(mode&2) {
            edge.delta=std::make_unique<Delta>(src,end);
            c.deltaBytes+=edge.delta->payload;
            if(mode&4) {
                State temp(end);
                edge.delta->apply(temp,false); equal(temp,src,"saved edge undo");
                edge.delta->apply(temp,true); equal(temp,end,"saved edge redo"); ++c.checks;
            }
        } else {
            edge.snapshot=std::make_shared<State>(end);
            ++snapshots; ++poolStates;
        }
        ++records; ++c.saved;
    }
};
}
