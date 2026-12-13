//
// Created by keega on 9/18/2021.
//

#include "sim/search/BattleScumSearcher2.h"
#include "sim/search/ExpertKnowledge.h"
#include "combat/HandPlayRules.h"

#include <utility>
#include <string>
#include <memory>
#include <stdexcept>
#include <type_traits>

#include <numeric>
#include "sim/search/nn_prior.h"
using namespace sts;

namespace sts::search {
    thread_local search::BattleScumSearcher2 *g_debug_scum_search;
    template<class NodeLike> void enumerateActionsImpl(NodeLike &, const BattleContext &, bool preservePotions);
    static Action sampleNormalAction(BattleScumSearcher2 &, const BattleContext &);
    template<class NodeLike> void enumerateCardActionsImpl(NodeLike &, const BattleContext &);
    template<class NodeLike> void enumeratePotionActionsImpl(NodeLike &, const BattleContext &, bool preservePotions);
    template<class NodeLike> void enumerateCardSelectActionsImpl(NodeLike &, const BattleContext &);
}

search::BattleScumSearcher2::Edge *search::BattleScumSearcher2::EdgeRange::begin() { return data; }
const search::BattleScumSearcher2::Edge *search::BattleScumSearcher2::EdgeRange::begin() const { return data; }
search::BattleScumSearcher2::Edge *search::BattleScumSearcher2::EdgeRange::end() { return count ? data + count : data; }
const search::BattleScumSearcher2::Edge *search::BattleScumSearcher2::EdgeRange::end() const { return count ? data + count : data; }
search::BattleScumSearcher2::Edge &search::BattleScumSearcher2::EdgeRange::operator[](std::size_t index) {
    assert(index < count); return data[index];
}
const search::BattleScumSearcher2::Edge &search::BattleScumSearcher2::EdgeRange::operator[](std::size_t index) const {
    assert(index < count); return data[index];
}

search::BattleScumSearcher2::Edge *search::BattleScumSearcher2::EdgeArena::allocate(std::size_t count) {
    static_assert(std::is_trivially_destructible_v<Edge>);
    if (count == 0) return nullptr;
    if (count > std::numeric_limits<std::uint32_t>::max())
        throw std::length_error("too many search actions");
    if (blocks.empty() || blocks.back().capacity() - blocks.back().size() < count) {
        const auto ordinary = blocks.empty() ? std::size_t{256}
            : std::min(std::size_t{4096}, blocks.back().capacity() * 2);
        std::vector<Edge> block;
        block.reserve(std::max(count, ordinary));
        blocks.push_back(std::move(block));
    }
    auto &block = blocks.back();
    const auto offset = block.size();
    block.resize(offset + count);
    return block.data() + offset;
}

std::size_t search::BattleScumSearcher2::EdgeArena::storageBytes() const {
    std::size_t bytes = 0;
    for (const auto &block : blocks) bytes += block.capacity() * sizeof(Edge);
    return bytes;
}

void search::BattleScumSearcher2::appendActions(Node &node, const std::vector<RolloutNode::Edge> &actions) {
    if (actions.empty()) return;
    const auto oldSize = node.edges.size();
    const auto size = oldSize + actions.size();
    auto *edges = edgeArena.allocate(size);
    if (oldSize) std::copy(node.edges.begin(), node.edges.end(), edges);
    for (std::size_t i = 0; i < actions.size(); ++i) edges[oldSize + i].action = actions[i].action;
    node.edges = EdgeRange(edges, static_cast<std::uint32_t>(size));
}

void search::BattleScumSearcher2::retainSubtree(const Node &node) {
    if (prefixCaching) throw std::logic_error("cannot replace a tree during search");
    EdgeArena retained;
    Node next = node;
    std::vector<Node *> pending{&next};
    while (!pending.empty()) {
        auto &parent = *pending.back();
        pending.pop_back();
        if (parent.edges.empty()) continue;
        const auto size = parent.edges.size();
        auto *children = retained.allocate(size);
        std::copy(parent.edges.begin(), parent.edges.end(), children);
        parent.edges.data = children;
        for (auto &edge : parent.edges)
            if (!edge.node.edges.empty()) pending.push_back(&edge.node);
    }
    // All copies succeeded: commit before releasing the old, unrelated tree.
    // Search-scoped caches have expired, and their raw node tags cannot escape.
    searchStack.clear();
    root = next;
    edgeArena = std::move(retained);
}



search::BattleScumSearcher2::BattleScumSearcher2(const BattleContext &bc, search::EvalFnc _evalFnc)
    : rootState(new BattleContext(bc)), evalFnc(std::move(_evalFnc)), randGen(bc.seed+bc.floorNum) {
    bestActionValue = std::numeric_limits<double>::lowest();
}

