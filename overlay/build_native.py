"""Build a small isolated search extension; never change the experiment runtime."""
from pathlib import Path
import os
import subprocess
import sysconfig
import sys
import pybind11

here=Path(__file__).resolve().parent
repo=here.parent/'candidates/sts-ironclad-agent'
engine=repo/'combat_engine/combat4r/engine-source'
out=here/'build/native'
out.mkdir(parents=True,exist_ok=True)

# tools/build_solver_runtime.py configures with CMAKE_BUILD_TYPE=Release. A
# multi-config generator then keeps the archive in Release/, a single-config one
# at the build root, so accept both layouts rather than one.
def core_archive(name='sts_core'):
    build=repo/'build/engine'
    for path in (build/'Release'/(name+'.lib'),build/(name+'.lib'),build/('lib'+name+'.a')):
        if path.is_file():
            return path
    raise FileNotFoundError('no '+name+' archive under '+str(build)+'; run tools/build_solver_runtime.py first')
source=(engine/'src/sim/search/BattleScumSearcher2.cpp').read_text(encoding='utf-8')
marker='''void enumeratePotionActionsImpl(NodeLike &node, const BattleContext &bc, bool preservePotions) {
    for (int i = 0; i < bc.potionCapacity; ++i) {'''
assert source.count(marker)==1,'upstream potion enumeration changed'
# Keep potion inventory and passive triggers intact. Only search edges change.
source=source.replace('using namespace sts;', '''using namespace sts;
extern bool overlayPotionAllowed(const BattleContext &, int);
extern bool overlayFastReady();
extern bool overlayHeartFight();
extern bool overlayAcceptTerminal(const BattleContext &, const std::vector<search::Action> &);
extern double overlayRecoveryBonus(const BattleContext &);
extern double overlayFocusValue(const BattleContext &);''',1)
source=source.replace(marker,marker+'\n        if(!overlayPotionAllowed(bc,i))continue;\n',1)
score='return evaluateEndState4q(bc) + 100.0 * (hp.curHp - bc.player.curHp)'
assert source.count(score)==1,'upstream recovery score changed'
source=source.replace(score,'return overlayRecoveryBonus(bc) + evaluateEndState4q(bc) + 100.0 * (hp.curHp - bc.player.curHp)',1)
terminal='    updateFromEvaluation(stack, actionStack, evaluation, terminalHp);'
assert source.count(terminal)==1
source=source.replace(terminal,'''    if (overlayAcceptTerminal(endState, actionStack)) {
        bestActionSequence = actionStack;
        bestActionValue = evaluation;
        outcomePlayerHp = terminalHp;
    }
'''+terminal,1)
victory='    const auto hp = bc.victoryHp();'
assert source.count(victory)==1
source=source.replace(victory,'''    // Terminal fight: survival dominates; among wins prefer fewer turns only (and High Focus mode's Focus).
    if (overlayHeartFight()) return 100000000.0 - 1000.0 * bc.turn + overlayFocusValue(bc);
'''+victory,1)
# Diagnostic seed offset for repeating a search with another MCTS stream (0 changes nothing).
seed='randGen(bc.seed+bc.floorNum)'
assert source.count(seed)==1,'upstream searcher seeding changed'
source=source.replace(seed,'randGen(bc.seed+bc.floorNum+overlaySeedOffset())',1)
source=source.replace('extern bool overlayFastReady();','extern bool overlayFastReady();'+chr(10)+'extern long long overlaySeedOffset();',1)
# Tick every 1024 simulations: live counts for the panel and prompt cancellation.
loop='''    for (std::int64_t simCount = 0; simCount < simulations; ++simCount) {
        step();'''
assert source.count(loop)==1,'upstream search loop changed'
source=source.replace(loop,loop+'\n        if (overlayFastReady()) break;\n        if ((simCount & 1023) == 1023 && overlaySearchTick(simCount + 1, outcomePlayerHp, static_cast<long long>(edgeArena.storageBytes()))) break;',1)
source=source.replace('extern double overlayRecoveryBonus(const BattleContext &);',
    'extern double overlayRecoveryBonus(const BattleContext &);\nextern bool overlaySearchTick(long long, int, long long);\nextern double overlayRankTerminal(const BattleContext &, double);',1)
# Rank the complete existing score, including failed terminals; keep UCT's scale bounded.
ranked='double search::BattleScumSearcher2::evaluateEndState4r(const BattleContext &bc, int initialMaxHp) {'
assert source.count(ranked)==1
start=source.index(ranked)+len(ranked)
end=source.index('\n}\n',start)
source=source[:start]+'\n    const double value = [&]() {'+source[start:end]+'''
    }();
    return overlayRankTerminal(bc, value);'''+source[end:]
