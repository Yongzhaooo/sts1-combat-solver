#ifndef STS_LIGHTSPEED_ACTIONQUEUE_H
#define STS_LIGHTSPEED_ACTIONQUEUE_H

#include "sts_common.h"
#include <array>
#include <cassert>
#include <functional>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace sts {

    struct BattleContext;
    struct DigestAccess; // combat/StateDigest.h reads the ring
    using ActionFunction = std::function<void(BattleContext &)>;

    // Most combat actions carry at most two integers. They can cross the
    // queue by value without copying or destroying a type-erased closure.
    // Other callables retain std::function's value and ownership semantics.
    struct Action {
        using SimpleFunction = void (*)(BattleContext &, int, int);
        struct Simple {
            SimpleFunction function;
            int first, second;
        };
        class Callback {
            std::variant<Simple, ActionFunction> function = Simple{};
        public:
            Callback() = default;
            Callback(Simple call) : function(call) {}
            template<class F, std::enable_if_t<
                !std::is_same_v<std::decay_t<F>, Callback> &&
                std::is_constructible_v<ActionFunction, F &&>, int> = 0>
            Callback(F &&call) : function(std::in_place_type<ActionFunction>, std::forward<F>(call)) {}

            void operator()(BattleContext &bc) const {
                if (const auto *call = std::get_if<Simple>(&function)) {
                    if (!call->function) throw std::bad_function_call();
                    call->function(bc, call->first, call->second);
                } else {
                    std::get<ActionFunction>(function)(bc);
                }
            }

            Callback(const Callback &) = default;
            Callback(Callback &&) noexcept = default;
            Callback &operator=(const Callback &) = default;
            Callback &operator=(Callback &&other) noexcept {
                if (this == &other) return *this;
                if (const auto *call = std::get_if<Simple>(&other.function)) {
                    if (auto *here = std::get_if<Simple>(&function)) *here = *call;
                    else function.emplace<Simple>(*call);
                } else {
                    function.emplace<ActionFunction>(std::move(std::get<ActionFunction>(other.function)));
                }
                return *this;
            }

            const Simple *simple() const { return std::get_if<Simple>(&function); }
            ActionFunction takeFunction() {
                if (const auto *call = simple()) {
                    if (!call->function) return {};
                    return [action = *call](BattleContext &state) {
                        action.function(state, action.first, action.second);
                    };
                }
                auto result = std::move(std::get<ActionFunction>(function));
                release();
                return result;
            }

            void release() noexcept {
                if (!std::holds_alternative<Simple>(function)) function.emplace<Simple>(Simple{});
            }
        };

        Callback actFunc;
        bool clearOnCombatVictory = true;
        Action() = default;
        Action(SimpleFunction function, int first, int second, bool clear = true)
            : actFunc(Simple{function, first, second}), clearOnCombatVictory(clear) {}
        template<class F, std::enable_if_t<std::is_constructible_v<ActionFunction, F &&>, int> = 0>
        Action(F &&function, bool clear = true)
            : actFunc(std::forward<F>(function)), clearOnCombatVictory(clear) {}
    };

    // Keep ordinary queues inline, but do not impose a game-rule limit on
    // deferred actions (for example, a late Book of Stabbing multi-attack).
    template<int inlineCapacity>
    struct ActionQueue {
        friend struct DigestAccess;
        static_assert(inlineCapacity > 0);
        int front = 0;
        int back = 0;
        int size = 0;

        ActionQueue() = default;
        ActionQueue(const ActionQueue &other)
            : front(other.front), back(other.back), size(other.size), expanded(other.expanded.size()) {
            refreshStorage();
            int index = front;
            for (int i = 0; i < size; ++i) {
                at(index) = other.at(index);
                if (++index == getCapacity()) index = 0;
            }
        }
        ActionQueue &operator=(const ActionQueue &other) {
            if (this == &other) return *this;
            if (other.size) {
                // A user-supplied closure may throw on copy. Build the copy
                // before replacing any live callbacks in this branch.
                ActionQueue copy(other);
                *this = std::move(copy);
            } else {
                // Search usually resets a completed rollout to a decision
                // state with no pending actions. Inactive slots own nothing.
                clear();
                expanded.resize(other.expanded.size());
                refreshStorage();
                front = other.front;
                back = other.back;
            }
            return *this;
        }
        ActionQueue(ActionQueue &&other) noexcept { *this = std::move(other); }
        ActionQueue &operator=(ActionQueue &&other) noexcept {
            if (this == &other) return *this;
            clear();
            expanded = std::move(other.expanded);
            refreshStorage();
            other.refreshStorage();
            // A heap cursor can exceed inline capacity. Transfer the cursor
            // along with its buffer and leave the source as an empty ring.
            front = std::exchange(other.front, 0);
            back = std::exchange(other.back, 0);
            size = std::exchange(other.size, 0);
            if (expanded.empty()) {
                int index = front;
                for (int i = 0; i < size; ++i) {
                    actions[index] = std::move(other.actions[index]);
                    other.actions[index].actFunc.release();
                    if (++index == inlineCapacity) index = 0;
                }
            }
            return *this;
        }

        void clear() {
            for (int i = 0; i < size; ++i) {
                at(front).actFunc.release();
                if (++front == getCapacity()) front = 0;
            }
            size = front = back = 0;
        }

        void pushFront(const Action &action) { pushFrontImpl(action); }
        void pushFront(Action &&action) { pushFrontImpl(std::move(action)); }
        void pushBack(const Action &action) { pushBackImpl(action); }
        void pushBack(Action &&action) { pushBackImpl(std::move(action)); }

    private:
        template<class A>
        void pushFrontImpl(A &&action) {
            if (size == getCapacity()) grow();
            const int next = front ? front - 1 : getCapacity() - 1;
            at(next) = std::forward<A>(action);
            front = next;
            ++size;
        }
        template<class A>
        void pushBackImpl(A &&action) {
            if (size == getCapacity()) grow();
            const int next = back == getCapacity() ? 0 : back;
            at(next) = std::forward<A>(action);
            back = next + 1;
            ++size;
        }
    public:
        [[nodiscard]] bool isEmpty() const { return size == 0; }

        ActionFunction popFront() {
            assert(size > 0);
            auto &slot = at(front).actFunc;
            advanceFront();
            return slot.takeFunction();
        }

        void executeFront(BattleContext &bc) {
            assert(size > 0);
            auto &slot = at(front).actFunc;
            advanceFront();
            // Extract before running: the callback may replace this slot or grow the queue.
            if (const auto *simple = slot.simple()) {
                const auto call = *simple;
                if (!call.function) throw std::bad_function_call();
                call.function(bc, call.first, call.second);
            } else {
                auto call = slot.takeFunction();
                call(bc);
            }
        }

        [[nodiscard]] int getCapacity() const {
            return capacity;
        }

        void clearCombatActions() {
            int read = front, write = front, retained = 0;
            for (int i = 0; i < size; ++i) {
                auto &action = at(read);
                if (action.clearOnCombatVictory) {
                    action.actFunc.release();
                } else {
                    if (write != read) {
                        at(write) = std::move(action);
                        action.actFunc.release();
                    }
                    if (++write == getCapacity()) write = 0;
                    ++retained;
                }
                if (++read == getCapacity()) read = 0;
            }
            size = retained;
            back = write;
        }

    private:
        std::array<Action, inlineCapacity> actions;
        std::vector<Action> expanded;

        // Refresh these two fields only when vector storage changes. Neither
        // copying nor moving a queue may leave a pointer into a different ring.
        Action *storage = actions.data();
        int capacity = inlineCapacity;

        void refreshStorage() noexcept {
            storage = expanded.empty() ? actions.data() : expanded.data();
            capacity = expanded.empty() ? inlineCapacity : static_cast<int>(expanded.size());
        }
        Action &at(int index) { return storage[index]; }
        const Action &at(int index) const { return storage[index]; }

        void advanceFront() {
            if constexpr ((inlineCapacity & (inlineCapacity - 1)) == 0) {
                // Each growth doubles capacity, preserving the power of two.
                front = (front + 1) & (capacity - 1);
            } else if (++front == capacity) front = 0;
            --size;
        }

        void grow() {
            const int oldCapacity = getCapacity();
            if (oldCapacity > std::numeric_limits<int>::max() / 2)
                throw std::length_error("action queue storage exhausted");
            std::vector<Action> grown(static_cast<std::size_t>(oldCapacity) * 2);
            int source = front;
            for (int i = 0; i < size; ++i) {
                grown[i] = std::move(at(source));
                at(source).actFunc.release();
                if (++source == oldCapacity) source = 0;
            }
            expanded = std::move(grown);
            refreshStorage();
            front = 0;
            back = size;
        }
    };
}
#endif
