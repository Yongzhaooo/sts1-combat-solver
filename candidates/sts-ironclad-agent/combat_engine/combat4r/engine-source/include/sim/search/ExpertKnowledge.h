//
// Created by keega on 9/19/2021.
//

#ifndef STS_LIGHTSPEED_EXPERTKNOWLEDGE_H
#define STS_LIGHTSPEED_EXPERTKNOWLEDGE_H

#include "sts_common.h"
#include "constants/Cards.h"
#include "constants/Relics.h"
#include <array>
#include <iterator>

namespace sts::search::Expert {

    extern const std::array<int, std::size(cardTypes)> playOrdering;
    inline int getPlayOrdering(CardId id) {
        const auto index = static_cast<std::size_t>(id);
        return playOrdering[index < playOrdering.size() ? index : static_cast<std::size_t>(CardId::INVALID)];
    }
    int getBossRelicOrdering(RelicId id);
    int getObtainWeight(CardId id);
    int getObtainWeight(CardId id, bool upgraded);





}



#endif //STS_LIGHTSPEED_EXPERTKNOWLEDGE_H
