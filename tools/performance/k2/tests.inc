m.def("_k2_test",[](const BattleContext& root) {
        using namespace loop_beam;
        const auto before = active(root);
        bool badState=false, badMenu=false;
        BattleContext changed(root);
        changed.player.curHp--;
        try{auditState(root,changed);}catch(const std::logic_error&){badState=true;}
        search::RolloutNode x,y;
        search::BattleScumSearcher2 e(root);
        e.preservePotions=true;
        e.enumerateActionsForNode(x,root);
        e.enumerateActionsForNode(y,root);
        requireSame(x.edges.size()>=2);
        std::swap(y.edges[0],y.edges[1]);
        try{auditMenu(x,y);}catch(const std::logic_error&){badMenu=true;}
        requireSame(badState && badMenu);
        for(int limit : {0,1,3,9,57,233}){
            stats={}; Best best;
            pass(root,8,500,[](const BattleContext&){return 0.;},
                [limit](){return stats.transitions>=limit;},best);
            requireSame(stats.transitions==limit && !poolStates && active(root)==before);
        }
        stats={};
        return true;
    });
