#include "combat/BattleContext.h"
#include "game/GameContext.h"
#include "sim/search/Action.h"
#include <stdexcept>

using namespace sts;
static void check(bool value, const char *why) {
    if (!value) throw std::runtime_error(why);
}

namespace {
    BattleContext freshBattle() {
        GameContext game(CharacterClass::SILENT, 123, 20);
        game.relics = RelicContainer{};
        game.regainControlAction = [](GameContext&) {};
        BattleContext battle;
        battle.init(game, MonsterEncounter::CULTIST);
        battle.cards = CardManager{};
        battle.player.energy = 3;
        battle.monsters.arr[0].curHp = battle.monsters.arr[0].maxHp = 3000;
        battle.setState(InputState::PLAYER_NORMAL);
        return battle;
    }

    void play(BattleContext &bc, CardId id, bool upgraded) {
        bc.cards.createTempCardInHand(CardInstance(id, upgraded));
        const int idx = bc.cards.cardsInHand - 1;
        search::Action a(search::ActionType::CARD, idx, 0);
        check(a.isValidAction(bc), "card should be playable");
        a.execute(bc);
    }

    int shivsInHand(const BattleContext &bc) {
        int n = 0;
        for (int i = 0; i < bc.cards.cardsInHand; ++i) n += bc.cards.hand[i].getId() == CardId::SHIV;
        return n;
    }
}

int main() {
    for (bool up : {false, true}) {
        // Accuracy: a Shiv already in hand, played afterwards, deals base + Accuracy.
        BattleContext bc = freshBattle();
        bc.cards.createTempCardInHand(CardInstance(CardId::SHIV, up));
        play(bc, CardId::ACCURACY, up);
        const int acc = up ? 6 : 4;
        check(bc.player.getStatus<PS::ACCURACY>() == acc, "Accuracy amount");
        const int hp = bc.monsters.arr[0].curHp;
        search::Action a(search::ActionType::CARD, 0, 0);
        a.execute(bc);
        check(hp - bc.monsters.arr[0].curHp == (up ? 6 : 4) + acc, "Shiv should add Accuracy to its base damage");
    }
    for (bool up : {false, true}) {
        BattleContext bc = freshBattle();
        play(bc, CardId::BLADE_DANCE, up);
        check(shivsInHand(bc) == (up ? 4 : 3), "Blade Dance shivs");
        BattleContext b2 = freshBattle();
        play(b2, CardId::CLOAK_AND_DAGGER, up);
        check(b2.player.block == 6 && shivsInHand(b2) == (up ? 2 : 1), "Cloak and Dagger");
        BattleContext b3 = freshBattle();
        play(b3, CardId::FOOTWORK, up);
        check(b3.player.getStatus<PS::DEXTERITY>() == (up ? 3 : 2), "Footwork");
        BattleContext b4 = freshBattle();
        play(b4, CardId::BLUR, up);
        check(b4.player.block == (up ? 8 : 5) && b4.player.getStatus<PS::BLUR>() == 1, "Blur");
        BattleContext b5 = freshBattle();
        play(b5, CardId::CALTROPS, up);
        check(b5.player.getStatus<PS::THORNS>() == (up ? 5 : 3), "Caltrops");
        BattleContext b6 = freshBattle();
        play(b6, CardId::NOXIOUS_FUMES, up);
        check(b6.player.getStatus<PS::NOXIOUS_FUMES>() == (up ? 3 : 2), "Noxious Fumes");
        BattleContext b7 = freshBattle();
        play(b7, CardId::A_THOUSAND_CUTS, up);
        check(b7.player.getStatus<PS::THOUSAND_CUTS>() == (up ? 2 : 1) && b7.player.energy == 1, "A Thousand Cuts");
        BattleContext b8 = freshBattle();
        play(b8, CardId::ENVENOM, up);
        check(b8.player.getStatus<PS::ENVENOM>() == 1 && b8.player.energy == (up ? 2 : 1), "Envenom");
        BattleContext b9 = freshBattle();
        play(b9, CardId::AFTER_IMAGE, up);
        check(b9.player.getStatus<PS::AFTER_IMAGE>() == 1, "After Image");
        BattleContext b10 = freshBattle();
        play(b10, CardId::INFINITE_BLADES, up);
        check(b10.player.getStatus<PS::INFINITE_BLADES>() == 1, "Infinite Blades");
    }
    return 0;
}
