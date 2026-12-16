#include "combat/CharacterCards.h"
#include "combat/BattleContext.h"
#include <stdexcept>
#include <string>

namespace sts {

    // A foreign card keeps its original behavior. Never dispatch on the player.
    static bool dispatch(BattleContext &bc, CardId id) {
        switch (id) {
            case CardId::STRIKE_RED:
            case CardId::STRIKE_GREEN:
            case CardId::STRIKE_BLUE:
            case CardId::STRIKE_PURPLE:
            case CardId::DEFEND_RED:
            case CardId::DEFEND_GREEN:
            case CardId::DEFEND_BLUE:
            case CardId::DEFEND_PURPLE:
                return useSharedCard(bc);
            default:
                break;
        }
        switch (getCardColor(id)) {
            case CardColor::RED:    return useIroncladCard(bc);
            case CardColor::GREEN:  return useSilentCard(bc);
            case CardColor::BLUE:   return useDefectCard(bc);
            case CardColor::PURPLE: return useWatcherCard(bc);
            case CardColor::COLORLESS:
                // Generated cards (Shiv, Miracle, Wish options) are colorless.
                return useSharedCard(bc) || useSilentCard(bc) || useWatcherCard(bc) || useDefectCard(bc);
            default:
                return false;
        }
    }

    void useCardEffect(BattleContext &bc) {
        const auto &card = bc.curCardQueueItem.card;
        if (!dispatch(bc, card.getId())) {
            throw std::runtime_error("attempted to use unimplemented card: " + std::string(card.getName()));
        }
    }
}
