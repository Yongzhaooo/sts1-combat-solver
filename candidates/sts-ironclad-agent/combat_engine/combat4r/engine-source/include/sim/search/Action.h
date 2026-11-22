//
// Created by keega on 9/17/2021.
//

#ifndef STS_LIGHTSPEED_ACTION_H
#define STS_LIGHTSPEED_ACTION_H

#include "sts_common.h"
#include "data_structure/fixed_list.h"

#include "combat/BattleContext.h"


#include <iostream>


namespace sts {
    struct BattleContext;
}


namespace sts::search {

    enum class ActionType {
        CARD=0,
        POTION,
        SINGLE_CARD_SELECT,
        MULTI_CARD_SELECT,
        END_TURN,
    };

    // The recorded action packs the type, target and source into 3, 13 and 16 bits.
    struct Action {
        std::uint32_t bits = -1;

        Action() = default;
        constexpr Action(std::uint32_t bits) : bits(bits) {}
        constexpr Action(ActionType type) : Action(type, 0, 0) {}
        constexpr Action(ActionType type, int source) : Action(type, source, 0) {}
        constexpr Action(ActionType type, int source, int target)
            : bits((static_cast<std::uint32_t>(type) << 29) |
                   ((static_cast<std::uint32_t>(target) & 0x1FFFu) << 16) |
                   (static_cast<std::uint32_t>(source) & 0xFFFFu)) {}

        constexpr bool operator==(const Action &rhs) const { return bits == rhs.bits; }
        constexpr bool operator!=(const Action &rhs) const { return bits != rhs.bits; }

        [[nodiscard]] constexpr ActionType getActionType() const { return static_cast<ActionType>(bits >> 29); }
        [[nodiscard]] constexpr int getSourceIdx() const { return bits & 0xFFFFu; }
        [[nodiscard]] constexpr int getTargetIdx() const { return (bits >> 16) & 0x1FFFu; }

        [[nodiscard]] constexpr int getSelectIdx() const { return getSourceIdx(); }
        [[nodiscard]] fixed_list<int,10> getSelectedIdxs() const;         // for multi card select actions

        [[nodiscard]] bool isValidAction(const sts::BattleContext &bc) const;
        std::ostream& printDesc(std::ostream &os, const sts::BattleContext &bc) const;
        void execute(BattleContext &bc) const;


        static std::vector<Action> enumerateCardSelectActions(const BattleContext &bc);

    private:
        friend struct BattleScumSearcher2;
        // For tree and rollout edges generated from this exact decision state.
        void executeEnumerated(BattleContext &bc) const;
        void applyToBattle(BattleContext &bc) const;
    };

}


#endif //STS_LIGHTSPEED_ACTION_H
