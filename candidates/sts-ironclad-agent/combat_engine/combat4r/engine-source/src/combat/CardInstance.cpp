//
// Created by gamerpuppy on 7/4/2021.
//

#include "combat/CardInstance.h"

#include <algorithm>
#include <iterator>

#include "combat/HandPlayRules.h"

using namespace sts;

CardInstance::CardInstance(CardId id, bool upgraded) : id(id), upgraded(upgraded), freeToPlayOnce(false), retain(false) {
    if (id == CardId::RITUAL_DAGGER) specialData = 15;
    // GeneticAlgorithm.java starts with misc = 1 and baseBlock = misc.
    else if (id == CardId::GENETIC_ALGORITHM) specialData = 1;
    cost = getEnergyCost(id, upgraded);
    costForTurn = cost;
}

CardInstance::CardInstance(const Card &card) : CardInstance(card.getId(), card.isUpgraded()) {
    if (id == CardId::SEARING_BLOW) {
        specialData = card.getUpgraded();
    } else {
        specialData = card.misc;
    }
}

const char *CardInstance::getName() const {
    if (upgraded) {

    }
    return cardNames[static_cast<int>(id)];
}

bool CardInstance::canUpgrade() const {
    return (!upgraded || id == CardId::SEARING_BLOW) &&
        getType() != CardType::CURSE &&
        getType() != CardType::STATUS;
}

bool CardInstance::isEthereal() const {
    return isCardEthereal(id, upgraded);
}

bool CardInstance::isStrikeCard() const {
    return isCardStrikeCard(id);
}

bool CardInstance::doesExhaust() const {
    return exhaust || doesCardExhaust(id, upgraded);
}

bool CardInstance::isXCost() const {
    return sts::isXCost(id);
}

int CardInstance::recycleEnergyGain(const int currentEnergy) const {
    // RecycleAction compares costForTurn against -1 and then against "> 0".
    // A card whose cost was randomised to 0 by Confusion therefore grants no
    // energy, which is why the game cannot afford a play it could before.
    if (costForTurn == -1) {
        return currentEnergy;
    }
    if (costForTurn > 0) {
        return costForTurn;
    }
    return 0;
}

bool CardInstance::usesSpecialData() const {
    switch (getId()) {
        case CardId::SEARING_BLOW:
        case CardId::RAMPAGE:
        case CardId::GENETIC_ALGORITHM:
        case CardId::RITUAL_DAGGER:
        case CardId::GLASS_KNIFE: // accumulated ModifyDamageAction total (negative)
        case CardId::EXPUNGER: // Expunger.setX: the number of hits
        case CardId::WINDMILL_STRIKE: // the damage added by every retain (upgradeDamage(magicNumber))
        case CardId::PERSEVERANCE: // block gained by onRetained
            return true;

        default:
            return false;
    }
}

void CardInstance::upgradeBaseCost(int newBaseCost) {
    int diff = costForTurn - cost;
    cost = static_cast<int8_t>(newBaseCost);
    if (costForTurn > 0) {
        costForTurn = static_cast<int8_t>(std::max(0, cost + diff));
    }
}

void CardInstance::updateCost(int amount) {
    auto tmpCost = std::max(0, cost + amount);
    int diff = cost - costForTurn;

    if (tmpCost != cost) {
        cost = static_cast<int8_t>(tmpCost);
        costForTurn = static_cast<int8_t>(std::max(0, static_cast<int>(cost)-diff));
    }
}

void CardInstance::modifyCostForCombat(int amount) {
    if (costForTurn > 0) {
        costForTurn = static_cast<int8_t>(std::max(0, costForTurn + amount));
        cost = costForTurn;
    } else if (cost >= 0) {
        cost = static_cast<int8_t>(std::max(0, cost + amount));
        costForTurn = 0;
    }
}

void CardInstance::setCostForCombat(int newCost) {
    // todo should this set costForTurn to newCost? this isn't used exactly like this in game
    cost = static_cast<int8_t>(newCost);
}

void CardInstance::setUniqueId(int _uniqueId) {
    this->uniqueId = static_cast<int16_t>(_uniqueId);
}

void CardInstance::upgrade() {
    if (!canUpgrade()) return;

    switch (id) {
        case CardId::SEARING_BLOW:
            ++specialData;
            break;

        case CardId::BLOOD_FOR_BLOOD:
            upgradeBaseCost(cost < 4 ? cost - 1 : 3);
            cost = std::max<int>(0, cost);
            break;

        case CardId::BLIND:
        case CardId::TRIP:
            if (!isUpgraded()) {
                // todo change card target here when caching of card info is implemented
            }
            break;


        default:
            break;
    }
    if (!isUpgraded()) {
        upgraded = true;
        int newcost = getEnergyCost(id, true);
        if (id != CardId::BLOOD_FOR_BLOOD && getEnergyCost(id, false) != newcost) {
            upgradeBaseCost(newcost);
        }
    }
}

void CardInstance::tookDamage() {
    if (getId() == CardId::BLOOD_FOR_BLOOD) {
        updateCost(-1);
    } else {
        // masterful stab
        // todo check if it is above a limit
        updateCost(1);
    }

}

