#include "combat/CharacterCards.h"
#include "combat/BattleContext.h"
#include "game/Game.h"

namespace sts {

    bool useSharedCard(BattleContext &bc) {
        auto &item = bc.curCardQueueItem;
        auto &c = item.card;
        const auto t = item.target;
        const bool up = c.isUpgraded();

        switch (c.getId()) {
            case CardId::STRIKE_RED:
            case CardId::STRIKE_BLUE:
            case CardId::STRIKE_GREEN:
            case CardId::STRIKE_PURPLE: {
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 9 : 6)) );
                return true;
            }

            case CardId::BITE:
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 8 : 7)) );
                bc.addToBot( Actions::HealPlayer(up ? 3 : 2) );
                return true;

            case CardId::DRAMATIC_ENTRANCE: {
                bc.addToBot(Actions::AttackAllEnemy(bc.calculateCardDamageMatrix(c, up ? 12 : 8)));
                return true;
            }

            case CardId::FLASH_OF_STEEL:
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 6 : 3)) );
                bc.addToBot( Actions::DrawCards(1) );
                return true;

            case CardId::HAND_OF_GREED:
                bc.addToBot( Actions::HandOfGreedAction(t, bc.calculateCardDamage(c, t, up ? 25 : 20), up) );
                return true;

            case CardId::MIND_BLAST: {
                // Java MindBlast sets baseDamage only in applyPowers; a card played from the draw top keeps the size seen
                // by PlayTopCardAction, before draws from the play that queued it (Havoc exhaust -> Dark Embrace).
                const auto damage = bc.calculateCardDamage(c, t, item.playTopDrawSize >= 0 ? item.playTopDrawSize
                                                                                        : static_cast<int>(bc.cards.drawPile.size()));
                bc.addToBot( Actions::AttackEnemy(t, damage) );
                return true;
            }

            case CardId::RITUAL_DAGGER:
                bc.addToBot( Actions::RitualDaggerAction(t, bc.calculateCardDamage(c, t, c.specialData)) );
                return true;

            case CardId::SWIFT_STRIKE:
                bc.addToBot( Actions::AttackEnemy(t, bc.calculateCardDamage(c, t, up ? 10 : 7)) );
                return true;

            case CardId::DEFEND_RED:
            case CardId::DEFEND_BLUE:
            case CardId::DEFEND_GREEN:
            case CardId::DEFEND_PURPLE:
                bc.addToBot( Actions::GainBlock(bc.calculateCardBlock(up ? 8 : 5)) );
                return true;

            case CardId::APOTHEOSIS:
                bc.addToBot( Actions::ApotheosisAction() );
                return true;

            case CardId::APPARITION:
                bc.addToBot( Actions::BuffPlayer<PS::INTANGIBLE>(1) );
                return true;

            case CardId::BANDAGE_UP:
                bc.addToBot( Actions::HealPlayer(up ? 6 : 4) );
                return true;

            case CardId::BLIND:
                if (up) {
                    bc.addToBot( Actions::DebuffAllEnemy<MS::WEAK>(2, false) );
                } else {
                    bc.addToBot( Actions::DebuffEnemy<MS::WEAK>(t, 2, false) );
                }
                return true;

            case CardId::CHRYSALIS:
                bc.addToBot( Actions::PutRandomCardsInDrawPile(CardType::SKILL, up ? 5 : 3) );
                return true;

            case CardId::DARK_SHACKLES:
                bc.addToBot( Actions::DebuffEnemy<MS::STRENGTH>(t, up ? -15 : -9, false) );
                if (!bc.monsters.arr[t].hasStatus<MS::ARTIFACT>()) {
                    bc.addToBot( Actions::BuffEnemy<MS::SHACKLED>(t, up ? 15 : 9) );
                }
                return true;

            case CardId::DEEP_BREATH:
                if (!bc.cards.discardPile.empty()) {
                    bc.onShuffle();
                    bc.addToBot( Actions::EmptyDeckShuffle() );
                    bc.addToBot( Actions::ShuffleDrawPile() );
                }
                bc.addToBot( Actions::DrawCards(up ? 2 : 1) );
                return true;

            case CardId::DISCOVERY:
                bc.undefinedBehaviorEvoked = true;
                bc.addToBot(Actions::DiscoveryAction(CardType::INVALID, 1));
                return true;

            case CardId::ENLIGHTENMENT:
                bc.addToBot( Actions::EnlightenmentAction(up) );
                return true;

            case CardId::FINESSE:
                bc.addToBot( Actions::GainBlock(bc.calculateCardBlock(up ? 4 : 2)) );
                bc.addToBot( Actions::DrawCards(1) );
                return true;

            case CardId::FORETHOUGHT:
                bc.addToBot( Actions::ForethoughtAction(up) );
                return true;

            case CardId::GOOD_INSTINCTS:
                bc.addToBot( Actions::GainBlock(bc.calculateCardBlock(up  ?  9 : 6)) );
                return true;

            case CardId::IMPATIENCE: {
                bool hasAttack = false;
                for (int i = 0; i < bc.cards.cardsInHand; ++i) {
                    if (bc.cards.hand[i].getType() == CardType::ATTACK) {
                        hasAttack = true;
                        break;
                    }
                }
                if (!hasAttack) {
                    bc.addToBot(Actions::DrawCards(up ? 3 : 2));
                }
                return true;
            }

            case CardId::JACK_OF_ALL_TRADES: // the game decides the random cards here and adds maketempcardtobot
                bc.addToBot(Actions::MakeTempCardInHand(sts::getTrulyRandomColorlessCardInCombat(bc.cardRandomRng)));
                if (up) bc.addToBot(Actions::MakeTempCardInHand(sts::getTrulyRandomColorlessCardInCombat(bc.cardRandomRng)));
                return true;

            case CardId::JAX:
                bc.addToBot( Actions::PlayerLoseHp(3, true) );
                bc.addToBot( Actions::BuffPlayer<PS::STRENGTH>(up ? 3 : 2) );
                return true;

            case CardId::MADNESS:
                bc.addToBot( Actions::MadnessAction() );
                return true;

            case CardId::MASTER_OF_STRATEGY:
                bc.addToBot( Actions::DrawCards(up ? 4 : 3) );
                return true;

            case CardId::METAMORPHOSIS:
                bc.addToBot( Actions::PutRandomCardsInDrawPile(CardType::ATTACK, up ? 5 : 3) );
                return true;

            case CardId::PANACEA:
                bc.addToBot( Actions::BuffPlayer<PS::ARTIFACT>(up ? 2 : 1) );
                return true;

            case CardId::PANIC_BUTTON:
                bc.addToBot( Actions::GainBlock(bc.calculateCardBlock(up ? 40 : 30)) );
                bc.addToBot( Actions::DebuffPlayer<PS::NO_BLOCK>(2) );
                return true;

            case CardId::PURITY:
                bc.addToBot( Actions::ExhaustMany(up ? 5 : 3) );
                return true;

            case CardId::SECRET_TECHNIQUE:
                bc.addToBot( Actions::DrawToHandAction(CardSelectTask::SECRET_TECHNIQUE, CardType::SKILL) );
                return true;

            case CardId::SECRET_WEAPON:
                bc.addToBot( Actions::DrawToHandAction(CardSelectTask::SECRET_WEAPON, CardType::ATTACK) );
                return true;

            case CardId::THE_BOMB:
                bc.addToBot( Actions::BuffPlayer<PS::THE_BOMB>(up ? 50 : 40) );
                return true;

            case CardId::THINKING_AHEAD: // same as upgraded warcry
                bc.addToBot( Actions::DrawCards(2) );
                bc.addToBot( Actions::WarcryAction() );
                return true;

            case CardId::TRANSMUTATION:
                if (bc.player.energy > item.energyOnUse) {
                    item.energyOnUse = bc.player.energy;
                }
                if (!item.ignoreEnergyTotal && bc.player.energy < item.energyOnUse) {
                    item.energyOnUse = bc.player.energy;
                }

                bc.addToBot( Actions::TransmutationAction(up, item.energyOnUse, item.freeToPlay || c.freeToPlayOnce) );
                return true;

            case CardId::TRIP: // maybe fixed --- todo this doesn't work properly because it only requires a target when not upgraded, also the trip card doesn't uses its own implementation of debuff all enemy
                if (up) {
                    bc.addToBot( Actions::DebuffAllEnemy<MS::VULNERABLE>(2, false) );
                } else {
                    bc.addToBot( Actions::DebuffEnemy<MS::VULNERABLE>(t, 2, false) );
                }
                return true;

            case CardId::VIOLENCE:
                bc.addToBot( Actions::ViolenceAction(up ? 4 : 3) );
                return true;

            case CardId::MAGNETISM:
                bc.addToBot( Actions::BuffPlayer<PS::MAGNETISM>(1) );
                return true;

            case CardId::MAYHEM:
                bc.addToBot( Actions::BuffPlayer<PS::MAYHEM>(1) );
                return true;

            case CardId::PANACHE:
                bc.addToBot( Actions::BuffPlayer<PS::PANACHE>(up ? 14 : 10) );
                return true;

            case CardId::SADISTIC_NATURE:
                bc.addToBot( Actions::BuffPlayer<PS::SADISTIC>(up ? 7 : 5) );
                return true;
            default:
                return false;
        }
    }
}
