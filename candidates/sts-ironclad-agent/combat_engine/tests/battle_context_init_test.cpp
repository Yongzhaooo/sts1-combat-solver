// A BattleContext built by default-initialisation on the stack (the snapshot importer does exactly this) must not
// expose leftover stack bytes through the potion array: the importer writes only the first potionCapacity slots,
// while R11's card-only opening check reads all five. Garbage there once flipped the opening scout on and off
// between processes (sw2, 2026-11-30). The context is constructed over memory pre-filled with a non-zero pattern,
// so the test fails on any member the constructor leaves untouched, whatever the stack held.
#include "combat/BattleContext.h"
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <new>

using namespace sts;

int main() {
    alignas(BattleContext) static unsigned char storage[sizeof(BattleContext)];
    for (const unsigned char fill : {0xAB, 0xFF, 0x5A}) {
        std::memset(storage, fill, sizeof(storage));
        auto *bc = new (storage) BattleContext;  // default-initialisation: members without an initialiser keep the fill
        bool ok = true;
        for (const auto potion : bc->potions)
            ok = ok && (potion == Potion::INVALID || potion == Potion::EMPTY_POTION_SLOT);
        bc->~BattleContext();
        if (!ok) {
            std::cerr << "BattleContext::potions holds uninitialised bytes (fill 0x" << std::hex << int(fill) << ")\n";
            return 1;
        }
    }
    std::cout << "PASS: BattleContext::potions is initialised\n";
    return 0;
}
