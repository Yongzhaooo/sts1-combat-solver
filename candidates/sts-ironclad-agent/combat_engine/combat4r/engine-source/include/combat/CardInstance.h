//
// Created by gamerpuppy on 7/4/2021.
//

#ifndef STS_LIGHTSPEED_CARDINSTANCE_H
#define STS_LIGHTSPEED_CARDINSTANCE_H

#include <iostream>
#include <vector>
#include <string>
#include <array>

#include "constants/Cards.h"

namespace sts {

    struct BattleContext;
    class Card;

    struct CardInstance  {
        // Keep the rule flags beside the card ID so pile moves copy one small value.
        static_assert(std::size(cardTypes) <= (1u << 13));
        CardId id : 13;
        bool upgraded : 1;
        bool freeToPlayOnce : 1;
        bool retain : 1;
        std::int16_t uniqueId = -1;
        std::int16_t specialData = 0;
        std::int8_t cost = 0;
        std::int8_t costForTurn = 0;

        bool exhaust = false; // Java AbstractCard.exhaust set in combat: Medical Kit marks a used status card

        CardInstance() : id(CardId::INVALID), upgraded(false), freeToPlayOnce(false), retain(false) {}
        CardInstance(CardId id, bool upgraded=false);
        CardInstance(const Card &card);

        [[nodiscard]] CardId getId() const { return id; }
        [[nodiscard]] CardType getType() const { return getCardType(id); }
        [[nodiscard]] const char *getName() const;
        [[nodiscard]] std::int16_t getUniqueId() const { return uniqueId; }
        [[nodiscard]] bool isUpgraded() const { return upgraded; }
        [[nodiscard]] int getUpgradeCount() const {
            return id == CardId::SEARING_BLOW ? specialData : static_cast<int>(upgraded);
        }
        [[nodiscard]] bool canUpgrade() const;

        [[nodiscard]] bool isEthereal() const;
        [[nodiscard]] bool isStrikeCard() const;
        [[nodiscard]] bool doesExhaust() const;
        [[nodiscard]] bool hasSelfRetain() const { return doesCardSelfRetain(id, upgraded); }
        [[nodiscard]] bool requiresTarget() const { return cardTargetsEnemy(id, upgraded); }
        [[nodiscard]] bool isXCost() const;
        // AbstractCard stores an X cost as -1 and prints it as "X"; the game
        // recognises those cards by that sentinel (getCost, RecycleAction), not
        // by card id. useCard() rewrites the pair to -1 for every X-cost card.
        [[nodiscard]] bool isXCostSentinel() const { return cost == -1 || costForTurn == -1; }
        // RecycleAction: costForTurn -1 gains all current energy, > 0 gains that
        // much, and 0 (or any other value) gains nothing.
        [[nodiscard]] int recycleEnergyGain(int currentEnergy) const;
        [[nodiscard]] bool isBloodCard() const {
            return id == CardId::BLOOD_FOR_BLOOD || id == CardId::MASTERFUL_STAB;
        }
        [[nodiscard]] bool usesSpecialData() const;

        // *****  *****
        void upgradeBaseCost(int newBaseCost); // Blood for Blood when upgraded
        void updateCost(int amount);
        void modifyCostForCombat(int amount); // AbstractCard.modifyCostForCombat
//        void modifyCostForCombat(int amount);

        void setCostForCombat(int cost);
        void setCostForTurn(int newCost) {
            if (costForTurn >= 0) costForTurn = static_cast<std::int8_t>(newCost < 0 ? 0 : newCost);
        }
        void setUniqueId(int uniqueId);
        void upgrade();
        void tookDamage(); // only call this on "Masterful Stab" and "Blood for Blood"

        std::ostream& printSimpleDesc(std::ostream &o) const;

        void triggerOnExhaust(BattleContext &bc);
        void triggerOnManualDiscard(BattleContext &bc);
        void triggerWhenDrawn(BattleContext &bc, int myHandIdx);


        [[nodiscard]] bool isFreeToPlay(const BattleContext &bc) const;

        [[nodiscard]] bool canUseOnAnyTarget(const BattleContext &bc) const; // not for use in critical path
        [[nodiscard]] bool canUse(const BattleContext &bc, int target, bool inAutoplay) const;


    };

    std::ostream& operator <<(std::ostream &os, const CardInstance &c);

    typedef CardInstance CI;


}


#endif //STS_LIGHTSPEED_CARDINSTANCE_H