void search::BattleScumSearcher2::search(int64_t simulations) {
    g_debug_scum_search = this;
    // Root addresses may be reused after re-rooting. Bound snapshots to this
    // call, including early returns and exceptions; direct step() calls copy
    // the current root instead of borrowing an expired snapshot.
    struct PrefixScope {
        BattleScumSearcher2 &searcher;
        explicit PrefixScope(BattleScumSearcher2 &s) : searcher(s) {
            s.prefixStates.clear();
            s.prefixStates.resize(32);
            s.deeperPrefixStates.clear();
            s.deeperPrefixStates.resize(256);
            s.pathSnapshots.clear();
            s.pathSnapshots.resize(4096);
            s.prefixCaching = true;
        }
        ~PrefixScope() {
            searcher.prefixCaching = false;
            searcher.prefixStates.clear();
            searcher.deeperPrefixStates.clear();
            searcher.pathSnapshots.clear();
        }
    } prefixScope(*this);

    if (isTerminalState(*rootState)) {
        auto evaluation = combat4rEnabled ? evaluateEndState4r(*rootState, combatInitialMaxHp) :
            combat4qEnabled ? evaluateEndState4q(*rootState) : evaluateEndState(*rootState);
        outcomePlayerHp = rootState->outcome == Outcome::UNDECIDED ? -1 : rootState->player.curHp;
        bestActionSequence = {};

        root.evaluationSum = evaluation;
        root.simulationCount = 1;
        return;
    }

    for (std::int64_t simCount = 0; simCount < simulations; ++simCount) {
        step();
    }
}

// Research: learned ordering of a freshly expanded node's edges (children carry no statistics yet).
static void nnOrderEdges(search::BattleScumSearcher2::Node &node, const BattleContext &bc) {
    // scorer-v2 omits subset masks, so a stable sort of only multi-picks is the identity.
    if (std::all_of(node.edges.begin(), node.edges.end(), [](const auto &edge) {
            return edge.action.getActionType() == search::ActionType::MULTI_CARD_SELECT;
        })) return;
    std::vector<search::Action> actions;
    actions.reserve(node.edges.size());
    for (auto &edge : node.edges) actions.push_back(edge.action);
    const auto z = nn_prior::logits(bc, actions);
    std::vector<int> order(actions.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return z[a] > z[b]; });
    for (std::size_t i = 0; i < order.size(); ++i) node.edges[i].action = actions[order[i]];
}

void search::BattleScumSearcher2::step() {
    searchStack = {&root};
    actionStack.clear();
    int firstEdge = -1;

    // Selection depends only on tree statistics. Defer deterministic state
    // transitions until a new leaf actually needs a simulation. Revisited
    // terminal paths reuse their exact evaluation without consuming RNG.
    while (!searchStack.back()->edges.empty()) {
        auto &node = *searchStack.back();
        const int selected = selectBestEdgeToSearch(node);
        if (searchStack.size() == 1) firstEdge = selected;
        auto &edge = node.edges[selected];
        actionStack.push_back(edge.action);
        searchStack.push_back(&edge.node);
    }
    auto &leaf = *searchStack.back();
    if (leaf.edges.terminalHp != -2) {
        updateFromEvaluation(searchStack, actionStack, leaf.evaluationSum, leaf.edges.terminalHp);
        return;
    }

    // Reconstruct the leaf from an exact snapshot of its own ancestor. Node
    // addresses are stable for this search call. Collisions only cause replay.
    const auto slotFor = [](const Node *node, std::size_t mask) {
        const auto address = reinterpret_cast<std::uintptr_t>(node);
        return ((address >> 4) ^ (address >> 13)) & mask;
    };
    std::size_t skipped = 0;
    const BattleContext *start = rootState.get();
    PrefixSnapshot *saveSlot = nullptr;
    std::size_t saveDepth = 0;
    if (prefixCaching && actionStack.size() >= 2) {
        // At most one new snapshot per simulation. Do not admit deep prefixes
        // that have seen little reuse; their descendants are cheap to replay.
        for (std::size_t d = actionStack.size() / 3 * 3; d >= 3; d -= 3) {
            const auto *node = searchStack[d];
            auto &slot = pathSnapshots[slotFor(node, pathSnapshots.size() - 1)];
            if (slot.node == node) {
                skipped = d;
                start = slot.state.get();
                break;
            }
            if (!saveSlot && node->simulationCount >= 4) {
                saveDepth = d;
                saveSlot = &slot;
            }
        }
        if (!skipped) {
            const auto *node = searchStack[2];
            auto &slot = deeperPrefixStates[slotFor(node, deeperPrefixStates.size() - 1)];
            if (slot.node == node) {
                skipped = 2;
                start = slot.state.get();
            } else if (!saveSlot) {
                saveDepth = 2;
                saveSlot = &slot;
            }
        }
    }
    if (!skipped && prefixCaching && firstEdge >= 0 && firstEdge < 32) {
        auto &cached = prefixStates[firstEdge];
        if (!cached) {
            auto next = std::make_unique<BattleContext>(*rootState);
            actionStack.front().executeEnumerated(*next);
            cached = std::move(next);
        }
        skipped = 1;
        start = cached.get();
    }
    auto &state = simulationState;
    state = *start;
    if (saveSlot) {
        for (; skipped < saveDepth; ++skipped) actionStack[skipped].executeEnumerated(state);
        saveSlot->node = nullptr;
        if (saveSlot->state) *saveSlot->state = state;
        else saveSlot->state = std::make_unique<BattleContext>(state);
        saveSlot->node = searchStack[saveDepth];
    }
    for (; skipped < actionStack.size(); ++skipped) actionStack[skipped].executeEnumerated(state);
    if (isTerminalState(state)) {
        updateFromPlayout(searchStack, actionStack, state);
        return;
    }
    enumerateActionsForNode(leaf, state);
    if (nn_prior::config().enabled && leaf.edges.size() > 1) nnOrderEdges(leaf, state);
    auto &edge = leaf.edges[selectFirstActionForLeafNode(leaf)];
    edge.action.executeEnumerated(state);
    actionStack.push_back(edge.action);
    searchStack.push_back(&edge.node);
    playoutRandom(state, actionStack);
    updateFromPlayout(searchStack, actionStack, state);
}

