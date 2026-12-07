#pragma once

#include "combat/BattleContext.h"
#include <iterator>

namespace sts {

// A decision shares energy, relics and debuffs across all cards in the hand.
class HandPlayRules {
    enum Flag : unsigned char {
        attack = 1, curse = 2, status = 4, invalid = 8, checkPiles = 16, targeted = 32
    };

    inline static constexpr auto playFlags = [] {
        std::array<std::array<unsigned char, std::size(cardTypes)>, 2> result{};
        for (unsigned upgraded = 0; upgraded < result.size(); ++upgraded) {
            for (std::size_t i = 0; i < result[upgraded].size(); ++i) {
                const auto id = static_cast<CardId>(i);
                auto &flags = result[upgraded][i];
                switch (cardTypes[i]) {
                    case CardType::ATTACK: flags = attack; break;
                    case CardType::CURSE: flags = curse; break;
                    case CardType::STATUS: flags = id == CardId::SLIMED ? 0 : status; break;
                    case CardType::INVALID: flags = invalid; break;
                    default: break;
                }
                if (id == CardId::CLASH || id == CardId::SECRET_TECHNIQUE || id == CardId::SECRET_WEAPON ||
                    id == CardId::GRAND_FINALE || id == CardId::SIGNATURE_MOVE)
                    flags |= checkPiles;
                // Tactician and Reflex.canUse() is false: they only act when discarded. Deus Ex Machina's is false
                // too: it only acts when drawn.
                if (id == CardId::TACTICIAN || id == CardId::REFLEX || id == CardId::DEUS_EX_MACHINA) flags |= invalid;
                if (cardTargetsEnemy(id, upgraded != 0)) flags |= targeted;
            }
        }
        return result;
    }();

    unsigned blocked = invalid;
    bool freeAttacks;
    static bool passesPileCheck(const CardInstance &card, const BattleContext &bc);

public:
    explicit HandPlayRules(const Player &player, bool hasLegalTarget = true)
        : freeAttacks(player.hasStatus<PS::FREE_ATTACK_POWER>()) {
        if (player.hasStatus<PS::ENTANGLED>()) blocked |= attack;
        if (!player.hasRelic<RelicId::BLUE_CANDLE>()) blocked |= curse;
        if (!player.hasRelic<RelicId::MEDICAL_KIT>()) blocked |= status;
        if (!hasLegalTarget) blocked |= targeted;
    }

    static unsigned flagsFor(const CardInstance &card) {
        return playFlags[card.upgraded][static_cast<unsigned>(card.id)];
    }
    static bool needsTarget(unsigned flags) { return (flags & targeted) != 0; }

    bool allows(const CardInstance &card, unsigned flags, const BattleContext &bc, bool autoplay = false) const {
        if (flags & blocked) return false;
        if (!autoplay && bc.player.energy < card.costForTurn && !card.freeToPlayOnce &&
            !(freeAttacks && (flags & attack))) return false;
        return !(flags & checkPiles) || passesPileCheck(card, bc);
    }
};

} // namespace sts
