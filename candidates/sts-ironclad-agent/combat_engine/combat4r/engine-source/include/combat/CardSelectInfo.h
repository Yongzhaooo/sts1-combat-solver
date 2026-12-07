//
// Created by gamerpuppy on 8/24/2021.
//

#ifndef STS_LIGHTSPEED_CARDSELECTINFO_H
#define STS_LIGHTSPEED_CARDSELECTINFO_H

#include <array>
#include <vector>

#include "constants/Cards.h"

namespace sts {

    enum class CardSelectTask {
        INVALID=0,
        ARMAMENTS,
        CODEX,
        DISCOVERY,
        DUAL_WIELD,
        EXHAUST_ONE,
        EXHAUST_MANY,
        EXHUME,
        FORETHOUGHT,
        GAMBLE,
        HEADBUTT,
        HOLOGRAM,
        LIQUID_MEMORIES_POTION,
        MEDITATE,
        NIGHTMARE,
        RECYCLE,
        SECRET_TECHNIQUE,
        SECRET_WEAPON,
        SEEK,
        SETUP,
        WARCRY,
        DISCARD_ONE,
        DISCARD_MANY, // exactly pickCount cards from the hand (DiscardAction), picked as one multi-select mask
        RETAIN_MANY,  // up to pickCount cards from the hand (RetainCardsAction), the mask may be empty
        SCRY,
        CHOOSE_ONE,
        OMNISCIENCE,
    };

    static constexpr const char* cardSelectTaskStrings[] = {
            "INVALID",
            "ARMAMENTS",
            "CODEX",
            "DISCOVERY",
            "DUAL_WIELD",
            "EXHAUST_ONE",
            "EXHAUST_MANY",
            "EXHUME",
            "FORETHOUGHT",
            "GAMBLE",
            "HEADBUTT",
            "HOLOGRAM",
            "LIQUID_MEMORIES_POTION",
            "MEDITATE",
            "NIGHTMARE",
            "RECYCLE",
            "SECRET_TECHNIQUE",
            "SECRET_WEAPON",
            "SEEK",
            "SETUP",
            "WARCRY",
            "DISCARD_ONE",
            "DISCARD_MANY",
            "RETAIN_MANY",
            "SCRY",
            "CHOOSE_ONE",
            "OMNISCIENCE",
    };

    struct CardSelectInfo {
        std::array<CardId, 3> cards;
        bool canPickZero = false;
        bool canPickAnyNumber = false;
        int pickCount = 0;
        int data0 = 0;
        bool discoveryZeroCost = true;
        bool discoveryFrameRng = false;
        CardType discoveryType = CardType::INVALID;
        // Indices refer to the unchanged source pile until selection completes.
        // Keeping order is required for Forethought and multi-card retrieval.
        std::vector<int> selectedIndices;

        CardSelectTask cardSelectTask;

        CardSelectInfo() = default;
        CardSelectInfo(const CardSelectInfo &) = default;
        CardSelectInfo(CardSelectInfo &&) = default;
        CardSelectInfo &operator=(CardSelectInfo &&) = default;
        // The search assigns whole BattleContexts at a high rate and selectedIndices is almost always empty on both sides,
        // so skip the out-of-line vector assignment then. A field added above must be added here too.
        CardSelectInfo &operator=(const CardSelectInfo &other) {
            cards = other.cards;
            canPickZero = other.canPickZero;
            canPickAnyNumber = other.canPickAnyNumber;
            pickCount = other.pickCount;
            data0 = other.data0;
            discoveryZeroCost = other.discoveryZeroCost;
            discoveryFrameRng = other.discoveryFrameRng;
            discoveryType = other.discoveryType;
            if (!selectedIndices.empty() || !other.selectedIndices.empty()) selectedIndices = other.selectedIndices;
            cardSelectTask = other.cardSelectTask;
            return *this;
        }

        std::array<CardId, 3>& discovery_Cards() { return cards; }
        int& discovery_CopyCount() { return data0; }
        int& dualWield_CopyCount() { return data0; }
        std::array<CardId, 3>& codexCards() { return cards; }
    };

}

#endif //STS_LIGHTSPEED_CARDSELECTINFO_H