void search::BattleScumSearcher2::updateFromPlayout(const std::vector<Node *> &stack, const std::vector<Action> &actionStack, const BattleContext &endState) {
    const auto evaluation = combat4rEnabled ? evaluateEndState4r(endState, combatInitialMaxHp) :
        combat4qEnabled ? evaluateEndState4q(endState) : evaluateEndState(endState);
    const int terminalHp = endState.outcome == Outcome::UNDECIDED ? -1 : endState.player.curHp;
    // Only cache a terminal reached by tree edges, not a random continuation
    // whose start node may have many other possible outcomes.
    if (actionStack.size() + 1 == stack.size()) stack.back()->edges.terminalHp = terminalHp;
    updateFromEvaluation(stack, actionStack, evaluation, terminalHp);
}

void search::BattleScumSearcher2::updateFromEvaluation(const std::vector<Node *> &stack,
        const std::vector<Action> &actionStack, double evaluation, int terminalHp) {
    if (evaluation > bestActionValue
            || (evaluation == bestActionValue && actionStack.size() < bestActionSequence.size())) {
        bestActionSequence = actionStack;
        bestActionValue = evaluation;
        outcomePlayerHp = terminalHp;
    }

    if (evaluation < minActionValue) {
        minActionValue = evaluation;
    }

    for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
        auto &node = *(*it);
        // Retain the best sampled continuation for deterministic planning.
        node.evaluationSum = node.simulationCount == 0
            ? evaluation : std::max(node.evaluationSum, evaluation);
        ++node.simulationCount;
    }
}

bool search::BattleScumSearcher2::isTerminalState(const BattleContext &bc) const { // maybe can optimize by making this evaluate directly if score cannot possibly be higher than best
    // A random rollout can exhaust all attacks and enter a real stalemate.
    // End that search branch before the executor's safety limit is reached.
    return bc.outcome != Outcome::UNDECIDED || bc.turn >= 500
        || bc.loopCount >= BattleContext::ACTION_EXECUTION_LIMIT;
}

double search::BattleScumSearcher2::evaluateEdge(const search::BattleScumSearcher2::Node &parent, int edgeIdx) {

    const auto &edge = parent.edges[edgeIdx];

    // Visit every legal edge before applying a finite confidence score.
    if (edge.node.simulationCount == 0) return std::numeric_limits<double>::infinity();
    double qualityValue = 0.0;
    const double evalRange = bestActionValue - minActionValue;
    if (std::isfinite(evalRange) && evalRange > 0.0) {
        const double bestReturn = edge.node.evaluationSum;
        qualityValue = (bestReturn - minActionValue) / evalRange;
    }
    // Identical returns carry no preference; avoid 0/0 and use exploration.
    const double explorationValue = explorationParameter *
        std::sqrt(std::log(parent.simulationCount + 1) / edge.node.simulationCount);

    return qualityValue + explorationValue;
}

int search::BattleScumSearcher2::selectBestEdgeToSearch(const search::BattleScumSearcher2::Node &cur) {
    if (cur.edges.size() == 1) {
        return 0;
    }
    if (nn_prior::config().enabled) {
        const auto &cfg = nn_prior::config();
        const int limit = nn_prior::allowedChildren(cur.simulationCount, static_cast<int>(cur.edges.size()));
        for (int i = 0; i < limit; ++i) {
            if (cur.edges[i].node.simulationCount == 0) return i;
        }
        const double parentLog = std::log(cur.simulationCount + 1);
        const double parentSqrt = std::sqrt(static_cast<double>(cur.simulationCount));
        const double evalRange = bestActionValue - minActionValue;
        const bool usableRange = std::isfinite(evalRange) && evalRange > 0.0;
        int bestEdge = 0;
        double bestEdgeValue = -std::numeric_limits<double>::infinity();
        for (int i = 0; i < limit; ++i) {
            const auto &child = cur.edges[i].node;
            const double quality = usableRange ? (child.evaluationSum - minActionValue) / evalRange : 0.0;
            const double exploration = explorationParameter * std::sqrt(parentLog / child.simulationCount);
            const double prior = cfg.priorWeight * nn_prior::rankWeight(i) * parentSqrt / (1.0 + child.simulationCount);
            const double value = quality + exploration + prior;
            if (value > bestEdgeValue) {
                bestEdge = i;
                bestEdgeValue = value;
            }
        }
        return bestEdge;
    }

    // An unvisited edge has infinite priority; preserve the original tie order.
    auto &next = cur.edges.firstUnvisited;
    while (next < cur.edges.count) {
        if (cur.edges[next].node.simulationCount == 0) return static_cast<int>(next);
        ++next;
    }
    const double parentLog = std::log(cur.simulationCount + 1);
    const double evalRange = bestActionValue - minActionValue;
    const bool usableRange = std::isfinite(evalRange) && evalRange > 0.0;
    const auto score = [&](const Node &child) {
        const double quality = usableRange ? (child.evaluationSum - minActionValue) / evalRange : 0.0;
        // Match the original two floating-point expressions. Combining this
        // into one return expression permits FMA contraction and changes ties.
        const double exploration = explorationParameter * std::sqrt(parentLog / child.simulationCount);
        return quality + exploration;
    };
    int bestEdge = 0;
    double bestEdgeValue = score(cur.edges[0].node);
    for (int i = 1; i < static_cast<int>(cur.edges.size()); ++i) {
        const double value = score(cur.edges[i].node);
        if (value > bestEdgeValue) {
            bestEdge = i;
            bestEdgeValue = value;
        }
    }
    return bestEdge;
}

