"""One exclusive phase/activity tag per worker, with optional K1 deduplication."""
import json
from common import lab, read, rep, variant, write
from cycle_tags import PHASES, PARTS
from dispatch_sites import beam, native, tree

if variant == 'copy_members':
    from copy_layout import MEMBER_PARTS
    PARTS = PARTS + MEMBER_PARTS

if variant == 'breakdown_k1':
    from kernel import checks, transform
    beam, _, _ = transform(beam, None, None)
    native = checks(native)

# Source tags and report labels come from the same ordered vocabulary.
header = '''#pragma once
#include <atomic>
#include <stdexcept>
#include <string>
namespace p5 {
enum Part { ''' + ', '.join(x.capitalize() for x in PARTS) + ''', Count };
enum Phase { Plan=0, Beam=Count, Tree=2*Count, Random=3*Count };
inline thread_local std::atomic<int> tag{0};
inline int current() { return tag.load(std::memory_order_relaxed); }
inline std::string label(int i) {
    const char *phases[] = {''' + ','.join(map(json.dumps, PHASES)) + '''};
    const char *parts[] = {''' + ','.join(map(json.dumps, PARTS)) + '''};
    return std::string(phases[i/Count]) + "." + parts[i%Count];
}
struct Frame {
    int old = current();
    explicit Frame(Phase phase) { tag.store(phase, std::memory_order_relaxed); }
    explicit Frame(Part part) { set(part); }
    void set(Part part) { tag.store(old - old%Count + part, std::memory_order_relaxed); }
    ~Frame() { tag.store(old, std::memory_order_relaxed); }
};
}
namespace flow {
enum Site { Beam, Tree, Random, Other };
struct Scope {
    int old = p5::current();
    Scope(Site site, unsigned kind) {
        if (kind >= 5) throw std::logic_error("unknown native action");
        const int phase = site == Other ? 0 : (int(site)+1)*p5::Count;
        p5::tag.store(phase+int(p5::Card)+int(kind), std::memory_order_relaxed);
    }
    ~Scope() { p5::tag.store(old, std::memory_order_relaxed); }
};
}
'''
write('probe.h', header)
observer = read(lab/'p5/observer.h')
start = observer.index('        const char *phases[]=')
stop = observer.index('        int n=0;', start)
observer = observer[:start] + observer[stop:]
observer = rep(observer, 'auto key=std::string(phases[i/Count])+"."+parts[i%Count];',
               'auto key=label(i);')
# Verify the partition against the independent difference of the endpoint readings.
observer = rep(observer, 'missed=0;', 'missed=0, elapsed=0;')
observer = rep(observer, 'HANDLE handles[]={stop,timer};',
               'const auto first=last; HANDLE handles[]={stop,timer};')
observer = rep(observer, 'missed=now-last;', 'elapsed=now-first;missed=now-last;')
observer = rep(observer, 'row["tail"]=missed;', 'row["tail"]=missed;row["elapsed"]=elapsed;')
write('observer.h', observer)

native = rep(native, 'PYBIND11_MODULE(overlay_search, m) {', '''#include "observer.h"
PYBIND11_MODULE(overlay_search, m) {
    using Kind = sts::search::ActionType;
    static_assert(int(Kind::CARD)==0 && int(Kind::POTION)==1 && int(Kind::SINGLE_CARD_SELECT)==2
                  && int(Kind::MULTI_CARD_SELECT)==3 && int(Kind::END_TURN)==4);
    p5::rate=500;
    m.def("_check_scopes", [](){
        std::vector<std::string> result;
        auto mark = [&](){ result.push_back(p5::label(p5::current())); };
        mark();
        {
            p5::Frame phase(p5::Tree);
            p5::Frame part(p5::Select);
            mark();
            { flow::Scope inner(flow::Tree, unsigned(Kind::CARD)); mark(); }
            mark();
            part.set(p5::Prefix); mark();
        }
        mark();
        return result;
    });''')
native = rep(native, 'progressIndex=index;', 'progressIndex=index; p5::Observer probe;')
native = rep(native, 'out["loop_beam_ran"]', 'out["_stats"]=probe.report();\n        out["loop_beam_ran"]')


def enter(text, anchor, part):
    return rep(text, anchor, anchor + ' p5::Frame measure' + part + '(p5::' + part + ');')


def wrap(text, line, part):
    return rep(text, line, '{ p5::Frame measure' + part + '(p5::' + part + '); ' + line + ' }')


for anchor, part in [
    ('int winFloor = -1, SameVictory sameVictory = nullptr, NearVictory near = {}) {', 'Beam'),
    ('clone(const BattleContext &src) {', 'Pool'),
    ('operator()(BattleContext *p) const {', 'Release'),
    ('bucketKey(Node &n) {', 'Store'),
    ('inline std::string_view bucketView(const BattleContext &b) {', 'Encode'),
    ('Inserted insert(const KeyRef &ref) {', 'Lookup'),
    ('    void clear() {', 'Lookup'),
    ('-> const std::vector<search::RolloutNode::Edge> & {', 'Menu'),
    ('auto rank = [&](Node &n) {', 'Rank'),
    ('auto sortByLane = [&](std::vector<std::size_t> &idx, int lane) {', 'Sort'),
    ('auto compact = [&]() {', 'Compact'),
    ('inline void materialize(Node &n) {', 'Path'),
]:
    beam = enter(beam, anchor, part)
beam = wrap(beam, '*p = src;', 'Copy')
beam = enter(beam, 'if (free_.empty()) { ++poolStates;', 'Copy')
hash_fn = 'hashWords' if variant == 'breakdown_k1' else 'std::hash<std::string_view>{}'
beam = wrap(beam, 'n.keyHash = ' + hash_fn + '(n.key);', 'Hash')

for anchor, part in [
    ('::search(int64_t simulations) {', 'Tree'),
    ('::playoutRandom(BattleContext &state, std::vector<Action> &actionStack) {', 'Random'),
    ('::step() {', 'Select'),
    ('::selectFirstActionForLeafNode(const search::BattleScumSearcher2::Node &leafNode) {', 'Select'),
    ('::appendActions(Node &node, const std::vector<RolloutNode::Edge> &actions) {', 'Expand'),
    ('::enumerateActionsForNode(RolloutNode &node, const BattleContext &bc) {', 'Menu'),
    ('const BattleContext &endState) {', 'Evaluate'),
    ('double evaluation, int terminalHp) {', 'Update'),
]:
    tree = enter(tree, anchor, part)
tree = rep(tree, '    const auto slotFor =', '    measureSelect.set(p5::Prefix);\n    const auto slotFor =')
tree = rep(tree, '    auto &state = simulationState;',
           '    measureSelect.set(p5::Rest);\n    auto &state = simulationState;')
tree = wrap(tree, 'state = *start;', 'Restore')
tree = enter(tree, 'if (!cached) {', 'Save')
tree = enter(tree, 'if (saveSlot) {', 'Save')
tree = wrap(tree, 'action = sampleNormalAction(*this, state);', 'Menu')
tree = wrap(tree, 'enumerateActionsImpl(rolloutNode, state, preservePotions);', 'Menu')

write('native.cpp', '#include "probe.h"\n' + native)
write('loop_beam.h', beam)
write('BattleScumSearcher2.cpp', '#include "probe.h"\n' + tree)
