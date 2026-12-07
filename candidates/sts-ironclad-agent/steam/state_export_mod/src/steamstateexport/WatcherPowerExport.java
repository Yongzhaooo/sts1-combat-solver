package steamstateexport;

import com.megacrit.cardcrawl.characters.AbstractPlayer;
import com.megacrit.cardcrawl.powers.AbstractPower;
import com.megacrit.cardcrawl.powers.watcher.DevaPower;

import java.lang.reflect.Field;
import java.util.List;
import java.util.Map;

/** Watcher power state that stock CommunicationMod omits. Depends on game classes only, so a headless run can call it. */
public final class WatcherPowerExport {
    private WatcherPowerExport() { }

    /**
     * Writes Deva Form's private energyGainAmount (the energy the next turn pays; it grows by the power's amount each
     * turn) as the power's "misc". powersJson is the player's exported power list, in the order of player.powers.
     */
    public static void putPowerState(List<?> powersJson, AbstractPlayer player) {
        for (int i = 0; i < player.powers.size() && i < powersJson.size(); i++) {
            AbstractPower power = player.powers.get(i);
            if (!(power instanceof DevaPower)) continue;
            try {
                Field field = DevaPower.class.getDeclaredField("energyGainAmount");
                field.setAccessible(true);
                @SuppressWarnings("unchecked")
                Map<String, Object> json = (Map<String, Object>) powersJson.get(i);
                json.put("misc", field.getInt(power));
            } catch (ReflectiveOperationException error) { throw new IllegalStateException(error); }
        }
    }
}