int search::BattleScumSearcher2::selectFirstActionForLeafNode(const search::BattleScumSearcher2::Node &leafNode) {
    if (nn_prior::config().enabled && leafNode.edges.size() > 1 &&
            std::uniform_real_distribution<double>(0.0, 1.0)(randGen) < nn_prior::config().leafGreedy) {
        const int k = nn_prior::allowedChildren(0, static_cast<int>(leafNode.edges.size()));
        double total = 0;
        for (int i = 0; i < k; ++i) total += nn_prior::rankWeight(i);
        double u = std::uniform_real_distribution<double>(0.0, total)(randGen);
        for (int i = 0; i < k; ++i) {
            u -= nn_prior::rankWeight(i);
            if (u <= 0) return i;
        }
        return k - 1;
    }
    auto dist = std::uniform_int_distribution<int>(0, static_cast<int>(leafNode.edges.size())-1);
    return dist(randGen);
}

void search::BattleScumSearcher2::playoutRandom(BattleContext &state, std::vector<Action> &actionStack) {
    while (!isTerminalState(state)) {
        rolloutNode.edges.clear();
        Action action;
        if (state.inputState == InputState::PLAYER_NORMAL) {
            action = sampleNormalAction(*this, state);
        } else {
            enumerateActionsImpl(rolloutNode, state, preservePotions);
            if (rolloutNode.edges.empty()) {
                // A Defect state with no legal action cannot be continued. Ending the
                // rollout here keeps the search alive; aborting the process would
                // take the whole backend down with a state we can still score.
                // Ironclad keeps the original diagnostics and assert.
                if (state.player.cc == CharacterClass::DEFECT) break;
                std::cerr << state.seed << " " << state.turn << std::endl;
                std::cerr << state.monsters.arr[0].getName() << " " << state.floorNum << " " << monsterEncounterStrings[static_cast<int>(state.encounter)] << std::endl;
                assert(false);
            }
            const int count = static_cast<int>(rolloutNode.edges.size());
            action = rolloutNode.edges[std::uniform_int_distribution<int>(0, count - 1)(randGen)].action;
        }
        actionStack.push_back(action);
        action.executeEnumerated(state);
    }
}

namespace sts::search {
template<class NodeLike>
void enumerateActionsImpl(NodeLike &node,
                                                               const BattleContext &bc, bool preservePotions) {
    switch (bc.inputState) {
        case InputState::PLAYER_NORMAL:
            enumerateCardActionsImpl(node, bc);
            enumeratePotionActionsImpl(node, bc, preservePotions);
            node.edges.push_back({Action(ActionType::END_TURN)});
            break;

        case InputState::CARD_SELECT:
            enumerateCardSelectActionsImpl(node, bc);
            break;

        default:
#ifdef sts_asserts
            std::cerr << "enumerateActionsForNode: invalid input state: " << static_cast<int>(bc.inputState) << std::endl;
            assert(false);
#endif
            break;
    }

#ifdef sts_print_debug
    std::cout << "{ (" << node.edges.size() << ") ";
    for (int i = 0; i < node.edges.size(); ++i) {
        node.edges[i].action.printDesc(std::cout, bc) << ", ";
    }
    std::cout << " }" << std::endl;
#endif
}

// The same hand description supplies exhaustive tree edges and random rollouts.
// A targeted card contributes one action per target, in descending monster order.
struct PlayableHand {
    fixed_list<std::pair<int,int>, CardManager::MAX_HAND_SIZE> slots;
    fixed_list<int, 5> targets;
    unsigned targetedSlots = 0;
    int actionCount = 0;
    int preferredCount = 0;
    int onlyPreferredSlot = -1;
    int preferredOrder = std::numeric_limits<int>::max();

    bool needsTarget(int slot) const { return (targetedSlots & (1u << slot)) != 0; }
    int width(int slot) const { return needsTarget(slot) ? targets.size() : 1; }