patched=out/'BattleScumSearcher2.cpp'
patched.write_text(source,encoding='utf-8')
game=(engine/'src/game/Game.cpp').read_text(encoding='utf-8')
game=game.replace('using namespace sts;', 'using namespace sts;\nextern const std::vector<CardId> *overlayCardPool(CardType);',1)
for signature,kind in [
    ('CardId sts::getTrulyRandomColorlessCardInCombat(Random &cardRandomRng) {','STATUS'),
    ('CardId sts::getTrulyRandomCardInCombat(Random &cardRandomRng, CharacterClass cc) {','INVALID'),
    ('CardId sts::getTrulyRandomCardInCombat(Random &cardRandomRng, const CharacterClass cc, const CardType type) {',None)]:
    assert game.count(signature)==1,'upstream combat pool function changed'
    which='type' if kind is None else 'CardType::'+kind
    game=game.replace(signature,signature+f'\n    if(auto pool=overlayCardPool({which}))return (*pool)[cardRandomRng.random(static_cast<int>(pool->size())-1)];',1)
patched_game=out/'Game.cpp'
patched_game.write_text(game,encoding='utf-8')
battle=(engine/'src/combat/BattleContext.cpp').read_text(encoding='utf-8')
intangible='''    if (monster.hasStatus<MS::INTANGIBLE>()) {
        damage = std::max(damage, 1.0f);
    }'''
