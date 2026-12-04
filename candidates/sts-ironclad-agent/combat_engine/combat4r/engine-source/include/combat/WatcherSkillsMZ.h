#ifndef STS_COMBAT_WATCHER_SKILLS_MZ_H
#define STS_COMBAT_WATCHER_SKILLS_MZ_H

#include <vector>

namespace sts {

    struct BattleContext;
    struct CardInstance;

    // Watcher skills Meditate to Wreath of Flame (src/combat/characters/WatcherSkillsMZ.cpp).
    // Dispatched from useWatcherCard; false for a card this file does not implement.
    bool useWatcherSkillsMZCard(BattleContext &bc);

    // MeditateAction's pick. The indices are discard pile positions in click order; every card goes to the
    // hand (while it has room) with Retain set.
    void watcherChooseMeditateCards(BattleContext &bc, const std::vector<int> &discardIdxs);

    // OmniscienceAction's pick: the draw pile card at that position is queued twice (the card, then one copy).
    void watcherChooseOmniscienceCard(BattleContext &bc, int drawIdx);

    // AbstractCard.onRetained, called for a card RestoreRetainedCardsAction puts back in the hand (Perseverance).
    void watcherSkillsMZOnRetained(BattleContext &bc, CardInstance &card);

}

#endif //STS_COMBAT_WATCHER_SKILLS_MZ_H
