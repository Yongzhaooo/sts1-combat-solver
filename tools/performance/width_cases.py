"""Count actually executed siblings, adjacent card runs and P5-B exclusions."""
from common import ov, read, rep, write

beam = read(ov/'loop_beam.h')
marker = '// One beam pass of the given width'
beam = rep(beam, marker, '''namespace cases {
struct Counts {
    long long parents=0, all=0, macros=0, pass=0, decision=0, callbacks=0,
              cards=0, capacity=0, eligible=0, callbacksAny=0, cardsAny=0,
              siblings4=0, siblings8=0, plays=0, runs2=0, runs4=0, runs8=0;
};
inline thread_local std::map<int,Counts> rows;
struct Expansion {
    Counts &c;
    const BattleContext &s;
    int width;
    int n=0, run=0;
    CardId previous=CardId::INVALID;
    void finishRun() {
        c.runs2+=run/2*2; c.runs4+=run/4*4; c.runs8+=run/8*8;
        run=0;
    }
    void visit(search::Action action) {
        ++n;
        if(action.getActionType()!=search::ActionType::CARD) {finishRun();return;}
        const auto id=s.cards.hand[action.getSourceIdx()].id;
        if(id!=previous) finishRun();
        previous=id;
        ++run; ++c.plays;
    }
    ~Expansion() {
        if(!n) return;
        finishRun();
        ++c.parents;
        c.all+=n;
        c.siblings4+=n/4*4; c.siblings8+=n/8*8;
        if(!s.actionQueue.isEmpty()) c.callbacksAny+=n;
        if(s.cardQueue.size) c.cardsAny+=n;
        // Same parent filter as overlap. First reason wins, including nonordinary passes.
        if(width<=8) c.pass+=n;
        else if(s.inputState!=InputState::PLAYER_NORMAL || s.outcome!=Outcome::UNDECIDED) c.decision+=n;
        else if(!s.actionQueue.isEmpty()) c.callbacks+=n;
        else if(s.actionQueue.getCapacity()!=16) c.capacity+=n;
        else if(s.cardQueue.size) c.cards+=n;
        else c.eligible+=n;
    }
};
}
''' + marker)
beam = rep(beam, '    StatePool pool(16 * std::size_t(width)',
           '''    const int observedWidth=playWeight ? -width : width;
    auto &observed=cases::rows[observedWidth];
    StatePool pool(16 * std::size_t(width)''')
beam = rep(beam, 'auto child = repeatCycle(parent, motif, cap, cancelled, checkpoint, payHp);',
           '''const auto beforeMacro=stats.transitions;
                    auto child = repeatCycle(parent, motif, cap, cancelled, checkpoint, payHp);
                    observed.macros+=stats.transitions-beforeMacro;''')
beam = rep(beam, '                for (auto edge : legal(*current.state)) {',
           '''                cases::Expansion expansion{observed,*current.state,observedWidth};
                for (auto edge : legal(*current.state)) {''')
beam = rep(beam, 'a.execute(*child.state); ++stats.transitions;',
           'a.execute(*child.state); ++stats.transitions; expansion.visit(a);')
native = rep(read(ov/'native.cpp'), 'progressIndex=index;', 'progressIndex=index; loop_beam::cases::rows.clear();')
native = rep(native, '        out["loop_beam_ran"]', '''        py::dict cases;
        for (const auto &[width,c]:loop_beam::cases::rows)
            cases[py::str(std::to_string(width))]=py::make_tuple(
                c.parents,c.all,c.macros,c.pass,c.decision,c.callbacks,c.capacity,c.cards,c.eligible,
                c.callbacksAny,c.cardsAny,c.siblings4,c.siblings8,c.plays,c.runs2,c.runs4,c.runs8);
        out["_stats"]=cases;
        out["loop_beam_ran"]''')
write('native.cpp', native)
write('loop_beam.h', beam)
