pending.push_back(std::move(parent));
            while (!pending.empty() && !stop()) {
                auto current = std::move(pending.back()); pending.pop_back();
                const auto &choices = legal(*current.state);
                // The menu is stable until this batch ends. No pending choice
                // may see a sibling's mutations. Only the final ordinary edge
                // can consume the parent's storage, after stepOf has read it.
                const auto &source = *current.state;
                const bool transferable = source.inputState == InputState::PLAYER_NORMAL
                    && source.actionQueue.isEmpty() && source.actionQueue.getCapacity()==16
                    && !source.cardQueue.size;
#ifdef K2_AUDIT
                ++counters.batches;
                std::unique_ptr<BattleContext> original;
                if (counters.edges < 4096 || (counters.edges>>10)!=((counters.edges+choices.size())>>10))
                    original=std::make_unique<BattleContext>(source);
#endif
                for (const auto &edge : choices) {
                    if (stop()) break;
                    const auto a = edge.action;
                    const bool take = transferable && &edge == &choices.back();
                    auto step = stepOf(current,a);
                    double powers = current.powers;
                    if (a.getActionType() == search::ActionType::CARD &&
                        source.cards.hand[a.getSourceIdx()].getType() == CardType::POWER) powers += 1;
                    Node child{take ? std::move(current.state) : pool.clone(source), nullptr, powers};
                    child.base = current.path; child.step = step; child.deferred = true;
                    a.execute(*child.state); ++stats.transitions;
#ifdef K2_AUDIT
                    ++counters.edges;
                    counters.moved+=take;
                    counters.deferred+=!transferable;
                    if (counters.edges<=4096 || !(counters.edges%1024)) {
                        requireSame(bool(original));
                        if (!take) auditState(source,*original);
                        BattleContext expected(*original);
                        a.execute(expected);
                        auditState(*child.state, expected);
                        requireSame(bucket(*child.state)==bucket(expected));
                        if(expected.outcome==Outcome::UNDECIDED && expected.player.curHp>0 && expected.turn<100
                            && expected.loopCount<BattleContext::ACTION_EXECUTION_LIMIT
                            && (expected.inputState==InputState::PLAYER_NORMAL || expected.inputState==InputState::CARD_SELECT)){
                            search::RolloutNode x,y;
                            enumerator.enumerateActionsForNode(x,expected);
                            enumerator.enumerateActionsForNode(y,*child.state);
                            auditMenu(x,y);
                            ++counters.menus;
                        }
                        ++counters.checked;
                        counters.movedChecks+=take;
                    }
#endif
