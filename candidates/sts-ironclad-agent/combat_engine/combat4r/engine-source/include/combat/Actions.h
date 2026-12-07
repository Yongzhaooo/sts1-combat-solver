//
// Created by gamerpuppy on 7/4/2021.
//

#ifndef STS_LIGHTSPEED_ACTIONS_H
#define STS_LIGHTSPEED_ACTIONS_H

#include <utility>
#include <functional>
#include <cstdint>

#include "constants/PlayerStatusEffects.h"
#include "constants/MonsterStatusEffects.h"
#include "constants/MonsterMoves.h"
#include "constants/Cards.h"
#include "constants/Potions.h"

#include "combat/InputState.h"
#include "combat/Monster.h"
#include "combat/CardSelectInfo.h"

#include "combat/ActionQueue.h"

namespace sts {

    struct BattleContext;
    struct CardInstance;
    struct CardQueueItem;

    using DamageMatrix = std::array<int, 5>;

    struct Actions {
        static Action SetState(InputState state);

        // implemented in BattleContext.h because of template
        template <PlayerStatus s> static Action BuffPlayer(int amount=1);
        template <PlayerStatus s> static Action DebuffPlayer(int amount=1, bool isSourceMonster=true);

        template <PlayerStatus s> static Action DecrementStatus(int amount=1);
        template <PlayerStatus s> static Action RemoveStatus();

        template <MonsterStatus> static Action BuffEnemy(int idx, int amount=1);
        template <MonsterStatus> static Action DebuffEnemy(int idx, int amount, bool isSourceMonster=true);
        template <MonsterStatus> static Action DebuffAllEnemy(int amount, bool isSourceMonster=true);


        // todo, action and damage actions should clear certain actions from the queue if the player kills all enemies
        // DamageType matters because the game's orb damage is typed THORNS, which
        // monster onAttacked powers (Curl Up, Malleable, Reactive, Flight) ignore.
        static Action AttackEnemy(int idx, int damage,
                                   DamageType type = DamageType::NORMAL);
        static Action SunderAction(int idx, int damage); // attack; +3 energy when the hit kills
        static Action FissionAction(bool upgraded); // remove (evoke when upgraded) all orbs: +1 energy/card each
        static Action RipAndTearAction(int damage, int times); // one random-target hit per time
        // Random card of the player's class at its printed cost. commonOnly restricts the
        // pool to Common cards (Hello World); zeroCost is only for White Noise, whose
        // Java sets the generated card's turn cost to 0. The card is rolled on
        // cardRandomRng now, as the Java callers roll before queueing
        // MakeTempCardInHandAction; the returned action only adds it to the hand.
        static Action CreateRandomCardInHandAction(BattleContext &bc, CardType type, bool commonOnly = false,
                                                   bool zeroCost = false);
        // AbstractDungeon.getCard(rarity, rng): a random card of the player's class with
        // that rarity and no type filter, which is what HelloPower.atStartOfTurn uses.
        // Rolled now, like CreateRandomCardInHandAction.
        static Action CreateRandomRarityCardInHandAction(BattleContext &bc, CardRarity rarity, bool zeroCost = false);
        static Action AllForOneAction(); // return every 0-cost discard pile card to hand

        // Per-target damage is captured when the card is used.
        static Action AttackAllEnemy(DamageMatrix damageMatrix, DamageType type = DamageType::NORMAL);

        static Action DamageEnemy(int idx, int damage);

        // all usages of this in game have pureDamage set to true
        static Action DamageAllEnemy(int damage); // todo maybe need to add boolean isPlayerOwner

        static Action AttackPlayer(int idx, int damage);
        static Action DamagePlayer(int damage, bool selfDamage=false);
        
        static Action VampireAttack(int damage); // only used by shelled parasite
        
        static Action PlayerLoseHp(int hp, bool selfDamage=false);
        static Action HealPlayer(int amount);

        static Action MonsterGainBlock(int idx, int amount);
        static Action RollMove(int monsterIdx);
        static Action SetMove(int monsterIdx, MonsterMoveId move);
        static Action ReactiveRollMove(); // for writhing mass

        static Action NoOpRollMove();

        static Action ChangeStance(Stance stance);
        // ScryAction(amount): Golden Eye adds 2, onScry powers fire, then the top cards of the draw pile open
        // CardSelectTask::SCRY. An empty draw pile only fires the powers.
        static Action ScryAction(int amount);
        // ChooseOneAction: the card-reward choose-one screen. kind 0 is Stance Potion (Wrath, Calm), kind 1 and 2
        // are Wish (Become Almighty, Fame and Fortune, Live Forever; 2 with upgraded options).
        static Action ChooseOneAction(int kind);
        // DiscardToHandAction(card): moves that instance from the discard pile to the hand if it is still
        // there and the hand has room when the action resolves.
        static Action DiscardToHand(std::int16_t uniqueId);
        // ApplyPowerAction(MantraPower), whose threshold lives in MantraPower.stackPower.
        static Action GainMantra(int amount);
        static Action GainEnergy(int amount);
        static Action GainBlock(int amount);
        static Action DrawCards(int amount);


        // the draw pile doesn't actually have to be empty
        // the game calls on shuffle when this is created
        static Action EmptyDeckShuffle();

        // used by Deep Breath and Reboot, does not trigger onShuffle relics
        static Action ShuffleDrawPile();

        static Action ShuffleTempCardIntoDrawPile(CardId id, int count=1);

