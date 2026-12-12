// In-module differential tests on authentic combat roots. Any failure aborts the gate.
m.def("_roundtrip",[](const BattleContext &root,const std::vector<int>& bits) {
    using namespace p4;
    State s(root);
    std::vector<Delta> stack;
    std::vector<std::string> keys;
    int changes=0, longest=0, siblings=0, barriers=0, negative=0, bytes=0;
    search::BattleScumSearcher2 en(root);
    en.preservePotions=true;
    search::RolloutNode choices;
    auto menu=[&](const State& b){
        en.enumerateActionsForNode(choices,b);
        std::vector<unsigned> out;
        for (auto &e:choices.edges) out.push_back(e.action.bits);
        return out;
    };
    auto unwind=[&](){
        if (stack.empty()) return;
        State end(s);
        for (size_t j=stack.size();j>0;--j) {
            stack[j-1].apply(s,false);
            require(pack(s)==keys[j-1],"nested undo");
        }
        for (auto& delta:stack) delta.apply(s,true);
        equal(s,end,"nested redo");
        stack.clear(); keys.clear();
    };
    for (auto raw:bits) {
        search::Action a(static_cast<unsigned>(raw));
        require(a.isValidAction(s),"invalid test route");
        State child(s);
        a.execute(child);
        if (eligible(s) && eligible(child)) {
            if (!negative) {
                auto reject=[&](State &q){
                    require(!eligible(q) || pack(q)!=pack(s),"false merge");
                    ++negative;
                };
                State q=s;
                q.shuffleRng.seed0^=1; reject(q);
                q=s; q.player.previousCardTypePlayed^=1; reject(q);
                q=s; q.player.curHp+=1; reject(q);
                q=s; q.potionBarkFlip^=1; reject(q);
                q=s; q.cardQueue.size=1; reject(q);
                q=s; q.actionQueue.pushBack([](State&){}); reject(q);
                q=s; q.inputState=InputState::CARD_SELECT; reject(q);
                q=s; q.player.statusMap[static_cast<PS>(254)]=1;
                State other=s; other.player.statusMap[static_cast<PS>(253)]=1;
                require(pack(q)!=pack(other),"status identity"); ++negative;
                if(s.cards.cardsInHand>0) {
                    q=s; q.cards.hand[0].costForTurn^=1; reject(q);
                    q=s; q.cards.hand[0].uniqueId^=1; reject(q);
                }
                q=s; q.cards.discardPile.emplace_back(); q.cards.discardPile.emplace_back();
                q.cards.discardPile.back().uniqueId=123;
                auto prior=pack(q);
                std::swap(q.cards.discardPile.back(),q.cards.discardPile[q.cards.discardPile.size()-2]);
                require(pack(q)!=prior,"discard order"); ++negative;
                // Force the actual graph's prefilter to put different keys in one bucket.
                Graph g;
                auto *x=g.find(s,nullptr,true);
                require(x!=nullptr && g.find(s,nullptr,true)==x,"graph positive");
                q=s; q.shuffleRng.counter++;
                require(g.find(q,nullptr,true)!=x,"graph collision");
                ++negative;
            }
            auto legal=menu(s);
            Delta d(s,child);
            bytes+=d.payload;
            keys.push_back(pack(s));
            State before(s);
            d.apply(s,true); equal(s,child,"advance");
            d.apply(s,false); equal(s,before,"undo");
            require(menu(s)==legal,"undo menu");
            for(auto alt:legal) if (alt!=a.bits) {
                State branch(s),oracle(before);
                search::Action(alt).execute(branch); search::Action(alt).execute(oracle);
                equal(branch,oracle,"sibling");
                ++siblings;break;
            }
            d.apply(s,true); equal(s,child,"redo");
            stack.push_back(std::move(d));
            ++changes;
            longest=std::max(longest,int(stack.size()));
        } else {
            unwind();
            ++barriers;
            s=child;
        }
    }
    unwind();
    return py::make_tuple(changes,longest,siblings,barriers,negative,bytes,sts::digest::stateDigest(s));
});