    void sortSlots() {
        // At most ten slots. Move only the preceding slots of higher rank;
        // equal ranks keep their original hand order in the returned actions.
        for (int i = 1; i < slots.size(); ++i) {
            const auto value = slots[i];
            int j = i;
            while (j > 0 && value.second < slots[j - 1].second) {
                slots[j] = slots[j - 1];
                --j;
            }
            slots[j] = value;
        }
    }
};

template<bool forRollout>
static PlayableHand describeHand(const BattleContext &bc) {
    PlayableHand hand;
    if (!bc.isCardPlayAllowed()) return hand;
    for (int i = bc.monsters.monsterCount - 1; i >= 0; --i) {
        if (bc.monsters.arr[i].isTargetable())
            hand.targets.push_back(i);
    }
    const bool hasLegalTarget = !hand.targets.empty() && !bc.monsters.areMonstersBasicallyDead();
    const HandPlayRules rules(bc.player, hasLegalTarget);
    for (int slot = 0; slot < bc.cards.cardsInHand; ++slot) {
        const auto &card = bc.cards.hand[slot];
        const unsigned flags = HandPlayRules::flagsFor(card);
        if (!rules.allows(card, flags, bc)) continue;
        if (slot > 0) {
            const auto &previous = bc.cards.hand[slot - 1];
            if (card.id == previous.id && card.costForTurn == previous.costForTurn &&
                card.cost == previous.cost && card.freeToPlayOnce == previous.freeToPlayOnce &&
                card.specialData == previous.specialData &&
                (card.upgraded == previous.upgraded || card.id == CardId::SEARING_BLOW)) continue;
        }

        const int order = Expert::getPlayOrdering(card.id);
        hand.slots.push_back({slot, order});
        if (HandPlayRules::needsTarget(flags)) hand.targetedSlots |= 1u << slot;
        if constexpr (forRollout) {
            const int width = hand.width(slot);
            hand.actionCount += width;
            if (order < hand.preferredOrder) {
                hand.preferredOrder = order;
                hand.preferredCount = width;
                hand.onlyPreferredSlot = slot;
            } else if (order == hand.preferredOrder) {
                hand.preferredCount += width;
                hand.onlyPreferredSlot = -1;
            }
        }
    }
    return hand;
}

template<class NodeLike>
void enumerateCardActionsImpl(NodeLike &node, const BattleContext &bc) {
    auto hand = describeHand<false>(bc);
    hand.sortSlots();
    for (const auto &entry : hand.slots) {
        const int slot = entry.first;
        if (hand.needsTarget(slot)) {
            for (int target : hand.targets)
                node.edges.push_back({Action(ActionType::CARD, slot, target)});
        } else {
            node.edges.push_back({Action(ActionType::CARD, slot)});
        }
    }
}

static Action sampleNormalAction(BattleScumSearcher2 &searcher, const BattleContext &bc) {
    auto hand = describeHand<true>(bc);
    auto &potions = searcher.rolloutNode;
    enumeratePotionActionsImpl(potions, bc, searcher.preservePotions);
    // The full list is cards, potions, then END_TURN. All random draws use
    // its original indices even when the selected action needs no sorted hand.
    const int endTurn = hand.actionCount + static_cast<int>(potions.edges.size());
    auto &rng = searcher.randGen;
    std::uniform_int_distribution<int> keepEndTurn(0, 9);
    int index;
    do {
        index = std::uniform_int_distribution<int>(0, endTurn)(rng);
    } while (hand.actionCount != 0 && index == endTurn && keepEndTurn(rng) != 0);
    if (index == endTurn) return Action(ActionType::END_TURN);
    if (index >= hand.actionCount) return potions.edges[index - hand.actionCount].action;

    const bool prefer = searcher.combat4Enabled ? std::uniform_int_distribution<int>(0, 3)(rng) != 0
                                                 : std::uniform_int_distribution<int>(0, 1)(rng) == 1;
    if (prefer) index = std::uniform_int_distribution<int>(0, hand.preferredCount - 1)(rng);
    int slot;
    if (prefer && hand.onlyPreferredSlot >= 0) {
        slot = hand.onlyPreferredSlot;
    } else if (hand.slots.size() == 1) {
        slot = hand.slots.front().first;
    } else {
        // Use a stable hand-slot tie rule for equal priorities. When a rollout
        // requests a preferred card, only minimum-rank slots can contribute.
        if (prefer) {
            int i = 0;
            for (;; ++i) {
                const auto &entry = hand.slots[i];
                if (entry.second != hand.preferredOrder) continue;
                const int width = hand.width(entry.first);
                if (index < width) break;
                index -= width;
            }
            slot = hand.slots[i].first;
        } else {
            hand.sortSlots();
            int i = 0;
            while (index >= hand.width(hand.slots[i].first)) {
                index -= hand.width(hand.slots[i].first);
                ++i;
            }
            slot = hand.slots[i].first;
        }
    }
    if (!hand.needsTarget(slot)) return Action(ActionType::CARD, slot);
    int target = hand.targets[index];
    if (searcher.focusTargets && hand.targets.size() > 1 && bc.cards.hand[slot].getType() == CardType::ATTACK) {
        const auto durability = [&](int i) { return bc.monsters.arr[i].curHp + bc.monsters.arr[i].block; };
        int best = durability(target);
        for (int other : hand.targets) {
            const int value = durability(other);
            if (value < best) {
                best = value;
                target = other;
            }
        }
    }
    return Action(ActionType::CARD, slot, target);
}

template<class NodeLike>
void enumeratePotionActionsImpl(NodeLike &node, const BattleContext &bc, bool preservePotions) {
    for (int i = 0; i < bc.potionCapacity; ++i) {
        const auto p = bc.potions[i];
        if (p == Potion::EMPTY_POTION_SLOT || p == Potion::INVALID) continue;
        if (potionRequiresTarget(p)) {
            for (int t = 0; t < bc.monsters.monsterCount; ++t) {
                Action use(ActionType::POTION, i, t);
                if (use.isValidAction(bc)) node.edges.push_back({use});
            }
        } else {
            Action use(ActionType::POTION, i);
            if (use.isValidAction(bc)) node.edges.push_back({use});
        }
        Action discard(ActionType::POTION, i, -1);
        // No reliable in-combat replacement proof: omit all discard edges.
        if (!preservePotions && discard.isValidAction(bc)) node.edges.push_back({discard});
    }
}

template <typename NodeLike, typename ForwardIt>
void setupCardOptionsHelper(NodeLike &node, const ForwardIt begin, const ForwardIt end, const std::function<bool(const CardInstance &)> &p= nullptr) {
    for (int i = 0; begin+i != end; ++i) {
        const auto &c = begin[i];
        if (!p || (p(c))) {
            node.edges.push_back(
                    {search::Action(search::ActionType::SINGLE_CARD_SELECT, i)}
                );
        }
    }
}

template<class NodeLike>
void enumerateCardSelectActionsImpl(NodeLike &node,
                                                                  const BattleContext &bc) {

    switch (bc.cardSelectInfo.cardSelectTask) {
        case CardSelectTask::ARMAMENTS:
            setupCardOptionsHelper( node, bc.cards.hand.begin(), bc.cards.hand.begin() + bc.cards.cardsInHand,
                                    [] (const CardInstance &c) { return c.canUpgrade(); });
            break;

        case CardSelectTask::CODEX:
            for (int i = 0; i < 4; ++i) { // i -> 3 action means skip
                node.edges.push_back({Action(search::ActionType::SINGLE_CARD_SELECT, i)});
            }
            break;

        case CardSelectTask::DISCOVERY:
            for (int i = 0; i < 3; ++i) {
                node.edges.push_back({Action(search::ActionType::SINGLE_CARD_SELECT, i)});
            }
            break;

        case CardSelectTask::CHOOSE_ONE:
            for (int i = 0; i < BattleContext::chooseOneCount(bc.cardSelectInfo.data0); ++i) {
                node.edges.push_back({Action(search::ActionType::SINGLE_CARD_SELECT, i)});
            }
            break;

        case CardSelectTask::DUAL_WIELD:
            setupCardOptionsHelper( node, bc.cards.hand.begin(), bc.cards.hand.begin() + bc.cards.cardsInHand,
                                    [] (const CardInstance &c) {
                                        return c.getType() == CardType::POWER || c.getType() == CardType::ATTACK;
                                    });
            break;

        case CardSelectTask::EXHUME:
            setupCardOptionsHelper(node, bc.cards.exhaustPile.begin(), bc.cards.exhaustPile.end(),
                                   [](const auto &c) { return c.getId() != CardId::EXHUME; });
            break;

        case CardSelectTask::EXHAUST_ONE:
            setupCardOptionsHelper(node, bc.cards.hand.begin(), bc.cards.hand.begin() + bc.cards.cardsInHand);
            break;

        case CardSelectTask::FORETHOUGHT:
        case CardSelectTask::LIQUID_MEMORIES_POTION:
        case CardSelectTask::MEDITATE:
        case CardSelectTask::OMNISCIENCE:
            for (const auto &action : Action::enumerateCardSelectActions(bc)) node.edges.push_back({action});
            break;

        case CardSelectTask::WARCRY:
        case CardSelectTask::SETUP:
            setupCardOptionsHelper(node, bc.cards.hand.begin(), bc.cards.hand.begin() + bc.cards.cardsInHand);
            break;

        case CardSelectTask::HEADBUTT:
            setupCardOptionsHelper(node, bc.cards.discardPile.begin(), bc.cards.discardPile.end());
            break;

        case CardSelectTask::SECRET_TECHNIQUE:
            setupCardOptionsHelper(node, bc.cards.drawPile.begin(), bc.cards.drawPile.end(),
                                    [] (const CardInstance &c) {
                                        return c.getType() == CardType::SKILL;
                                    });
            break;

        case CardSelectTask::SECRET_WEAPON:
            setupCardOptionsHelper(node, bc.cards.drawPile.begin(), bc.cards.drawPile.end(),
                                    [] (const CardInstance &c) {
                                        return c.getType() == CardType::ATTACK;
                                    });
            break;

        case CardSelectTask::EXHAUST_MANY:
        case CardSelectTask::GAMBLE:
        case CardSelectTask::DISCARD_MANY:
        case CardSelectTask::RETAIN_MANY:
        case CardSelectTask::SCRY:
            for (const auto &action : Action::enumerateCardSelectActions(bc)) {
                node.edges.push_back({action});
            }
            break;

        case CardSelectTask::HOLOGRAM:
            setupCardOptionsHelper(node, bc.cards.discardPile.begin(), bc.cards.discardPile.end());
            break;

        case CardSelectTask::NIGHTMARE:
        case CardSelectTask::DISCARD_ONE:
        case CardSelectTask::RECYCLE:
            setupCardOptionsHelper(node, bc.cards.hand.begin(), bc.cards.hand.begin() + bc.cards.cardsInHand);
            break;

        case CardSelectTask::SEEK:
            // The grid keeps showing every card until the last pick, so a card
            // already picked is still on screen but no longer selectable.
            for (int i = 0; i < static_cast<int>(bc.cards.drawPile.size()); ++i) {
                const auto &chosen = bc.cardSelectInfo.selectedIndices;
                if (std::find(chosen.begin(), chosen.end(), i) != chosen.end()) continue;
                node.edges.push_back({Action(search::ActionType::SINGLE_CARD_SELECT, i)});
            }
            break;

        default:
#ifdef sts_asserts
            assert(false);
#endif
            break;
    }
}

} // namespace sts::search

