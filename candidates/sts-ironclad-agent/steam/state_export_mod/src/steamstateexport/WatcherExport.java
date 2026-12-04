package steamstateexport;

import com.megacrit.cardcrawl.cards.AbstractCard;
import com.megacrit.cardcrawl.characters.AbstractPlayer;
import com.megacrit.cardcrawl.powers.AbstractPower;

import java.util.Map;

/** Watcher combat state that stock CommunicationMod omits. Depends on game classes only, so a headless run can call it. */
public final class WatcherExport {
    private WatcherExport() { }

    /** Adds the stance id ("Neutral", "Calm", "Wrath", "Divinity") and the Mantra power amount (0 if none). */
    public static void putPlayerState(Map<String, Object> playerJson, AbstractPlayer player) {
        playerJson.put("stance", player.stance.ID);
        AbstractPower mantra = player.getPower("Mantra");
        playerJson.put("mantra", mantra == null ? 0 : mantra.amount);
    }

    /**
     * The one-shot retain flag (Well-Laid Plans, Meditate, Equilibrium). Cards that always retain are not
     * flagged here: the engine derives selfRetain from the card, and the game clears this flag after each turn.
     */
    public static boolean retained(AbstractCard card) {
        return card.retain;
    }
}