std::ostream &CardInstance::printSimpleDesc(std::ostream &os) const {
    os << getName();
    switch (id) {
        case CardId::RITUAL_DAGGER:
        case CardId::RAMPAGE:
            os << "=" << specialData;
            break;

        default:
            break;
    }

    if (upgraded) {
        os << "+";
        if (id == CardId::SEARING_BLOW) {
            os << upgraded;
        }
    }
    return os;
}

void CardInstance::triggerOnExhaust(BattleContext &bc) {
    if (id == CardId::SENTINEL) {
        bc.addToTop( Actions::GainEnergy(upgraded ? 3 : 2) );
    } else if (id == CardId::CURSE_OF_THE_BELL) {
        bc.addToBot(Actions::MakeTempCardInHand(CardId::CURSE_OF_THE_BELL) );
    }
}

void CardInstance::triggerOnManualDiscard(BattleContext &bc) {
    if (id == CardId::REFLEX) {
        bc.addToBot( Actions::DrawCards(upgraded ? 3 : 2) );
    } else if (id == CardId::TACTICIAN) {
        bc.addToTop( Actions::GainEnergy(upgraded ? 2 : 1) );
    }
}

void CardInstance::triggerWhenDrawn(BattleContext &bc, int myHandIdx) {

}

//void CardInstance::triggerWhenDrawn(BattleContext &bc, int myHandIdx) {
//    switch (id) {
//        case CardId::ENDLESS_AGONY:
//            //addToTop((AbstractGameAction)new MakeTempCardInHandAction(makeStatEquivalentCopy()));
//            bc.addToTop(Actions::MakeTempCardInHand(id, upgraded) );
//            break;
//        case CardId::EVISCERATE:
//            //setCostForTurn(this.cost - GameActionManager.totalDiscardedThisTurn);
//            costForTurn = this->cost - bc.player.cardsDiscardedThisTurn;
//            break;
//
//        case CardId::DEUS_EX_MACHINA:
//            bc.addToTop(Actions::MakeTempCardInHand(CardId::MIRACLE, upgraded ? 3 : 2));
//            bc.addToTop(Actions::ExhaustSpecificCardInHand(myHandIdx) );
//            break;
//
//        case CardId::VOID:
//            bc.addToBot( [](BattleContext &bc){ bc.player.energy = std::max(0, bc.player.energy-1); } );
//            break;
//
//            // case CardId::DOUBT:
//            // addToBot((AbstractGameAction)new SetDontTriggerAction(this, false));
//        default:
//            break;
//    }
//}

bool CardInstance::isFreeToPlay(const BattleContext &bc) const {
    return freeToPlayOnce ||
           getType() == CardType::ATTACK && bc.player.hasStatus<PS::FREE_ATTACK_POWER>();
}


bool canUseClash(const BattleContext &bc) {
    for (int i = 0; i < bc.cards.cardsInHand; ++i) {
        const auto &c = bc.cards.hand[i];
        if (c.getType() != sts::CardType::ATTACK) {
            return false;
        }
    }
    return true;
}

bool CardInstance::canUseOnAnyTarget(const BattleContext &bc) const {
    if (requiresTarget()) {
        return canUse(bc, bc.monsters.getFirstTargetable(), false);
    } else {
        return canUse(bc, 0, false);
    }
}

bool HandPlayRules::passesPileCheck(const CardInstance &card, const BattleContext &bc) {
    const auto id = card.id;
    if (id == CardId::CLASH) return canUseClash(bc);
    if (id == CardId::SIGNATURE_MOVE) {
        // SignatureMove.canUse: no other Attack in the hand (the card itself is skipped by identity).
        for (int i = 0; i < bc.cards.cardsInHand; ++i) {
            const auto &other = bc.cards.hand[i];
            if (other.getType() == CardType::ATTACK && other.uniqueId != card.uniqueId) return false;
        }
        return true;
    }
    if (id == CardId::GRAND_FINALE) return bc.cards.drawPile.empty(); // GrandFinale.canUse
    const auto needed = id == CardId::SECRET_TECHNIQUE ? CardType::SKILL : CardType::ATTACK;
    return std::any_of(bc.cards.drawPile.begin(), bc.cards.drawPile.end(),
                       [needed](const auto &card) { return card.getType() == needed; });
}

bool CardInstance::canUse(const BattleContext &bc, int target, const bool inAutoplay) const {
    const auto flags = HandPlayRules::flagsFor(*this);
    if (HandPlayRules::needsTarget(flags) && (target < 0 || target >= bc.monsters.monsterCount ||
            bc.monsters.areMonstersBasicallyDead() || !bc.monsters.arr[target].isTargetable())) return false;
    return HandPlayRules(bc.player).allows(*this, flags, bc, inAutoplay);
}

namespace sts {

    std::ostream &operator<<(std::ostream &os, const CardInstance &c) {
        os << "("
           << c.getName()
           << (c.upgraded ? "+" : "")
           << "," << std::to_string(c.uniqueId)
           << "," << static_cast<int>(c.cost)
           << "," << static_cast<int>(c.costForTurn);

        if (c.usesSpecialData()) {
            os << ",s=" << static_cast<int>(c.specialData);
        }
        if (c.freeToPlayOnce) {
            os << ",f";
        }
        if (c.retain) {
            os << ",r";
        }
        return os  <<")";
    }

}
