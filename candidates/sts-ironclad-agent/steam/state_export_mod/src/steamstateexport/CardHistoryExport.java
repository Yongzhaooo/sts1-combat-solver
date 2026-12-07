package steamstateexport;

import com.megacrit.cardcrawl.actions.GameActionManager;
import com.megacrit.cardcrawl.cards.AbstractCard;
import com.megacrit.cardcrawl.dungeons.AbstractDungeon;

import java.util.ArrayList;
import java.util.Map;

/** Card history that stock CommunicationMod omits. Depends on game classes only, so a headless run can call it. */
public final class CardHistoryExport {
    private CardHistoryExport() { }

    /**
     * The type ("ATTACK", "SKILL", "POWER", "CURSE", "STATUS") of the last and second-to-last entry of
     * GameActionManager.cardsPlayedThisCombat (Crush Joints, Follow Up, Sash Whip and Sanctity read the second one
     * while their own card is last), "NONE" while the list is shorter, and GameActionManager.mantraGained (Brilliance).
     * Also the number of master-deck cards that canUpgrade(): Lesson Learned's kill draws one miscRng number over them.
     */
    public static void put(Map<String, Object> combatJson, GameActionManager manager) {
        ArrayList<AbstractCard> played = manager.cardsPlayedThisCombat;
        combatJson.put("last_card_type_played", typeFromEnd(played, 1));
        combatJson.put("previous_card_type_played", typeFromEnd(played, 2));
        combatJson.put("mantra_gained_this_combat", manager.mantraGained);
        int upgradable = 0;
        for (AbstractCard card : AbstractDungeon.player.masterDeck.group) {
            if (card.canUpgrade()) upgradable++;
        }
        combatJson.put("master_deck_upgradable_count", upgradable);
    }

    private static String typeFromEnd(ArrayList<AbstractCard> played, int back) {
        return played.size() < back ? "NONE" : played.get(played.size() - back).type.name();
    }
}
