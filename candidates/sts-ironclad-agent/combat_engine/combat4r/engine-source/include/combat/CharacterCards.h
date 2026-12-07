#ifndef STS_COMBAT_CHARACTER_CARDS_H
#define STS_COMBAT_CHARACTER_CARDS_H

#include "constants/Cards.h"

namespace sts {

    struct BattleContext;
    struct CardInstance;

    // Per-character card behavior, one file each in src/combat/characters/. Each function runs
    // the card in bc.curCardQueueItem and returns true, or returns false for a card it does not
    // implement. A false from all of them leaves the shared switch's "unimplemented card" error
    // in place, so a missing card is never silently skipped.
    bool useSilentCard(BattleContext &bc);
    bool useDefectCard(BattleContext &bc);
    bool useWatcherCard(BattleContext &bc);
    bool useWatcherPowerCard(BattleContext &bc); // WatcherPowers.cpp, reached from useWatcherCard's default
    bool useWatcherSkillsALCard(BattleContext &bc); // skills Collect to Judgement, WatcherSkillsAL.cpp

    // Watcher hooks a card author extends with a case. Both walk the discard pile in order.
    // AbstractCard.triggerExhaustedCardsOnStanceChange, run after every real stance change (Flurry of Blows).
    void watcherOnStanceChanged(BattleContext &bc);
    // AbstractCard.triggerOnScry, run when a scry that had cards to show resolves (Weave).
    void watcherOnScryResolved(BattleContext &bc);
    // onChoseThisOption of the Wish result cards (Become Almighty, Fame and Fortune, Live Forever).
    void watcherChooseWishOption(BattleContext &bc, CardId id, bool upgraded);

    // The Watcher attack cards, in WatcherAttacks.cpp. useWatcherCard hands every card it does not know to it.
    bool useWatcherAttackCard(BattleContext &bc);
    // AbstractCard.onRetained for every Watcher card that has one (Sands of Time, Windmill Strike, Perseverance),
    // run by RestoreRetainedCardsAction on each retained card before it returns to the hand.
    void watcherOnRetained(BattleContext &bc, CardInstance &c);

    // Reached from the default branch of useAttackCard, useSkillCard and usePowerCard.
    bool useCharacterCard(BattleContext &bc);

}

#endif //STS_COMBAT_CHARACTER_CARDS_H
