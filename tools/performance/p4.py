"""Offline source generator for P4. Run via build.py."""
from common import read, write, rep, ov, gen, src, engine, lab
here=lab/'p4'
replace=rep
import active_key
# Explicitly handle the two queues and inactive choice fields. All active
# data members in public aggregate types are counted via structured bindings.
from members import members, cards as card_members
bc=members.split()
cards=card_members.split()
player="""cc gold curHp maxHp isBloodied redSkullActive energy energyPerTurn cardDrawPerTurn stance orbSlots firstOrbSlotOnChannel orbs
lastTargetedMonster block artifact dexterity focus strength justAppliedBits statusBits0 statusBits1 statusMap powerOrder
relicBits0 relicBits1 cardUseRelics hpLossDrawRelics endTurnBotRelics postDrawRelics happyFlowerCounter
incenseBurnerCounter inkBottleCounter inserterCounter nunchakuCounter penNibCounter sundialCounter
haveUsedNecronomiconThisTurn emotionChipPulse reboundJustEvoked combustHpLoss devaFormEnergyPerTurn echoFormCardsDoubled
panacheCounter cardsPlayedThisTurn attacksPlayedThisTurn skillsPlayedThisTurn powersPlayedThisCombat lastCardTypePlayed
previousCardTypePlayed mantraGainedThisCombat masterDeckUpgradable orangePelletsCardTypesPlayed cardsDiscardedThisTurn
hoveringKiteTriggered nightmareCardId nightmareCardUpgraded nightmareCardSpecialData nightmareCardCost lightningChanneledThisCombat
frostChanneledThisCombat lastAttackUnblockedDamage timesDamagedThisCombat bombs nextBombId""".split()
fields=[]
for prefix,names in [('',bc),('cards.',cards),('player.',player),
    ('cardSelectInfo.','cards canPickZero canPickAnyNumber pickCount data0 discoveryZeroCost discoveryFrameRng discoveryType selectedIndices cardSelectTask'.split()),
    ('monsters.','monstersAlive monsterCount arr extraRollMoveOnTurn skipTurn'.split())]:
    assert len(names)==len(set(names)) and names
    target='before.'+prefix[:-1] if prefix else 'before'
    fields.append('{ const auto& ['+','.join('x'+str(i) for i in range(len(names)))+']='+target+'; }')
    for name in names:
        k=prefix+name
        if k in ('player','monsters','cards','actionQueue','cardQueue','cardSelectInfo',
                 'cardSelectInfo.cards','cardSelectInfo.cardSelectTask'): continue
        if k in ('monsters.arr','cards.hand','cards.limbo','cards.stasisCards'):
            for i in range({'monsters.arr':5,'cards.hand':10,'cards.limbo':10,'cards.stasisCards':2}[k]):
                fields.append(f'FIELD({k}[{i}]);')
        else:fields.append(f'FIELD({k});')
fields.extend(f'FIELD({k});' for k in ['actionQueue.front','actionQueue.back','cardQueue.frontIdx','cardQueue.backIdx'])
write('fields.inc','\n'.join(fields))
beam=read(ov/'loop_beam.h')
beam=rep(beam,'// One beam pass of the given width','#include "graph.inc"\n// One beam pass of the given width')
beam=rep(beam,'int winFloor = -1, SameVictory sameVictory = nullptr, NearVictory near = {}) {','int winFloor = -1, SameVictory sameVictory = nullptr, NearVictory near = {}, graph_impl::Graph* graph=nullptr) {')
i=beam.index('            pending.push_back(parent);')
j=beam.index('                    auto &b = *child.state;',i)
beam=beam[:i]+read(here/'edge.inc').rstrip()+'\n'+beam[j:]
beam=rep(beam,'    stats = prior;', '    graph_impl::Graph graph;\n    stats = prior;')
beam=rep(beam,'        pass(root, width, cap, value, cancelled, best, macros);','        pass(root,width,cap,value,cancelled,best,macros,0,-1,nullptr,{},(p4::mode&17)?&graph:nullptr);')
write('loop_beam.h',beam)
n=read(ov/'native.cpp')
n=rep(n,'#include "loop_beam.h"','#include "journal.h"\n#include "loop_beam.h"')
n=rep(n,'PYBIND11_MODULE(overlay_search, m) {','''PYBIND11_MODULE(overlay_search, m) {
    m.def("_p4",[](int flags){p4::config=flags;});
    using loop_beam::graph_impl::Graph;
    #include "tests.inc"''')
n=rep(n,'        progressIndex=index;','''        progressIndex=index;
        p4::mode=p4::config; p4::c={};''')
keys='edges executed moved parents eligibleParents admitted same other sameEdges otherEdges filtered overflow saved hits crossHits undo checks deltaBytes barriers'.split()
n=rep(n,'        out["loop_beam_ran"]','        py::dict counts;\n'+''.join(f'        counts["{k}"]=p4::c.{k};\n' for k in keys)+'        out["_stats"]=counts;\n        out["loop_beam_ran"]')
write('native.cpp',n)