assert battle.count(intangible)==1,'upstream intangible calculation changed'
battle=battle.replace(intangible,intangible.replace('std::max','std::min'),1)
battle=battle.replace('using namespace sts;', 'using namespace sts;\nextern bool overlayDiscoveryReroll();\nextern bool overlayDiscoveryFrames();',1)
begin=battle.index('    if (cardSelectInfo.discoveryFrameRng) {',battle.index('void BattleContext::chooseDiscoveryCard'))
end=battle.index('    CardInstance c = createGeneratedCard(id);',begin)
battle=battle[:begin]+'''    // DiscoveryAction.update() generates choices every frame until its 0.25 s run out. In the
    // live game SelectionTimingPatch spends that time while the picker is open and
    // DiscoveryRetrieved ends the action on retrieval, so exactly one post-pick generation
    // happens at any frame time, including SuperFastMode's multiplied delta.
    // Headless truth has no picker pause: every update of the 0.25 s window regenerates.
    if (cardSelectInfo.discoveryFrameRng && overlayDiscoveryReroll()) {
        if (overlayDiscoveryFrames()) {
            if (!(actionFrameDelta >= 0.000125f && actionFrameDelta <= 1.0f))
                throw std::invalid_argument("Discovery replay requires a finite frame interval in [0.000125, 1] seconds");
            for (float duration = 0.25f - actionFrameDelta; duration >= 0.0f; duration -= actionFrameDelta)
                generateDiscoveryCards(cardRandomRng, player.cc, cardSelectInfo.discoveryType);
        } else {
            generateDiscoveryCards(cardRandomRng, player.cc, cardSelectInfo.discoveryType);
        }
    }
'''+battle[end:]
patched_battle=out/'BattleContext.cpp'
marker='        case CardId::DARK_SHACKLES:'
assert battle.count(marker)==1,'upstream skill switch changed'
battle=battle.replace(marker,'''        case CardId::PIERCING_WAIL:
            // Match the two original enqueue loops. Artifact is checked before
            // the queued Strength debuff consumes it, not after execution.
            for (int i = 0; i < monsters.monsterCount; ++i) {
                if (monsters.arr[i].isTargetable())
                    addToBot(Actions::DebuffEnemy<MS::STRENGTH>(i, up ? -8 : -6, false));
            }
            for (int i = 0; i < monsters.monsterCount; ++i) {
                if (monsters.arr[i].isTargetable() && !monsters.arr[i].hasStatus<MS::ARTIFACT>())
                    addToBot(Actions::BuffEnemy<MS::SHACKLED>(i, up ? 8 : 6));
            }
            break;

'''+marker,1)
early_end='''    addToTopCard(CardQueueItem::endTurnItem());
    endTurnQueued = true;
}'''
assert battle.count(early_end)==1,'upstream early-turn-end layout changed'
battle=battle.replace(early_end,'''    // Java callEndTurnEarlySequence -> releaseCard -> refreshHandLayout: Unceasing Top checks the empty hand
    // and the empty action queue now (queued autoplay UseCardActions block it) and its draw goes ahead of
    // Time Warp's Strength and the played card's exhaust hooks (Dead Branch, Dark Embrace).
    if (player.hasRelic<R::UNCEASING_TOP>() && cards.cardsInHand == 0 && actionQueue.isEmpty()
            && !turnHasEnded && !player.hasStatus<PS::NO_DRAW>()) {
        addToBot(Actions::DrawCards(1));
    }
'''+early_end,1)
end_of_turn_cards='''    // todo for cards in hand call triggerOnEndOfTurnForPlayingCard
'''
assert battle.count(end_of_turn_cards)==1,'upstream end-of-turn layout changed'
battle=battle.replace(end_of_turn_cards,'''    // Java refreshes the hand once the end-turn item's actions drain, before AbstractRoom.endTurn queues
    // ClearCardQueue and the discard: Unceasing Top draws there when a Time Warp ending found the queue busy
    // (train-r5 5213729386368735704, 6468454909721897195). A hand still holding a Burn-type card autoplays it
    // instead, and GameActionManager disables the Top until the turn ends (1500749541642889918).
    if (player.hasRelic<R::UNCEASING_TOP>() && cards.cardsInHand == 0) {
        addToBot([](BattleContext &bc) {
            if (bc.cards.cardsInHand == 0 && !bc.player.hasStatus<PS::NO_DRAW>()) {
                bc.addToBot(Actions::DrawCards(1));
            }
        });
    }

'''+end_of_turn_cards,1)
# playCardQueueItem distinguishes playable cards with no target from rejected autoplay.
# A rejected Clash still runs UseCardAction and Havoc exhausts it during rebirth.
patched_battle.write_text(battle,encoding='utf-8')
# FlightPower queues ReducePowerAction at the bottom; all already queued hits
# still see Flight. Removing it immediately overestimates Sword Boomerang damage.
monster=(engine/'src/combat/Monster.cpp').read_text(encoding='utf-8')
flight='''    } else if (hasStatus<MS::FLIGHT>() && damage > 0 && type == DamageType::NORMAL) {
        // FlightPower.onAttacked skips HP_LOSS and THORNS, so orb damage does not
        // spend a flight charge either.
        auto flight = getStatus<MS::FLIGHT>();
        if (flight == 1) {
            removeStatus<MS::FLIGHT>();
            setMove(MMID::BYRD_STUNNED);
        } else {
            setStatus<MS::FLIGHT>(flight-1);
        }
'''
assert monster.count(flight)==1,'upstream flight damage handling changed'
monster=monster.replace(flight,'''    } else if (hasStatus<MS::FLIGHT>() && damage > 0 && type == DamageType::NORMAL) {
        if (damage * .5f < curHp) {
            const int target = idx;
            bc.addToBot(Action{[target](BattleContext &state) {
                auto &enemy = state.monsters.arr[target];
                if (!enemy.hasStatus<MS::FLIGHT>()) return;
                const auto stacks = enemy.getStatus<MS::FLIGHT>();
                if (stacks > 1) enemy.setStatus<MS::FLIGHT>(stacks - 1);
                else {
                    enemy.removeStatus<MS::FLIGHT>();
                    state.addToBot(Action{[target](BattleContext &next) {
                        next.monsters.arr[target].setMove(MMID::BYRD_STUNNED);
                    }});
                }
            }});
        }
''',1)
patched_monster=out/'Monster.cpp'
patched_monster.write_text(monster,encoding='utf-8')
# Metamorphosis/Chrysalis reduce positive costs only; generated X-cost cards
# retain -1, so their damage still uses the player's available energy.
actions=(engine/'src/combat/Actions.cpp').read_text(encoding='utf-8')
generated_cost='''            CardInstance card(ids[i], false);
            card.cost = 0;
            card.costForTurn = 0;'''
assert actions.count(generated_cost)==1,'upstream generated draw-pile costs changed'
actions=actions.replace(generated_cost,'''            CardInstance card(ids[i], false);
            if (card.cost > 0) {
                card.cost = 0;
                card.costForTurn = 0;
            }''',1)
