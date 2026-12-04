#include "combat/CharacterCards.h"
#include "combat/BattleContext.h"

namespace sts {

    // Watcher power cards (cards/purple). Each one only applies its power; the power's own hooks live in
    // Player.cpp, Actions.cpp and BattleContext.cpp. Called from the default branch of useWatcherCard.
    bool useWatcherPowerCard(BattleContext &bc) {
        const auto &c = bc.curCardQueueItem.card;
        const bool up = c.isUpgraded();
        switch (c.getId()) {
            case CardId::BATTLE_HYMN:
                // BattleHymn.java: BattleHymnPower(1). Upgrade only makes the card Innate.
                bc.addToBot(Actions::BuffPlayer<PS::BATTLE_HYMN>(1));
                return true;

            case CardId::DEVA_FORM:
                // DevaForm.java: DevaPower, amount 1 (each further copy stacks it). Upgrade removes Ethereal.
                bc.addToBot(Actions::BuffPlayer<PS::DEVA>(1));
                return true;

            case CardId::DEVOTION:
                // Devotion.java: DevotionPower(magicNumber 2, upgradeMagicNumber(1)).
                bc.addToBot(Actions::BuffPlayer<PS::DEVOTION>(up ? 3 : 2));
                return true;

            case CardId::ESTABLISHMENT:
                // Establishment.java: EstablishmentPower(1). Upgrade only makes the card Innate.
                bc.addToBot(Actions::BuffPlayer<PS::ESTABLISHMENT>(1));
                return true;

            case CardId::FASTING:
                // Fasting.java (id Fasting2): Strength and Dexterity (magicNumber 3, upgradeMagicNumber(1)),
                // then EnergyDownPower(1), a debuff that Artifact blocks.
                bc.addToBot(Actions::BuffPlayer<PS::STRENGTH>(up ? 4 : 3));
                bc.addToBot(Actions::BuffPlayer<PS::DEXTERITY>(up ? 4 : 3));
                bc.addToBot(Actions::DebuffPlayer<PS::FASTING>(1, false));
                return true;

            case CardId::FORESIGHT:
                // Foresight.java (id Wireheading): ForesightPower(magicNumber 3, upgradeMagicNumber(1)).
                bc.addToBot(Actions::BuffPlayer<PS::FORESIGHT>(up ? 4 : 3));
                return true;

            case CardId::LIKE_WATER:
                // LikeWater.java: LikeWaterPower(magicNumber 5, upgradeMagicNumber(2)).
                bc.addToBot(Actions::BuffPlayer<PS::LIKE_WATER>(up ? 7 : 5));
                return true;

            case CardId::MASTER_REALITY:
                // MasterReality.java: MasterRealityPower, which has no amount. Upgrade lowers the cost to 0.
                bc.addToBot(Actions::BuffPlayer<PS::MASTER_REALITY>(1));
                return true;

            case CardId::MENTAL_FORTRESS:
                // MentalFortress.java: MentalFortressPower(magicNumber 4, upgradeMagicNumber(2)).
                bc.addToBot(Actions::BuffPlayer<PS::MENTAL_FORTRESS>(up ? 6 : 4));
                return true;

            case CardId::NIRVANA:
                // Nirvana.java: NirvanaPower(magicNumber 3, upgradeMagicNumber(1)).
                bc.addToBot(Actions::BuffPlayer<PS::NIRVANA>(up ? 4 : 3));
                return true;

            case CardId::RUSHDOWN:
                // Rushdown.java (id Adaptation): RushdownPower(2). Upgrade lowers the cost to 0.
                bc.addToBot(Actions::BuffPlayer<PS::RUSHDOWN>(2));
                return true;

            case CardId::STUDY:
                // Study.java: StudyPower(1). Upgrade lowers the cost to 1.
                bc.addToBot(Actions::BuffPlayer<PS::STUDY>(1));
                return true;

            default:
                return false;
        }
    }

}
