// The live bridge gives the production reuse policy an already initialized
// BattleContext. Search owns a copy; the caller advances its prediction only
// after the corresponding command has executed in the original game.
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <algorithm>
#include <combat_search_reuse.h>

namespace py = pybind11;
using namespace sts;
#include "live_run_state.h"

static Action queuedPower(const py::dict &a) {
    const auto owner=a["owner"].cast<std::string>();
    const auto power=a["power"].cast<std::string>();
    const int amount=a["amount"].cast<int>();
    const bool sourceMonster=a["source_monster"].cast<bool>();
    if(owner=="player") {
        if(power=="Buffer")return Actions::BuffPlayer<PS::BUFFER>(amount);
        if(power=="Intangible")return Actions::BuffPlayer<PS::INTANGIBLE>(amount);
        if(power=="Artifact")return Actions::BuffPlayer<PS::ARTIFACT>(amount);
        if(power=="Pen Nib")return Actions::BuffPlayer<PS::PEN_NIB>(amount);
        if(power=="Strength")return amount<0?Actions::DebuffPlayer<PS::STRENGTH>(amount,sourceMonster):Actions::BuffPlayer<PS::STRENGTH>(amount);
        if(power=="Dexterity")return amount<0?Actions::DebuffPlayer<PS::DEXTERITY>(amount,sourceMonster):Actions::BuffPlayer<PS::DEXTERITY>(amount);
        if(power=="LoseStrength")return Actions::DebuffPlayer<PS::LOSE_STRENGTH>(amount,sourceMonster);
        if(power=="Weak")return Actions::DebuffPlayer<PS::WEAK>(amount,sourceMonster);
        if(power=="Vulnerable")return Actions::DebuffPlayer<PS::VULNERABLE>(amount,sourceMonster);
        if(power=="Frail")return Actions::DebuffPlayer<PS::FRAIL>(amount,sourceMonster);
        if(power=="No Draw")return Actions::DebuffPlayer<PS::NO_DRAW>(amount,sourceMonster);
        if(power=="Mantra")return Actions::GainMantra(amount);
    } else if(owner=="monster") {
        const int target=a["target"].cast<int>();
        if(power=="Strength")return amount<0?Actions::DebuffEnemy<MS::STRENGTH>(target,amount,sourceMonster):Actions::BuffEnemy<MS::STRENGTH>(target,amount);
        if(power=="Artifact")return Actions::BuffEnemy<MS::ARTIFACT>(target,amount);
        if(power=="Weak")return Actions::DebuffEnemy<MS::WEAK>(target,amount,sourceMonster);
        if(power=="Vulnerable")return Actions::DebuffEnemy<MS::VULNERABLE>(target,amount,sourceMonster);
        if(power=="Poison")return Actions::DebuffEnemy<MS::POISON>(target,amount,sourceMonster);
    }
    throw std::invalid_argument("unsupported queued original power");
}