void search::BattleScumSearcher2::enumerateActionsForNode(Node &node, const BattleContext &bc) {
    enumerateActionsForNode(expansionActions, bc);
    appendActions(node, expansionActions.edges);
}
void search::BattleScumSearcher2::enumerateActionsForNode(RolloutNode &node, const BattleContext &bc) {
    node.edges.clear();
    enumerateActionsImpl(node, bc, preservePotions);
}
void search::BattleScumSearcher2::enumerateCardActions(Node &node, const BattleContext &bc) {
    expansionActions.edges.clear();
    enumerateCardActionsImpl(expansionActions, bc);
    appendActions(node, expansionActions.edges);
}
void search::BattleScumSearcher2::enumeratePotionActions(Node &node, const BattleContext &bc) {
    expansionActions.edges.clear();
    enumeratePotionActionsImpl(expansionActions, bc, preservePotions);
    appendActions(node, expansionActions.edges);
}
void search::BattleScumSearcher2::enumerateCardSelectActions(Node &node, const BattleContext &bc) {
    expansionActions.edges.clear();
    enumerateCardSelectActionsImpl(expansionActions, bc);
    appendActions(node, expansionActions.edges);
}

double getNonMinionMonsterCurHpRatio(const BattleContext &bc) {
    int curHpTotal = 0;
    int maxHpTotal = 0;

    for (int i = 0; i < bc.monsters.monsterCount; ++i) {
        const auto &m = bc.monsters.arr[i];
        if (!m.hasStatus<MS::MINION>() && m.id != sts::MonsterId::INVALID) {
            curHpTotal += m.curHp;
            maxHpTotal += m.maxHp;
        }
    }

    if (curHpTotal == 0 || maxHpTotal == 0) {
        return 0;
    }

    return (double)curHpTotal / maxHpTotal;
}

