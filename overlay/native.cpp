#include <tuple>
// Search user-authorized bottles (one or a set), including timing, without changing inventory.
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <combat_search_reuse.h>
#include "search_profile.h"
#include <array>
#include <atomic>
#include <map>
#include <cmath>
namespace py = pybind11;
using namespace sts;
namespace {
// Each potion branch searches on its own thread; per-call policy is thread-local.
thread_local unsigned allowedMask=0;          // bit i: the bottle in slot i may be used once
thread_local std::array<Potion,16> allowedPotion{};
thread_local std::array<Potion,16> initialPotion{};
thread_local bool allowGeneratedPotions=false;
thread_local int futureHeal=0, progressIndex=-1;
thread_local bool requireThiefKill=false;
thread_local bool heartFight=false, fastBoss=false, fastReady=false, initialTail=false;
thread_local int initialHp=0, initialFairies=0;
thread_local int initialTurn=0;
thread_local bool smokeProbe=false;
thread_local int smokeLossThreshold=15;
// R11 behavior options (r11_behavior.h), bit per option; off by default. The mask is set under the GIL before searches.
unsigned r11Mask=0;
// Added to the MCTS stream seed (bc.seed+bc.floorNum) to repeat a search with another stream; 0 keeps the engine's seed.
long long mctsSeedOffset=0;
thread_local bool r11OmitPotions=false, r11RankLoss=false, r11NoFastReady=false;
thread_local std::vector<std::string> r11Events;  // options that changed the plan, in order
thread_local long long r11Work=0;                  // plan-edit and replay steps the options spent
thread_local Random originalPotionRng;
// Set under the GIL before any search starts; searches only read them.
bool discoveryReroll=true;
// Small-loop rescue beam transitions per MCTS simulation, for fights the loop gate admits and for the others (set_rescue).
long long rescuePerSim=160, rescuePerSimNoGate=160;
// Experiment (set_beam_only): > 0 skips MCTS and gives the rescue portfolio this many transitions per simulation.
long long beamOnlyPerSim=0;
bool discoveryFrames=false;  // headless truth: vanilla per-frame Discovery regeneration instead of the live single one
unsigned incenseTargets=0;  // bit c: ending the fight with Incense Burner counter c is worth one Intangible
int focusTarget=0;  // High Focus mode (mod setting): the Focus a win should end with; 0 is off
std::map<std::string,std::vector<CardId>> actualPools;
// Live counters per branch index, read by the progress reporter while plans run.
struct Progress { std::atomic<long long> simulations{0}, transitions{0}, transitionLimit{0};
    std::atomic<int> rounds{0}, turn{0}, bestHp{-1}, done{0}, phase{0}, budget{0}; };
std::array<Progress,32> progress;
// cancel() bumps the generation; older searches stop at their next replanning round.
std::atomic<int> generation{0};
std::atomic<bool> stopRequested{false};
thread_local int searchGeneration=0;
thread_local long long finishedRounds=0;  // simulations of completed replanning rounds
// Memory budget of the whole process: the sum over all running plan() calls (potion branches search in parallel).
// Accounted, not measured: MCTS edge-arena blocks plus the beam's BattleContext pool, so one branch stops at the same
// point on every machine. A call that sees the sum above the budget ends like a cancel(): best route so far.
constexpr long long DEFAULT_MEMORY_BUDGET=3LL<<30;
// Heap behind one pooled BattleContext (card piles, action queue) on top of sizeof(BattleContext) (~20 KB on Linux):
// RSS growth of a single beam call was 26-28 KB per pooled state, so 8 KB covers the vectors.
constexpr long long BEAM_STATE_HEAP=8192;
long long memoryBudget=DEFAULT_MEMORY_BUDGET;     // set under the GIL; searches only read it
std::atomic<long long> memoryTotal{0};            // sum of every call's current accounted bytes
thread_local long long memoryMine=0, memoryPeak=0, memoryMcts=0, memoryBeam=0;
thread_local bool memoryCapped=false;
// Gives this call's share back when plan() returns or throws.
struct MemoryShare { ~MemoryShare() { memoryTotal-=memoryMine; memoryMine=0; } };
}
static bool memoryTick(long long bytes) {
    const long long total=memoryTotal+=bytes-memoryMine;
    memoryMine=bytes;
    memoryPeak=std::max(memoryPeak,total);
    if(total>memoryBudget)memoryCapped=true;
    return memoryCapped;
}
static Progress *live() {
    return progressIndex>=0 && progressIndex<static_cast<int>(progress.size()) ? &progress[progressIndex] : nullptr;
}
void overlayProgress(int rounds, long long simulations, int bestHp, int turn) {
    finishedRounds=simulations;
    if(auto *p=live()){ p->rounds=rounds; p->simulations=simulations; p->bestHp=bestHp; p->turn=turn; }
}
bool overlaySearchTick(long long done, int roundBestHp, long long arenaBytes) {
    if(auto *p=live()){
        p->simulations=finishedRounds+done;
        if(roundBestHp>p->bestHp.load())p->bestHp=roundBestHp;
    }
    memoryMcts=std::max(memoryMcts,arenaBytes);
    return memoryTick(arenaBytes) || stopRequested.load() || searchGeneration!=generation.load();
}
long long overlaySeedOffset() { return mctsSeedOffset; }
bool overlayInterrupted() { return memoryCapped || stopRequested.load() || searchGeneration!=generation.load(); }
bool overlayFastReady() { return fastReady; }
bool overlayDiscoveryReroll() { return discoveryReroll; }
bool overlayDiscoveryFrames() { return discoveryFrames; }
const std::vector<CardId> *overlayCardPool(CardType type) {
    const char *name=type==CardType::ATTACK?"ATTACK":type==CardType::SKILL?"SKILL":
        type==CardType::POWER?"POWER":type==CardType::STATUS?"COLORLESS":"ALL";
    auto found=actualPools.find(name);
    return found==actualPools.end()?nullptr:&found->second;
}
bool overlayPotionAllowed(const BattleContext &bc, int slot) {
    if(slot<0 || slot>=16 || r11OmitPotions)return false;
    // Smoke is an immediate opening policy branch, never a rollout action.
    if(bc.potions[slot]==Potion::SMOKE_BOMB)return false;
    if(allowGeneratedPotions && bc.potionRng.counter!=originalPotionRng.counter
            && (initialPotion[slot]==Potion::EMPTY_POTION_SLOT || bc.potions[slot]!=initialPotion[slot]))
        return true;
    if(!(allowedMask>>slot & 1u) || bc.potions[slot]!=allowedPotion[slot])return false;
    if(allowGeneratedPotions)return true;
    // A used slot is empty; only a potion generator (Entropic Brew, Alchemize) can refill it,
    // and it advances potionRng. Bottles appearing after that are never authorized, so with
    // several authorized slots any generated potion closes the remaining authorizations.
    bool single=(allowedMask & (allowedMask-1))==0;
    if(single && allowedPotion[slot]!=Potion::ENTROPIC_BREW)return true;
    return bc.potionRng.counter==originalPotionRng.counter;
}
// Run value a victory carries into later fights, in HP-equivalents (score unit = 100).
// ponytail: hand-set weights, not fitted; replace with values estimated from paired runs.
constexpr double EXTRA_PER_MAX_HP=2.0;   // on top of the engine's +1 and the healed current HP
// Incense Burner on target is a must-hold (user rule, 2026-10-21: at least 30 HP).
constexpr double ENERGY_HP=4.0, PEN_NIB_HP=4.0, INTANGIBLE_HP=30.0, DRAW_HP=1.5;
// High Focus mode outranks HP: each Focus point short of the target costs FOCUS_HP, reaching it adds FOCUS_REACH_HP.
constexpr double FOCUS_HP=10.0, FOCUS_REACH_HP=100.0;
static bool focusShort(const BattleContext &bc) { return focusTarget>0 && bc.player.focus<focusTarget; }
double overlayFocusValue(const BattleContext &bc) {
    if(!focusTarget || bc.outcome!=Outcome::PLAYER_VICTORY)return 0;
    return 100.0*(FOCUS_HP*std::min(static_cast<int>(bc.player.focus),focusTarget) + (focusShort(bc) ? 0.0 : FOCUS_REACH_HP));
}
double carryWeight=1.0;  // recovery.carry_weight: the other counters count x2 before an elite, x3 before a Boss
thread_local int initialMaxHp=0;
thread_local double initialDeckCurseHp=0;
thread_local bool initialParasiteRisk=false;
thread_local int initialGoldWealth=0;
thread_local std::vector<std::pair<int,int>> initialGenetic;  // (uniqueId, misc) of each Genetic Algorithm at the root
// Genetic Algorithm's IncreaseMiscAction persists in the deck, so this fight's growth is run value.
// shortcut: the snapshot has no master-deck link, so a copy generated before the root (Hello World) also counts; rare.
static int geneticGrowth(const BattleContext &bc) {
    int total=0;
    for(const auto &[id,start]:initialGenetic) {
        int end=start;
        auto card=[&](const CardInstance &c) {
            if(c.id==CardId::GENETIC_ALGORITHM && c.uniqueId==id) end=std::max(end,static_cast<int>(c.specialData));
        };
        for(int i=0;i<bc.cards.cardsInHand;++i) card(bc.cards.hand[i]);
        for(const auto &c:bc.cards.drawPile) card(c);
        for(const auto &c:bc.cards.discardPile) card(c);
        for(const auto &c:bc.cards.exhaustPile) card(c);
        for(const auto &c:bc.cards.stasisCards) card(c);
        total+=end-start;
    }
    return total;
}
static int fairyCount(const BattleContext &bc) {
    int count=0;
    for(int i=0;i<bc.potionCapacity;++i) count+=bc.potions[i]==Potion::FAIRY_POTION;
    return count;
}
static bool relicsHeld(const BattleContext &bc);
static bool newPermanentCurse(const BattleContext &bc);
bool overlayAcceptTerminal(const BattleContext &bc, const std::vector<search::Action> &actions) {
    if(bc.outcome!=Outcome::PLAYER_VICTORY || bc.player.curHp<=0 || r11NoFastReady)return false;
    if(newPermanentCurse(bc))return false;
    if(smokeProbe) {
        if(std::max(0,initialHp-bc.player.curHp)<smokeLossThreshold
                && fairyCount(bc)>=initialFairies
                && (!initialTail || bc.player.hasRelic<RelicId::LIZARD_TAIL>()))return fastReady=true;
        return false;
    }
    if(focusShort(bc))return false;  // High Focus mode: an early win short of the target does not end the search
    if(heartFight)return fastReady=true;
    if(!fastBoss || bc.turn-initialTurn>20 || 2*std::max(0,initialHp-bc.player.curHp)>initialMaxHp
            || fairyCount(bc)<initialFairies
            || (initialTail && !bc.player.hasRelic<RelicId::LIZARD_TAIL>())
            || !relicsHeld(bc))return false;  // a fast finish still holds Sundial/Nunchaku/... counters
    for(const auto &action:actions)if((action.bits>>29)==1)return false;
    return fastReady=true;
}
bool overlayHeartFight() { return heartFight; }
static double revivalValue(const BattleContext &bc) {
    bool heart=false;
    for(int i=0;i<bc.monsters.monsterCount;++i) heart |= bc.monsters.arr[i].id==MonsterId::CORRUPT_HEART;
    // A refill (especially Bark + Flower) must not outscore keeping a revival.
    // Fairy already receives 4 HP of base inventory value. Keep total reserve at
    // max HP + 20; finite, so spending it remains preferable to losing the fight.
    // Heart is terminal: no future reserve is needed there.
    return (heart ? 0.0 : bc.player.maxHp+16.0)*fairyCount(bc)
        + (!heart && bc.player.hasRelic<RelicId::LIZARD_TAIL>() ? bc.player.maxHp+20.0 : 0.0);
}
// Use the same base exchange rate as the engine's escaped-thief valuation.
constexpr double GOLD_PER_HP=10.0;
static int goldWealth(const BattleContext &bc) {
    int gold=bc.player.gold;
    // Theft is scored separately. Include held stolen gold even if the thief escaped,
    // so moving coins between player and thief cannot masquerade as generated gold.
    for(int i=0;i<bc.monsters.monsterCount;++i) {
        const auto &m=bc.monsters.arr[i];
        if(m.id==MonsterId::LOOTER || m.id==MonsterId::MUGGER) gold+=std::max(0,m.miscInfo);
    }
    return gold;
}
// Progress toward a cross-fight trigger is inventory: n/period of the trigger's value.
// Firing a trigger on the last turn resets progress and is usually wasted, so the
// search learns to hold Nunchaku/Pen Nib and to time Happy Flower/Incense Burner.
// best=true: the value with every counter held one step short of firing (the most a fight can carry).
static double carriedRelicValue(const BattleContext &bc, bool best=false) {
    const auto &p=bc.player;
    auto part=[best](int counter, int period) { return (best ? period-1 : std::max(0, counter)) / static_cast<double>(period); };
    double value=0;
    if(p.hasRelic<RelicId::NUNCHAKU>()) value+=ENERGY_HP*part(p.nunchakuCounter,10);
    // Happy Flower at 2 gives the energy on the next fight's first turn: worth a full energy (streak players hold 2).
    if(p.hasRelic<RelicId::HAPPY_FLOWER>()) value+=ENERGY_HP*(best || p.happyFlowerCounter==2 ? 1.0 : part(p.happyFlowerCounter,3));
    if(p.hasRelic<RelicId::SUNDIAL>()) value+=2*ENERGY_HP*part(p.sundialCounter,3);
    if(p.hasRelic<RelicId::PEN_NIB>()) value+=PEN_NIB_HP*part(p.penNibCounter,10);
    if(p.hasRelic<RelicId::INK_BOTTLE>()) value+=DRAW_HP*part(p.inkBottleCounter,10);
    value*=carryWeight;
    // Targets come from recovery.incense_targets (user rule); none means the counter is worthless.
    if(p.hasRelic<RelicId::INCENSE_BURNER>() && p.incenseBurnerCounter>=0)
        value+=INTANGIBLE_HP*(best ? incenseTargets!=0 : incenseTargets>>p.incenseBurnerCounter & 1u);
    return value;
}
static bool relicsHeld(const BattleContext &bc) { return carriedRelicValue(bc)+1e-9>=carriedRelicValue(bc,true); }
// A permanent curse costs about this much HP over the rest of the run (user estimate).
constexpr double CURSE_HP=30.0, OMAMORI_CHARGE_HP=15.0;
// Writhing Mass's Implant marks miscInfo; exitBattle then adds Parasite to the deck,
// or spends an Omamori charge instead.
static double deckCurseHp(const BattleContext &bc) {
    const auto &m=bc.monsters.arr[0];
    if(m.id!=MonsterId::WRITHING_MASS || !m.miscInfo)return 0;
    return bc.player.hasRelic<RelicId::OMAMORI>() ? OMAMORI_CHARGE_HP : CURSE_HP;
}
static bool newPermanentCurse(const BattleContext &bc) {
    return initialParasiteRisk && deckCurseHp(bc)==CURSE_HP;
}
double getNonMinionMonsterCurHpRatio(const BattleContext &bc);
static double terminalRank(const BattleContext &bc, double value) {
    // R11 loss rescue: a failed retry is ranked by the enemy HP it removed.
    if(r11RankLoss && bc.outcome==Outcome::PLAYER_LOSS)return 1.0+100.0*(1.0-getNonMinionMonsterCurHpRatio(bc));
    if(!initialParasiteRisk)return value;
    const int tier=bc.outcome==Outcome::PLAYER_VICTORY ? (newPermanentCurse(bc) ? 1 : 2)
        : bc.outcome==Outcome::PLAYER_ESCAPE ? 2 : 0;
    const double scale=100.0*std::max(1,initialMaxHp);
    return tier+0.5*(1.0+value/(scale+std::abs(value)));
}
double overlayRankTerminal(const BattleContext &bc, double value) {
    const double rank=terminalRank(bc,value);
    if(search_profile::active && bc.outcome==Outcome::PLAYER_VICTORY && bc.player.curHp>0)
        search_profile::active->win(rank);
    return rank;
}
static int escapedThiefGold(const BattleContext &bc) {
    if(bc.player.hasRelic<RelicId::ECTOPLASM>())return 0;
    int stolen=0;
    bool thief=false, allEscaped=true;
    for(int i=0;i<bc.monsters.monsterCount;++i) {
        const auto &monster=bc.monsters.arr[i];
        if(monster.id==MonsterId::INVALID)continue;
        allEscaped &= monster.isEscaping();
        if(monster.id!=MonsterId::LOOTER && monster.id!=MonsterId::MUGGER)continue;
        thief=true;
        if(monster.isEscaping() && monster.curHp>0)stolen+=std::max(0,monster.miscInfo);
    }
    return thief ? stolen+(allEscaped?15:0) : 0;
}
static int escapedThieves(const BattleContext &bc) {
    int count=0;
    for(int i=0;i<bc.monsters.monsterCount;++i) {
        const auto &monster=bc.monsters.arr[i];
        if((monster.id==MonsterId::LOOTER || monster.id==MonsterId::MUGGER)
                && monster.isEscaping() && monster.curHp>0)++count;
    }
    return count;
}
double overlayRecoveryBonus(const BattleContext &bc) {
    if(bc.outcome!=Outcome::PLAYER_VICTORY)return 0;
    if(requireThiefKill && escapedThieves(bc))return -100000000.0;
    auto hp=bc.victoryHp();
    const int curseGrowth=deckCurseHp(bc)>initialDeckCurseHp
        && bc.player.hasRelic<RelicId::DARKSTONE_PERIAPT>()
        && !bc.player.hasRelic<RelicId::OMAMORI>()
        ? std::min(6,std::max(0,bc.player.maxHp-initialMaxHp)) : 0;
    return overlayFocusValue(bc) + 100.0*(revivalValue(bc) + std::min(futureHeal,hp.maxHp-hp.curHp)
        + EXTRA_PER_MAX_HP*std::max(0,bc.player.maxHp-initialMaxHp)
        // Implant's relic reward must not earn Feed's growth premium.
        - (EXTRA_PER_MAX_HP+search::BattleScumSearcher2::maxHpGainWeight)*curseGrowth
        // A growth point blocks one more damage in every later fight it is played, as a max HP point holds one
        // more HP: price it at Feed's permanent max-HP premium (the engine weight plus EXTRA_PER_MAX_HP).
        + (EXTRA_PER_MAX_HP+search::BattleScumSearcher2::maxHpGainWeight)*geneticGrowth(bc)
        + carriedRelicValue(bc) - deckCurseHp(bc)
        + std::max(0,goldWealth(bc)-initialGoldWealth)/GOLD_PER_HP);
}
static bool overlaySameVictory(const BattleContext &a, const BattleContext &b) {
    if (a.outcome != Outcome::PLAYER_VICTORY || b.outcome != Outcome::PLAYER_VICTORY
            || a.player.curHp <= 0 || b.player.curHp <= 0) return false;
    const auto ah = a.victoryHp();
    const auto bh = b.victoryHp();
    auto inventory = [](const BattleContext &s) {
        const auto &p=s.player;
        return std::make_tuple(p.curHp,p.maxHp,p.gold,p.relicBits0,p.relicBits1,
            p.happyFlowerCounter,p.incenseBurnerCounter,p.inkBottleCounter,p.inserterCounter,
            p.nunchakuCounter,p.penNibCounter,p.sundialCounter,
            goldWealth(s),escapedThiefGold(s),escapedThieves(s),deckCurseHp(s),
            focusTarget ? static_cast<int>(p.focus) : 0);
    };
    if (inventory(a)!=inventory(b) || ah.curHp!=bh.curHp || ah.maxHp!=bh.maxHp
            || a.potionCapacity!=b.potionCapacity || a.potionBarkFlip!=b.potionBarkFlip) return false;
    for (int i=0;i<a.potionCapacity;++i) if (a.potions[i]!=b.potions[i]) return false;
    auto growth = [](const BattleContext &s, bool &supported) {
        std::vector<std::pair<int,int>> out;
        auto card = [&](const CardInstance &c) {
            // shortcut: these permanent rewards are not modeled by the native exit path.
            if (c.id==CardId::LESSON_LEARNED || c.id==CardId::GENETIC_ALGORITHM) supported=false;
            if (c.id==CardId::RITUAL_DAGGER) out.emplace_back(c.uniqueId,c.specialData);
        };
        for (int i=0;i<s.cards.cardsInHand;++i) card(s.cards.hand[i]);
        for (auto &c:s.cards.drawPile) card(c);
        for (auto &c:s.cards.discardPile) card(c);
        for (auto &c:s.cards.exhaustPile) card(c);
        for (auto &c:s.cards.stasisCards) card(c);
        std::sort(out.begin(),out.end());
        return out;
    };
    bool supported=true;
    const auto ag=growth(a,supported), bg=growth(b,supported);
    return supported && ag==bg;
}