PYBIND11_MODULE(live_combat_search, m) {
    m.def("sync_run", &syncLiveRun);
    m.def("import_search_state", [](BattleContext &b, const py::dict &d) {
        b.cardsDrawn=d["cards_drawn"].cast<int>();
        b.energyWasted=d["energy_wasted"].cast<int>();
        b.victoryHpRelics=VictoryHpRelics{};
        for(auto id:d["relics"].cast<std::vector<int>>()) {
            auto r=static_cast<RelicId>(id);
            if(r==RelicId::MEAT_ON_THE_BONE)b.victoryHpRelics.meatOnTheBone=true;
            if(r==RelicId::MAGIC_FLOWER)b.victoryHpRelics.magicFlower=true;
            if(r==RelicId::MARK_OF_THE_BLOOM)b.victoryHpRelics.healingBlocked=true;
            if(r==RelicId::BURNING_BLOOD || r==RelicId::BLACK_BLOOD || r==RelicId::FACE_OF_CLERIC)
                b.victoryHpRelics.ordered.push_back(r);
        }
    });
    m.def("search_state", [](const BattleContext &b) {
        py::dict d;d["cards_drawn"]=b.cardsDrawn;d["energy_wasted"]=b.energyWasted;
        auto hp=b.victoryHp();
        d["victory_hp"]=hp.curHp;d["victory_max_hp"]=hp.maxHp;
        if(b.killCurHp>=0)d["victory_hp_at_kill"]=b.victoryHpRelics.project(b.killCurHp,b.player.maxHp).curHp;
        d["centennial_puzzle_used"]=!b.player.hasRelic<RelicId::CENTENNIAL_PUZZLE>();
        return d;
    });
    m.def("import_start_selection", [](BattleContext &b, const py::dict &d) {
        b.inputState=InputState::CARD_SELECT;
        b.cardSelectInfo=CardSelectInfo{};
        auto task=d["task"].cast<std::string>();
        if(task=="TOOLBOX") {
            b.cardSelectInfo.cardSelectTask=CardSelectTask::DISCOVERY;
            b.cardSelectInfo.cards=d["cards"].cast<std::array<CardId,3>>();
            b.cardSelectInfo.data0=1;
            b.cardSelectInfo.discoveryZeroCost=false;
            b.cardSelectInfo.discoveryFrameRng=false;
        } else if(task=="GAMBLING_CHIP") {
            b.cardSelectInfo.cardSelectTask=CardSelectTask::GAMBLE;
        } else if(task=="TOOLS_DISCARD") {
            // ToolsOfTheTradePower has already drawn the extra cards. Resume only DiscardAction.
            const int count=d["pick_count"].cast<int>();
            const auto offered=d["cards"].cast<std::vector<CardId>>();
            if(count<1||count>=b.cards.cardsInHand||(int)offered.size()!=b.cards.cardsInHand)
                throw std::invalid_argument("invalid Tools of the Trade discard count or hand size");
            for(int i=0;i<b.cards.cardsInHand;i++)
                if(b.cards.hand[i].id!=offered[i])
                    throw std::invalid_argument("discard picker differs from the imported hand");
            b.openSimpleCardSelectScreen(count==1?CardSelectTask::DISCARD_ONE:CardSelectTask::DISCARD_MANY,count);
        } else if(task=="HEADBUTT") {
            b.cardSelectInfo.cardSelectTask=CardSelectTask::HEADBUTT;
            b.cardSelectInfo.pickCount=1;
        } else if(task=="SCRY") {
            // ScryAction already ran its onScry powers (Nirvana) and opened the grid: the top cards of the draw
            // pile, top first. Restore the same screen chooseScryCards resolves, after checking it shows them.
            const int shown=d["pick_count"].cast<int>();
            const auto offered=d["cards"].cast<std::vector<CardId>>();
            const int size=(int)b.cards.drawPile.size();
            if(shown<1||shown>10||shown>size||(int)offered.size()!=shown)
                throw std::invalid_argument("scry shows a different number of cards than the draw pile holds");
            for(int i=0;i<shown;i++)
                if(b.cards.drawPile[size-1-i].id!=offered[i])
                    throw std::invalid_argument("scry shows different cards than the top of the draw pile");
            b.openSimpleCardSelectScreen(CardSelectTask::SCRY,shown);
            b.cardSelectInfo.canPickAnyNumber=true;
            b.cardSelectInfo.canPickZero=true;
        } else if(task=="CHOOSE_ONE") {
            b.openChooseOne(d["kind"].cast<int>());
        } else if(task=="MID_TURN") {
            // A picker a Defect card opened mid-turn (Hologram, Recycle, Seek).
            // The task and picks are restored here and the opening card's own
            // UseCardAction arrives as the queue; the choose* helper then reads
            // the same pile the game is showing. Check the candidate list first so a
            // mismatch between game and simulator cannot silently pick a
            // different card.
            const auto selectTask=d["select_task"].cast<std::string>();
            if(selectTask=="HOLOGRAM")b.cardSelectInfo.cardSelectTask=CardSelectTask::HOLOGRAM;
            else if(selectTask=="RECYCLE")b.cardSelectInfo.cardSelectTask=CardSelectTask::RECYCLE;
            else if(selectTask=="SEEK")b.cardSelectInfo.cardSelectTask=CardSelectTask::SEEK;
            else throw std::invalid_argument("unsupported mid-turn select task");
            b.cardSelectInfo.pickCount=d["pick_count"].cast<int>();
            if(d.contains("selected_indices"))
                b.cardSelectInfo.selectedIndices=d["selected_indices"].cast<std::vector<int>>();
            {
                const auto pickTask=b.cardSelectInfo.cardSelectTask;
                auto offered=d["cards"].cast<std::vector<CardId>>();
                if(pickTask==CardSelectTask::SEEK) {
                    // Seek's grid shows the draw pile sorted by name and rarity, so
                    // its order differs from the pile's. Only the multiset has to
                    // agree; the plan's index stays a draw pile index and the
                    // caller translates it to a grid position by identity.
                    if(offered.size()!=b.cards.drawPile.size())
                        throw std::invalid_argument("mid-turn picker offers a different number of cards");
                    auto sorted=[&] (std::vector<CardId> cards) {
                        std::sort(cards.begin(),cards.end(),
                            [] (CardId a,CardId b) { return static_cast<int>(a)<static_cast<int>(b); });
                        return cards;
                    };
                    std::vector<CardId> pile;
                    pile.reserve(b.cards.drawPile.size());
                    for(const auto &card:b.cards.drawPile) pile.push_back(card.id);
                    if(sorted(offered)!=sorted(pile))
                        throw std::invalid_argument("mid-turn picker offers different cards");
                } else {
                    const int count=pickTask==CardSelectTask::RECYCLE?b.cards.cardsInHand:
                        pickTask==CardSelectTask::HOLOGRAM?(int)b.cards.discardPile.size():(int)b.cards.drawPile.size();
                    if((int)offered.size()!=count)
                        throw std::invalid_argument("mid-turn picker offers a different number of cards");
                    for(int i=0;i<count;i++) {
                        const auto &card=pickTask==CardSelectTask::RECYCLE?b.cards.hand[i]:
                            pickTask==CardSelectTask::HOLOGRAM?b.cards.discardPile[i]:b.cards.drawPile[i];
                        if(card.id!=offered[i])
                            throw std::invalid_argument("mid-turn picker offers different cards");
                    }
                }
            }
        } else throw std::invalid_argument("unsupported start selection");
        if(!d.contains("queue"))return;
        for(auto value:d["queue"].cast<py::list>()) {
            auto a=value.cast<py::dict>();auto kind=a["kind"].cast<std::string>();
            if(kind=="draw")b.addToBot(Actions::DrawCards(a["amount"].cast<int>()));
            else if(kind=="block")b.addToBot(Actions::GainBlock(a["amount"].cast<int>()));
            else if(kind=="energy")b.addToBot(Actions::GainEnergy(a["amount"].cast<int>()));
            else if(kind=="power")b.addToBot(queuedPower(a));
            else if(kind=="damage_all")b.addToBot(Actions::DamageAllEnemy(a["amount"].cast<int>()));
            else if(kind=="make_draw")b.addToBot(Actions::MakeTempCardInDrawPile(CardInstance(a["card"].cast<CardId>()),a["amount"].cast<int>(),a["shuffle"].cast<bool>()));
            else if(kind=="red_skull")b.addToBot(Action{[](BattleContext &next) {
                auto &p=next.player;
                // RedSkull$1 adds Strength directly and sets its private flag.
                if (!p.redSkullActive && p.isBloodied) {
                    const bool had=p.strength!=0;
                    p.buff<PS::STRENGTH>(3);
                    // AbstractCreature.addPower appends a new power without Collections.sort; atDamageGive follows that list.
                    if(!had)std::stable_partition(p.powerOrder.begin(),p.powerOrder.end(),
                        [](const Player::PowerRef &power){return power.status!=PS::STRENGTH;});
                    p.redSkullActive=true;
                }
            }});
            else if(kind=="gamble")b.addToBot(Actions::GambleAction());
            else if(kind=="upgrade_random")b.addToBot(Actions::UpgradeRandomCardAction());
            else if(kind=="finish_card") {
                // The card that opened the picker (Headbutt, Seek, Hologram, Recycle):
                // its on-use effects already happened in Java. Resume only
                // UseCardAction's after-use callbacks and destination movement.
                CardInstance card(a["card"].cast<CardId>(),a["upgrades"].cast<int>()>0);
                card.uniqueId=b.cards.nextUniqueCardId++;
                card.cost=a["base_cost"].cast<int>();
                card.costForTurn=a["cost"].cast<int>();
                b.curCardQueueItem=CardQueueItem(card,0,0);
                b.curCardQueueItem.exhaustOnUse=a["exhaust"].cast<bool>();
                b.curCardQueueItem.purgeOnUse=a["purge"].cast<bool>();
                b.curCardQueueItem.triggerOnUse=a["trigger"].cast<bool>();
                b.addToBot(Actions::OnAfterCardUsed());
            }
            else throw std::invalid_argument("unsupported pending queue action");
        }
    });
    m.def("run_rng", &liveRunRng);
    m.def("recover_run_after_battle", [](const BattleContext &prediction, GameContext &run, bool won) {
        // Called only after the real game has ended this battle and the
        // predicted outcome disagreed. Preserve the disagreement in the log;
        // rebuild the native continuation, then import the real run resources.
        BattleContext completed(prediction);
        completed.outcome=won?Outcome::PLAYER_VICTORY:Outcome::PLAYER_LOSS;
        completed.exitBattle(run);
    });
    m.def("live_catalog", [](){py::dict d;d["events"]=std::vector<std::string>(std::begin(eventIdStrings),std::end(eventIdStrings));d["encounters"]=std::vector<std::string>(std::begin(monsterEncounterStrings),std::end(monsterEncounterStrings));return d;});
    m.def("selection_info", [](const BattleContext &battle) {
        if (battle.inputState != InputState::CARD_SELECT)
            throw std::invalid_argument("battle has no pending card selection");
        const auto &info = battle.cardSelectInfo;
        py::dict out;
        out["task"] = cardSelectTaskStrings[static_cast<int>(info.cardSelectTask)];
        out["pick_count"] = info.pickCount;
        out["selected_indices"] = info.selectedIndices;
        const char *pile = nullptr;
        switch (info.cardSelectTask) {
            case CardSelectTask::CODEX:
            case CardSelectTask::DISCOVERY:
                out["generated_cards"] = std::vector<CardId>(info.cards.begin(), info.cards.end());
                break;
            case CardSelectTask::CHOOSE_ONE:
                // Option cards that have no CardId (Stance Potion's Wrath and Calm) are matched by their Java id.
                if (info.data0 == 0) out["option_ids"] = std::vector<std::string>{"Wrath", "Calm"};
                else out["option_ids"] = std::vector<std::string>{"BecomeAlmighty", "FameAndFortune", "LiveForever"};
                out["option_upgraded"] = info.data0 == 2;
                break;
            case CardSelectTask::HEADBUTT:
            case CardSelectTask::HOLOGRAM:
            case CardSelectTask::LIQUID_MEMORIES_POTION:
            case CardSelectTask::MEDITATE: pile = "discard_pile"; break;
            case CardSelectTask::EXHUME: pile = "exhaust_pile"; break;
            case CardSelectTask::SECRET_TECHNIQUE:
            case CardSelectTask::SECRET_WEAPON:
            case CardSelectTask::SEEK:
            case CardSelectTask::SCRY:
            case CardSelectTask::OMNISCIENCE: pile = "draw_pile"; break;
            case CardSelectTask::INVALID:
                throw std::invalid_argument("invalid card selection task");
            default: pile = "hand"; break;
        }
        if (pile) out["source_pile"] = pile;
        return out;
    });
    m.def("plan_reusing", [](const BattleContext &root, int simulations, double bossMultiplier) {
        if (root.outcome != Outcome::UNDECIDED ||
            (root.inputState != InputState::PLAYER_NORMAL && root.inputState != InputState::CARD_SELECT))
            throw std::invalid_argument("plan_reusing requires a living decision boundary");
        BattleContext predicted(root);
        // Keep the GIL: this engine has process-global mutable diagnostic
        // counters. Each live runner is single-threaded and owns one instance.
        const auto result = combat_search::playoutReusing(predicted, simulations, bossMultiplier);
        py::dict out;
        out["actions"] = result.actions;
        out["simulations"] = result.simulations;
        out["outcome"] = static_cast<int>(predicted.outcome);
        out["hp"] = predicted.player.curHp;
        out["max_hp"] = predicted.player.maxHp;
        out["turns"] = predicted.turn + 1;
        out["search_rounds"] = result.rounds;
        out["reused_trees"] = result.reusedTrees;
        out["reused_visits"] = result.reusedVisits;
        return out;
    }, py::arg("battle"), py::arg("simulations") = 32000, py::arg("boss_multiplier") = 12.0,
    "Run the unchanged P300 reuse policy on a copy of an imported battle; return its executable plan.");
}
