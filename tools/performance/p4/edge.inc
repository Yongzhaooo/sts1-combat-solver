if(p4::mode&8) pending.push_back(std::move(parent));
            else pending.push_back(parent);
            while (!pending.empty() && !stop()) {
                auto current = std::move(pending.back()); pending.pop_back();
                const auto &choices=legal(*current.state);
                const size_t prior=graph?graph->vertices:0;
                auto* vertex=graph?graph->lookup(current,choices):nullptr;
                const bool revisited=vertex && prior==graph->vertices;
                for (const auto& edge : choices) {
                    if (stop()) break;
                    ++p4::c.edges;
                    if (revisited) ++(vertex->cross?p4::c.otherEdges:p4::c.sameEdges);
                    const auto a=edge.action;
                    Node child{nullptr,nullptr,current.powers};
                    child.base=current.path; child.step=stepOf(current,a); child.deferred=true;
                    if (a.getActionType()==search::ActionType::CARD &&
                        current.state->cards.hand[a.getSourceIdx()].getType()==CardType::POWER) child.powers+=1;
                    const bool cache=vertex && (p4::mode&1);
                    if (cache && revisited) {
                        auto it=vertex->children.find(a.bits);
                        if (it!=vertex->children.end()) {
                            auto &hit=it->second;
                            if(hit.delta) {
                                // A private cursor can be advanced, materialized and then
                                // rewound before any sibling sees it. Never mutate shared state.
                                p4::require(current.state.use_count()==1,"aliased journal cursor");
                                hit.delta->apply(*current.state,true);
                                child.state=pool.clone(*current.state);
                                hit.delta->apply(*current.state,false);
                                ++p4::c.undo;
                                if(p4::mode&4) p4::require(p4::pack(*current.state)==vertex->key,"parent changed");
                            } else child.state=hit.snapshot;
                            if(p4::mode&4) {
                                BattleContext shadow(*current.state);
                                a.execute(shadow);
                                p4::equal(shadow,*child.state,"shared successor");
                                ++p4::c.checks;
                            }
                            ++p4::c.hits;
                            if(vertex->cross) ++p4::c.crossHits;
                        }
                    }
                    if(!child.state) {
                        const bool record=cache && graph->records<4096;
                        const bool standalone=(p4::mode&3)==2 && p4::c.saved<4096 && p4::eligible(*current.state);
                        if((p4::mode&8) && &edge==&choices.back() && current.state.use_count()==1 && !record && !standalone) {
                            child.state=std::move(current.state); ++p4::c.moved;
                        } else child.state=pool.clone(*current.state);
                        a.execute(*child.state);
                        ++p4::c.executed;
                        if(record) graph->admit(*vertex,a.bits,*current.state,*child.state);
                        if(standalone && p4::eligible(*child.state)) {
                            p4::Delta d(*current.state,*child.state);
                            p4::c.deltaBytes+=d.payload;
                            ++p4::c.saved;
                            auto expected=(p4::mode&4)?p4::pack(*child.state):std::string{};
                            d.apply(*child.state,false);
                            ++p4::c.undo;
                            if(p4::mode&4) p4::equal(*child.state,*current.state,"direct undo");
                            d.apply(*child.state,true);
                            if(p4::mode&4) {
                                p4::require(p4::pack(*child.state)==expected,"direct redo");
                                ++p4::c.checks;
                            }
                        }
                    }
                    ++stats.transitions;
