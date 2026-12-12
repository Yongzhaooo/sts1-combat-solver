"""Offline source generator for P5. Run via build.py."""
from common import read, write, rep, ov, gen, src, engine, lab
here=lab/'p5'
replace=rep
def enter(t,a,k):
    return rep(t,a,a+' TRACK('+k+');')
def wrap(t,a,k,n=1):
    return rep(t,a,'{ TRACK('+k+'); '+a+' }',n)

native,beam=read(ov/'native.cpp'),read(ov/'loop_beam.h')
tree,bc=read(gen/'BattleScumSearcher2.cpp'),read(gen/'BattleContext.cpp')
native=rep(native,'#include "loop_beam.h"','#include "probe.h"\n#include "loop_beam.h"')
native=rep(native,'PYBIND11_MODULE(overlay_search, m) {','#include "observer.h"\nPYBIND11_MODULE(overlay_search, m) {')
native=rep(native,'PYBIND11_MODULE(overlay_search, m) {','''PYBIND11_MODULE(overlay_search, m) {
m.def("_p5",[](int period){p5::rate=period;});
m.def("_nested",[]{
    std::vector<int> result;
    auto note=[&]{result.push_back(p5::current());};
    note();{TRACK(Clone);note();{TRACK(Sort);note();}note();}note();
    return result;
});''')
native=rep(native,'progressIndex=index;', 'progressIndex=index; p5::Observer probe;')
native=rep(native,'out["loop_beam_ran"]','out["_stats"]=probe.report();\n        out["loop_beam_ran"]')
for key,k in [('clone(const BattleContext &src) {','Clone'),('operator()(BattleContext *p) const {','Release'),
              ('bucketKey(Node &n) {','Key'),('int winFloor = -1, SameVictory sameVictory = nullptr, NearVictory near = {}) {','Beam'),
              ('-> const std::vector<search::RolloutNode::Edge> & {','Menu'),
              ('auto rank = [&](Node &n) {','Rank'),('auto sortByLane = [&](std::vector<std::size_t> &idx, int lane) {','Sort')]:
    if k=='Beam':beam=rep(beam,key,key+' TRACK(Beam);')
    else:beam=enter(beam,key,k)
beam=wrap(beam,'a.execute(*child.state);','Dispatch')
tree='#include "probe.h"\n'+tree
for key,k in [('::search(int64_t simulations) {','Tree'),('::playoutRandom(BattleContext &state, std::vector<Action> &actionStack) {','Random'),
              ('::selectBestEdgeToSearch(const search::BattleScumSearcher2::Node &cur) {','Select'),
              ('double evaluation, int terminalHp) {','Update')]:
    tree=enter(tree,key,k)
for a,k,n in [('action.executeEnumerated(state);','Dispatch',1),('actionStack[skipped].executeEnumerated(state);','Replay',2),
              ('state = *start;','Clone',1),('action = sampleNormalAction(*this, state);','Menu',1),
              ('enumerateActionsForNode(leaf, state);','Menu',1),('enumerateActionsImpl(rolloutNode, state, preservePotions);','Menu',1)]:
    if a.startswith('action.execute'):a='        '+a
    tree=wrap(tree,a,k,n)
bc='#include "probe.h"\n'+bc
for key,k in [('::executeActions() {','Loop'),('::drawCards(int count) {','Draw')]:bc=enter(bc,key,k)
for a,k,n in [('actionQueue.executeFront(*this);','Queue',1),('playCardQueueItem(item);','Card',1),
              ('monsters.doMonsterTurn(*this);','Monster',1),('afterMonsterTurns();','Turn',1),
              ('onTurnEnding();','Turn',1),('useCardEffect(*this);','Effect',3)]:
    bc=wrap(bc,a,k,n)

write('native.cpp',native)
write('loop_beam.h',beam)
write('BattleScumSearcher2.cpp',tree)
write('BattleContext.cpp',bc)