static double evaluatePotionEndState(const BattleContext &bc, double potionScore) {
    if (bc.outcome == Outcome::UNDECIDED) return -1000000.0;

    if (bc.outcome == Outcome::PLAYER_VICTORY) {
        return 100 * (35 + bc.player.curHp + potionScore - (bc.turn * 0.01));
    } else if (bc.outcome == Outcome::PLAYER_ESCAPE) {
        return 100 * (bc.player.curHp + potionScore);
    } else {
//        double statusScore =
//                (bc.player.getStatus<PS::STRENGTH>() * .5);
        const bool couldHaveSpikers = bc.encounter == MonsterEncounter::THREE_SHAPES || bc.encounter == MonsterEncounter::FOUR_SHAPES;
        double energyPenalty = bc.energyWasted * -0.2 * (couldHaveSpikers ? 0 : 1);
        double drawBonus = bc.cardsDrawn * 0.03;
        double aliveScore = bc.monsters.monstersAlive*-1;

        return (1-getNonMinionMonsterCurHpRatio(bc))*10 + aliveScore + energyPenalty + std::min(20.0, drawBonus + bc.turn * .2) + potionScore / 2;
    }
}

double search::BattleScumSearcher2::evaluateEndState(const BattleContext &bc) {
    return evaluatePotionEndState(bc, bc.potionCount * 4);
}

// No inventory value for a failed terminal, including an undecided cutoff.
double search::BattleScumSearcher2::evaluateEndState4q(const BattleContext &bc) {
    const bool survived = bc.outcome == Outcome::PLAYER_VICTORY || bc.outcome == Outcome::PLAYER_ESCAPE;
    return evaluatePotionEndState(bc, survived ? bc.potionCount * 4 : 0);
}

static double escapedThiefPenaltyHp(const BattleContext &bc, int victoryHp) {
    if (bc.player.hasRelic<RelicId::ECTOPLASM>() || victoryHp <= 0) return 0;

    bool hasThief = false;
    bool allEscaped = true;
    int lostGold = 0;
    for (int i = 0; i < bc.monsters.monsterCount; ++i) {
        const auto &monster = bc.monsters.arr[i];
        if (monster.id == MonsterId::INVALID) continue;
        allEscaped &= monster.isEscaping();
        if (monster.id != MonsterId::LOOTER && monster.id != MonsterId::MUGGER) continue;
        hasThief = true;
        // An escape intent alone is not an escape: killing it first returns its gold.
        if (monster.isEscaping() && monster.curHp > 0) lostGold += std::max(0, monster.miscInfo);
    }
    if (!hasThief) return 0;

    // Normal gold is rolled from [10, 20] unless every monster escaped. Use its
    // base mean, not a future reward roll or modifiers absent from this state.
    // Card rewards survive escape; potion odds depend on run state absent from
    // BattleContext and are not estimated here.
    if (allEscaped) lostGold += 15;
    if (lostGold == 0) return 0;

    // Ten gold starts at one HP of value. Diminishing value keeps the entire
    // penalty below 10% of post-victory HP, so low-health survival dominates.
    // Unlike a hard cap, this remains strictly increasing in lost gold: partial
    // recovery must still improve otherwise equal plans, even at low HP.
    const double goldHp = lostGold / 10.0;
    return goldHp * victoryHp / (victoryHp + 10.0 * goldHp);
}

