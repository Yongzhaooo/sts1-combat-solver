"""Count actual queue dispatches by native search site and action, without timing each event."""
from common import gen, ov, read, rep, write

header = '#include "counters.h"\n'


def instrument(text, action, method, state, site, count=1):
    line = f'{action}.{method}({state});'
    scope = f'flow::Scope measure(flow::{site}, unsigned({action}.getActionType()));'
    return rep(text, line, '{ ' + scope + ' ' + line + ' }', count)


beam = instrument(read(ov/'loop_beam.h'), 'a', 'execute', '*child.state', 'Beam')
beam = instrument(beam, 'action', 'execute', 'b', 'Beam')
tree = read(gen/'BattleScumSearcher2.cpp')
for action, state, site, count in [('actionStack.front()', '*next', 'Tree', 1),
                                   ('actionStack[skipped]', 'state', 'Tree', 2),
                                   ('edge.action', 'state', 'Tree', 1),
                                   ('action', 'state', 'Random', 1)]:
    # Match the standalone action separately from edge.action.
    if action == 'action':
        tree = rep(tree, '        action.executeEnumerated(state);',
                   '        ' + instrument('action.executeEnumerated(state);', action,
                                            'executeEnumerated', state, site))
    else:
        tree = instrument(tree, action, 'executeEnumerated', state, site, count)
tree = instrument(tree, 'action', 'execute', 'bc', 'Other')
battle = read(gen/'BattleContext.cpp')
for statement, counter in [('actionQueue.executeFront(*this);', 'flow::current->observe(actionQueue.size);'),
                           ('playCardQueueItem(item);', '++flow::current->cards;'),
                           ('monsters.doMonsterTurn(*this);', '++flow::current->monsters;')]:
    battle = rep(battle, statement, '{ ' + counter + ' ' + statement + ' }')

native = instrument(read(ov/'native.cpp'), 'action', 'execute', 'replay', 'Other')
native = rep(native, 'progressIndex=index;', '''progressIndex=index;
        if (flow::current != &flow::record.outside) throw std::logic_error("nested plan");
        flow::record = {};''')
native = rep(native, '        out["loop_beam_ran"]', '''        py::dict rows;
        auto emit = [&](const std::string &name, const flow::Counts &c) {
            rows[py::str(name)] = py::make_tuple(c.actions, c.cards, c.monsters, c.peak,
                c.depth[0], c.depth[1], c.depth[2], c.depth[3], c.depth[4]);
        };
        using A = sts::search::ActionType;
        static_assert(int(A::CARD)==0 && int(A::POTION)==1 && int(A::SINGLE_CARD_SELECT)==2
                      && int(A::MULTI_CARD_SELECT)==3 && int(A::END_TURN)==4);
        const char *sites[] = {"beam", "tree", "random", "other"};
        const char *kinds[] = {"card", "potion", "single", "multi", "end"};
        for (int site=0; site<flow::Sites; ++site)
            for (int kind=0; kind<flow::kinds; ++kind) {
                const auto &c=flow::record.groups[site][kind];
                if (c.actions) emit(std::string(sites[site])+"."+kinds[kind], c);
            }
        emit("outside", flow::record.outside);
        out["_stats"]=rows;
        out["loop_beam_ran"]''')
write('native.cpp', header + native)
write('loop_beam.h', beam)
write('BattleScumSearcher2.cpp', header + tree)
write('BattleContext.cpp', header + battle)