        static Action PlayTopCard(int monsterTargetIdx, bool exhausts);
        static Action MakeTempCardInHand(CardId card, bool upgraded= false, int amount = 1);
        static Action MakeTempCardInHand(CardInstance c, int amount = 1);
        static Action MakeTempCardInDrawPile(const CardInstance &c, int amount, bool shuffleInto);
        static Action MakeTempCardInDiscard(const CardInstance &c, int amount = 1);
        static Action MakeTempCardsInHand(std::vector<CardInstance> cards);

        static Action DiscardNoTriggerCard(); // for doubt, shame, etc, discards the BattleContext.curCard


        static Action ClearCardQueue();
        static Action DiscardAtEndOfTurn();
        static Action DiscardAtEndOfTurnHelper();
        static Action RestoreRetainedCards(int count);

        static Action UnnamedEndOfTurnAction();
        static Action MonsterStartTurnAction();
        static Action DoubleEnergy(); // DoubleEnergyAction: double the current energy
        static Action EmptyEnergy(bool freeToPlay); // X cards: the action drains the pool unless freeToPlayOnce
        static Action MultiCastAction(int times); // MulticastAction: evoke the oldest orb N times, consume once
        static Action TriggerStartOfTurnOrbsAction();
        static void TriggerFirstOrbPassive(BattleContext &bc); // Loop: run both orb hooks now
        static Action TriggerEndOfTurnOrbsAction();
        static Action ImpulseAction(); // Emotion Chip: every orb runs start then end passive
        static Action DarkImpulseAction(); // upgraded Darkness: every Dark orb grows once now

        static Action ExhaustTopCardInHand();
        static Action ExhaustSpecificCardInHand(int idx, std::int16_t uniqueId);

        // Random Actions

        static Action DamageRandomEnemy(int damage); // juggernaut
        static Action GainBlockRandomEnemy(int sourceMonster, int amount);

        static Action SummonGremlins();
        static Action SpawnTorchHeads();
        static Action SpireShieldDebuff(); // only called if player has orb slots

        static Action ExhaustRandomCardInHand(int count, bool anyNumber);
        static Action MadnessAction();
        static Action RandomizeHandCost();
        static Action UpgradeRandomCardAction(); // Warped Tongs Relic

        static Action CodexAction(); // Nilrys Codex onPlayerEndTurn
        static Action ExhaustMany(int limit);
        static Action GambleAction();
        // DiscardAction(amount, not random): a hand of at most `amount` goes without a screen
        // (top card first), otherwise the player picks exactly `amount` (DISCARD_ONE / DISCARD_MANY).
        static Action DiscardCards(int amount);
        // RetainCardsAction: pick up to `amount` hand cards to retain (RETAIN_MANY), queued at end of turn.
        static Action RetainCards(int amount);
        static Action ToolboxAction();
        static Action FiendFireAction(int targetIdx, int calculatedDamage); // Fiend Fire Card
        static Action SwordBoomerangAction(int baseDamage); // Sword Boomerang

        static Action PutRandomCardsInDrawPile(CardType type, int count); // used by chrysalis and metamorphosis
        static Action DiscoveryAction(CardType type, int amount); // attack potion, skill potion
        static Action InfernalBladeAction();
        static Action JackOfAllTradesAction(bool upgraded);
        static Action TransmutationAction(bool upgraded, int energy, bool freeToPlay);
        static Action ViolenceAction(int count);

        static Action BetterDiscardPileToHandAction(int amount, CardSelectTask task); // used by hologram and liquid memories
        static Action ArmamentsAction();
        static Action DualWieldAction(int copyCount);
        static Action ExhumeAction();
        static Action ForethoughtAction(bool upgraded);
        static Action HeadbuttAction();
        static Action ChooseExhaustOne();
        static Action DrawToHandAction(CardSelectTask task, CardType cardType);
        static Action WarcryAction();

        // ************

        static Action TimeEaterPlayCardQueueItem(const CardQueueItem &item);
        static Action UpgradeAllCardsInHand();
        static Action OnAfterCardUsed(); // called UseCardAction in game
        static Action EssenceOfDarkness(int darkOrbsPerSlot); // handle sacred bark
        static Action IncreaseOrbSlots(int count);
        static Action ChannelOrb(Orb orb, std::int16_t darkCounter = -1);
        static Action EvokeOrbAction(int orbIdx, int times = 1);

        static Action SuicideAction(int monsterIdx, bool triggerRelics);

        static Action PoisonLoseHpAction(int targetIdx, int amount);
        static Action ChokeLoseHpAction(int targetIdx, int amount); // ChokePower.onUseCard's LoseHPAction
        static Action RemovePlayerDebuffs(); // Orange Pellets Relic

        static Action DualityAction(); // Duality Relic

        static Action ApotheosisAction();
        static Action DropkickAction(int targetIdx, int damage);
        static Action EnlightenmentAction(bool upgraded);
        static Action EntrenchAction();
        static Action FeedAction(int idx, int damage, bool upgraded);
        static Action HandOfGreedAction(int idx, int damage, bool upgraded);
        static Action LessonLearnedAction(int idx, int damage);
        static Action LimitBreakAction();
        static Action ReaperAction(DamageMatrix damageMatrix);
        static Action RitualDaggerAction(int idx, int damage);
        static Action SecondWindAction(int blockPerCard);
        static Action SeverSoulExhaustAction();
        static Action SpotWeaknessAction(int target, int strength); // Spot Weakness
        static Action WhirlwindAction(DamageMatrix damageMatrix, int energy, bool freeToPlay);

    };

}

#endif //STS_LIGHTSPEED_ACTIONS_H
