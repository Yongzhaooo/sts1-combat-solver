//
// Created by gamerpuppy on 7/4/2021.
//

#ifndef STS_LIGHTSPEED_PLAYERSTATUSEFFECTS_H
#define STS_LIGHTSPEED_PLAYERSTATUSEFFECTS_H

#include <cstdint>

enum class PlayerStatus : std::uint8_t {

    // *********    Statuses that use JustApplied  ************
    INVALID=0,
    DOUBLE_DAMAGE,
    DRAW_REDUCTION,
    FRAIL,
    INTANGIBLE,
    VULNERABLE,
    WEAK,

    // *********    DEBUFFS   ************
    BIAS,
    CONFUSED,
    CONSTRICTED,
    ENTANGLED,
    FASTING,
    HEX,
    LOSE_DEXTERITY,
    LOSE_STRENGTH,
    NO_BLOCK,
    NO_DRAW,
    WRAITH_FORM,

    // *********    POWERS   ************
    // Bool
    BARRICADE,
    BLASPHEMER,
    CORRUPTION,
    ELECTRO,
    SURROUNDED,
    MASTER_REALITY,
    PEN_NIB,
    WRATH_NEXT_TURN,

    // Counter
    AMPLIFY,
    BLUR,
    BUFFER,
    COLLECT,
    DOUBLE_TAP,
    DUPLICATION,
    ECHO_FORM,
    FREE_ATTACK_POWER,
    REBOUND,
    MANTRA,

    // Intensity
    ACCURACY,
    AFTER_IMAGE,
    BATTLE_HYMN,
    BRUTALITY,
    BURST,
    COMBUST,
    CREATIVE_AI,
    DARK_EMBRACE,
    DEMON_FORM,
    DEVA,
    DEVOTION,
    DRAW_CARD_NEXT_TURN,
    ENERGIZED,
    ENVENOM,
    ESTABLISHMENT,
    EVOLVE,
    FEEL_NO_PAIN,
    FIRE_BREATHING,
    FLAME_BARRIER,
    FOCUS,
    FORESIGHT,
    HELLO_WORLD,
    INFINITE_BLADES,
    JUGGERNAUT,
    LIKE_WATER,
    LOOP,
    MAGNETISM,
    MAYHEM,
    METALLICIZE,
    NEXT_TURN_BLOCK,
    NOXIOUS_FUMES,
    OMEGA,
    PANACHE,
    PHANTASMAL,
    PLATED_ARMOR,
    RAGE,
    REGEN,
    RITUAL,
    RUPTURE,
    SADISTIC,
    STATIC_DISCHARGE,
    THORNS,
    THOUSAND_CUTS,
    TOOLS_OF_THE_TRADE,
    VIGOR,
    WAVE_OF_THE_HAND,

    // Duration
    EQUILIBRIUM,
    ARTIFACT,
    DEXTERITY,
    STRENGTH,

    // special
    THE_BOMB,

    STORM,
    HEATSINKS,

    SELF_REPAIR,

    NIGHTMARE,
    RETAIN_CARDS, // Well-Laid Plans (RetainCardPower)
    MENTAL_FORTRESS,
    RUSHDOWN,
    NIRVANA,
    STUDY,
    CANNOT_CHANGE_STANCE,

    // Append new statuses above this line; never renumber. Player::statusBits holds STATUS_COUNT of them.
    STATUS_COUNT
};

typedef PlayerStatus PS;

static constexpr const char* const playerStatusStrings[] {
        "INVALID","Double Damage","Draw Reduction","Frail","Intangible","Vulnerable","Weak","Bias","Confused","Constricted","Entangled","Fasting","Hex","Lose Dexterity","Lose Strength","No Block","No Draw","Wraith Form","Barricade","Blasphemer","Corruption","Electro","Surrounded","Master Reality","Pen Nib","Wrath Next Turn","Amplify","Blur","Buffer","Collect","Double Tap","Duplication","Echo Form","Free Attack Power","Rebound","Mantra","Accuracy","After Image","Battle Hymn","Brutality","Burst","Combust","Creative Ai","Dark Embrace","Demon Form","Deva","Devotion","Draw Card Next Turn","Energized","Envenom","Establishment","Evolve","Feel No Pain","Fire Breathing","Flame Barrier","Focus","Foresight","Hello World","Infinite Blades","Juggernaut","Like Water","Loop","Magnetism","Mayhem","Metallicize","Next Turn Block","Noxious Fumes","Omega","Panache","Phantasmal","Plated Armor","Rage","Regen","Ritual","Rupture","Sadistic","Static Discharge","Thorns","Thousand Cuts","Tools Of The Trade","Vigor","Wave Of The Hand","Equilibrium","Artifact","Dexterity","Strength","The Bomb","Storm","Heatsinks","Self Repair","Night Terror","Retain Cards","Mental Fortress","Rushdown","Nirvana","Study","Cannot Change Stance",
};

