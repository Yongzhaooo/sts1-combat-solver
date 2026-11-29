//
// Created by gamerpuppy on 7/4/2021.
//

#ifndef STS_LIGHTSPEED_CARDQUEUE_H
#define STS_LIGHTSPEED_CARDQUEUE_H

#include <array>
#include <cassert>

#include "combat/CardInstance.h"

namespace sts {

    struct CardQueueItem {
        CardInstance card; // todo taking a copy is is incorrect because the card needs to be read from hand I believe in some scenarios, not sure
//        int cardIdx;
        int target = 0;

        // special data
        bool isEndTurn = false;
        bool triggerOnUse = true;
        bool ignoreEnergyTotal = false;
        int energyOnUse = 0;
        bool freeToPlay = false;
        bool randomTarget = false;
        bool autoplay = false;
        int regretCardCount = 0; // maybe use to indicate triggerOnUse too?
        int playTopDrawSize = -1; // draw-pile size when PlayTopCardAction ran applyPowers (Mind Blast)
        int stackDiscardSize = -1; // discard size behind Stack's baseBlock; purgeOnUse copies inherit it

        bool purgeOnUse = false;
        bool exhaustOnUse = false;

        CardQueueItem() = default;
        CardQueueItem(const CardInstance &card, int target, int energyOnUse) : card(card), target(target), energyOnUse(energyOnUse) {}

        static CardQueueItem endTurnItem() {
            CardQueueItem ret;
            ret.isEndTurn = true;
            return ret;
        }
    };

    struct CardQueue {
        // Java's card queue is an unbounded ArrayList: Mayhem 11 queues its 11 top cards before any of them plays
        // (seed 8981829751574833072 asserted at 10). 32 is a practical bound, not a proof; beyond it push throws.
        static constexpr int capacity = 32;
        int size = 0;
        int backIdx = 0;
        int frontIdx = 0;
        std::array<CardQueueItem, capacity> arr;

        CardQueue() = default;
        CardQueue(const CardQueue &) = default;
        // Only the queued items are copied: a slot outside [frontIdx, frontIdx + size) is never read (a push overwrites
        // a slot before it counts), and this queue is almost always empty when the search copies a state.
        CardQueue &operator=(const CardQueue &other) {
            size = other.size;
            backIdx = other.backIdx;
            frontIdx = other.frontIdx;
            for (int i = 0, index = frontIdx; i < size; ++i) {
                arr[index] = other.arr[index];
                if (++index == capacity) index = 0;
            }
            return *this;
        }

        void clear();
        void pushFront(CardQueueItem item);
        void pushBack(CardQueueItem item);
        [[nodiscard]] bool isEmpty() const;
        [[nodiscard]] bool containsCardWithId(int uniqueId) const;

        CardQueueItem popFront();
        CardQueueItem popBack();
        CardQueueItem &front();


    };

}


#endif //STS_LIGHTSPEED_CARDQUEUE_H
