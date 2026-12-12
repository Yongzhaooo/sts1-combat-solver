if (p3::mode&1) pending.push_back(std::move(parent));
            else pending.push_back(parent);
            while (!pending.empty() && !stop()) {
                auto current = std::move(pending.back()); pending.pop_back();
                const auto &choices=legal(*current.state);
                for (const auto &edge : choices) {
                    if (stop()) break;
                    ++p3::c.edges;
                    const auto a=edge.action;
                    Node child{nullptr, nullptr, current.powers};
                    child.base=current.path; child.step=stepOf(current,a); child.deferred=true;
                    if (a.getActionType()==search::ActionType::CARD &&
                        current.state->cards.hand[a.getSourceIdx()].getType()==CardType::POWER) child.powers+=1;
                    const bool share=tree && current.prefix>=0;
                    std::uint64_t k=0;
                    if (share) {
                        k=p3::Tree::key(current.prefix,a.bits);
                        const auto it=tree->entries.find(k);
                        if (it!=tree->entries.end()) {
                            ++p3::c.hit;
                            child.prefix=it->second.id;
                            child.state=it->second.state;
                            if (p3::mode&8) {
                                BattleContext replay(*current.state);
                                a.execute(replay);
                                p3::check(*child.state,replay);
                            }
                        }
                    }
                    if (!child.state) {
                        // Read all metadata before transferring ownership. A state referenced
                        // by the trie, another survivor, or a retained path is never mutated.
                        if ((p3::mode&1) && &edge==&choices.back() && current.state.use_count()==1) {
                            ++p3::c.moved;
                            child.state=std::move(current.state);
                        } else {
                            ++p3::c.copied;
                            child.state=pool.clone(*current.state);
                        }
                        a.execute(*child.state);
                        ++p3::c.executed;
                        if (share) {
                            tree->admit(k,child.prefix,*child.state);
                            if (child.prefix>=0) ++poolStates;
                        }
                    }
                    ++stats.transitions;
