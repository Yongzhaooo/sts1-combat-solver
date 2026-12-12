"""Count selected logical writes in BattleContext, separately from cycle sampling."""
from common import rep, write
from dispatch_sites import battle, beam, native, tree

for side in ('Front', 'Back'):
    for value in ('a', 'std::move(a)'):
        statement = f'actionQueue.push{side}({value});'
        # Inspect the payload before a possible move. Both overloads grow iff full.
        battle = rep(battle, statement, '''{
        ++flow::current->''' + side.lower() + ''';
        flow::current->simple += (a.actFunc.simple() != nullptr);
        flow::current->grow += (actionQueue.size == actionQueue.getCapacity());
        ''' + statement + '\n    }')

for statement, change, count in [
        ('actionQueue.executeFront(*this);', '++flow::current->callbacks;', 1),
        ('cardQueue.pushFront(item);', '++flow::current->cardPush;', 2),
        ('cardQueue.pushBack(item);', '++flow::current->cardPush;', 1),
        ('cardQueue.pushBack(CardQueueItem::endTurnItem());', '++flow::current->cardPush;', 1),
        ('cards.draw(*this, amountToDraw);', 'flow::current->draw += amountToDraw;', 1),
        ('cards.moveToDiscardPile(c);', '++flow::current->discard;', 4),
        ('cards.moveToDiscardPile(cards.hand[i]);', '++flow::current->discard;', 1),
        ('cards.moveToDiscardPile(chosen);', '++flow::current->discard;', 1)]:
    battle = rep(battle, statement, '{ ' + statement + ' ' + change + ' }', count)

native = rep(native, 'progressIndex=index;', '''progressIndex=index;
        if (flow::current != &flow::record.outside) throw std::logic_error("nested plan");
        flow::record = {};''')
native = rep(native, '        out["loop_beam_ran"]', '''        py::dict rows;
        auto emit = [&](const std::string &name, const flow::Counts &c) {
            rows[py::str(name)] = py::make_tuple(c.actions, c.callbacks, c.front, c.back,
                c.simple, c.grow, c.cardPush, c.draw, c.discard);
        };
        using A = sts::search::ActionType;
        static_assert(int(A::CARD)==0 && int(A::POTION)==1 && int(A::SINGLE_CARD_SELECT)==2
                      && int(A::MULTI_CARD_SELECT)==3 && int(A::END_TURN)==4);
        const char *sites[] = {"beam", "tree", "random", "other"};
        const char *kinds[] = {"card", "potion", "single", "multi", "end"};
        for (int site=0; site<4; ++site)
            for (int kind=0; kind<5; ++kind) {
                const auto &c=flow::record.groups[site][kind];
                if (c.actions) emit(std::string(sites[site])+"."+kinds[kind], c);
            }
        emit("outside", flow::record.outside);
        out["_stats"]=rows;
        out["loop_beam_ran"]''')
header = '#include "counters.h"\n'
write('native.cpp', header + native)
write('loop_beam.h', beam)
write('BattleScumSearcher2.cpp', header + tree)
write('BattleContext.cpp', header + battle)