// The same victory as reference except for at most one HP less; with half the actions it replaces a long line outside the
// Heart (user, 2026-11-07: a 157-action Intangible grind is not worth one HP).
static bool overlayNearVictory(const BattleContext &a, const BattleContext &reference) {
    if (a.outcome!=Outcome::PLAYER_VICTORY || a.player.curHp<reference.player.curHp-1 || a.player.curHp>reference.player.curHp)
        return false;
    BattleContext lifted=a;
    lifted.player.curHp=reference.player.curHp;
    return overlaySameVictory(lifted,reference);
}

#include "growth_gate.h"
#include "sim/search/nn_prior.h"
#include "loop_beam.h"
#include "smoke_opening.h"
#include "r11_behavior.h"
static bool overlayBeamTick() {
    if (auto *p=live()) {
        if (loop_beam::stats.transitions-p->transitions.load(std::memory_order_relaxed)>=256)
            p->transitions.store(loop_beam::stats.transitions,std::memory_order_relaxed);
    }
    const long long bytes=static_cast<long long>(loop_beam::poolStates)*(static_cast<long long>(sizeof(BattleContext))+BEAM_STATE_HEAP);
    memoryBeam=std::max(memoryBeam,bytes);
    memoryTick(bytes);
    return overlayInterrupted();
}
static bool macroFinish(const BattleContext &root, const BattleContext &end) {
    if (end.outcome != Outcome::PLAYER_VICTORY || end.player.curHp <= 0 || focusShort(end)) return false;
    if (heartFight) return true;
    auto hp = end.victoryHp();
    if (hp.curHp < hp.maxHp || end.player.maxHp < root.player.maxHp || !relicsHeld(end)
            || escapedThieves(end) || deckCurseHp(end) || goldWealth(end) < goldWealth(root)
            || fairyCount(end) < fairyCount(root)
            || (initialTail && !end.player.hasRelic<RelicId::LIZARD_TAIL>())) return false;
    for (int i = 0; i < root.potionCapacity; ++i) if (root.potions[i] != end.potions[i]) return false;
    // Full HP is not an upper bound on permanent card rewards.
    auto reward = [](const CardInstance &c) { return c.id == CardId::FEED || c.id == CardId::HAND_OF_GREED
        || c.id == CardId::RITUAL_DAGGER || c.id == CardId::WISH || c.id == CardId::LESSON_LEARNED
        || c.id == CardId::GENETIC_ALGORITHM; };
    for (int i = 0; i < root.cards.cardsInHand; ++i) if (reward(root.cards.hand[i])) return false;
    for (auto &c : root.cards.drawPile) if (reward(c)) return false;
    for (auto &c : root.cards.discardPile) if (reward(c)) return false;
    for (auto &c : root.cards.exhaustPile) if (reward(c)) return false;
    return true;
}
PYBIND11_MODULE(overlay_search, m) {
    // The observer brackets a single raw plan() on this same thread, including exceptions.
    m.def("_start_profile", []() {
        static thread_local search_profile::Trace trace;
        trace = {};
        trace.start = search_profile::Clock::now();
        search_profile::active = &trace;
    });
    m.def("_finish_profile", []() {
        auto *trace = search_profile::active;
        search_profile::active = nullptr;
        if (!trace) throw std::logic_error("no active search profile");
        py::list stages;
        for (size_t i = 0; i < trace->count; ++i) {
            const auto &s = trace->stages[i];
            py::dict row;
            row["stage"] = s.name; row["width"] = s.width;
            row["offset_s"] = s.offset; row["wall_s"] = s.seconds;
            row["transitions"] = s.transitions;
            stages.append(row);
        }
        py::dict out;
        out["stages"] = stages;
        out["overflow"] = trace->overflow;
        if (trace->firstWin >= 0) {
            out["first_win_s"] = trace->firstWin;
            out["last_score_gain_s"] = trace->lastGain;
        }
        return out;
    });
    m.def("_same_victory", &overlaySameVictory);
    m.def("_near_victory", &overlayNearVictory);
    // Rule-table check for tools/check_loop_gate.py: matched family ids for (card id, upgraded) pairs and relic ids.
    m.def("loop_families", [](const std::vector<std::pair<CardId,bool>> &cards, const std::vector<RelicId> &relics) {
        std::vector<std::string> ids;
        const auto mask=loop_gate::matches(cards,relics);
        for(std::size_t i=0;i<loop_gate::families().size();++i) if(mask>>i & 1u) ids.push_back(loop_gate::families()[i].id);
        return ids;
    });
    m.def("revival_inventory", [](const BattleContext &bc) {
        return std::make_pair(bc.player.hasRelic<RelicId::LIZARD_TAIL>() ? 1 : 0, fairyCount(bc));
    });
    m.def("revival_value", &revivalValue);
    m.def("carried_relic_value", [](const BattleContext &bc) { return carriedRelicValue(bc); });
    m.def("set_discovery_reroll", [](bool value) { discoveryReroll=value; });
    m.def("set_discovery_frames", [](bool value) { discoveryFrames=value; });
    m.def("set_rescue_per_sim", [](long long value) { rescuePerSim=rescuePerSimNoGate=value; });
    m.def("set_beam_only", [](long long perSim) { beamOnlyPerSim=perSim; });
    m.def("set_rescue", [](long long perSim, long long perSimNoGate, int maxWidth, bool plateau) {
        rescuePerSim=perSim; rescuePerSimNoGate=perSimNoGate; loop_beam::rescueMaxWidth=maxWidth; loop_beam::rescuePlateau=plateau;
    });
    m.def("set_mcts_seed_offset", [](long long offset) { mctsSeedOffset=offset; });
    m.def("set_r11", [](unsigned mask) {
        if(mask & ~r11::IMPLEMENTED)throw std::invalid_argument("undefined R11 option bit");
        r11Mask=mask;
    });
    m.def("set_memory_budget", [](long long bytes) {
        if(bytes<=0)throw std::invalid_argument("memory budget must be positive");
        memoryBudget=bytes;
    });
    m.def("set_carry_weight",[](double weight) { carryWeight=weight; });
    m.def("set_max_hp_gain_weight", [](double weight) { search::BattleScumSearcher2::maxHpGainWeight=weight; });
    m.def("set_focus_target", [](int target) {
        if(target<0)throw std::invalid_argument("negative Focus target");
        focusTarget=target;
    });
    m.def("set_incense_targets", [](const std::vector<int> &counters) {
        unsigned mask=0;
        for(int counter:counters) {
            if(counter<0 || counter>5)throw std::invalid_argument("incense counter outside 0-5");
            mask|=1u<<counter;
        }
        incenseTargets=mask;
    });
    m.def("set_card_pools", [](const std::map<std::string,std::vector<CardId>> &pools) {
        for(auto &entry:pools)if(entry.second.size()<3)
            throw std::invalid_argument("card pool has fewer than three candidates");
        actualPools=pools;
    });
    m.def("execute", [](BattleContext &battle, std::uint32_t bits) {
        search::Action action(bits);
        if(!action.isValidAction(battle))throw std::invalid_argument("invalid predicted action");
        action.execute(battle);
    });
    m.def("nn_load", [](const std::string &path) { nn_prior::load(path); });
    m.def("nn_config", [](bool enabled, double widenC, double widenAlpha, int minWidth,
                          double priorWeight, double rankTau, double leafGreedy) {
        auto &c = nn_prior::config();
        c.enabled = enabled; c.widenC = widenC; c.widenAlpha = widenAlpha; c.minWidth = minWidth;
        c.priorWeight = priorWeight; c.rankTau = rankTau; c.leafGreedy = leafGreedy;
    });
    // Candidate edges exactly as tree expansion enumerates them, with their features.
    m.def("nn_candidates", [](const BattleContext &bc) {
        search::BattleScumSearcher2 searcher(bc);
        searcher.enumerateActionsForNode(searcher.root, bc);
        py::list bits, dense, cards, potions;
        nn_prior::Encoded e;
        nn_prior::encodeState(bc, e.dense);
        for (auto &edge : searcher.root.edges) {
            nn_prior::encodeAction(bc, edge.action, e);
            bits.append(edge.action.bits);
            dense.append(std::vector<float>(e.dense, e.dense + nn_prior::DENSE));
            cards.append(e.card);
            potions.append(e.potion);
        }
        return py::make_tuple(bits, dense, cards, potions);
    });
    m.def("nn_logits", [](const BattleContext &bc, const std::vector<std::uint32_t> &bits) {
        std::vector<search::Action> actions;
        for (auto b : bits) actions.emplace_back(b);
        return nn_prior::logits(bc, actions);
    });
    m.def("plan", [](const BattleContext &root, int simulations, const std::vector<int> &slots, int recovery, int index, bool killThieves, bool generatedPotions, bool bossFast, bool smokeOpening, bool bounded, int lossThreshold) {
        if(root.outcome != Outcome::UNDECIDED || root.player.curHp <= 0)
            throw std::invalid_argument("search requires a living combat decision");
        if(recovery<0 || index<0 || index>=static_cast<int>(progress.size()))
            throw std::invalid_argument("invalid potion/recovery policy");
        if(lossThreshold<0)throw std::invalid_argument("negative Smoke Bomb loss threshold");
        smokeProbe=bounded; smokeLossThreshold=lossThreshold;
        if(bounded && (!slots.empty() || simulations<=0))
            throw std::invalid_argument("bounded probe requires no active potions and a positive budget");
        bool smoke=false;
        for(int slot:slots)if(slot>=0 && slot<root.potionCapacity && root.potions[slot]==Potion::SMOKE_BOMB)smoke=true;
        if(smoke && (!smokeOpening || root.turn!=0 || root.player.cardsPlayedThisTurn!=0 || root.player.timesDamagedThisCombat!=0))
            throw std::invalid_argument("Smoke Bomb requires an untouched turn-one opening");
        allowedMask=0;
        heartFight=false;
        for(int i=0;i<root.monsters.monsterCount;++i)heartFight |= root.monsters.arr[i].id==MonsterId::CORRUPT_HEART;
        fastBoss=bossFast; fastReady=false;
        initialHp=root.player.curHp; initialFairies=fairyCount(root);
        initialTurn=root.turn;
        initialTail=root.player.hasRelic<RelicId::LIZARD_TAIL>();
        for(int slot=0;slot<root.potionCapacity;++slot)initialPotion[slot]=root.potions[slot];
        allowGeneratedPotions=generatedPotions;
        for(int slot:slots) {
            if(slot<0 || slot>=root.potionCapacity || slot>=16 || (allowedMask>>slot & 1u))
                throw std::invalid_argument("invalid potion/recovery policy");
            allowedMask|=1u<<slot;
            allowedPotion[slot]=root.potions[slot];
        }
        progressIndex=index;
        originalPotionRng=root.potionRng;
        futureHeal=recovery;
        requireThiefKill=killThieves;
        initialMaxHp=root.player.maxHp;
        initialDeckCurseHp=deckCurseHp(root);
        initialParasiteRisk=root.monsters.arr[0].id==MonsterId::WRITHING_MASS
            && !root.monsters.arr[0].miscInfo && !root.player.hasRelic<RelicId::OMAMORI>();
        initialGoldWealth=goldWealth(root);
        initialGenetic.clear();
        auto genetic=[](const CardInstance &c) {
            if(c.id==CardId::GENETIC_ALGORITHM) initialGenetic.emplace_back(c.uniqueId,c.specialData);
        };
        for(int i=0;i<root.cards.cardsInHand;++i) genetic(root.cards.hand[i]);
        for(const auto &c:root.cards.drawPile) genetic(c);
        for(const auto &c:root.cards.discardPile) genetic(c);
        for(const auto &c:root.cards.exhaustPile) genetic(c);
        for(const auto &c:root.cards.stasisCards) genetic(c);
        searchGeneration=generation.load();
        finishedRounds=0;
        memoryPeak=memoryMcts=memoryBeam=0; memoryCapped=false;
        r11Events.clear(); r11Work=0; r11OmitPotions=r11RankLoss=r11NoFastReady=false;
        MemoryShare memoryShare;
        auto &live=progress[index];
        live.simulations=0; live.rounds=0; live.turn=root.turn; live.bestHp=-1; live.done=0;
        live.phase=1; live.budget=simulations; live.transitions=0; live.transitionLimit=0;
        BattleContext predicted(root);
        combat_search::ReuseResult result;
        bool beamRan=false, beamUsed=false;
        bool macroUsed=false;
        int shortenedFrom=0;  // actions before the shortening pass; 0 when it kept the line
        int smokePrefixes=0;
        bool smokeCapped=false;
        double mctsValue=0;
        {
            // The copy above was taken under the GIL; the search touches no Python objects.
            py::gil_scoped_release release;
            loop_beam::stats = {};
            if(smoke) {
                search_profile::Scope timing("smoke_opening");
                live.phase=5;
                int smokeSlot=-1;
                for(int slot:slots) {
                    auto p=root.potions[slot];
                    if(p==Potion::SMOKE_BOMB)smokeSlot=slot;
                    else if(p!=Potion::STRENGTH_POTION && p!=Potion::FLEX_POTION)
                        throw std::invalid_argument("Smoke prefix only authorizes immediate strength potions");
                }
                auto opening=smokeOpeningPlan(root,smokeSlot,slots);
                predicted=opening.state; result.actions=opening.actions;
                smokePrefixes=opening.prefixes; smokeCapped=opening.capped;
                result.bestHp=predicted.player.curHp;
            } else if(bounded) {
                search_profile::Scope timing("smoke_probe");
                live.phase=4;
                search::BattleScumSearcher2 probe(root);
                probe.preservePotions=true;
                probe.combat4qEnabled=probe.combat4rEnabled=true;
                probe.combatInitialMaxHp=initialMaxHp;
                probe.search(simulations);
                result.simulations=probe.root.simulationCount;
                // Only a complete terminal witness qualifies; an unfinished probe does not act.
                BattleContext replay(root);
                for(const auto &action:probe.bestActionSequence) {
                    if(!action.isValidAction(replay))throw std::runtime_error("invalid bounded probe action");
                    action.execute(replay);
                }
                if(replay.outcome==Outcome::PLAYER_VICTORY) {
                    predicted=replay;
                    for(const auto &action:probe.bestActionSequence)result.actions.push_back(static_cast<int>(action.bits));
                    result.bestHp=predicted.player.curHp;
                }
            } else {
                loop_beam::Best quick;
            const long long beamCap = 160LL * simulations;
            auto value = [](const BattleContext &b){return search::BattleScumSearcher2::evaluateEndState4r(b,initialMaxHp);};
            auto cancelled = [](){return overlayBeamTick();};
            if (loop_beam::cyclePotential(root)) {
                beamRan=true;
                live.phase=2; live.transitionLimit=std::min(beamCap/32,40000LL);
                loop_beam::pass(root,8,std::min(beamCap/32,40000LL),value,cancelled,quick,true);
                ++loop_beam::stats.passes;
            }
            // Any Heart win passes macroFinish, so the deep budget (a long win or a loss at the standard one) skips the
            // shortcut and runs MCTS; the macro win stays a candidate below.
            const bool heartDeep=heartFight && simulations>=128000;
            const loop_beam::Best macroLine=heartDeep && loop_beam::stats.macroActions>0 ? quick : loop_beam::Best{};
            if (quick.found && loop_beam::stats.macroActions > 0 && macroFinish(root,*quick.state) && !heartDeep) {
                predicted=*quick.state; result.actions=quick.actions; result.bestHp=predicted.player.curHp;
                macroUsed=beamUsed=true;
                fastReady=heartFight;
            } else if (beamOnlyPerSim > 0) {
                // Beam alone with the whole budget; a tenth-budget MCTS only supplies a line when the beam finds no win.
                beamRan=true;
                live.phase=3; live.transitionLimit=beamOnlyPerSim*simulations;
                auto best=loop_beam::portfolio(root,beamOnlyPerSim*simulations,value,cancelled,std::move(quick),loop_beam::stats);
                if(best.found) {
                    predicted=*best.state; result.actions=best.actions; result.bestHp=predicted.player.curHp; beamUsed=true;
                } else {
                    live.phase=1;
                    search_profile::Scope timing("mcts");
                    result=combat_search::playoutReusing(predicted,std::max(1,simulations/10),4.0,false,false,true,true,true);
                }
            } else {
                live.transitions=loop_beam::stats.transitions; live.phase=1;
                search_profile::Scope timing(r11Mask ? "r11" : "mcts");
                result=r11Mask ? r11::playout(predicted,simulations)
                    : combat_search::playoutReusing(predicted,simulations,4.0,false,false,true,true,true);
            }
            // Small-loop rescue: only when the MCTS line loses or costs a lot of HP (formed simple loops are found faster by MCTS).
            // The beam gets rescuePerSim state transitions per MCTS simulation and wins only on the planner's own end-state value.
            const long long LOOP_BEAM_PER_SIM=loop_beam::cyclePotential(root) ? rescuePerSim : rescuePerSimNoGate;
            const bool mctsWin=predicted.outcome==Outcome::PLAYER_VICTORY;
            const int cost=std::max(0,root.player.curHp-predicted.player.curHp)
                + static_cast<int>(std::max(0.0,deckCurseHp(predicted)-initialDeckCurseHp));
            mctsValue=search::BattleScumSearcher2::evaluateEndState4r(predicted,initialMaxHp);
            // Deep (refinement) budgets: any HP loss is worth a beam; standard budgets: only a loss or a costly line.
            // Heart victory ends the run; further HP or turn improvements have no continuation value.
            if(!macroUsed && beamOnlyPerSim<=0 && !(heartFight && mctsWin) && (!mctsWin || newPermanentCurse(predicted)
                    || focusShort(predicted)
                    || cost>(simulations>=128000 ? 0 : std::max(6,root.player.maxHp*15/100)))) {
                beamRan=true;
                live.phase=3; live.transitionLimit=LOOP_BEAM_PER_SIM*simulations;
                const int growth = simulations >= 128000 ? growth_gate::remaining(root,allowedMask,allowGeneratedPotions) : -1;
                auto best=loop_beam::portfolio(root,LOOP_BEAM_PER_SIM*simulations,
                    [](const BattleContext &b){return search::BattleScumSearcher2::evaluateEndState4r(b,initialMaxHp);},
                    [](){return overlayBeamTick();},std::move(quick),loop_beam::stats,
                    simulations >= 128000 ? &predicted : nullptr, growth < 0 ? -1 : root.player.maxHp+growth);
                const int mctsHp=predicted.player.curHp;
                if(best.found && (!mctsWin || best.value>mctsValue
                        || (best.value==mctsValue && best.actions.size()<result.actions.size()))) {
                    predicted=*best.state; result.actions=best.actions; result.bestHp=predicted.player.curHp; beamUsed=true;
                }
                if(const char *log=std::getenv("LOOP_BEAM_LOG")) {      // diagnostic only
                    if(FILE *f=std::fopen(log,"a")) {
                        std::fprintf(f,"{\"tid\":%zu,\"t\":%.3f,\"turn\":%d,\"hp0\":%d,\"sims\":%d,\"mcts_win\":%d,\"mcts_hp\":%d,\"mcts_value\":%.3f,\"beam_found\":%d,\"beam_hp\":%d,\"beam_value\":%.3f,\"used\":%d,\"transitions\":%lld,\"layers\":%d,\"passes\":%d}\n",
                            std::hash<std::thread::id>{}(std::this_thread::get_id()),std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count(),root.turn,root.player.curHp,simulations,int(mctsWin),mctsHp,mctsValue,int(best.found),best.found?best.state->player.curHp:-1,
                            best.found?best.value:0.0,int(beamUsed),loop_beam::stats.transitions,loop_beam::stats.layers,loop_beam::stats.passes);
                        std::fclose(f);
                    }
                }
            }
            // Of the deep Heart MCTS line and the macro win, the shorter win is kept.
            if(macroLine.found && macroFinish(root,*macroLine.state)
                    && (predicted.outcome!=Outcome::PLAYER_VICTORY || macroLine.actions.size()<result.actions.size())) {
                predicted=*macroLine.state; result.actions=macroLine.actions; result.bestHp=predicted.player.curHp;
                macroUsed=beamUsed=true;
            }
            // Equal resources, fewest actions: shortening may trade a turn penalty for fewer plays. A Heart
            // victory ends the run and no run fights a second Heart, so there any shorter win is equal (user, 2026-10-24).
            // Elsewhere a win one HP short of this line also counts when it has at most half the actions (user, 2026-11-07).
            if(predicted.outcome==Outcome::PLAYER_VICTORY && result.actions.size()>64 && !overlayInterrupted()) {
                const BattleContext reference=predicted;
                loop_beam::Best seed{true,value(predicted),std::make_shared<BattleContext>(predicted),
                                     result.actions};
                const int floor=heartFight ? 1 : -1;
                const loop_beam::NearVictory near=heartFight ? loop_beam::NearVictory{}
                    : loop_beam::NearVictory{overlayNearVictory,&reference,static_cast<int>(result.actions.size())/2};
                auto shorter=loop_beam::shorten(root,std::move(seed),std::min(LOOP_BEAM_PER_SIM*simulations,2000000LL),
                                                value,cancelled,floor,overlaySameVictory,near);
                if(shorter.actions.size()<result.actions.size()) {
                    shortenedFrom=static_cast<int>(result.actions.size());
                    predicted=*shorter.state; result.actions=shorter.actions; result.bestHp=predicted.player.curHp; beamUsed=true;
                }
            }
            }
        }
        if(macroUsed){ live.bestHp=predicted.player.curHp; live.turn=predicted.turn; }
        live.transitions=loop_beam::stats.transitions;
        if(bounded)live.simulations=result.simulations;
        live.done=1;
        // Smoke Bomb still invokes AbstractRoom.endBattle and victory healing.
        auto hp=(predicted.outcome==Outcome::PLAYER_VICTORY || predicted.outcome==Outcome::PLAYER_ESCAPE)
            ? predicted.victoryHp()
            : VictoryHp{predicted.player.curHp,predicted.player.maxHp};
        py::dict out;
        int emptySlots=0;
        for(int slot=0;slot<predicted.potionCapacity;++slot)emptySlots+=predicted.potions[slot]==Potion::EMPTY_POTION_SLOT;
        out["empty_potion_slots"]=emptySlots;
        out["actions"]=result.actions;
        out["smoke_prefixes"]=smokePrefixes;
        out["smoke_prefix_capped"]=smokeCapped;
        out["turns"]=predicted.turn-root.turn;
        out["fast_ready"]=fastReady;
        out["simulations"]=result.simulations;
        out["hp"]=predicted.player.curHp;
        out["focus"]=static_cast<int>(predicted.player.focus);
        out["post_hp"]=hp.curHp;
        out["max_hp"]=hp.maxHp;
        out["used_tail"]=root.player.hasRelic<RelicId::LIZARD_TAIL>() && !predicted.player.hasRelic<RelicId::LIZARD_TAIL>();
        out["relics_held"]=relicsHeld(predicted);
        out["used_fairy"]=std::max(0,fairyCount(root)-fairyCount(predicted));
        out["gained_gold"]=predicted.outcome==Outcome::PLAYER_VICTORY ? std::max(0,goldWealth(predicted)-initialGoldWealth) : 0;
        out["outcome"]=static_cast<int>(predicted.outcome);
        out["curse_hp"]=predicted.outcome==Outcome::PLAYER_VICTORY ? static_cast<int>(deckCurseHp(predicted)) : 0;
        out["new_permanent_curse"]=predicted.outcome==Outcome::PLAYER_VICTORY && newPermanentCurse(predicted);
        out["lost_gold"]=predicted.outcome==Outcome::PLAYER_VICTORY ? escapedThiefGold(predicted) : 0;
        out["escaped_thieves"]=escapedThieves(predicted);
        out["value"]=search::BattleScumSearcher2::evaluateEndState4r(predicted,initialMaxHp);
        out["loop_beam_ran"]=beamRan;
        out["loop_beam_used"]=beamUsed;
        out["shortened_from"]=shortenedFrom;
        out["loop_beam_transitions"]=beamRan ? loop_beam::stats.transitions : 0;
        out["loop_beam_mcts_value"]=mctsValue;
        out["loop_macro_used"]=macroUsed;
        out["loop_macro_actions"]=loop_beam::stats.macroActions;
        out["loop_gate"]=loop_beam::cyclePotential(root);
        out["memory_peak"]=memoryPeak; out["memory_mcts"]=memoryMcts; out["memory_beam"]=memoryBeam;
        out["memory_capped"]=memoryCapped;
        out["r11_events"]=r11Events; out["r11_work"]=r11Work;
        return out;
    },py::arg("root"),py::arg("simulations"),py::arg("slots"),py::arg("recovery"),py::arg("index"),py::arg("kill_thieves")=false,py::arg("generated_potions")=false,py::arg("boss_fast")=false,py::arg("smoke_opening")=false,py::arg("bounded")=false,py::arg("smoke_loss_threshold")=15);
    m.def("cancel", []() { stopRequested=true; ++generation; });
    m.def("resume", []() { stopRequested=false; });
    m.def("progress", [](int index) {
        if(index<0 || index>=static_cast<int>(progress.size()))throw std::invalid_argument("invalid branch");
        auto &p=progress[index];
        py::dict out;
        const char *phases[]={"waiting","mcts","cycle","beam","smoke_probe","smoke_opening"};
        out["phase"]=phases[p.phase.load()]; out["budget"]=p.budget.load();
        out["transitions"]=p.transitions.load(); out["transition_limit"]=p.transitionLimit.load();
        out["simulations"]=p.simulations.load(); out["rounds"]=p.rounds.load();
        out["turn"]=p.turn.load()+1; out["best_hp"]=p.bestHp.load(); out["done"]=p.done.load()!=0;
        return out;
    });
}