static constexpr const char* const playerStatusEnumStrings[] {
        "INVALID","DOUBLE_DAMAGE","DRAW_REDUCTION","FRAIL","INTANGIBLE","VULNERABLE","WEAK","BIAS","CONFUSED","CONSTRICTED","ENTANGLED","FASTING","HEX","LOSE_DEXTERITY","LOSE_STRENGTH","NO_BLOCK","NO_DRAW","WRAITH_FORM","BARRICADE","BLASPHEMER","CORRUPTION","ELECTRO","SURROUNDED","MASTER_REALITY","PEN_NIB","WRATH_NEXT_TURN","AMPLIFY","BLUR","BUFFER","COLLECT","DOUBLE_TAP","DUPLICATION","ECHO_FORM","FREE_ATTACK_POWER","REBOUND","MANTRA","ACCURACY","AFTER_IMAGE","BATTLE_HYMN","BRUTALITY","BURST","COMBUST","CREATIVE_AI","DARK_EMBRACE","DEMON_FORM","DEVA","DEVOTION","DRAW_CARD_NEXT_TURN","ENERGIZED","ENVENOM","ESTABLISHMENT","EVOLVE","FEEL_NO_PAIN","FIRE_BREATHING","FLAME_BARRIER","FOCUS","FORESIGHT","HELLO_WORLD","INFINITE_BLADES","JUGGERNAUT","LIKE_WATER","LOOP","MAGNETISM","MAYHEM","METALLICIZE","NEXT_TURN_BLOCK","NOXIOUS_FUMES","OMEGA","PANACHE","PHANTASMAL","PLATED_ARMOR","RAGE","REGEN","RITUAL","RUPTURE","SADISTIC","STATIC_DISCHARGE","THORNS","THOUSAND_CUTS","TOOLS_OF_THE_TRADE","VIGOR","WAVE_OF_THE_HAND","EQUILIBRIUM","ARTIFACT","DEXTERITY","STRENGTH","THE_BOMB","STORM","HEATSINKS","SELF_REPAIR","NIGHTMARE","RETAIN_CARDS","MENTAL_FORTRESS","RUSHDOWN","NIRVANA","STUDY","CANNOT_CHANGE_STANCE",
};

static_assert(sizeof(playerStatusStrings) / sizeof(playerStatusStrings[0]) == static_cast<int>(PlayerStatus::STATUS_COUNT),
              "playerStatusStrings must name every PlayerStatus");
static_assert(sizeof(playerStatusEnumStrings) / sizeof(playerStatusEnumStrings[0]) == static_cast<int>(PlayerStatus::STATUS_COUNT),
              "playerStatusEnumStrings must name every PlayerStatus");

// MantraPower.PRAYER_REQUIRED: this much mantra enters Divinity.
static constexpr int MANTRA_PRAYER_REQUIRED = 10;

enum class Stance : uint8_t {
    NEUTRAL=0,
    CALM,
    WRATH,
    DIVINITY,
};

// The stance ids as the game spells them: AbstractStance.STANCE_ID and the argument of
// ChangeStanceAction ("Calm", "Wrath", "Divinity", "Neutral"), one per enum value in enum order.
// The old stanceStrings listed WRATH before CALM, which read as the wrong stance name.
static constexpr const char* const stanceNames[] {
        "Neutral",
        "Calm",
        "Wrath",
        "Divinity",
};

static_assert(sizeof(stanceNames) / sizeof(stanceNames[0]) == static_cast<int>(Stance::DIVINITY) + 1,
              "stanceNames must name every Stance");

inline const char *getStanceName(Stance stance) {
    return stanceNames[static_cast<int>(stance)];
}

enum class Orb : uint8_t {
    EMPTY=0,
    DARK,
    FROST,
    FUSION,
    LIGHTNING,
};


#endif //STS_LIGHTSPEED_PLAYERSTATUSEFFECTS_H