patched_actions=out/'Actions.cpp'
patched_actions.write_text(actions,encoding='utf-8')
# Use the engine's settled pile costs. Soul.update clears temporary attributes
# when a discard/draw transfer completes; the Java bridge waits for SoulGroup.
# Report each replanning round so the panel can show the search as it runs.
reuse=(repo/'combat_engine/combat4r/agent/combat_search_reuse.h').read_text(encoding='utf-8')
rounds='        result.simulations += s.root.simulationCount - oldVisits;\n'
assert reuse.count(rounds)==1,'upstream reuse loop changed'
reuse=reuse.replace('namespace combat_search {','void overlayProgress(int rounds, long long simulations, int bestHp, int turn);\nbool overlayInterrupted();\nbool overlayFastReady();\n\nnamespace combat_search {',1)
reuse=reuse.replace(rounds,rounds+'        overlayProgress(result.rounds + 1, result.simulations, bestHp, battle.turn);\n',1)
second='if (combat4Enabled && result.rounds == 0 && s.outcomePlayerHp <= 0) {'
assert reuse.count(second)==1,'upstream adaptive search layout changed'
reuse=reuse.replace(second,'if (!overlayInterrupted() && combat4Enabled && result.rounds == 0 && s.outcomePlayerHp <= 0) {',1)
cancel_point='        const auto start = agent.gameActionHistory.size();\n'
assert reuse.count(cancel_point)==1,'upstream replanning layout changed'
reuse=reuse.replace(cancel_point,'''        if (overlayInterrupted() || overlayFastReady()) {
            auto actions = !overlayFastReady() && bestHp > 0 ? bestActions :
                std::vector(s.bestActionSequence.rbegin(), s.bestActionSequence.rend());
            if (actions.empty()) throw std::runtime_error("搜索中断前尚无可执行路线");
            while (!actions.empty() && battle.outcome == Outcome::UNDECIDED) {
                agent.takeAction(battle, actions.back());
                actions.pop_back();
            }
            if (battle.outcome == Outcome::UNDECIDED)
                throw std::runtime_error("中断时尚无完整路线");
            result.actions = std::move(agent.gameActionHistory);
            result.bestHp = bestHp;
            return result;
        }
'''+cancel_point,1)
(out/'combat_search_reuse.h').write_text(reuse,encoding='utf-8')
binary=out/('overlay_search'+sysconfig.get_config_var('EXT_SUFFIX'))
pending=binary.with_name(binary.name+'.pending')
if sys.platform == 'win32':
    # Reuse CMake's installed MSVC toolchain; no developer shell required.
    # CI may select Ninja inside a developer shell for its compiler cache; -A and /MP are MSBuild-only.
    visual_studio='Visual Studio' in os.environ.get('CMAKE_GENERATOR','Visual Studio')
    def cmake_path(path):
        return '"' + str(path).replace('\\', '/') + '"'
    sources=[here/'native.cpp',patched,patched_game,patched_battle,patched_monster,patched_actions]
    includes=[out,engine/'include',repo/'combat_engine/combat4r/agent',repo/'combat_engine/third_party']
    (out/'CMakeLists.txt').write_text('''cmake_minimum_required(VERSION 3.19)
project(overlay_search LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
find_package(pybind11 CONFIG REQUIRED)
pybind11_add_module(overlay_search '''+' '.join(map(cmake_path,sources))+''')
target_compile_options(overlay_search PRIVATE /O2 /UNDEBUG /utf-8 /EHsc /bigobj'''+(' /MP' if visual_studio else '')+''')
target_compile_definitions(overlay_search PRIVATE COMBAT3_TARGET_POLICY=1 NOMINMAX)
target_include_directories(overlay_search PRIVATE '''+' '.join(map(cmake_path,includes))+''')
target_link_libraries(overlay_search PRIVATE '''+cmake_path(core_archive())+''')
set_target_properties(overlay_search PROPERTIES LIBRARY_OUTPUT_DIRECTORY '''+cmake_path(out)+''' LIBRARY_OUTPUT_DIRECTORY_RELEASE '''+cmake_path(out)+''')
''',encoding='utf-8')
    subprocess.run(['cmake','-S',str(out),'-B',str(out/'cmake'),*(['-A','x64'] if visual_studio else []),'-DCMAKE_BUILD_TYPE=Release',
        '-Dpybind11_DIR='+pybind11.get_cmake_dir(),'-DPython_EXECUTABLE='+sys.executable,
        '-DPYTHON_EXECUTABLE='+sys.executable],check=True)
    subprocess.run(['cmake','--build',str(out/'cmake'),'--config','Release','-j','4'],check=True)
else:
    subprocess.run(['c++','-std=c++17','-O3','-UNDEBUG','-DCOMBAT3_TARGET_POLICY=1',
    '-fPIC','-fvisibility=hidden','-shared','-pthread',
    # Python supplies its C API at import time; Darwin's linker needs this explicitly.
    *(['-undefined','dynamic_lookup'] if sys.platform == 'darwin' else []),
    # The patched reuse header in out/ must shadow the agent copy.
    '-I'+str(out),'-I'+str(engine/'include'),'-I'+str(repo/'combat_engine/combat4r/agent'),
    '-I'+str(repo/'combat_engine/third_party'),'-I'+pybind11.get_include(),
    '-I'+sysconfig.get_paths()['include'],str(here/'native.cpp'),str(patched),str(patched_game),str(patched_battle),str(patched_monster),str(patched_actions),
        str(core_archive()),'-o',str(pending)],check=True)
    pending.replace(binary)  # Existing workers retain their loaded library until stopped.
assert binary.stat().st_size>1000
print(binary)