double search::BattleScumSearcher2::evaluateEndState4r(const BattleContext &bc, int initialMaxHp) {
    if (bc.outcome != Outcome::PLAYER_VICTORY) return evaluateEndState4q(bc);
    const auto hp = bc.victoryHp();
    // Keep the existing Feed, potion and turn values, then account for escaped gold.
    // The projection cannot create rewards, enter another room or consume RNG.
    return evaluateEndState4q(bc) + 100.0 * (hp.curHp - bc.player.curHp)
        + 100.0 * maxHpGainWeight * std::max(0, bc.player.maxHp - initialMaxHp)
        - 100.0 * escapedThiefPenaltyHp(bc, hp.curHp);
}

struct LayerStruct {
    const search::BattleScumSearcher2::Node *node;
    BattleContext *bc;
    int edgeIdx;
};

typedef std::pair<search::BattleScumSearcher2::Edge, std::unique_ptr<const BattleContext>> EdgeInfo;

std::vector<EdgeInfo> getEdgesForLayer(const search::BattleScumSearcher2 &s, int layerNum) {
    if (layerNum <= 0) {
        return {};
    }

    std::vector<EdgeInfo> layerEdges;

    std::vector<LayerStruct> curStack { {&s.root, new BattleContext(*s.rootState), 0} };

    while (!curStack.empty()) {
        if (curStack.size() == layerNum) {
            for (const auto &edge : curStack.back().node->edges) {
                layerEdges.emplace_back(edge, new BattleContext(*curStack.back().bc));
            }
        }

       // curStack size less than layerNum
       const bool visitedAll = curStack.back().edgeIdx >= curStack.back().node->edges.size();
       if (visitedAll || curStack.size() == layerNum) {
           delete curStack.back().bc;
           curStack.pop_back();
           continue;
       }

        // visit next edge
        auto &nextIdx = curStack.back().edgeIdx;
        const auto action = curStack.back().node->edges[nextIdx].action;

        BattleContext bc(*curStack.back().bc);
        action.execute(bc);

        curStack.push_back( {&curStack.back().node->edges[nextIdx++].node, new BattleContext(bc), 0} );
    }

    return layerEdges;
}

void search::BattleScumSearcher2::printSearchTree(std::ostream &os, int levels) {
    std::vector<std::vector<EdgeInfo>> layerEdges;
    for (int depth = 1; depth <= levels; ++depth) {
        layerEdges.push_back(getEdgesForLayer(*this, depth));
    }

//    auto maxIt = std::max(layerEdges.begin(), layerEdges.end(), [](auto a, auto b) { return a->size() < b->size(); });
//    if (maxIt == layerEdges.end()) {
//        return;
//    }
//    // maxIt points to something
//    const auto maxSize = maxIt->size();
//    constexpr auto edgeWidth = 30;

    for (int depth = 0; depth < levels; ++depth) {
        for (const auto &x : layerEdges[depth]) {
            os << "(" << x.first.node.simulationCount << ")";
            x.first.action.printDesc(os, *x.second) << "\t";
        }
        std::cout << '\n';
    }

}

void search::BattleScumSearcher2::printSearchStack(std::ostream &os, bool skipLast) {
    for (int i = 0; i < actionStack.size(); ++i) {
        const auto &a = actionStack[i];
        os << std::hex << a.bits << '\n';
    }

    os.flush();

//    BattleContext curBc = *rootState;
//    os << "explorationParameter: " << explorationParameter << '\n';
//    os << "bestActionValue: " << bestActionValue << '\n';
//    os << "minActionValue: " << minActionValue << '\n';
//    os << "outcomePlayerHp: " << outcomePlayerHp << '\n';
//    os << "root node:\n";
//    os << curBc << "\n";
//
//    for (int i = 0; i < actionStack.size(); ++i) {
//        if (i < searchStack.size()) {
//            const auto &n = searchStack[i];
//            os << i << " nodeSearched: " << n->simulationCount << " { ";
//            for (const auto &edge : n->edges) {
//                os << "(" << edge.node.simulationCount << ")";
//                edge.action.printDesc(os, curBc) << " ";
//            }
//            os << "}\n";
//        }
//
//        const auto &a = actionStack[i];
//        os << i << " actionTaken: ";
//        a.printDesc(os, curBc) << '\n';
//
//        if (skipLast && (i + 1 >= actionStack.size())) {
//            break;
//        }
//
//        a.execute(curBc);
//        os << curBc << '\n';
//    }
//
//    os.flush();
}
