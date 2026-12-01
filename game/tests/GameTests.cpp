#include "battle/systems/BattleCameraController.h"
#include "battle/BattleSession.h"
#include "battle/combat/PendingAttackController.h"
#include "battle/combat/SkillEffects.h"
#include "battle/map/BattleMap.h"
#include "battle/map/Grid.h"
#include "battle/map/Pathfinder.h"
#include "battle/unit/Unit.h"
#include "battle/ui/UnitPanelWindow.h"
#include "data/SkillLoader.h"
#include "data/SaveManager.h"
#include "data/UnitLoader.h"
#include "engine/renderer/Camera.h"
#include "inventory/GearCategory.h"
#include "inventory/GearCatalog.h"
#include "renderer/BattleLayout.h"
#include "systems/AudioManager.h"
#include "systems/QuestLog.h"
#include "systems/PartyContext.h"
#include "ai/EnemyAI.h"
#include "battle/systems/MovementCommitSystem.h"
#include "scenes/BattleState.h"
#include "engine/core/App.h"
#include "engine/input/Input.h"
#include "ui/UIKeyRepeat.h"
#include "ui/UIManager.h"
#include "ui/UITheme.h"
#include "ui/UnitPortrait.h"
#include "ui/windows/SkillProgressionWindow.h"
#include "ui/windows/UnitDetailWindow.h"
#include "engine/renderer/Renderer.h"
#include "world/WorldPathfinding.h"

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <cmath>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

namespace
{
    void require(bool condition, const char *message)
    {
        if (!condition)
            throw std::runtime_error(message);
    }

    void testRepeat()
    {
        UIKeyRepeat repeat;
        repeat.start(0.35f, 0.09f);
        require(repeat.tick(0.f, true), "first press did not fire");
        for (int i = 0; i < 20; ++i)
            require(!repeat.tick(0.016f, true), "repeat fired before initial delay");
        require(repeat.tick(0.04f, true), "first repeat did not fire after delay");
        for (int i = 0; i < 5; ++i)
            require(!repeat.tick(0.016f, true), "repeat burst after initial delay");
        require(repeat.tick(0.016f, true), "steady repeat did not fire");
        require(!repeat.tick(0.f, false), "release fired");
        require(repeat.tick(0.f, true), "new press did not fire");
    }

    void testQuests()
    {
        QuestLog log;
        log.acceptAuto();
        require(log.isActive("first_watch"), "first watch not active");
        require(log.completeByNode(2, false).empty(), "victory quest completed without victory");
        require(!log.completeByNode(2, true).empty(), "victory did not complete quest");
        require(log.isCompleted("first_watch") && !log.isActive("first_watch"), "quest state incorrect");
        require(log.completeByNode(2, true).empty(), "completed quest rewarded twice");
        log.acceptAuto();
        log.acceptAll();
        require(!log.isActive("first_watch"), "completed quest was reactivated");
        QuestLog restored;
        require(restored.fromJson(log.toJson()), "quest save failed to load");
        require(restored.isCompleted("first_watch") && !restored.isActive("first_watch"), "quest save lost completion");
        auto inconsistent = log.toJson();
        inconsistent["active"].push_back("first_watch");
        require(restored.fromJson(inconsistent), "inconsistent quest save failed to load");
        require(!restored.isActive("first_watch"), "completed quest remained active on load");
    }

    void testBattleEventsResetOnInitialize()
    {
        BattleDefinition battle;
        battle.events = {
            BattleEvent{.trigger = BattleTriggerType::OnTurnStart, .once = true,
                        .actions = {BattleEventAction{.type = BattleActionType::GiveReward, .value = 1}}},
            BattleEvent{.trigger = BattleTriggerType::OnTurnEnd, .minTurn = 3,
                        .actions = {BattleEventAction{.type = BattleActionType::GiveReward, .value = 10}}}};
        int rewards = 0;
        BattleEventSystem events;
        const auto callbacks = BattleEventSystem::Callbacks{.giveRewardXp = [&rewards](int xp) { rewards += xp; }};
        events.initialize(battle, callbacks);
        events.setTurn(3);
        events.emit(BattleTriggerType::OnTurnStart);
        events.emit(BattleTriggerType::OnTurnStart);
        require(rewards == 1, "once event fired more than once");
        events.initialize(battle, callbacks);
        events.emit(BattleTriggerType::OnTurnEnd);
        require(rewards == 1, "new battle inherited prior turn count");
        events.emit(BattleTriggerType::OnTurnStart);
        require(rewards == 2, "new battle inherited fired-once events");
    }

    void testLargeBattleKeepsUnitPointersValid()
    {
        std::vector<UnitSpawn> spawns(17);
        for (auto &spawn : spawns)
            spawn.unitFilePath = "assets/units/soldier.json";
        BattleSession session;
        session.init(spawns);
        const auto &units = session.getUnits();
        const auto &pointers = session.getUnitPtrs();
        require(units.size() == spawns.size() && pointers.size() == spawns.size(),
                "large battle lost initial units");
        for (std::size_t i = 0; i < units.size(); ++i)
            require(pointers[i] == &units[i], "large battle retained invalidated unit pointers");
        bool rejected = false;
        for (int attempt = 0; attempt < 1000; ++attempt)
        {
            const std::size_t before = units.size();
            if (!session.spawnUnit(spawns.front()))
            {
                require(units.size() == before && pointers.size() == before,
                        "rejected reinforcement changed battle units");
                rejected = true;
                break;
            }
            for (std::size_t i = 0; i < units.size(); ++i)
                require(pointers[i] == &units[i], "reinforcement invalidated existing unit pointers");
        }
        require(rejected, "reinforcements did not reject exhausted stable storage");
    }

    void testFailedCampaignLoadIsAtomic()
    {
        PartyContext &ctx = PartyContext::instance();
        ctx.ensureInitialized();
        ctx.resetForNewGame();
        ctx.setGold(777);
        const auto beforeUnits = ctx.roster().units();
        const auto beforeParty = ctx.party().memberIds();
        const auto beforeInventory = ctx.inventory().toJson();
        const auto beforeQuests = ctx.questLog().toJson();

        CampaignSave bad;
        bad.gold = 1234;
        RosterUnit incoming;
        incoming.instanceId = 9001;
        incoming.templatePath = "assets/units/aria.json";
        bad.roster.push_back(incoming);
        bad.partyMemberIds = {9001};
        bad.inventoryJson = {
            {"capacity", 65536},
            {"stacks", nlohmann::json::array({
                           nlohmann::json{{"itemId", 65535u}, {"quantity", 1u}}})}};
        require(!ctx.applyCampaign(bad), "invalid inventory unexpectedly loaded");
        require(ctx.gold() == 777, "failed campaign load changed gold");
        require(ctx.roster().units().size() == beforeUnits.size() &&
                    ctx.roster().units().front().instanceId == beforeUnits.front().instanceId,
                "failed campaign load changed roster");
        require(ctx.party().memberIds() == beforeParty, "failed campaign load changed party");
        require(ctx.inventory().toJson() == beforeInventory, "failed campaign load changed inventory");
        require(ctx.questLog().toJson() == beforeQuests, "failed campaign load changed quests");

        bad.inventoryJson = {{"capacity", 1u},
                             {"stacks", nlohmann::json::array({
                                            nlohmann::json{{"itemId", 1u}, {"quantity", 2u}}})}};
        require(!ctx.applyCampaign(bad), "campaign accepted over-capacity inventory");
        require(ctx.gold() == 777 && ctx.inventory().toJson() == beforeInventory,
                "over-capacity load changed campaign");
        bad.inventoryJson = beforeInventory;
        bad.roster.push_back(incoming);
        require(!ctx.applyCampaign(bad), "campaign accepted duplicate roster member");
        require(ctx.gold() == 777 && ctx.party().memberIds() == beforeParty,
                "duplicate roster load changed campaign");
        bad.roster.pop_back();
        bad.partyMemberIds = {9001, 9002};
        require(!ctx.applyCampaign(bad), "campaign accepted unknown party member");
        require(ctx.gold() == 777 && ctx.party().memberIds() == beforeParty,
                "invalid party load changed campaign");
        bad.partyMemberIds = {9001, 9001};
        require(!ctx.applyCampaign(bad), "campaign accepted duplicate party member");
        require(ctx.gold() == 777 && ctx.inventory().toJson() == beforeInventory,
                "duplicate party load changed campaign");
        bad.partyMemberIds = {9001};
        bad.roster.front().equippedGear.slots[0] = 65535;
        require(!ctx.applyCampaign(bad), "campaign accepted unknown equipment");
        require(ctx.gold() == 777 && ctx.inventory().toJson() == beforeInventory,
                "unknown equipment load changed campaign");
        bad.roster.front().equippedGear.slots[0].reset();
        bad.worldNodeId = 99;
        require(!ctx.applyCampaign(bad), "campaign accepted an unknown world node");
        require(ctx.gold() == 777 && ctx.party().memberIds() == beforeParty,
                "unknown world node changed campaign");
        bad.worldNodeId = 4;
        bad.questLogJson = {{"active", "invalid"}};
        require(!ctx.applyCampaign(bad), "campaign accepted malformed active quests");
        require(ctx.gold() == 777 && ctx.questLog().toJson() == beforeQuests,
                "malformed quest load changed campaign");
        bad.questLogJson = nlohmann::json::array();
        require(!ctx.applyCampaign(bad), "campaign accepted non-object quest data");
        require(!ctx.completeQuestsForNode(2, true).empty(), "could not set prior quest state");
        require(!ctx.receiveReward("missing_legacy_test_item"), "unknown item unexpectedly delivered");
        bad.questLogJson = nullptr;
        require(ctx.applyCampaign(bad), "valid campaign failed to load");
        require(ctx.gold() == 1234 && ctx.roster().units().size() == 1 &&
                    ctx.party().memberIds() == std::vector<int>{9001},
                "valid campaign was not applied");
        require(ctx.questLog().isActive("first_watch") && !ctx.questLog().isCompleted("first_watch") &&
                    ctx.questLog().pendingRewards().empty(),
                "legacy campaign inherited the previous campaign's quest state");
        ctx.resetForNewGame();
    }

    void testPurchaseIsAtomic()
    {
        PartyContext &ctx = PartyContext::instance();
        ctx.ensureInitialized();
        ctx.inventory() = Inventory(1);
        const ItemDefinition *item = ctx.gearCatalog().findItem(1);
        require(item != nullptr, "missing starter item");
        require(ctx.inventory().add(*item, 1), "could not fill test inventory");
        ctx.setGold(100);
        require(!ctx.purchase(*item, 50), "full inventory accepted purchase");
        require(ctx.gold() == 100 && ctx.inventory().quantity(item->id) == 1,
                "failed purchase changed gold or inventory");
        require(ctx.inventory().remove(item->id, 1), "could not clear test inventory");
        require(!ctx.purchase(*item, 101), "purchase exceeded available gold");
        require(ctx.gold() == 100 && ctx.inventory().quantity(item->id) == 0,
                "unaffordable purchase changed gold or inventory");
        require(ctx.purchase(*item, 50), "affordable purchase failed");
        require(ctx.gold() == 50 && ctx.inventory().quantity(item->id) == 1,
                "purchase did not transfer gold and item exactly once");
        ctx.setGold(std::numeric_limits<int>::max());
        require(!ctx.addGold(1) && ctx.gold() == std::numeric_limits<int>::max(),
                "gold addition overflowed instead of being rejected");
        require(!ctx.sell(item->id, 1) && ctx.inventory().quantity(item->id) == 1 &&
                    ctx.gold() == std::numeric_limits<int>::max(),
                "overflowing sale changed gold or removed item");
        ctx.setGold(std::numeric_limits<int>::max() - 1);
        require(ctx.sell(item->id, 1) && ctx.inventory().quantity(item->id) == 0 &&
                    ctx.gold() == std::numeric_limits<int>::max(),
                "sale at gold capacity did not transfer item and gold");
        ctx.inventory() = Inventory();
        ctx.resetForNewGame();
    }

    void testMalformedCampaignPayloadIsRejected()
    {
        CampaignSave result;
        const nlohmann::json bad = {
            {"roster", nlohmann::json::array({{{"instanceId", "not-an-integer"},
                                                {"templatePath", "assets/units/aria.json"}}})}};
        require(!campaignFromJson(bad, result), "malformed campaign payload was accepted");
        nlohmann::json battle = bad;
        battle["battle"] = nlohmann::json::object();
        nlohmann::json payload;
        require(!battleFromJson(battle, result, payload), "malformed battle payload was accepted");
        const nlohmann::json exhausted = {
            {"roster", nlohmann::json::array({{{"instanceId", std::numeric_limits<int>::max()},
                                                {"templatePath", "assets/units/aria.json"}}})}};
        require(!campaignFromJson(exhausted, result), "campaign accepted exhausted roster ID");
        nlohmann::json oversizedId = {
            {"roster", nlohmann::json::array({{{"instanceId", 4294967297ULL},
                                                {"templatePath", "assets/units/aria.json"}}})}};
        require(!campaignFromJson(oversizedId, result), "campaign truncated oversized roster ID");
        oversizedId["battle"] = nlohmann::json::object();
        require(!battleFromJson(oversizedId, result, payload), "battle save truncated oversized roster ID");
        oversizedId["roster"][0]["instanceId"] = 1;
        oversizedId["gold"] = 4294967297ULL;
        require(!campaignFromJson(oversizedId, result), "campaign truncated oversized gold");
        require(!battleFromJson(oversizedId, result, payload), "battle save truncated oversized gold");
        oversizedId.erase("gold");
        oversizedId["worldNodeId"] = 4294967300ULL;
        require(!campaignFromJson(oversizedId, result), "campaign truncated oversized world node");
        require(!battleFromJson(oversizedId, result, payload), "battle save truncated oversized world node");
        oversizedId.erase("worldNodeId");
        oversizedId["party"] = nlohmann::json::array({4294967297ULL});
        require(!campaignFromJson(oversizedId, result), "campaign truncated oversized party ID");
        require(!battleFromJson(oversizedId, result, payload), "battle save truncated oversized party ID");
        for (const nlohmann::json &invalid : {nlohmann::json(-1), nlohmann::json(1.5)})
        {
            oversizedId.erase("party");
            oversizedId["gold"] = invalid;
            require(!campaignFromJson(oversizedId, result) && !battleFromJson(oversizedId, result, payload),
                    "save accepted invalid gold");
            oversizedId.erase("gold");
            oversizedId["worldNodeId"] = invalid;
            require(!campaignFromJson(oversizedId, result) && !battleFromJson(oversizedId, result, payload),
                    "save accepted invalid world node");
            oversizedId.erase("worldNodeId");
            oversizedId["party"] = nlohmann::json::array({invalid});
            require(!campaignFromJson(oversizedId, result) && !battleFromJson(oversizedId, result, payload),
                    "save accepted invalid party ID");
        }
        const nlohmann::json duplicateSkill = {
            {"roster", nlohmann::json::array({
                           {{"instanceId", 1},
                            {"templatePath", "assets/units/aria.json"},
                            {"skills", {{"learned", {{"slash", 1}}},
                                        {"equipped", {{"active", nlohmann::json::array({"slash", "slash"})}}}}}}})}};
        require(!campaignFromJson(duplicateSkill, result), "campaign silently discarded duplicate equipped skill");
        const nlohmann::json missingTemplate = {
            {"roster", nlohmann::json::array({{{"instanceId", 1},
                                                {"templatePath", "assets/units/missing_legacy_unit.json"}}})}};
        require(!campaignFromJson(missingTemplate, result), "legacy save guessed a class for a missing template");
        nlohmann::json invalidClass = {
            {"roster", nlohmann::json::array({{{"instanceId", 1},
                                                {"templatePath", "assets/units/aria.json"},
                                                {"baseClass", 999}}})}};
        require(!campaignFromJson(invalidClass, result), "campaign accepted unknown roster class");
        invalidClass["roster"][0]["baseClass"] = 0;
        invalidClass["roster"][0]["skills"] = {{"baseClass", 999}};
        require(!campaignFromJson(invalidClass, result), "campaign accepted unknown skill class");
        invalidClass["roster"][0]["skills"] = {{"promotion", 999}};
        require(!campaignFromJson(invalidClass, result), "campaign accepted unknown promotion");
        invalidClass["roster"][0]["skills"] = {{"baseClass", static_cast<int>(BaseClass::Soldier)},
                                                {"promotion", static_cast<int>(PromotionClass::Fencer)}};
        require(!campaignFromJson(invalidClass, result), "campaign accepted promotion from a different class");
        invalidClass["roster"][0]["skills"] = {{"promotion", 1.5}};
        require(!campaignFromJson(invalidClass, result), "campaign accepted fractional promotion");
        invalidClass["roster"][0]["skills"] = {{"promotion", std::numeric_limits<std::uint64_t>::max()}};
        invalidClass["battle"] = nlohmann::json::object();
        require(!battleFromJson(invalidClass, result, payload), "battle save accepted oversized promotion");
        invalidClass["roster"][0]["skills"] = {{"learned", {{"slash", 4294967297ULL}}}};
        require(!campaignFromJson(invalidClass, result), "campaign truncated oversized skill level");
        invalidClass["roster"][0]["skills"] = {{"learned", {{"slash", 1.5}}}};
        require(!campaignFromJson(invalidClass, result), "campaign truncated fractional skill level");
        invalidClass["roster"][0].erase("skills");
        invalidClass["roster"][0]["skillPoints"] = 4294967297ULL;
        require(!campaignFromJson(invalidClass, result), "campaign truncated oversized skill points");
        require(!battleFromJson(invalidClass, result, payload), "battle save truncated oversized skill points");
        invalidClass["roster"][0]["skillPoints"] = 1.5;
        require(!campaignFromJson(invalidClass, result), "campaign truncated fractional skill points");
        invalidClass["roster"][0].erase("skillPoints");
        invalidClass["roster"][0]["level"] = 4294967297ULL;
        require(!campaignFromJson(invalidClass, result), "campaign truncated oversized unit level");
        require(!battleFromJson(invalidClass, result, payload), "battle save truncated oversized unit level");
        invalidClass["roster"][0]["level"] = 0;
        require(!campaignFromJson(invalidClass, result), "campaign accepted zero unit level");
        invalidClass["roster"][0].erase("level");
        invalidClass["roster"][0]["exp"] = -1;
        require(!campaignFromJson(invalidClass, result), "campaign accepted negative unit experience");
        invalidClass["roster"][0].erase("exp");
        invalidClass["roster"][0].erase("baseClass");
        require(campaignFromJson(invalidClass, result) && result.roster[0].baseClass == BaseClass::Mage,
                "legacy campaign failed to derive class from existing template");
    }

    void testInvalidProgressionCannotLoad()
    {
        PartyContext &ctx = PartyContext::instance();
        ctx.resetForNewGame();
        ctx.setGold(777);
        CampaignSave save;
        save.worldNodeId = 4;
        save.gold = 12;
        save.inventoryJson = ctx.inventory().toJson();
        save.questLogJson = ctx.questLog().toJson();
        RosterUnit unit;
        unit.instanceId = 9001;
        unit.templatePath = "assets/units/aria.json";
        unit.skills.restore(BaseClass::Soldier, PromotionClass::None, {{"unknown_skill", 1}}, {}, {}, {});
        save.roster.push_back(unit);
        save.partyMemberIds = {9001};
        require(!ctx.applyCampaign(save), "campaign accepted unknown learned skill");
        require(ctx.gold() == 777, "invalid progression changed campaign");
        save.roster.front().skills.restore(BaseClass::Soldier, PromotionClass::None, {{"slash", 4}}, {}, {}, {});
        require(!ctx.applyCampaign(save), "campaign accepted excessive skill level");
        save.roster.front().skills.restore(BaseClass::Soldier, PromotionClass::None, {}, {"slash"}, {}, {});
        require(!ctx.applyCampaign(save), "campaign accepted unlearned equipped skill");
        save.roster.front().skills.restore(BaseClass::Soldier, PromotionClass::None, {{"slash", 1}}, {}, {"slash"}, {});
        require(!ctx.applyCampaign(save), "campaign accepted skill in the wrong slot category");
        save.roster.front().skills.restore(BaseClass::Scout, PromotionClass::None,
                                           {{"slash", 1}, {"fireball", 1}, {"valor", 1}, {"sunder", 1},
                                            {"venom_strike", 1}, {"thunder_jolt", 1}},
                                           {"slash", "fireball", "valor", "sunder", "venom_strike", "thunder_jolt"}, {}, {});
        require(!ctx.applyCampaign(save), "campaign accepted too many equipped skills");
        save.roster.front().skills.restore(BaseClass::Soldier, PromotionClass::None, {{"slash", 2}}, {"slash"}, {}, {});
        require(ctx.applyCampaign(save), "valid progression failed to load");
        require(ctx.roster().units().front().skills.levelOf("slash") == 2 &&
                    ctx.roster().units().front().skills.isEquipped("slash"),
                "valid progression was changed during load");
        ctx.resetForNewGame();
    }

    void testRosterLoadoutReimportKeepsOnlyInnateAndEquippedSkills()
    {
        UnitData data;
        data.skillIds = {"fireball"};
        Unit unit(data, RaceData{}, GenderData{}, Vec2i{0, 0});
        SkillProgression progression(BaseClass::Mage, PromotionClass::None);
        int points = 2;
        require(progression.learnOrUpgrade("fireball", points) && progression.equip("fireball") &&
                    progression.learnOrUpgrade("heal", points) && progression.equip("heal"),
                "could not prepare loadout");
        unit.importRosterProgression(points, progression);
        require(std::count(unit.getSkillIds().begin(), unit.getSkillIds().end(), "fireball") == 1 &&
                    std::count(unit.getSkillIds().begin(), unit.getSkillIds().end(), "heal") == 1,
                "loadout did not deduplicate innate skills");
        require(progression.unequip("heal") && progression.unequip("fireball"), "could not unequip test skills");
        unit.importRosterProgression(points, progression);
        require(unit.getSkillIds() == std::vector<std::string>{"fireball"},
                "loadout reimport retained unequipped skills or removed innate skills");
    }

    void testFailedSavePreservesQueue()
    {
        namespace fs = std::filesystem;
        const auto oldDirectory = fs::current_path();
        const auto name = "trpg-save-test-" +
                          std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        const auto directory = fs::temp_directory_path() / name;
        require(fs::create_directory(directory), "could not create isolated save test directory");
        fs::current_path(directory);
        SaveManager &saves = SaveManager::instance();
        saves.loadIndex();
        fs::create_directory(directory / "user.dat");
        const auto oldSize = saves.slots().size();
        RosterSystem roster;
        PartySystem party;
        Inventory inventory;
        const bool ok = saves.saveCampaign(roster, party, inventory, 4, 100, false, false);
        const auto newSize = saves.slots().size();

        fs::remove(directory / "user.dat");
        require(saves.saveCampaign(roster, party, inventory, 4, 100, false, false),
                "isolated valid save failed");
        const int slot = saves.latestCampaignSlot();
#if defined(_WIN32)
        const auto savePath = directory / "user.dat";
        require(SetFileAttributesW(savePath.c_str(), FILE_ATTRIBUTE_READONLY) != 0,
                "could not protect isolated save");
        saves.deleteSave(slot);
        const bool deletePreserved = saves.latestCampaignSlot() == slot;
        require(SetFileAttributesW(savePath.c_str(), FILE_ATTRIBUTE_NORMAL) != 0,
                "could not unprotect isolated save");
#endif
        CampaignSave loaded;
        const bool persisted = saves.loadCampaign(slot, loaded) && loaded.gold == 100;
        const bool deleted = saves.deleteSave(slot);
        fs::current_path(oldDirectory);
        fs::remove(directory / "user.dat");
        fs::remove(directory);
        require(!ok, "save into directory unexpectedly succeeded");
        require(newSize == oldSize, "failed save changed the in-memory save queue");
        require(persisted && deleted, "isolated save could not be loaded or deleted");
#if defined(_WIN32)
        require(deletePreserved, "failed save deletion changed the queue");
#endif
    }

    void testDeferredRewardRoundTrip()
    {
        PartyContext &ctx = PartyContext::instance();
        ctx.resetForNewGame();
        ctx.inventory() = Inventory(1);
        const ItemDefinition *item = ctx.gearCatalog().findItem(1);
        require(item != nullptr && ctx.inventory().add(*item, 1), "could not fill reward inventory");
        require(!ctx.receiveReward("starter_sword"), "full inventory accepted reward");
        require(ctx.questLog().pendingRewards().size() == 1, "full inventory lost the reward");
        const auto saved = ctx.questLog().toJson();
        QuestLog restored;
        require(restored.fromJson(saved) && restored.pendingRewards().size() == 1,
                "pending reward did not survive serialization");
        auto malformed = saved;
        malformed["pendingRewards"] = nlohmann::json::array({1});
        require(!restored.fromJson(malformed), "malformed pending reward was accepted");
        require(restored.pendingRewards().size() == 1, "invalid pending reward replaced prior state");
        require(ctx.inventory().remove(item->id, 1), "could not free reward space");
        require(ctx.claimPendingRewards() == 1 && ctx.inventory().quantity(item->id) == 1,
                "pending reward was not delivered");
        require(ctx.claimPendingRewards() == 0 && ctx.questLog().pendingRewards().empty(),
                "pending reward was delivered twice");
        require(!ctx.receiveReward("missing_test_reward"), "missing reward unexpectedly delivered");
        require(!ctx.receiveReward("starter_shield"), "full inventory accepted second reward");
        require(ctx.inventory().remove(item->id, 1), "could not free space for queued reward");
        require(ctx.claimPendingRewards() == 1 && ctx.inventory().quantity(2) == 1,
                "known reward behind unknown reward was not delivered");
        require(ctx.questLog().pendingRewards() == std::vector<std::string>{"missing_test_reward"},
                "unknown reward was lost or known reward was duplicated");
        require(!ctx.receiveReward(""), "empty reward unexpectedly delivered");
        QuestLog invalidKeyRestored;
        require(invalidKeyRestored.fromJson(ctx.questLog().toJson()) &&
                    invalidKeyRestored.pendingRewards().size() == 2,
                "unknown empty reward prevented campaign reload");
        ctx.inventory() = Inventory();
        ctx.resetForNewGame();
    }

    void testDeferredGoldRoundTrip()
    {
        PartyContext &ctx = PartyContext::instance();
        ctx.resetForNewGame();
        ctx.setGold(std::numeric_limits<int>::max() - 1);
        require(ctx.questLog().fromJson({{"pendingGold", {2}}}),
                "pending gold without item field could not be loaded");
        require(ctx.claimPendingRewards() == 0 && ctx.gold() == std::numeric_limits<int>::max() - 1,
                "undeliverable gold changed the purse");
        const auto saved = ctx.questLog().toJson();
        for (const auto &bad : nlohmann::json::array({0, -1, 1.5, "1", 4294967296ULL}))
        {
            auto malformed = saved;
            malformed["pendingGold"] = nlohmann::json::array({bad});
            require(!ctx.questLog().fromJson(malformed) && ctx.questLog().toJson() == saved,
                    "invalid pending gold was accepted or replaced existing rewards");
        }
        ctx.resetForNewGame();
        require(ctx.questLog().pendingGold().empty(), "new game inherited pending gold");
        require(ctx.questLog().fromJson(saved), "pending gold did not survive serialization");
        ctx.setGold(std::numeric_limits<int>::max() - 2);
        require(ctx.claimPendingRewards() == 1 && ctx.gold() == std::numeric_limits<int>::max(),
                "pending gold was not delivered at capacity boundary");
        require(ctx.claimPendingRewards() == 0 && ctx.questLog().pendingGold().empty(),
                "pending gold was delivered twice");
        ctx.resetForNewGame();
    }

    void testDeferredExperienceRoundTrip()
    {
        PartyContext &ctx = PartyContext::instance();
        ctx.resetForNewGame();
        const int id = ctx.roster().units().front().instanceId;
        RosterUnit *unit = ctx.roster().findById(id);
        require(unit != nullptr, "missing unit for deferred experience");
        unit->level = 1;
        unit->exp = 80;
        unit->skillPoints = std::numeric_limits<int>::max();
        require(ctx.questLog().fromJson({{"pendingXp", {{{"rosterId", id}, {"amount", 30}},
                                                        {{"rosterId", id}, {"amount", 1}}}}}),
                "pending experience could not be loaded");
        require(ctx.claimPendingRewards() == 0 && unit->level == 1 && unit->exp == 80,
                "unclaimable experience changed progression");
        const auto saved = ctx.questLog().toJson();
        for (const auto &bad : nlohmann::json::array({
                 nlohmann::json{{"rosterId", id}, {"amount", 0}},
                 nlohmann::json{{"rosterId", id}, {"amount", 1.5}},
                 nlohmann::json{{"rosterId", -1}, {"amount", 1}},
                 nlohmann::json{{"rosterId", id}, {"amount", 4294967296ULL}},
                 nlohmann::json{{"rosterId", id}}}))
        {
            auto malformed = saved;
            malformed["pendingXp"] = nlohmann::json::array({bad});
            require(!ctx.questLog().fromJson(malformed) && ctx.questLog().toJson() == saved,
                    "invalid pending experience was accepted or replaced existing rewards");
        }
        require(ctx.questLog().fromJson(nlohmann::json::object()), "could not clear pending experience");
        require(ctx.questLog().fromJson(saved), "pending experience could not be restored");
        unit = ctx.roster().findById(id);
        require(unit != nullptr, "missing restored unit for deferred experience");
        unit->level = 1;
        unit->exp = 80;
        unit->skillPoints = 0;
        require(ctx.claimPendingRewards() == 2 && unit->level == 2 && unit->exp == 11 &&
                    unit->skillPoints == 1 && ctx.claimPendingRewards() == 0,
                "pending experience was lost or applied more than once");
        unit->level = 40;
        unit->exp = std::numeric_limits<int>::max();
        unit->skillPoints = 0;
        require(!ctx.grantExperience(id, 1) && unit->exp == std::numeric_limits<int>::max(),
                "experience overflow was not deferred");
        unit->skills.setClass(unit->baseClass, PromotionClass::Templar);
        require(ctx.claimPendingRewards() == 1 && unit->level == 50 && unit->exp == 2147439148 &&
                    unit->skillPoints == 10 && ctx.claimPendingRewards() == 0,
                "promotion did not free capacity for deferred experience");
        ctx.resetForNewGame();
    }

    void testInterruptedSavePreservesFile()
    {
        namespace fs = std::filesystem;
        const auto directory = fs::temp_directory_path() /
                               ("trpg-save-atomic-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        require(fs::create_directory(directory), "could not create isolated atomic save directory");
        const auto path = directory / "user.dat";
        {
            std::ofstream original(path, std::ios::binary);
            original << "old-save";
        }
        const bool ok = writeAtomically(path, "new-save",
                                         [](const fs::path &output, const std::string &)
                                         {
                                             std::ofstream partial(output, std::ios::binary | std::ios::trunc);
                                             partial << "partial";
                                             return false;
                                         });
        const bool incompleteOk = writeAtomically(path, "new-save",
                                                   [](const fs::path &output, const std::string &)
                                                   {
                                                       std::ofstream partial(output, std::ios::binary | std::ios::trunc);
                                                       partial << "partial";
                                                       return true;
                                                   });
        std::ifstream saved(path, std::ios::binary);
        const std::string contents((std::istreambuf_iterator<char>(saved)), std::istreambuf_iterator<char>());
        saved.close();
        fs::remove(path);
        fs::remove(directory);
        require(!ok && !incompleteOk && contents == "old-save",
                "interrupted or incomplete save damaged the previous file");
    }

    void testCorruptSaveIsNotOverwritten()
    {
        namespace fs = std::filesystem;
        const auto oldDirectory = fs::current_path();
        const auto directory = fs::temp_directory_path() /
                               ("trpg-save-corrupt-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        require(fs::create_directory(directory), "could not create isolated corrupt save directory");
        fs::current_path(directory);
        {
            std::ofstream file("user.dat", std::ios::binary);
            file << "corrupt-save";
        }
        SaveManager &saves = SaveManager::instance();
        saves.loadIndex();
        const bool ok = saves.saveCampaign(RosterSystem{}, PartySystem{}, Inventory{}, 4, 100, false, false);
        std::ifstream file("user.dat", std::ios::binary);
        const std::string contents((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        file.close();
        fs::current_path(oldDirectory);
#if defined(_DEBUG)
        if (std::FILE *log = engine_log::latestRunFile())
            std::fclose(log);
        fs::remove(directory / "latest_debug_run.txt");
#endif
        fs::remove(directory / "user.dat");
        fs::remove(directory);
        require(!ok && contents == "corrupt-save", "corrupt save was overwritten");
    }

    void testCampaignRewardSaveLoad()
    {
        namespace fs = std::filesystem;
        const auto oldDirectory = fs::current_path();
        const auto directory = fs::temp_directory_path() /
                               ("trpg-campaign-loop-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        require(fs::create_directory(directory), "could not create isolated campaign directory");
        fs::create_directories(directory / "assets" / "quests");
        fs::create_directories(directory / "assets" / "units");
        fs::copy_file(oldDirectory / "assets" / "units" / "aria.json",
                      directory / "assets" / "units" / "aria.json");
        fs::copy_file(oldDirectory / "assets" / "units" / "soldier.json",
                      directory / "assets" / "units" / "soldier.json");
        const auto questFile = directory / "assets" / "quests" / "reward.json";
        {
            std::ofstream fixture(questFile);
            fixture << R"({"id":"reward_test","title":"Reward test","objective":{"type":"victory","nodeId":2},"reward":{"gold":80,"xp":20,"items":["starter_sword","starter_shield","unknown_item"]},"unlocks":[7]})";
        }
        const auto reachQuestFile = directory / "assets" / "quests" / "reach.json";
        {
            std::ofstream fixture(reachQuestFile);
            fixture << R"({"id":"reach_test","title":"Reach test","objective":{"type":"reach","nodeId":5},"reward":{"gold":10},"unlocks":[8]})";
        }
        const auto invalidQuestFile = directory / "assets" / "quests" / "invalid.json";
        {
            std::ofstream fixture(invalidQuestFile);
            fixture << R"({"id":"invalid_test","title":"Invalid test","objective":{"type":"reach","nodeId":6},"reward":{"gold":10,"xp":-1},"unlocks":[9]})";
        }
        const auto concurrentQuestFile = directory / "assets" / "quests" / "concurrent.json";
        {
            std::ofstream fixture(concurrentQuestFile);
            fixture << R"({"id":"concurrent_test","title":"Concurrent test","objective":{"type":"reach","nodeId":6},"reward":{"gold":20}})";
        }
        const auto invalidGoldQuestFile = directory / "assets" / "quests" / "invalid_gold.json";
        {
            std::ofstream fixture(invalidGoldQuestFile);
            fixture << R"({"id":"invalid_gold_test","title":"Invalid gold test","objective":{"type":"reach","nodeId":1},"reward":{"gold":-1,"xp":10},"unlocks":[10]})";
        }
        fs::current_path(directory);
        PartyContext &ctx = PartyContext::instance();
        ctx.ensureInitialized();
        const int firstId = ctx.roster().units().at(1).instanceId;
        const int secondId = ctx.roster().units().at(0).instanceId;
        RosterUnit *first = ctx.roster().findById(firstId);
        RosterUnit *second = ctx.roster().findById(secondId);
        first->skillPoints = 5;
        require(first->skills.learnOrUpgrade("slash", first->skillPoints) &&
                    first->skills.learnOrUpgrade("slash", first->skillPoints) &&
                    first->skills.equip("slash"), "could not prepare first saved build");
        first->skills.setClass(BaseClass::Soldier, PromotionClass::Knight);
        first->level = 41;
        second->skillPoints = 3;
        require(second->skills.learnOrUpgrade("heal", second->skillPoints) && second->skills.equip("heal"),
                "could not prepare second saved build");
        second->exp = 90;
        ctx.inventory() = Inventory(1);
        const ItemDefinition *sword = ctx.gearCatalog().findItem(1);
        require(sword && ctx.inventory().add(*sword, 1), "could not fill campaign inventory");
        const int beforeGold = ctx.gold();
        std::string invalidRewardError;
        require(ctx.completeQuestsForNode(6, false, &invalidRewardError).empty() && !invalidRewardError.empty() &&
                    !ctx.questLog().isCompleted("invalid_test") && !ctx.questLog().isCompleted("concurrent_test") &&
                    !ctx.questLog().isNodeUnlocked(9) &&
                    ctx.gold() == beforeGold,
                "invalid quest XP partially completed a quest");
        require(ctx.completeQuestsForNode(1, false, &invalidRewardError).empty() && !invalidRewardError.empty() &&
                    !ctx.questLog().isCompleted("invalid_gold_test") && !ctx.questLog().isNodeUnlocked(10) &&
                    ctx.gold() == beforeGold,
                "invalid quest gold partially completed a quest");
        require(!ctx.questLog().isNodeUnlocked(7), "quest gate started unlocked");
        require(ctx.completeQuestsForNode(2, false).empty(), "defeat completed victory quest");
        ctx.setGold(std::numeric_limits<int>::max() - 79);
        std::string questError;
        require(ctx.completeQuestsForNode(2, true, &questError).empty() && !questError.empty() &&
                    !ctx.questLog().isCompleted("reward_test") &&
                    ctx.questLog().pendingRewards().empty() &&
                    second->level == 1 && second->exp == 90 && second->skillPoints == 2,
                "overflowing gold partially completed the quest");
        ctx.setGold(beforeGold);
        second->skillPoints = std::numeric_limits<int>::max();
        require(ctx.completeQuestsForNode(2, true, &questError).empty() && !questError.empty() &&
                    !ctx.questLog().isCompleted("reward_test") &&
                    ctx.gold() == beforeGold && ctx.questLog().pendingRewards().empty() &&
                    second->level == 1 && second->exp == 90,
                "overflowing skill points partially completed the quest");
        second->skillPoints = 2;
        first->level = 50;
        first->exp = std::numeric_limits<int>::max() - 19;
        require(ctx.completeQuestsForNode(2, true, &questError).empty() && !questError.empty() &&
                    !ctx.questLog().isCompleted("reward_test") &&
                    ctx.gold() == beforeGold && ctx.questLog().pendingRewards().empty() &&
                    first->level == 50 && first->exp == std::numeric_limits<int>::max() - 19 &&
                    second->level == 1 && second->exp == 90 && second->skillPoints == 2,
                "overflowing XP partially completed the quest");
        first->level = 41;
        first->exp = 0;
        require(ctx.completeQuestsForNode(2, true, &questError).size() == 1 && questError.empty(),
                "victory did not complete quest");
        require(ctx.questLog().isNodeUnlocked(7), "quest gate did not unlock");
        require(ctx.gold() == beforeGold + 80 && second->level == 2 &&
                    second->exp == 10 && second->skillPoints == 3,
                "quest XP failed to level the unit and grant its skill point");
        require(ctx.completeQuestsForNode(2, true).empty() && ctx.gold() == beforeGold + 80,
                "repeated victory awarded quest twice");
        require(ctx.questLog().pendingRewards().size() == 3, "quest rewards were lost");
        SaveManager &saves = SaveManager::instance();
        require(saves.saveCampaign(ctx.roster(), ctx.party(), ctx.inventory(), 2, ctx.gold(),
                                   false, false, ctx.questLog().toJson()),
                "campaign loop save failed");
        std::vector<unsigned char> bytes;
        require(readWholeFile("user.dat", bytes), "could not read campaign save");
        const auto saved = nlohmann::json::parse(deobfuscate(bytes));
        CampaignSave campaign;
        require(campaignFromJson(saved.at("entries").at(0).at("data"), campaign),
                "could not parse campaign save");
        ctx.resetForNewGame();
        require(ctx.applyCampaign(campaign), "could not restore campaign");
        require(ctx.questLog().isCompleted("reward_test") && ctx.questLog().isNodeUnlocked(7) &&
                    ctx.questLog().pendingRewards().size() == 3 && ctx.gold() == beforeGold + 80,
                "campaign state was not preserved");
        first = ctx.roster().findById(firstId);
        second = ctx.roster().findById(secondId);
        require(first && second && first->skillPoints == 3 && first->skills.levelOf("slash") == 2 &&
                    first->skills.isEquipped("slash") && first->skills.getPromotion() == PromotionClass::Knight &&
                    first->level == 41 && second->level == 2 && second->exp == 10 && second->skillPoints == 3 &&
                    second->skills.levelOf("heal") == 1 && second->skills.isEquipped("heal"),
                "distinct saved builds changed during campaign reload");
        BattleSession battle;
        battle.init({UnitSpawn{.unitFilePath = first->templatePath, .startPos = Vec2i{0, 0},
                               .rosterInstanceId = firstId},
                     UnitSpawn{.unitFilePath = second->templatePath, .startPos = Vec2i{1, 0},
                               .rosterInstanceId = secondId}});
        const auto &battleUnits = battle.getUnits();
        require(battleUnits.size() == 2 && battleUnits[0].getSkillProgression().levelOf("slash") == 2 &&
                    std::count(battleUnits[0].getSkillIds().begin(), battleUnits[0].getSkillIds().end(), "slash") == 1 &&
                    battleUnits[0].getPromotion() == PromotionClass::Knight &&
                    battleUnits[0].getLevel() == 41 && battleUnits[0].getSkillPoints() == 3 &&
                    battleUnits[0].getMaxHp() == 110 &&
                    battleUnits[1].getSkillProgression().levelOf("heal") == 1 &&
                    std::count(battleUnits[1].getSkillIds().begin(), battleUnits[1].getSkillIds().end(), "heal") == 1,
                "reloaded builds did not reach their battle units");
        const SkillData slash = SkillLoader::load((oldDirectory / "assets" / "skills" / "slash.json").string());
        const HitContext slashContext = CombatSystem::hitContextFor(slash, battleUnits[0], battleUnits[1]);
        require(slashContext.basePower == 8,
                "reloaded level-two skill did not reach the combat power calculation");
        require(!ctx.questLog().isNodeUnlocked(8), "reach quest gate started unlocked");
        require(ctx.completeQuestsForNode(5, false).size() == 1 && ctx.gold() == beforeGold + 90 &&
                    ctx.questLog().isCompleted("reach_test") && ctx.questLog().isNodeUnlocked(8),
                "reaching a node failed to award its quest and unlock the next node");
        require(ctx.completeQuestsForNode(5, false).empty() && ctx.gold() == beforeGold + 90,
                "repeated node arrival awarded a reach quest twice");
        require(saves.saveCampaign(ctx.roster(), ctx.party(), ctx.inventory(), 5, ctx.gold(),
                                   false, false, ctx.questLog().toJson()),
                "could not save completed reach quest");
        CampaignSave reachSave;
        require(saves.loadLatestCampaign(reachSave), "could not reload completed reach quest");
        ctx.resetForNewGame();
        require(ctx.applyCampaign(reachSave) && ctx.questLog().isCompleted("reach_test") &&
                    ctx.questLog().isNodeUnlocked(8) && ctx.gold() == beforeGold + 90 &&
                    ctx.completeQuestsForNode(5, false).empty(),
                "completed reach quest did not survive reload exactly once");
        require(ctx.inventory().remove(1, 1) && ctx.claimPendingRewards() == 1 &&
                    ctx.inventory().quantity(1) == 1, "first pending reward was not delivered");
        require(ctx.inventory().remove(1, 1) && ctx.claimPendingRewards() == 1 &&
                    ctx.inventory().quantity(2) == 1, "second pending reward was not delivered");
        require(ctx.questLog().pendingRewards() == std::vector<std::string>{"unknown_item"} &&
                    ctx.claimPendingRewards() == 0,
                "unknown reward was lost or duplicated");
        ctx.resetForNewGame();
        const int queuedId = ctx.party().memberIds().front();
        RosterUnit *queued = ctx.roster().findById(queuedId);
        require(queued != nullptr, "missing unit for ordered quest experience");
        queued->level = 1;
        queued->exp = 0;
        queued->skillPoints = std::numeric_limits<int>::max();
        require(!ctx.grantExperience(queuedId, 100), "overflowing battle experience was not queued");
        std::string orderedError;
        require(ctx.completeQuestsForNode(2, true, &orderedError).size() == 1 && orderedError.empty() &&
                    queued->level == 1 && queued->exp == 0 &&
                    ctx.questLog().pendingXp().size() == 2 &&
                    ctx.questLog().pendingXp()[0].amount == 100 &&
                    ctx.questLog().pendingXp()[1].amount == 20,
                "quest experience bypassed earlier deferred battle experience");
        require(saves.saveCampaign(ctx.roster(), ctx.party(), ctx.inventory(), 2, ctx.gold(),
                                   false, false, ctx.questLog().toJson()),
                "could not save ordered experience");
        CampaignSave orderedSave;
        require(saves.loadLatestCampaign(orderedSave), "could not reload ordered experience");
        ctx.resetForNewGame();
        require(ctx.applyCampaign(orderedSave), "could not restore ordered experience");
        queued = ctx.roster().findById(queuedId);
        require(queued && ctx.questLog().pendingXp().size() == 2 &&
                    ctx.questLog().pendingXp()[0].amount == 100 && ctx.questLog().pendingXp()[1].amount == 20,
                "ordered experience did not survive campaign reload");
        queued->skillPoints = 0;
        require(ctx.claimPendingRewards() == 2 && queued->level == 2 && queued->exp == 20 &&
                    queued->skillPoints == 1 && ctx.questLog().pendingXp().empty(),
                "ordered experience batches did not claim exactly once");
        fs::current_path(oldDirectory);
#if defined(_DEBUG)
        if (std::FILE *log = engine_log::latestRunFile())
            std::fclose(log);
        fs::remove(directory / "latest_debug_run.txt");
#endif
        fs::remove(directory / "user.dat");
        fs::remove(questFile);
        fs::remove(reachQuestFile);
        fs::remove(invalidQuestFile);
        fs::remove(invalidGoldQuestFile);
        fs::remove(concurrentQuestFile);
        fs::remove(directory / "assets" / "units" / "aria.json");
        fs::remove(directory / "assets" / "units" / "soldier.json");
        fs::remove(directory / "assets" / "units");
        fs::remove(directory / "assets" / "quests");
        fs::remove(directory / "assets");
        fs::remove(directory);
    }

    void testSkillPointTransactions()
    {
        SkillProgression skills(BaseClass::Scout, PromotionClass::None);
        int points = 4;
        require(skills.learnOrUpgrade("slash", points) && points == 3,
                "learning a skill spent the wrong number of points");
        require(skills.learnOrUpgrade("slash", points) && points == 2,
                "upgrading a skill spent the wrong number of points");
        require(skills.learnOrUpgrade("slash", points) && points == 0 &&
                    skills.levelOf("slash") == 3,
                "maximum skill level did not consume its full point cost");
        require(!skills.learnOrUpgrade("slash", points) && points == 0 &&
                    skills.levelOf("slash") == 3,
                "upgrading a maxed skill changed progression");
        require(!skills.learnOrUpgrade("fireball", points) && points == 0 &&
                    !skills.isLearned("fireball"),
                "an unaffordable skill changed progression");
    }

    void testSkillLevelDescriptionsMatchCombatPower()
    {
        const SkillData slash = SkillLoader::load("assets/skills/slash.json");
        require(skill_effects::describeLevelProgression(slash, 0, 3) == "Next: Lv 1 power 5",
                "unlearned skill did not show its first-level power");
        require(skill_effects::describeLevelProgression(slash, 2, 3) ==
                    "Current: Lv 2 power 8 | Next: Lv 3 power 11",
                "skill description did not show current and next combat power");
        require(skill_effects::describeLevelProgression(slash, 3, 3) ==
                    "Current: Lv 3 power 11 | Max level",
                "maxed skill description offered an unavailable upgrade");
        const SkillData valor = SkillLoader::load("assets/skills/valor.json");
        require(skill_effects::describeLevelProgression(valor, 1, 1) == "Current: Lv 1 | Max level",
                "non-scaling buff description implied a power upgrade");
    }

    void testSkillEquipmentLimit()
    {
        SkillProgression skills(BaseClass::Scout, PromotionClass::None);
        int points = 6;
        for (const char *id : {"slash", "fireball", "valor", "sunder", "venom_strike", "thunder_jolt"})
            require(skills.learnOrUpgrade(id, points), "failed to learn a skill for the equip test");
        for (const char *id : {"slash", "fireball", "valor", "sunder", "venom_strike"})
            require(skills.equip(id), "failed to equip a learned skill");
        require(!skills.equip("thunder_jolt") && !skills.isEquipped("thunder_jolt"),
                "equipping beyond the active skill limit succeeded");
        require(skills.unequip("fireball") && skills.equip("thunder_jolt"),
                "freeing an active slot did not allow another skill");
        require(skills.isLearned("fireball") && !skills.isEquipped("fireball"),
                "unequipping a skill removed permanent learning");
    }

    void testShippedUnitSkillReferences()
    {
        const auto skills = SkillLoader::loadAll("assets/skills");
        const auto units = UnitLoader::loadAll("assets/units");
        require(!skills.empty() && !units.empty(), "shipped unit or skill catalog was empty");
        std::unordered_set<std::string> ids;
        for (const auto &skill : skills)
            ids.insert(skill.id);
        for (const auto &unit : units)
            for (const auto &skillId : unit.skillIds)
                require(ids.count(skillId) != 0,
                        ("unit '" + unit.name + "' references missing skill '" + skillId + "'").c_str());
    }

    void testWorldPathUsesCheapestRoute()
    {
        world::WorldGraph graph;
        for (int id = 0; id < 5; ++id)
            graph.addNode(id, Vec2f{});
        graph.addUndirectedEdge(0, 1, 10);
        graph.addUndirectedEdge(0, 2, 1);
        graph.addUndirectedEdge(2, 1, 1);
        graph.addUndirectedEdge(1, 3, 1);
        graph.addUndirectedEdge(2, 3, 20);
        require(world::shortestPath(graph, 0, 3) == std::vector<int>{0, 2, 1, 3},
                "world route did not use the least-cost path");
        require(world::shortestPath(graph, 0, 4).empty(),
                "world route reached a disconnected node");
    }

    void testCamera()
    {
        Camera camera;
        const Vec2f view{640.f, 360.f};
        camera.setTileSize(64, 32);
        camera.setMapSize(100, 100);
        camera.setViewportSize(view);
        camera.setMapBoundsMargin(Vec2f{0.f, 0.f});
        BattleCameraController controller;
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{50, 50};
        controller.frameCursor(camera, view, ctx);
        Vec2f screen = camera.tileToScreen(ctx.cursorTile);
        require(std::abs(screen.x - 320.f) < 1.f && std::abs(screen.y - 180.f) < 1.f,
                "turn-start cursor framing incorrect");
        ctx.cursorTile = Vec2i{54, 50};
        ctx.centerCursor = true;
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        screen = camera.tileToScreen(ctx.cursorTile);
        require(std::abs(screen.x - 320.f) < 1.f && std::abs(screen.y - 180.f) < 1.f,
                "target cursor framing incorrect");
        ctx.centerCursor = false;
        ctx.casterTile = Vec2i{50, 50};
        ctx.focusTile = Vec2i{54, 50};
        ctx.frameActionMidpoint = true;
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        const Vec2f actor = camera.tileToScreen(ctx.casterTile);
        const Vec2f target = camera.tileToScreen(ctx.focusTile);
        require(std::abs((actor.x + target.x) * 0.5f - 320.f) < 1.f &&
                    std::abs((actor.y + target.y) * 0.5f - 180.f) < 1.f,
                "action midpoint framing incorrect");
    }

    void testTargetSelectionPan()
    {
        Camera camera;
        const Vec2f view{640.f, 360.f};
        camera.setTileSize(64, 32);
        camera.setMapSize(100, 100);
        camera.setViewportSize(view);
        camera.setMapBoundsMargin(Vec2f{0.f, 0.f});
        BattleCameraController controller;
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{50, 50};
        controller.frameCursor(camera, view, ctx);
        const float initial = camera.getOffset().x;
        ctx.centerCursor = true;
        ctx.centerOnIso = Vec2f{192.f, 1696.f};
        controller.update(0.05f, camera, view, ctx);
        const float first = camera.getOffset().x;
        controller.update(0.05f, camera, view, ctx);
        const float second = camera.getOffset().x;
        require(first > initial && second - first > first - initial,
                "target pan did not accelerate from its starting point");
        controller.update(0.05f, camera, view, ctx);
        const float third = camera.getOffset().x;
        controller.update(0.05f, camera, view, ctx);
        const float fourth = camera.getOffset().x;
        controller.update(0.05f, camera, view, ctx);
        const float fifth = camera.getOffset().x;
        require(fifth - fourth < fourth - third,
                "target pan did not decelerate as it approached");
        controller.update(0.05f, camera, view, ctx);
        require(std::abs(camera.getOffset().x - (192.f - view.x * 0.5f)) < 1.f,
                "target pan did not settle promptly");

        ctx.centerOnIso = Vec2f{384.f, 1696.f};
        for (int i = 0; i < 2; ++i)
            controller.update(0.05f, camera, view, ctx);
        const Vec2f beforeRedirect = camera.getOffset();
        ctx.centerOnIso = Vec2f{-192.f, 1696.f};
        controller.update(0.f, camera, view, ctx);
        require(std::abs(camera.getOffset().x - beforeRedirect.x) < 0.01f,
                "changing targets snapped the camera");
        for (int i = 0; i < 6; ++i)
            controller.update(0.05f, camera, view, ctx);
        require(std::abs(camera.getOffset().x - (-192.f - view.x * 0.5f)) < 1.f,
                "redirected target pan did not reach the new target");
    }

    void testSmallMapCamera()
    {
        Camera camera;
        const Vec2f view{640.f, 360.f};
        camera.setTileSize(64, 32);
        camera.setMapSize(5, 5);
        camera.setMapBoundsTopExtra(80.f);
        camera.setViewportSize(view);
        camera.setMapBoundsMargin(Vec2f{48.f, 112.f});
        camera.clampToBounds(Camera::SmallMapFit::Frame);
        const Vec2f initial = camera.getOffset();

        BattleCameraController controller;
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{4, 4};
        ctx.centerOnIso = Vec2f{0.f, 128.f};
        for (int i = 0; i < 120; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        require(std::abs(camera.getOffset().x - initial.x) < 0.01f &&
                    std::abs(camera.getOffset().y - initial.y) < 0.01f,
                "fitting map moved while focusing a target");
        require(controller.isCenteredOn(camera, view, *ctx.centerOnIso),
                "fitting map cannot finish target playback");

        ctx.centerOnIso.reset();
        ctx.followMovement = true;
        ctx.followTile = Vec2f{4.f, 4.f};
        controller.update(1.f / 60.f, camera, view, ctx);
        require(std::abs(camera.getOffset().x - initial.x) < 0.01f &&
                    std::abs(camera.getOffset().y - initial.y) < 0.01f,
                "fitting map moved while following a unit");
    }

    void testCameraWithOneFittingAxis()
    {
        Camera camera;
        const Vec2f view{640.f, 600.f};
        camera.setTileSize(64, 32);
        camera.setMapSize(20, 5);
        camera.setMapBoundsTopExtra(80.f);
        camera.setViewportSize(view);
        camera.setMapBoundsMargin(Vec2f{48.f, 112.f});
        camera.clampToBounds(Camera::SmallMapFit::Frame);
        const Vec2f initial = camera.getOffset();

        BattleCameraController controller;
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{10, 2};
        ctx.centerOnIso = Vec2f{400.f, 300.f};
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        require(std::abs(camera.getOffset().x - initial.x) > 10.f,
                "overflowing axis did not focus");
        require(std::abs(camera.getOffset().y - initial.y) < 0.01f,
                "fitting axis moved during target focus");
        require(controller.isCenteredOn(camera, view, *ctx.centerOnIso),
                "fitting axis blocked target playback");
    }

    void testTurnFocusAfterViewportExpansion()
    {
        Camera camera;
        camera.setTileSize(64, 32);
        camera.setMapSize(5, 5);
        camera.setViewportSize(Vec2f{400.f, 360.f});
        camera.setMapBoundsMargin(Vec2f{0.f, 0.f});
        camera.clampToBounds(Camera::SmallMapFit::Frame);
        camera.setViewportSize(Vec2f{640.f, 360.f});
        const Vec2f start = camera.getOffset();
        Camera framed = camera;
        framed.clampToBounds(Camera::SmallMapFit::Frame);
        BattleCameraController controller;
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{2, 2};
        controller.startTurnFocus(ctx.cursorTile, 0, false);
        controller.update(1.f / 60.f, camera, camera.getViewportSize(), ctx);
        require(camera.getOffset().x < start.x &&
                    camera.getOffset().x > framed.getOffset().x,
                "turn focus snapped instead of easing onto a newly fitting axis");
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, camera.getViewportSize(), ctx);
        require(std::abs(camera.getOffset().x - framed.getOffset().x) < 0.01f,
                "turn focus failed to frame the newly fitting map");
    }

    void testBattleIntroTimingAndCamera()
    {
        Camera camera;
        const Vec2f view{640.f, 360.f};
        camera.setTileSize(64, 32);
        camera.setMapSize(100, 100);
        camera.setViewportSize(view);
        camera.setMapBoundsMargin(Vec2f{0.f, 0.f});
        camera.setOffset(Vec2f{-600.f, 1000.f});
        const Vec2f start = camera.getOffset();
        BattleCameraController controller;
        controller.startBattleIntro(camera, view, Vec2f{64.f, 32.f}, Vec2i{50, 50}, 0);
        require(controller.isBattleIntroActive() && !controller.isBattleIntroBannerVisible(),
                "battle intro did not begin with a quiet pause");
        controller.updateBattleIntro(0.19f, camera);
        require(camera.getOffset() == start && !controller.isBattleIntroBannerVisible(),
                "battle intro moved or showed its banner before the opening pause");
        controller.updateBattleIntro(0.02f, camera);
        require(controller.isBattleIntroBannerVisible(),
                "battle intro banner did not appear when the pan began");
        controller.updateBattleIntro(0.991f, camera);
        const Vec2f screen = camera.tileToScreen(Vec2i{50, 50});
        require(std::abs(screen.x - 320.f) < 0.01f && std::abs(screen.y - 180.f) < 0.01f,
                "battle intro pan did not reach the first unit before the banner ended");
        require(controller.isBattleIntroActive() && !controller.isBattleIntroBannerVisible(),
                "battle intro did not remain locked for the final pause");
        const Vec2f settled = camera.getOffset();
        controller.updateBattleIntro(0.19f, camera);
        require(controller.isBattleIntroActive() && camera.getOffset() == settled,
                "battle intro moved or ended before the final pause finished");
        controller.updateBattleIntro(0.02f, camera);
        require(!controller.isBattleIntroActive() && camera.getOffset() == settled,
                "battle intro did not finish at the settled camera position");
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{50, 50};
        controller.startTurnFocus(ctx.cursorTile, 0);
        controller.update(1.f / 60.f, camera, view, ctx);
        require(camera.getOffset() == settled,
                "first turn changed the settled battle intro framing");
    }

    void testBattleIntroViewportChange()
    {
        Camera camera;
        camera.setTileSize(64, 32);
        camera.setMapSize(100, 100);
        camera.setViewportSize(Vec2f{640.f, 360.f});
        camera.setOffset(Vec2f{-600.f, 1000.f});
        BattleCameraController controller;
        controller.startBattleIntro(camera, camera.getViewportSize(),
                                    Vec2f{64.f, 32.f}, Vec2i{50, 50}, 0);
        controller.updateBattleIntro(0.7f, camera);
        const Vec2f beforeResize = camera.getOffset();
        camera.setViewportSize(Vec2f{800.f, 450.f});
        controller.updateBattleIntro(0.f, camera);
        require(camera.getOffset() == beforeResize,
                "resizing during the battle intro snapped the camera");
        controller.updateBattleIntro(0.51f, camera);
        const Vec2f screen = camera.tileToScreen(Vec2i{50, 50});
        require(std::abs(screen.x - 400.f) < 0.01f && std::abs(screen.y - 225.f) < 0.01f,
                "battle intro kept a stale target after the viewport changed");
        camera.setViewportSize(Vec2f{900.f, 500.f});
        controller.updateBattleIntro(0.f, camera);
        const Vec2f resizedScreen = camera.tileToScreen(Vec2i{50, 50});
        require(std::abs(resizedScreen.x - 450.f) < 0.01f && std::abs(resizedScreen.y - 250.f) < 0.01f,
                "resizing during the settled pause left a stale intro target");
        const Vec2f settled = camera.getOffset();
        controller.updateBattleIntro(0.2f, camera);
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{50, 50};
        controller.startTurnFocus(ctx.cursorTile, 0);
        controller.update(1.f / 60.f, camera, camera.getViewportSize(), ctx);
        require(camera.getOffset() == settled,
                "resizing during the intro caused a first-turn camera correction");
    }

    void testDeploymentLayoutHandoff()
    {
        for (const Vec2i output : {Vec2i{1280, 720}, Vec2i{1600, 900}, Vec2i{1920, 1080}})
        {
            const BattleLayout framed = computeBattleLayout(output.x, output.y, BattleLayoutMode::Framed);
            const BattleLayout full = computeBattleLayout(output.x, output.y, BattleLayoutMode::Fullscreen);
            Camera oldCamera;
            oldCamera.setTileSize(64, 32);
            oldCamera.setViewportSize(Vec2f{static_cast<float>(framed.playRect.w), static_cast<float>(output.y)});
            oldCamera.setRenderScale(static_cast<float>(framed.artScale));
            oldCamera.setZoom(framed.worldScale / framed.artScale);
            oldCamera.setOffset(Vec2f{-100.f, 230.f});
            Camera camera = oldCamera;
            camera.setViewportSize(Vec2f{static_cast<float>(output.x), static_cast<float>(output.y)});
            preserveBattleLayoutView(camera, oldCamera, framed, full);
            for (const Vec2i tile : {Vec2i{8, 9}, Vec2i{13, 2}})
            {
                const Vec2f oldPos = oldCamera.tileToScreen(tile);
                const Vec2f newPos = camera.tileToScreen(tile);
                require(std::abs(oldPos.x + framed.playRect.x - newPos.x) < 0.01f &&
                            std::abs(oldPos.y - newPos.y) < 0.01f,
                        "deployment-to-combat layout changed the on-screen map position");
            }
        }
    }

    void testCursorDeadZone()
    {
        Camera camera;
        const Vec2f view{640.f, 360.f};
        camera.setTileSize(64, 32);
        camera.setMapSize(100, 100);
        camera.setViewportSize(view);
        camera.setMapBoundsMargin(Vec2f{0.f, 0.f});
        BattleCameraController controller;
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{50, 50};
        controller.frameCursor(camera, view, ctx);
        const Vec2f initial = camera.getOffset();
        ctx.cursorTile = Vec2i{51, 51};
        for (int i = 0; i < 60; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        require(std::abs(camera.getOffset().x - initial.x) < 0.01f &&
                    std::abs(camera.getOffset().y - initial.y) < 0.01f,
                "cursor inside dead zone moved the camera");
    }

    void testTurnFocusAndTargetTracking()
    {
        Camera camera;
        const Vec2f view{640.f, 360.f};
        camera.setTileSize(64, 32);
        camera.setMapSize(100, 100);
        camera.setViewportSize(view);
        camera.setMapBoundsMargin(Vec2f{0.f, 0.f});
        BattleCameraController controller;
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{40, 40};
        controller.frameCursor(camera, view, ctx);
        ctx.cursorTile = Vec2i{50, 50};
        controller.startTurnFocus(ctx.cursorTile, 0);
        controller.update(1.f / 60.f, camera, view, ctx);
        float y = camera.tileToScreen(ctx.cursorTile).y;
        require(y > view.y * 0.5f + 1.f, "turn focus snapped rather than panned");
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        require(std::abs(camera.tileToScreen(ctx.cursorTile).y - view.y * 0.5f) < 1.f,
                "turn focus did not settle");

        controller.startTurnFocus(Vec2i{70, 70}, 0);
        ctx.cursorTile = Vec2i{50, 50};
        const Vec2f interrupted = camera.getOffset();
        controller.update(1.f / 60.f, camera, view, ctx);
        require(std::abs(camera.getOffset().y - interrupted.y) < 1.f,
                "turn pan ignored changed cursor");

        controller.startTurnFocus(Vec2i{60, 60}, 0, false);
        controller.update(1.f / 60.f, camera, view, ctx);
        require(camera.getOffset().y > interrupted.y + 1.f,
                "enemy turn pan was interrupted by the player cursor");
        ctx.cursorTile = Vec2i{50, 50};
        controller.startTurnFocus(ctx.cursorTile, 0);
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);

        ctx.centerOnIso = Vec2f{0.f, 1760.f};
        ctx.quickCenter = true;
        require(!controller.isCenteredOn(camera, view, *ctx.centerOnIso),
                "distant target incorrectly marked as centered");
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        const Vec2f screen = camera.tileToScreen(Vec2i{55, 55});
        require(std::abs(screen.x - view.x * 0.5f) < 1.f &&
                    std::abs(screen.y - view.y * 0.5f) < 1.f,
                "global focus was not centered");
        require(controller.isCenteredOn(camera, view, *ctx.centerOnIso),
                "centered target not ready for playback");
        ctx.centerOnIso = Vec2f{0.f, -10000.f};
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        require(controller.isCenteredOn(camera, view, *ctx.centerOnIso),
                "map bounds prevented playback readiness");
    }

    void testMovementCameraFollow()
    {
        Camera camera;
        const Vec2f view{640.f, 360.f};
        camera.setTileSize(64, 32);
        camera.setMapSize(100, 100);
        camera.setViewportSize(view);
        camera.setMapBoundsMargin(Vec2f{0.f, 0.f});
        BattleCameraController controller;
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{50, 50};
        controller.frameCursor(camera, view, ctx);
        controller.startTurnFocus(Vec2i{70, 70}, 0, false);
        ctx.followMovement = true;
        ctx.followTile = Vec2f{50.f, 50.f};
        controller.update(1.f / 60.f, camera, view, ctx);

        for (int i = 1; i <= 30; ++i)
        {
            ctx.followTile = Vec2f{50.f + static_cast<float>(i) * 0.1f, 50.f};
            ctx.followHeight = static_cast<float>(i) * 0.05f;
            controller.update(1.f / 60.f, camera, view, ctx);
            Vec2f screen = camera.tileToScreen(ctx.followTile);
            screen.y -= ctx.followHeight * 16.f * camera.getZoom() * camera.getRenderScale();
            require(std::abs(screen.x - view.x * 0.5f) < 1.f &&
                        std::abs(screen.y - view.y * 0.5f) < 1.f,
                    "camera did not follow moving unit on both axes");
        }

        ctx.followMovement = false;
        controller.update(1.f / 60.f, camera, view, ctx);
        ctx.followMovement = true;
        ctx.followTile = Vec2f{70.f, 70.f};
        ctx.followHeight = 0.f;
        controller.update(1.f / 60.f, camera, view, ctx);
        const Vec2f screen = camera.tileToScreen(ctx.followTile);
        require(std::abs(screen.y - view.y * 0.5f) > 10.f,
                "new movement snapped instead of easing to its subject");

        ctx.followTile = Vec2f{0.f, 0.f};
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        Camera clamped = camera;
        clamped.clampToBounds();
        require(std::abs(clamped.getOffset().x - camera.getOffset().x) < 0.01f &&
                    std::abs(clamped.getOffset().y - camera.getOffset().y) < 0.01f,
                "movement follow escaped map bounds");
    }

    void testAllEnemyTargets()
    {
        const SkillData skill = SkillLoader::load("assets/skills/debug_fire_all.json");
        require(skill.targetAllEnemies && skill.visualOnHit.id == "fire", "all-enemy skill was not loaded");
        UnitData data{};
        data.race = Race::Human;
        data.gender = Gender::Female;
        Unit caster(data, RaceData{}, GenderData{}, Vec2i{0, 0});
        Unit ally(data, RaceData{}, GenderData{}, Vec2i{1, 0});
        data.team = 1;
        Unit enemy(data, RaceData{}, GenderData{}, Vec2i{2, 0});
        Unit dead(data, RaceData{}, GenderData{}, Vec2i{3, 0});
        dead.kill();
        data.team = 2;
        Unit enemy2(data, RaceData{}, GenderData{}, Vec2i{9, 9});
        Grid grid(10, 10);
        TileMapData mapData;
        mapData.width = 10;
        mapData.height = 10;
        mapData.tileWidth = 64;
        mapData.tileHeight = 32;
        mapData.layers.emplace_back();
        BattleMap map;
        require(map.buildFrom(mapData), "test map failed to build");
        map.at(9, 9).height = 8;
        PendingAttackController pending;
        pending.begin(&caster, Vec2i{0, 0}, nullptr, &skill, RangeRule{}, grid, map,
                      {&caster, &ally, &enemy, &dead, &enemy2, nullptr});
        require(pending.targets().size() == 2 && pending.focusedTarget() == &enemy,
                "all-enemy target filtering failed");
        require(pending.tiles().count(enemy2.getPosition()) == 1, "distant enemy not highlighted");
        const auto center = pending.focusedTargetCenter(map, 64, 32);
        require(center && std::abs(center->x - 64.f) < 0.01f &&
                    std::abs(center->y - 32.f) < 0.01f,
                "camera focus did not use the selected enemy");
        pending.cycleFocus(1);
        require(pending.focusedTarget() == &enemy2, "enemy focus did not cycle");
        const auto nextCenter = pending.focusedTargetCenter(map, 64, 32);
        require(nextCenter && std::abs(nextCenter->x) < 0.01f &&
                    std::abs(nextCenter->y - 160.f) < 0.01f,
                "camera focus did not follow the elevated selected enemy");
        pending.cycleFocus(1);
        require(pending.focusedTarget() == &enemy, "enemy focus did not wrap");
        pending.begin(&caster, enemy2.getPosition(), &enemy2, &skill, RangeRule{}, grid, map,
                      {&caster, &enemy, &enemy2});
        require(pending.focusedTarget() == &enemy2, "selected enemy was not focused");
        pending.begin(&caster, Vec2i{0, 0}, nullptr, &skill, RangeRule{}, grid, map, {&caster, &ally, &dead});
        require(pending.empty(), "all-enemy cast accepted without living enemies");
        require(!pending.focusedTargetCenter(map, 64, 32), "empty targets have a center");

        const SkillData all = SkillLoader::load("tests/data/skill_all_units.json");
        require(all.targetAllUnits && !all.targetAllEnemies, "all-units skill was not loaded");
        pending.begin(&caster, Vec2i{0, 0}, nullptr, &all, RangeRule{}, grid, map,
                      {&caster, &ally, &enemy, &dead, &enemy2, nullptr});
        require(pending.targets().size() == 4 && pending.targets().front() == &caster &&
                    pending.tiles().count(enemy2.getPosition()) == 1,
                "all-units targeting missed caster, allies or distant elevated enemies");

        SkillData areaSkill;
        areaSkill.area = 2;
        RangeRule areaRule;
        areaRule.area = 2;
        pending.begin(&caster, Vec2i{1, 0}, nullptr, &areaSkill, areaRule, grid, map,
                      {&enemy, &ally});
        require(pending.targets().size() == 2, "area skill missed nearby units");
        pending.cycleFocus(1);
        const auto areaCenter = pending.focusedTargetCenter(map, 64, 32);
        require(areaCenter && std::abs(areaCenter->x - 32.f) < 0.01f &&
                    std::abs(areaCenter->y - 16.f) < 0.01f,
                "area skill camera did not follow selected target");
    }

    void testEnemySelectsLegalAuthoredOffensiveSkill()
    {
        Grid grid(5, 5);
        TileMapData mapData;
        mapData.width = 5;
        mapData.height = 5;
        mapData.tileWidth = 64;
        mapData.tileHeight = 32;
        mapData.layers.emplace_back();
        BattleMap map;
        require(map.buildFrom(mapData), "enemy skill map failed to build");
        UnitData enemyData;
        enemyData.team = 1;
        enemyData.maxMp = 8;
        enemyData.skillIds = {"thunder_jolt"};
        Unit enemy(enemyData, RaceData{}, GenderData{}, Vec2i{0, 0});
        UnitData targetData;
        targetData.team = 0;
        Unit target(targetData, RaceData{}, GenderData{}, Vec2i{2, 0});
        const auto basic = SkillData::makeBasicAttack();
        SkillData jolt = SkillLoader::load("assets/skills/thunder_jolt.json");
        std::unordered_map<std::string, SkillData> skills{{jolt.id, jolt}};
        std::vector<Unit *> units{&enemy, &target};
        const SkillData *selected = EnemyAI::chooseOffensiveSkill(enemy, &target, grid, map, units, skills, basic);
        require(selected && selected->id == "thunder_jolt", "enemy did not choose legal ranged skill");
        require(EnemyAI::chooseOffensiveSkill(enemy, nullptr, grid, map, units, skills, basic) == nullptr,
                "enemy selected a skill without a target");
        const auto plan = EnemyAI::planTurn(enemy, grid, map, units, &skills, &basic);
        require(plan.target == &target && !plan.wantsToMove,
                "enemy moved needlessly despite having a useful ranged skill");
        const auto defaultPlan = EnemyAI::planTurn(enemy, grid, map, units, &skills, nullptr);
        require(defaultPlan.target == &target && !defaultPlan.wantsToMove,
                "enemy ignored a useful ranged skill when using the default basic attack");
        SkillData alpha = jolt;
        SkillData omega = jolt;
        alpha.id = "alpha_jolt";
        omega.id = "omega_jolt";
        const std::unordered_map<std::string, SkillData> tiedSkills{{omega.id, omega}, {alpha.id, alpha}};
        UnitData tiedData = enemyData;
        tiedData.skillIds = {omega.id, alpha.id};
        Unit tiedEnemy(tiedData, RaceData{}, GenderData{}, Vec2i{0, 0});
        std::vector<Unit *> tiedUnits{&tiedEnemy, &target};
        const auto tiedPlan = EnemyAI::planTurn(tiedEnemy, grid, map, tiedUnits, &tiedSkills, &basic);
        tiedData.skillIds = {alpha.id, omega.id};
        Unit reorderedEnemy(tiedData, RaceData{}, GenderData{}, Vec2i{0, 0});
        tiedUnits[0] = &reorderedEnemy;
        const auto reorderedPlan = EnemyAI::planTurn(reorderedEnemy, grid, map, tiedUnits, &tiedSkills, &basic);
        require(tiedPlan.skillId == alpha.id && reorderedPlan.skillId == alpha.id &&
                    tiedPlan.target == &target && reorderedPlan.target == &target &&
                    tiedPlan.destination == reorderedPlan.destination,
                "equivalent enemy skill plan depended on authored skill order");
        Unit defeated(enemyData, RaceData{}, GenderData{}, Vec2i{0, 0});
        defeated.kill();
        std::vector<Unit *> defeatedUnits{&defeated, &target};
        const auto defeatedPlan = EnemyAI::planTurn(defeated, grid, map, defeatedUnits, &skills, &basic);
        require(!defeatedPlan.target && !defeatedPlan.wantsToMove,
                "dead enemy planned an action");
        UnitData strongData = enemyData;
        strongData.attack = 50;
        Unit strongEnemy(strongData, RaceData{}, GenderData{}, Vec2i{0, 0});
        Unit nearby(targetData, RaceData{}, GenderData{}, Vec2i{1, 0});
        Unit distant(targetData, RaceData{}, GenderData{}, Vec2i{3, 0});
        SkillData weakJolt = jolt;
        weakJolt.basePower = 1;
        std::unordered_map<std::string, SkillData> weakSkills{{weakJolt.id, weakJolt}};
        std::vector<Unit *> mixedTargets{&strongEnemy, &nearby, &distant};
        const auto basicPreferred = EnemyAI::planTurn(strongEnemy, grid, map, mixedTargets, &weakSkills, &basic);
        require(basicPreferred.target == &nearby && !basicPreferred.wantsToMove,
                "enemy preferred weak ranged skill over stronger immediate basic attack");
        enemy.setCurrentMp(0);
        require(EnemyAI::chooseOffensiveSkill(enemy, &target, grid, map, units, skills, basic) == nullptr,
                "enemy selected unaffordable skill");
        enemy.setCurrentMp(8);
        target.setPosition(Vec2i{4, 0});
        require(EnemyAI::chooseOffensiveSkill(enemy, &target, grid, map, units, skills, basic) == nullptr,
                "enemy selected out-of-range skill");
        target.setPosition(Vec2i{2, 0});
        target.kill();
        require(EnemyAI::chooseOffensiveSkill(enemy, &target, grid, map, units, skills, basic) == nullptr,
                "enemy selected skill for a dead target");
        Unit ally(enemyData, RaceData{}, GenderData{}, Vec2i{2, 0});
        require(EnemyAI::chooseOffensiveSkill(enemy, &ally, grid, map, units, skills, basic) == nullptr,
                "enemy selected offensive skill against an ally");
        Unit anotherTarget(targetData, RaceData{}, GenderData{}, Vec2i{2, 0});
        require(EnemyAI::chooseOffensiveSkill(enemy, &anotherTarget, grid, map, units, skills, basic) == nullptr,
                "enemy selected a target not present in the battle");
        anotherTarget.setPosition(Vec2i{1, 0});
        require(!EnemyAI::resolveAttack(enemy, &anotherTarget, grid, map, units, basic).attacked,
                "enemy attacked a target not present in the battle");
        anotherTarget.setPosition(Vec2i{2, 0});
        units.push_back(&anotherTarget);
        enemy.setCurrentMp(jolt.mpCost);
        require(EnemyAI::chooseOffensiveSkill(enemy, &anotherTarget, grid, map, units, skills, basic) != nullptr,
                "enemy could not use skill with exactly enough MP");
        enemy.setMajorAction(MajorAction::Attack);
        require(EnemyAI::chooseOffensiveSkill(enemy, &anotherTarget, grid, map, units, skills, basic) == nullptr,
                "enemy selected skill after using its action");

        enemyData.skillIds = {"debug_oneshot"};
        Unit koEnemy(enemyData, RaceData{}, GenderData{}, Vec2i{0, 0});
        SkillData ko = SkillLoader::load("assets/skills/debug_oneshot.json");
        skills.emplace(ko.id, ko);
        std::vector<Unit *> koUnits{&koEnemy, &anotherTarget};
        selected = EnemyAI::chooseOffensiveSkill(koEnemy, &anotherTarget, grid, map, koUnits, skills, basic);
        require(selected && selected->id == "debug_oneshot",
                "enemy failed to select a legal KO-only skill");

        enemyData.skillIds = {"sunder"};
        Unit debuffer(enemyData, RaceData{}, GenderData{}, Vec2i{0, 0});
        Unit debuffTarget(targetData, RaceData{}, GenderData{}, Vec2i{2, 0});
        SkillData sunder = SkillLoader::load("assets/skills/sunder.json");
        skills.emplace(sunder.id, sunder);
        std::vector<Unit *> debuffUnits{&debuffer, &debuffTarget};
        selected = EnemyAI::chooseOffensiveSkill(debuffer, &debuffTarget, grid, map, debuffUnits, skills, basic);
        require(selected && selected->id == "sunder",
                "enemy failed to select a useful pure debuff");
        debuffTarget.applyStatus(StatusType::ArmorDown, 3, 0);
        require(!EnemyAI::chooseOffensiveSkill(debuffer, &debuffTarget, grid, map, debuffUnits, skills, basic),
                "enemy selected a pure debuff that cannot improve the target's status");
        debuffTarget.removeStatus(StatusType::ArmorDown);
        debuffer.setCurrentMp(0);
        require(!EnemyAI::chooseOffensiveSkill(debuffer, &debuffTarget, grid, map, debuffUnits, skills, basic),
                "enemy selected an unaffordable debuff");
        debuffer.setCurrentMp(8);
        sunder.targetAllEnemies = true;
        skills[sunder.id] = sunder;
        debuffTarget.setPosition(Vec2i{4, 4});
        selected = EnemyAI::chooseOffensiveSkill(debuffer, &debuffTarget, grid, map, debuffUnits, skills, basic);
        require(selected && selected->id == "sunder",
                "enemy did not use a useful global debuff");
        debuffTarget.applyStatus(StatusType::ArmorDown, 3, 0);
        require(!EnemyAI::chooseOffensiveSkill(debuffer, &debuffTarget, grid, map, debuffUnits, skills, basic),
                "enemy selected a no-op global debuff");
        debuffTarget.removeStatus(StatusType::ArmorDown);
        debuffTarget.setPosition(Vec2i{2, 0});
        sunder.targetAllEnemies = false;
        sunder.area = 1;
        skills[sunder.id] = sunder;
        Unit debuffAlly(enemyData, RaceData{}, GenderData{}, Vec2i{2, 1});
        debuffUnits.push_back(&debuffAlly);
        require(!EnemyAI::chooseOffensiveSkill(debuffer, &debuffTarget, grid, map, debuffUnits, skills, basic),
                "enemy selected an area debuff with equal friendly-fire cost");
        debuffer.exhaustMovement();
        const auto areaPlan = EnemyAI::planTurn(debuffer, grid, map, debuffUnits, &skills, &basic);
        require(areaPlan.castCenter && *areaPlan.castCenter != debuffTarget.getPosition() &&
                    *areaPlan.castCenter != debuffAlly.getPosition(),
                "enemy failed to find a safe area debuff center");

        sunder.area = 0;
        sunder.effectTypes.push_back(SkillEffectType::Heal);
        sunder.basePower = 5;
        skills[sunder.id] = sunder;
        debuffTarget.setCurrentHp(1);
        require(!EnemyAI::chooseOffensiveSkill(debuffer, &debuffTarget, grid, map, debuffUnits, skills, basic),
                "enemy ignored healing an opposing target");
        sunder.healRecipient = HealRecipient::Caster;
        skills[sunder.id] = sunder;
        debuffer.setCurrentHp(1);
        require(EnemyAI::chooseOffensiveSkill(debuffer, &debuffTarget, grid, map, debuffUnits, skills, basic),
                "enemy ignored useful caster healing");
    }

    void testEnemyTargetTieDoesNotDependOnUnitOrder()
    {
        UnitData enemyData{};
        enemyData.team = 1;
        Unit enemy(enemyData, RaceData{}, GenderData{}, Vec2i{2, 2});
        UnitData playerData{};
        Unit left(playerData, RaceData{}, GenderData{}, Vec2i{1, 2});
        Unit right(playerData, RaceData{}, GenderData{}, Vec2i{3, 2});
        std::vector<Unit *> first{&enemy, &left, &right};
        std::vector<Unit *> second{&right, &enemy, &left};
        require(EnemyAI::chooseTarget(enemy, first) == EnemyAI::chooseTarget(enemy, second),
                "enemy target changed when equivalent units were reordered");
    }

    void testEnemyChoosesReachableSkillTarget()
    {
        Grid grid(5, 5);
        TileMapData mapData;
        mapData.width = 5;
        mapData.height = 5;
        mapData.tileWidth = 64;
        mapData.tileHeight = 32;
        mapData.layers.emplace_back();
        BattleMap map;
        require(map.buildFrom(mapData), "enemy target map failed to build");
        map.at(1, 0).height = 3;
        UnitData enemyData{};
        enemyData.team = 1;
        enemyData.skillIds = {"thunder_jolt"};
        Unit enemy(enemyData, RaceData{}, GenderData{}, Vec2i{0, 0});
        UnitData playerData{};
        Unit blocked(playerData, RaceData{}, GenderData{}, Vec2i{1, 0});
        Unit reachable(playerData, RaceData{}, GenderData{}, Vec2i{2, 0});
        std::vector<Unit *> units{&enemy, &blocked, &reachable};
        const SkillData jolt = SkillLoader::load("assets/skills/thunder_jolt.json");
        const std::unordered_map<std::string, SkillData> skills{{jolt.id, jolt}};
        const SkillData basic = SkillData::makeBasicAttack();
        const auto plan = EnemyAI::planTurn(enemy, grid, map, units, &skills, &basic);
        require(plan.target == &reachable && !plan.wantsToMove,
                "enemy ignored a legal skill target to chase an unreachable target");

        reachable.setPosition(Vec2i{0, 1});
        blocked.setCurrentHp(1);
        enemy.setMajorAction(MajorAction::None);
        enemy.exhaustMovement();
        const auto basicPlan = EnemyAI::planTurn(enemy, grid, map, units);
        require(basicPlan.target == &reachable,
                "enemy ignored a legal basic attack to target an unreachable enemy");
        require(EnemyAI::resolveAttack(enemy, basicPlan.target, grid, map, units, basic).attacked,
                "enemy failed to use the available basic attack");
    }

    void testEnemyDoesNotSpendMpOnEquivalentOverkill()
    {
        Grid grid(3, 3);
        TileMapData mapData;
        mapData.width = 3;
        mapData.height = 3;
        mapData.tileWidth = 64;
        mapData.tileHeight = 32;
        mapData.layers.emplace_back();
        BattleMap map;
        require(map.buildFrom(mapData), "enemy overkill map failed to build");
        UnitData enemyData{};
        enemyData.team = 1;
        enemyData.skillIds = {"thunder_jolt"};
        Unit enemy(enemyData, RaceData{}, GenderData{}, Vec2i{0, 0});
        UnitData playerData{};
        Unit target(playerData, RaceData{}, GenderData{}, Vec2i{1, 0});
        target.setCurrentHp(1);
        SkillData jolt = SkillLoader::load("assets/skills/thunder_jolt.json");
        jolt.neverMiss = true;
        SkillData basic = SkillData::makeBasicAttack();
        basic.neverMiss = true;
        const std::unordered_map<std::string, SkillData> skills{{jolt.id, jolt}};
        std::vector<Unit *> units{&enemy, &target};
        require(EnemyAI::chooseOffensiveSkill(enemy, &target, grid, map, units, skills, basic) == nullptr,
                "enemy spent MP for overkill when basic attack has equal expected outcome");
        target.setCurrentHp(target.getMaxHp());
        SkillData statusAttack = basic;
        statusAttack.id = jolt.id;
        statusAttack.isBasicAttack = false;
        statusAttack.statuses = {{.type = StatusType::Stun, .turns = 2, .chance = 100}};
        const std::unordered_map<std::string, SkillData> riderSkills{{statusAttack.id, statusAttack}};
        require(EnemyAI::chooseOffensiveSkill(enemy, &target, grid, map, units, riderSkills, basic),
                "enemy ignored a useful status rider on otherwise equivalent damage");
        target.applyStatus(StatusType::Stun, 2, 0);
        require(!EnemyAI::chooseOffensiveSkill(enemy, &target, grid, map, units, riderSkills, basic),
                "enemy spent an action for an ineffective status rider");
        statusAttack.statuses = {{.type = StatusType::Sleep, .turns = 2, .chance = 100}};
        const std::unordered_map<std::string, SkillData> sleepSkills{{statusAttack.id, statusAttack}};
        target.applyStatus(StatusType::Sleep, 2, 0);
        require(EnemyAI::chooseOffensiveSkill(enemy, &target, grid, map, units, sleepSkills, basic),
                "enemy ignored sleep reapplied after a damaging hit wakes the target");
    }

    void testEnemyMovesOnlyFarEnoughToCast()
    {
        Grid grid(5, 5);
        TileMapData mapData;
        mapData.width = 5;
        mapData.height = 5;
        mapData.tileWidth = 64;
        mapData.tileHeight = 32;
        mapData.layers.emplace_back();
        BattleMap map;
        require(map.buildFrom(mapData), "enemy move-and-cast map failed to build");
        UnitData enemyData{};
        enemyData.team = 2;
        enemyData.moveRange = 2;
        enemyData.skillIds = {"thunder_jolt"};
        Unit enemy(enemyData, RaceData{}, GenderData{}, Vec2i{0, 0});
        Unit target(UnitData{}, RaceData{}, GenderData{}, Vec2i{4, 0});
        std::vector<Unit *> units{&enemy, &target};
        const SkillData jolt = SkillLoader::load("assets/skills/thunder_jolt.json");
        const std::unordered_map<std::string, SkillData> skills{{jolt.id, jolt}};
        const SkillData basic = SkillData::makeBasicAttack();
        const auto plan = EnemyAI::planTurn(enemy, grid, map, units, &skills, &basic);
        require(plan.target == &target && plan.wantsToMove && plan.destination == Vec2i{1, 0},
                "enemy did not take the shortest move that enables its ranged skill");
        require(enemy.getPosition() == Vec2i{0, 0} && enemy.getMoveRangeLeft() == 2 &&
                    enemy.getCurrentMp() == enemy.getMaxMp(),
                "enemy planning mutated the acting unit");
    }

    void testEnemyHealsInjuredAllyWhenNoAttackIsAvailable()
    {
        Grid grid(5, 5);
        TileMapData mapData;
        mapData.width = 5;
        mapData.height = 5;
        mapData.tileWidth = 64;
        mapData.tileHeight = 32;
        mapData.layers.emplace_back();
        BattleMap map;
        require(map.buildFrom(mapData), "enemy healing map failed to build");
        UnitData healerData{};
        healerData.team = 2;
        healerData.maxMp = 8;
        healerData.skillIds = {"heal"};
        Unit healer(healerData, RaceData{}, GenderData{}, Vec2i{0, 0});
        Unit ally(healerData, RaceData{}, GenderData{}, Vec2i{1, 0});
        Unit opponent(UnitData{}, RaceData{}, GenderData{}, Vec2i{4, 4});
        ally.setCurrentHp(1);
        std::vector<Unit *> units{&healer, &ally, &opponent};
        const SkillData heal = SkillLoader::load("assets/skills/heal.json");
        const std::unordered_map<std::string, SkillData> skills{{heal.id, heal}};
        const SkillData basic = SkillData::makeBasicAttack();
        const auto plan = EnemyAI::planTurn(healer, grid, map, units, &skills, &basic);
        require(plan.target == &ally && !plan.wantsToMove,
                "enemy did not heal an injured ally when no attack was available");
        opponent.setPosition(Vec2i{2, 0});
        const auto urgentHeal = EnemyAI::planTurn(healer, grid, map, units, &skills, &basic);
        require(urgentHeal.target == &ally && !urgentHeal.wantsToMove,
                "enemy ignored a stronger heal for a weaker reachable basic attack");
        opponent.setPosition(Vec2i{4, 4});
        ally.setCurrentHp(ally.getMaxHp());
        require(EnemyAI::planTurn(healer, grid, map, units, &skills, &basic).target == &opponent,
                "enemy chose a no-op heal on a healthy ally");
        ally.setCurrentHp(1);
        healer.setCurrentMp(0);
        require(EnemyAI::planTurn(healer, grid, map, units, &skills, &basic).target == &opponent,
                "enemy chose an unaffordable heal");
        healer.setCurrentMp(8);
        ally.setPosition(Vec2i{3, 0});
        SkillData shortHeal = heal;
        shortHeal.range = 1;
        const std::unordered_map<std::string, SkillData> shortSkills{{shortHeal.id, shortHeal}};
        const auto movePlan = EnemyAI::planTurn(healer, grid, map, units, &shortSkills, &basic);
        require(movePlan.target == &ally && movePlan.wantsToMove && movePlan.destination == Vec2i{2, 0},
                "enemy did not move to heal an injured ally");
        const auto defaultBasicMove = EnemyAI::planTurn(healer, grid, map, units, &shortSkills, nullptr);
        require(defaultBasicMove.target == &ally && defaultBasicMove.wantsToMove,
                "enemy did not move to heal when using the default basic attack");
    }

    void testEnemyBuffsAllyWhenNoAttackIsAvailable()
    {
        Grid grid(5, 5);
        TileMapData mapData;
        mapData.width = 5;
        mapData.height = 5;
        mapData.tileWidth = 64;
        mapData.tileHeight = 32;
        mapData.layers.emplace_back();
        BattleMap map;
        require(map.buildFrom(mapData), "enemy buff map failed to build");
        UnitData healerData{};
        healerData.team = 1;
        healerData.maxMp = 8;
        healerData.skillIds = {"valor"};
        Unit buffer(healerData, RaceData{}, GenderData{}, Vec2i{0, 0});
        Unit ally(healerData, RaceData{}, GenderData{}, Vec2i{1, 0});
        UnitData enemyData{};
        Unit opponent(enemyData, RaceData{}, GenderData{}, Vec2i{4, 4});
        SkillData valor = SkillLoader::load("assets/skills/valor.json");
        const std::unordered_map<std::string, SkillData> skills{{valor.id, valor}};
        const SkillData basic = SkillData::makeBasicAttack();
        std::vector<Unit *> units{&buffer, &ally, &opponent};
        const auto plan = EnemyAI::planTurn(buffer, grid, map, units, &skills, &basic);
        require(plan.target && plan.target->getTeam() == buffer.getTeam() && !plan.wantsToMove,
                "enemy failed to use a useful allied buff");
        buffer.applyStatus(StatusType::AttackUp, 3, 0);
        ally.applyStatus(StatusType::AttackUp, 3, 0);
        require(EnemyAI::planTurn(buffer, grid, map, units, &skills, &basic).target == &opponent,
                "enemy selected an ineffective buff");
        buffer.removeStatus(StatusType::AttackUp);
        ally.removeStatus(StatusType::AttackUp);
        buffer.setCurrentMp(0);
        require(EnemyAI::planTurn(buffer, grid, map, units, &skills, &basic).target == &opponent,
                "enemy selected an unaffordable buff");
        buffer.setCurrentMp(8);
        valor.targetAllUnits = true;
        valor.range = 1;
        const std::unordered_map<std::string, SkillData> globalSkills{{valor.id, valor}};
        ally.setPosition(Vec2i{4, 0});
        require(EnemyAI::chooseBuffSkill(buffer, &ally, grid, map, units, globalSkills),
                "enemy failed to use a useful global buff beyond normal range");
        const auto globalPlan = EnemyAI::planTurn(buffer, grid, map, units, &globalSkills, &basic);
        require(globalPlan.target && globalPlan.target->getTeam() == buffer.getTeam() && !globalPlan.wantsToMove,
                "enemy turn did not plan the useful global buff");
        UnitData mixedData = healerData;
        mixedData.skillIds = {"heal", "valor"};
        Unit mixedBuffer(mixedData, RaceData{}, GenderData{}, Vec2i{0, 0});
        mixedBuffer.setCurrentHp(mixedBuffer.getMaxHp() - 1);
        Unit slightlyInjured(healerData, RaceData{}, GenderData{}, Vec2i{1, 0});
        Unit secondAlly(healerData, RaceData{}, GenderData{}, Vec2i{0, 1});
        slightlyInjured.setCurrentHp(slightlyInjured.getMaxHp() - 1);
        std::vector<Unit *> mixedUnits{&mixedBuffer, &slightlyInjured, &secondAlly, &opponent};
        const SkillData smallHeal = SkillLoader::load("assets/skills/heal.json");
        const std::unordered_map<std::string, SkillData> mixedSkills{{valor.id, valor}, {smallHeal.id, smallHeal}};
        const auto mixedSupport = EnemyAI::planTurn(mixedBuffer, grid, map, mixedUnits, &mixedSkills, &basic);
        require(mixedSupport.target == &mixedBuffer && !mixedSupport.wantsToMove &&
                    mixedSupport.action == EnemyAI::EnemyTurnPlan::Action::Buff && mixedSupport.skillId == valor.id,
                "enemy preferred a one-HP heal over a more useful global buff");
        const SkillData *planned = EnemyAI::revalidatePlannedSkill(mixedSupport, mixedBuffer, grid, map,
                                                                   mixedUnits, mixedSkills, basic);
        require(planned && planned->id == valor.id,
                "enemy execution did not preserve the planned buff over healing");
        auto stalePlan = mixedSupport;
        stalePlan.skillId = smallHeal.id;
        require(!EnemyAI::revalidatePlannedSkill(stalePlan, mixedBuffer, grid, map, mixedUnits, mixedSkills, basic),
                "enemy execution substituted a different skill for the planned one");
        stalePlan = mixedSupport;
        stalePlan.target = &slightlyInjured;
        const std::vector<Unit *> remainingUnits{&mixedBuffer, &secondAlly, &opponent};
        require(!EnemyAI::revalidatePlannedSkill(stalePlan, mixedBuffer, grid, map, remainingUnits, mixedSkills, basic),
                "enemy execution accepted a removed target");
        mixedBuffer.setCurrentMp(0);
        require(!EnemyAI::revalidatePlannedSkill(mixedSupport, mixedBuffer, grid, map,
                                                 mixedUnits, mixedSkills, basic),
                "enemy execution accepted a planned skill after MP became insufficient");
        mixedBuffer.setCurrentMp(8);
        mixedBuffer.kill();
        require(!EnemyAI::revalidatePlannedSkill(mixedSupport, mixedBuffer, grid, map,
                                                 mixedUnits, mixedSkills, basic),
                "enemy execution accepted a planned skill after the actor died");
        buffer.applyStatus(StatusType::AttackUp, 3, 0);
        require(!EnemyAI::chooseBuffSkill(buffer, &ally, grid, map, units, globalSkills),
                "enemy used a global buff with equal hostile benefit");
        buffer.removeStatus(StatusType::AttackUp);
        valor.targetAllUnits = false;
        valor.area = 1;
        valor.range = 4;
        const std::unordered_map<std::string, SkillData> areaSkills{{valor.id, valor}};
        ally.setPosition(Vec2i{2, 0});
        opponent.setPosition(Vec2i{2, 1});
        buffer.exhaustMovement();
        const auto areaPlan = EnemyAI::planTurn(buffer, grid, map, units, &areaSkills, &basic);
        require(areaPlan.target && areaPlan.castCenter && !areaPlan.wantsToMove,
                "enemy failed to plan a useful area buff");
        PendingAttackController pending;
        pending.begin(&buffer, *areaPlan.castCenter, areaPlan.target, &valor,
                      valor.toRangeRuleFor(buffer.getAtkRange(), buffer.getJump()), grid, map, units);
        require(std::find(pending.targets().begin(), pending.targets().end(), &ally) != pending.targets().end() &&
                    std::find(pending.targets().begin(), pending.targets().end(), &opponent) == pending.targets().end(),
                "enemy area buff would benefit an opponent");
        require(EnemyAI::chooseBuffSkill(buffer, areaPlan.target, grid, map, units, areaSkills, areaPlan.castCenter),
                "planned area buff did not pass execution revalidation");
        SkillData directValor = valor;
        directValor.id = "direct_valor";
        directValor.area = 0;
        UnitData bothData = healerData;
        bothData.skillIds = {"direct_valor", "valor"};
        Unit versatileBuffer(bothData, RaceData{}, GenderData{}, Vec2i{0, 0});
        units[0] = &versatileBuffer;
        ally.setPosition(Vec2i{1, 0});
        opponent.setPosition(Vec2i{4, 4});
        const std::unordered_map<std::string, SkillData> bothSkills{{valor.id, valor}, {directValor.id, directValor}};
        const auto mixedPlan = EnemyAI::planTurn(versatileBuffer, grid, map, units, &bothSkills, &basic);
        require(mixedPlan.target && mixedPlan.castCenter,
                "enemy preferred a single-target buff over a stronger area buff");
        units[0] = &buffer;
        ally.setPosition(Vec2i{2, 0});
        opponent.setPosition(*areaPlan.castCenter);
        require(!EnemyAI::chooseBuffSkill(buffer, areaPlan.target, grid, map, units, areaSkills, areaPlan.castCenter),
                "enemy accepted an area buff centered on a newly arrived opponent");
    }

    void testEnemyUsesSafeAreaHealing()
    {
        Grid grid(5, 5);
        TileMapData mapData;
        mapData.width = 5;
        mapData.height = 5;
        mapData.tileWidth = 64;
        mapData.tileHeight = 32;
        mapData.layers.emplace_back();
        BattleMap map;
        require(map.buildFrom(mapData), "enemy area healing map failed to build");
        UnitData healerData{};
        healerData.team = 1;
        healerData.maxMp = 8;
        healerData.skillIds = {"heal"};
        Unit healer(healerData, RaceData{}, GenderData{}, Vec2i{0, 0});
        Unit ally(healerData, RaceData{}, GenderData{}, Vec2i{2, 0});
        ally.setCurrentHp(1);
        UnitData opponentData{};
        Unit opponent(opponentData, RaceData{}, GenderData{}, Vec2i{3, 0});
        opponent.setCurrentHp(1);
        SkillData heal = SkillLoader::load("assets/skills/heal.json");
        heal.area = 1;
        heal.range = 4;
        const std::unordered_map<std::string, SkillData> skills{{heal.id, heal}};
        const SkillData basic = SkillData::makeBasicAttack();
        std::vector<Unit *> units{&healer, &ally, &opponent};
        healer.exhaustMovement();
        const auto plan = EnemyAI::planTurn(healer, grid, map, units, &skills, &basic);
        require(plan.target == &ally && plan.castCenter && !plan.wantsToMove,
                "enemy failed to select safe area healing");
        PendingAttackController pending;
        pending.begin(&healer, *plan.castCenter, &ally, &heal,
                      heal.toRangeRuleFor(healer.getAtkRange(), healer.getJump()), grid, map, units);
        require(std::find(pending.targets().begin(), pending.targets().end(), &ally) != pending.targets().end() &&
                    std::find(pending.targets().begin(), pending.targets().end(), &opponent) == pending.targets().end(),
                "area healing center would heal the opponent");
        Unit mobileHealer(healerData, RaceData{}, GenderData{}, Vec2i{0, 0});
        units[0] = &mobileHealer;
        const auto preferredHeal = EnemyAI::planTurn(mobileHealer, grid, map, units, &skills, &basic);
        require(preferredHeal.target == &ally && preferredHeal.castCenter,
                "enemy ignored a stronger area heal for a weaker reachable attack");
        units[0] = &healer;

        Unit secondAlly(healerData, RaceData{}, GenderData{}, Vec2i{1, 1});
        secondAlly.setCurrentHp(1);
        opponent.setPosition(Vec2i{4, 4});
        units = {&healer, &ally, &secondAlly, &opponent};
        const auto firstOrder = EnemyAI::planTurn(healer, grid, map, units, &skills, &basic);
        std::swap(units[1], units[2]);
        const auto secondOrder = EnemyAI::planTurn(healer, grid, map, units, &skills, &basic);
        require(firstOrder.target == secondOrder.target && firstOrder.castCenter == secondOrder.castCenter,
                "area healing plan changed when unit order changed");
        ally.setPosition(Vec2i{1, 0});
        secondAlly.setPosition(Vec2i{2, 1});
        const auto bestArea = EnemyAI::planTurn(healer, grid, map, units, &skills, &basic);
        require(bestArea.target && bestArea.castCenter, "enemy did not plan area healing");
        PendingAttackController bestPending;
        bestPending.begin(&healer, *bestArea.castCenter, bestArea.target, &heal,
                          heal.toRangeRuleFor(healer.getAtkRange(), healer.getJump()), grid, map, units);
        require(std::find(bestPending.targets().begin(), bestPending.targets().end(), &ally) != bestPending.targets().end() &&
                    std::find(bestPending.targets().begin(), bestPending.targets().end(), &secondAlly) != bestPending.targets().end(),
                "area healing ignored a center that heals both allies");
        SkillData directHeal = heal;
        directHeal.id = "direct_heal";
        directHeal.area = 0;
        UnitData bothData = healerData;
        bothData.skillIds = {"direct_heal", "heal"};
        Unit versatileHealer(bothData, RaceData{}, GenderData{}, Vec2i{0, 0});
        units[0] = &versatileHealer;
        const std::unordered_map<std::string, SkillData> bothSkills{{heal.id, heal}, {directHeal.id, directHeal}};
        const auto mixedPlan = EnemyAI::planTurn(versatileHealer, grid, map, units, &bothSkills, &basic);
        require(mixedPlan.target && mixedPlan.castCenter,
                "enemy preferred single-target healing over a stronger area heal");

        SkillData mixedHeal = heal;
        mixedHeal.effectTypes.push_back(SkillEffectType::Buff);
        mixedHeal.statKey = "defense";
        mixedHeal.statAmount = 2;
        mixedHeal.buffTurns = 2;
        const std::unordered_map<std::string, SkillData> mixedSkills{{mixedHeal.id, mixedHeal}};
        units[0] = &healer;
        const auto mixedArea = EnemyAI::planTurn(healer, grid, map, units, &mixedSkills, &basic);
        require(mixedArea.action == EnemyAI::EnemyTurnPlan::Action::Heal && mixedArea.castCenter &&
                    EnemyAI::revalidatePlannedSkill(mixedArea, healer, grid, map, units, mixedSkills, basic),
                "enemy failed to plan and revalidate a useful area heal with a buff");
        auto outOfRangeArea = mixedArea;
        outOfRangeArea.castCenter = Vec2i{4, 4};
        require(!EnemyAI::revalidatePlannedSkill(outOfRangeArea, healer, grid, map, units, mixedSkills, basic),
                "enemy accepted an out-of-range planned area center");
        const Vec2i plannedTargetPosition = mixedArea.target->getPosition();
        mixedArea.target->setPosition(Vec2i{4, 4});
        require(!EnemyAI::revalidatePlannedSkill(mixedArea, healer, grid, map, units, mixedSkills, basic),
                "enemy accepted an area plan after its target left the affected tiles");
        mixedArea.target->setPosition(plannedTargetPosition);
        ally.setCurrentHp(ally.getMaxHp());
        secondAlly.setCurrentHp(secondAlly.getMaxHp());
        mixedHeal.area = 0;
        const std::unordered_map<std::string, SkillData> directMixedSkills{{mixedHeal.id, mixedHeal}};
        const auto healthyBuff = EnemyAI::planTurn(healer, grid, map, units, &directMixedSkills, &basic);
        require(healthyBuff.action == EnemyAI::EnemyTurnPlan::Action::Heal &&
                    healthyBuff.target && healthyBuff.target->getTeam() == healer.getTeam(),
                "enemy ignored a useful heal-and-buff on a healthy ally");
        mixedHeal.area = 1;
        mixedHeal.id = "zzz_mixed_heal";
        UnitData choiceData = healerData;
        choiceData.skillIds = {"heal", mixedHeal.id};
        Unit chooser(choiceData, RaceData{}, GenderData{}, Vec2i{0, 0});
        chooser.exhaustMovement();
        ally.setCurrentHp(1);
        units[0] = &chooser;
        const std::unordered_map<std::string, SkillData> competingSkills{{heal.id, heal}, {mixedHeal.id, mixedHeal}};
        const auto bestMixed = EnemyAI::planTurn(chooser, grid, map, units, &competingSkills, &basic);
        require(bestMixed.skillId == mixedHeal.id,
                "enemy ignored useful buffs when comparing otherwise equivalent area heals");
    }

    void testEnemyUsesSafeGlobalHealing()
    {
        Grid grid(5, 5);
        TileMapData mapData;
        mapData.width = 5;
        mapData.height = 5;
        mapData.tileWidth = 64;
        mapData.tileHeight = 32;
        mapData.layers.emplace_back();
        BattleMap map;
        require(map.buildFrom(mapData), "enemy global healing map failed to build");
        UnitData healerData{};
        healerData.team = 1;
        healerData.maxMp = 8;
        healerData.skillIds = {"heal"};
        Unit healer(healerData, RaceData{}, GenderData{}, Vec2i{0, 0});
        Unit ally(healerData, RaceData{}, GenderData{}, Vec2i{4, 0});
        UnitData opponentData{};
        Unit opponent(opponentData, RaceData{}, GenderData{}, Vec2i{4, 4});
        ally.setCurrentHp(1);
        SkillData heal = SkillLoader::load("assets/skills/heal.json");
        heal.range = 1;
        heal.targetAllUnits = true;
        const std::unordered_map<std::string, SkillData> skills{{heal.id, heal}};
        const SkillData basic = SkillData::makeBasicAttack();
        std::vector<Unit *> units{&healer, &ally, &opponent};
        const auto plan = EnemyAI::planTurn(healer, grid, map, units, &skills, &basic);
        require(plan.target == &ally && !plan.wantsToMove &&
                    EnemyAI::chooseHealingSkill(healer, &ally, grid, map, units, skills),
                "enemy failed to use useful global healing beyond normal range");
        PendingAttackController pending;
        pending.begin(&healer, ally.getPosition(), &ally, &heal,
                      heal.toRangeRuleFor(healer.getAtkRange(), healer.getJump()), grid, map, units);
        require(pending.targets().size() == 3 &&
                    std::find(pending.targets().begin(), pending.targets().end(), &opponent) != pending.targets().end(),
                "global healing did not use all-unit targeting semantics");
        opponent.setCurrentHp(1);
        require(!EnemyAI::chooseHealingSkill(healer, &ally, grid, map, units, skills),
                "enemy used global healing with equal hostile benefit");
        healer.setCurrentHp(healer.getMaxHp());
        ally.setCurrentHp(ally.getMaxHp());
        opponent.setCurrentHp(opponent.getMaxHp());
        heal.effectTypes.push_back(SkillEffectType::Buff);
        heal.statKey = "defense";
        heal.statAmount = 2;
        heal.buffTurns = 2;
        const std::unordered_map<std::string, SkillData> mixedSkills{{heal.id, heal}};
        require(EnemyAI::chooseHealingSkill(healer, &ally, grid, map, units, mixedSkills),
                "enemy ignored net-positive global healing and buff at full health");
        healer.applyStatMod(StatKind::Defense, 2, 2);
        require(!EnemyAI::chooseHealingSkill(healer, &ally, grid, map, units, mixedSkills),
                "enemy used global healing and buff with equal hostile benefit");
    }

    void testEnemyMovementTieUsesStableTileOrder()
    {
        Grid grid(4, 4);
        TileMapData mapData;
        mapData.width = 4;
        mapData.height = 4;
        mapData.tileWidth = 64;
        mapData.tileHeight = 32;
        mapData.layers.emplace_back();
        BattleMap map;
        require(map.buildFrom(mapData), "enemy movement map failed to build");
        UnitData enemyData{};
        enemyData.team = 1;
        enemyData.moveRange = 1;
        Unit enemy(enemyData, RaceData{}, GenderData{}, Vec2i{0, 0});
        UnitData playerData{};
        Unit target(playerData, RaceData{}, GenderData{}, Vec2i{2, 2});
        std::vector<Unit *> units{&enemy, &target};
        const auto plan = EnemyAI::planTurn(enemy, grid, map, units);
        require(plan.wantsToMove && plan.destination == Vec2i{0, 1},
                "enemy movement tie did not choose first tile in coordinate order");
    }

    void testWeightedMovementFindsCheapestRoute()
    {
        Grid grid(4, 2);
        grid.getTile(Vec2i{1, 0}).moveCost = 2;
        TileMapData mapData;
        mapData.width = 4;
        mapData.height = 2;
        mapData.tileWidth = 64;
        mapData.tileHeight = 32;
        mapData.layers.emplace_back();
        BattleMap map;
        require(map.buildFrom(mapData), "weighted movement map failed to build");
        const auto result = MovementRange::compute(grid, map, Vec2i{0, 0}, 4, 0, {}, 1);
        const auto cost = result.costs.find(Vec2i{2, 1});
        require(cost != result.costs.end() && cost->second == 3,
                "weighted movement did not use cheapest route");
        require(result.reachable.count(Vec2i{3, 1}) == 1 && result.costs.at(Vec2i{3, 1}) == 4,
                "weighted movement omitted affordable destination");
        PathRules rules;
        rules.getNeighbors = [&grid](Vec2i from)
        {
            std::vector<Vec2i> neighbors;
            for (const Vec2i delta : {Vec2i{1, 0}, Vec2i{-1, 0}, Vec2i{0, 1}, Vec2i{0, -1}})
            {
                const Vec2i next = from + delta;
                if (grid.isValid(next))
                    neighbors.push_back(next);
            }
            return neighbors;
        };
        rules.moveCost = [&grid](Vec2i from, Vec2i to) { return grid.getMoveCost(from, to); };
        const auto path = Pathfinder::findPath(grid, PathRequest{Vec2i{0, 0}, Vec2i{3, 1}}, rules);
        require(!path.empty() && path.front() == Vec2i{0, 0} && path.back() == Vec2i{3, 1},
                "weighted reachable tile had no path");
        int costOfPath = 0;
        for (std::size_t i = 1; i < path.size(); ++i)
            costOfPath += grid.getMoveCost(path[i - 1], path[i]);
        require(costOfPath == 4, "weighted path cost disagreed with movement range");

        BattleSession session;
        session.init({UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{0, 0}},
                      UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 1}}});
        Unit *actor = session.getUnitPtrs().front();
        const auto occupied = MovementCommitSystem::commitMovement(session, grid, map, actor, Vec2i{1, 1});
        require(!occupied.valid, "movement commit allowed landing on an ally");
        const auto committed = MovementCommitSystem::commitMovement(session, grid, map, actor, Vec2i{3, 1});
        require(committed.valid && !committed.teleport && committed.path.front() == Vec2i{0, 0} &&
                    committed.path.back() == Vec2i{3, 1},
                "movement commit could not find a path through an ally");
        int committedCost = 0;
        for (std::size_t i = 1; i < committed.path.size(); ++i)
            committedCost += grid.getMoveCost(committed.path[i - 1], committed.path[i]);
        require(committedCost == 4 && committed.cost == 4,
                "movement commit path disagreed with the least-cost range");
        actor->spendMovePoints(1);
        require(!MovementCommitSystem::commitMovement(session, grid, map, actor, Vec2i{3, 1}).valid,
                "movement commit accepted a path exceeding the remaining budget");

        StateMachine<Scene> machine;
        BattleState state(machine, nullptr, BattleRequest{}, {});
        auto context = state.makeHumanTurnContext();
        context.grid = grid;
        context.battleMap = map;
        context.session.init({UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{0, 0}},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 1}}});
        Unit *moving = context.session.getUnitPtrs().front();
        context.grid.getTile(Vec2i{0, 0}).occupied = true;
        int completions = 0;
        state.beginUnitWalk(moving, Vec2i{3, 1}, false, [&completions]() { ++completions; });
        require(moving->getPosition() == Vec2i{3, 1} && moving->getMoveRangeLeft() == 0 &&
                    !context.grid.getTile(Vec2i{0, 0}).occupied && context.grid.getTile(Vec2i{3, 1}).occupied,
                "battle walk did not commit the weighted move and occupancy");
        auto &animation = state.movementAnimation();
        require(animation.isAnimating() && animation.getVisualTilePos() == Vec2f{0.f, 0.f} && completions == 0,
                "battle walk did not begin at the original visual position");
        animation.update(0.075f);
        const Vec2f intermediate = animation.getVisualTilePos();
        require(animation.isAnimating() && intermediate != Vec2f{0.f, 0.f} &&
                    intermediate != Vec2f{3.f, 1.f} && completions == 0,
                "battle walk did not animate between tiles");
        animation.update(10.f);
        animation.update(10.f);
        require(!animation.isAnimating() && completions == 1,
                "battle walk did not finish exactly once");
        state.beginUnitWalk(moving, Vec2i{0, 0}, false, [&completions]() { ++completions; });
        require(moving->getPosition() == Vec2i{3, 1} && moving->getMoveRangeLeft() == 0 &&
                    context.grid.getTile(Vec2i{3, 1}).occupied && completions == 2 &&
                    !animation.isAnimating(),
                "rejected battle walk changed state or failed to resume the turn");

        TileMapData corridorData;
        corridorData.width = 3;
        corridorData.height = 1;
        corridorData.tileWidth = 64;
        corridorData.tileHeight = 32;
        corridorData.layers.emplace_back();
        context.grid = Grid(3, 1);
        require(context.battleMap.buildFrom(corridorData), "teleport movement map failed to build");
        context.session.init({UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{0, 0}, .team = 0},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 0}, .team = 2}});
        moving = context.session.getUnitPtrs().front();
        require(!MovementCommitSystem::commitMovement(context.session, context.grid, context.battleMap,
                                                       moving, Vec2i{2, 0}).valid,
                "ordinary movement passed through an enemy");
        Gear teleportGear(ItemDefinition{}, GearSlot::Accessory, false, WeaponHandedness::OneHanded,
                          false, AccessorySubtype::Shoes, {}, GearSpecialEffect::TeleportMovement);
        EquipmentLoadout teleportLoadout{};
        teleportLoadout.slots[static_cast<std::size_t>(GearSlot::Accessory)] = &teleportGear;
        moving->setResolvedEquipmentLoadout(teleportLoadout);
        require(!MovementCommitSystem::commitMovement(context.session, context.grid, context.battleMap,
                                                       moving, Vec2i{1, 0}).valid,
                "teleport movement landed on an enemy");
        context.grid.getTile(Vec2i{0, 0}).occupied = true;
        const int beforeTeleport = moving->getMoveRangeLeft();
        state.beginUnitWalk(moving, Vec2i{2, 0}, false, [&completions]() { ++completions; });
        require(moving->getPosition() == Vec2i{2, 0} && moving->getMoveRangeLeft() == beforeTeleport - 2 &&
                    !context.grid.getTile(Vec2i{0, 0}).occupied && context.grid.getTile(Vec2i{2, 0}).occupied &&
                    completions == 3 && !animation.isAnimating(),
                "teleport movement did not cross the enemy and commit exactly once");
        context.grid = Grid(3, 1);
        context.session.init({UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{0, 0}, .team = 0},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{2, 0}, .team = 2}});
        moving = context.session.getUnitPtrs()[0];
        Unit *blocker = context.session.getUnitPtrs()[1];
        context.grid.getTile(Vec2i{0, 0}).occupied = true;
        const auto preview = MovementRange::compute(context.grid, context.battleMap, moving->getPosition(),
                                                     moving->getMoveRangeLeft(), moving->getTeam(),
                                                     context.session.getUnitPtrs(), moving->getJump());
        require(preview.reachable.count(Vec2i{1, 0}) == 1, "empty destination missing from movement preview");
        blocker->setPosition(Vec2i{1, 0});
        const int beforeBlocked = moving->getMoveRangeLeft();
        state.beginUnitWalk(moving, Vec2i{1, 0}, false, [&completions]() { ++completions; });
        require(moving->getPosition() == Vec2i{0, 0} && moving->getMoveRangeLeft() == beforeBlocked &&
                    context.grid.getTile(Vec2i{0, 0}).occupied && completions == 4 && !animation.isAnimating(),
                "movement committed a destination occupied after preview");
    }

    void testEnemyAreaSkillAccountsForFriendlyFire()
    {
        Grid grid(5, 5);
        TileMapData mapData;
        mapData.width = 5;
        mapData.height = 5;
        mapData.tileWidth = 64;
        mapData.tileHeight = 32;
        mapData.layers.emplace_back();
        BattleMap map;
        require(map.buildFrom(mapData), "enemy area map failed to build");
        UnitData data{};
        data.team = 1;
        data.skillIds = {"fireball"};
        Unit enemy(data, RaceData{}, GenderData{}, Vec2i{0, 0});
        Unit ally(data, RaceData{}, GenderData{}, Vec2i{2, 1});
        data.team = 0;
        Unit target(data, RaceData{}, GenderData{}, Vec2i{2, 0});
        SkillData fireball = SkillLoader::load("assets/skills/fireball.json");
        const std::unordered_map<std::string, SkillData> skills{{fireball.id, fireball}};
        const SkillData basic = SkillData::makeBasicAttack();
        std::vector<Unit *> units{&enemy, &target};
        require(EnemyAI::chooseOffensiveSkill(enemy, &target, grid, map, units, skills, basic) != nullptr,
                "enemy failed to select useful area skill");
        units.push_back(&ally);
        require(EnemyAI::chooseOffensiveSkill(enemy, &target, grid, map, units, skills, basic) == nullptr,
                "enemy selected area skill with equal friendly-fire cost");
        const auto plan = EnemyAI::planTurn(enemy, grid, map, units, &skills, &basic);
        require(plan.target == &target && !plan.wantsToMove && plan.castCenter &&
                    *plan.castCenter != target.getPosition() &&
                    *plan.castCenter != ally.getPosition(),
                "enemy failed to use an empty area center that avoids friendly fire");
        PendingAttackController pending;
        const RangeRule rule = fireball.toRangeRuleFor(enemy.getAtkRange(), enemy.getJump());
        pending.begin(&enemy, *plan.castCenter, &target, &fireball, rule, grid, map, units);
        require(pending.targets().size() == 1 && pending.targets().front() == &target,
                "planned area center does not hit only the intended opponent");
        ally.setPosition(*plan.castCenter);
        require(EnemyAI::chooseOffensiveSkill(enemy, &target, grid, map, units, skills, basic,
                                              plan.castCenter) == nullptr,
                "enemy accepted a stale area center occupied by an ally");

        enemy.setPosition(Vec2i{0, 0});
        target.setPosition(Vec2i{4, 2});
        ally.setPosition(Vec2i{4, 3});
        const auto movePlan = EnemyAI::planTurn(enemy, grid, map, units, &skills, &basic);
        require(movePlan.target == &target && movePlan.wantsToMove && movePlan.castCenter,
                "enemy failed to move into range of a safe empty area center");

        enemy.setPosition(Vec2i{0, 0});
        target.setPosition(Vec2i{2, 0});
        Unit secondTarget(data, RaceData{}, GenderData{}, Vec2i{3, 1});
        units = {&enemy, &target, &secondTarget};
        const auto bestPlan = EnemyAI::planTurn(enemy, grid, map, units, &skills, &basic);
        require(bestPlan.target != nullptr, "enemy did not plan an area attack");
        const Vec2i center = bestPlan.castCenter.value_or(bestPlan.target->getPosition());
        PendingAttackController bestPending;
        bestPending.begin(&enemy, center, bestPlan.target, &fireball,
                          fireball.toRangeRuleFor(enemy.getAtkRange(), enemy.getJump()), grid, map, units);
        require(std::find(bestPending.targets().begin(), bestPending.targets().end(), &target) != bestPending.targets().end() &&
                    std::find(bestPending.targets().begin(), bestPending.targets().end(), &secondTarget) != bestPending.targets().end(),
                "enemy chose a weaker area cast when a center hits both opponents");
        target.setPosition(Vec2i{4, 0});
        secondTarget.setPosition(Vec2i{4, 2});
        const auto improvedMove = EnemyAI::planTurn(enemy, grid, map, units, &skills, &basic);
        require(improvedMove.wantsToMove && improvedMove.castCenter && improvedMove.target,
                "enemy stayed in place instead of moving for a stronger area cast");
        PendingAttackController movedPending;
        movedPending.begin(&enemy, *improvedMove.castCenter, improvedMove.target, &fireball,
                           fireball.toRangeRuleFor(enemy.getAtkRange(), enemy.getJump()), grid, map, units);
        require(std::find(movedPending.targets().begin(), movedPending.targets().end(), &target) != movedPending.targets().end() &&
                    std::find(movedPending.targets().begin(), movedPending.targets().end(), &secondTarget) != movedPending.targets().end(),
                "enemy movement did not enable the stronger area cast");
        std::swap(units[1], units[2]);
        const auto reordered = EnemyAI::planTurn(enemy, grid, map, units, &skills, &basic);
        require(reordered.target == improvedMove.target && reordered.destination == improvedMove.destination &&
                    reordered.castCenter == improvedMove.castCenter && reordered.wantsToMove == improvedMove.wantsToMove,
                "move-and-cast plan changed with unit order");
    }

    void testEnemySkillPlayback()
    {
        App app("Battle integration test", 1280, 720);
        {
            RosterUnit unit;
            unit.instanceId = 9910;
            unit.templatePath = "assets/units/soldier.json";
            unit.baseClass = BaseClass::Soldier;
            unit.skillPoints = 3;
            unit.skills.setClass(BaseClass::Soldier, PromotionClass::None);
            RosterSystem roster;
            roster.setUnits({unit});
            UIManager ui;
            ui.push<SkillProgressionWindow>(WindowId::PartySkills, *roster.findById(9910), roster);
            require(ui.hasBlockingWindow(), "skill window did not block input below it");
            auto press = [&ui](SDL_Scancode code, bool repeat = false)
            {
                SDL_Event event{};
                event.type = SDL_EVENT_KEY_DOWN;
                event.key.scancode = code;
                require(SDL_PushEvent(&event), "could not queue skill window input");
                Input &input = Input::instance();
                require(input.pollEvents(), "unexpected quit while testing skill input");
                ui.update(0.016f);
                ui.handleInput(input);
                if (repeat)
                {
                    event.key.repeat = true;
                    require(SDL_PushEvent(&event), "could not queue repeated skill input");
                    require(input.pollEvents(), "unexpected quit during repeated skill input");
                    ui.update(0.5f);
                    ui.handleInput(input);
                }
                event.type = SDL_EVENT_KEY_UP;
                require(SDL_PushEvent(&event), "could not release skill window input");
                require(input.pollEvents(), "unexpected quit while releasing skill input");
                ui.update(0.016f);
                ui.handleInput(input);
            };
            press(SDL_SCANCODE_RETURN, true);
            require(roster.findById(9910)->skillPoints == 3 &&
                        roster.findById(9910)->skills.levelOf("slash") == 0,
                    "opening skill confirmation spent points");
            press(SDL_SCANCODE_ESCAPE);
            require(ui.drainEvents().empty(), "canceling skill confirmation closed the window");
            press(SDL_SCANCODE_RETURN);
            require(roster.findById(9910)->skillPoints == 3,
                    "skill confirmation was not canceled");
            press(SDL_SCANCODE_RETURN);
            require(roster.findById(9910)->skillPoints == 2 &&
                        roster.findById(9910)->skills.levelOf("slash") == 1 &&
                        roster.findById(9910)->skills.isEquipped("slash"),
                    "confirming a skill did not spend once and auto-equip");
            press(SDL_SCANCODE_TAB);
            press(SDL_SCANCODE_RETURN);
            require(!roster.findById(9910)->skills.isEquipped("slash"),
                    "skill equip mode did not unequip the selected skill");
            press(SDL_SCANCODE_RETURN);
            require(roster.findById(9910)->skills.isEquipped("slash") &&
                        roster.findById(9910)->skillPoints == 2,
                    "skill equip mode changed points or failed to re-equip");
            press(SDL_SCANCODE_ESCAPE);
            require(ui.drainEvents().size() == 1, "closing skill window did not emit a UI event");

            ui.clear();
            RosterUnit *changed = roster.findById(9910);
            changed->skillPoints = 3;
            changed->skills = SkillProgression(BaseClass::Soldier, PromotionClass::None);
            ui.push<SkillProgressionWindow>(WindowId::PartySkills, *changed, roster);
            press(SDL_SCANCODE_RETURN);
            changed->baseClass = BaseClass::Mage;
            changed->skills = SkillProgression(BaseClass::Mage, PromotionClass::None);
            press(SDL_SCANCODE_RETURN);
            require(changed->skills.getBaseClass() == BaseClass::Mage &&
                        changed->skillPoints == 3 && !changed->skills.isLearned("slash"),
                    "stale skill confirmation changed the unit's class or spent points");
            press(SDL_SCANCODE_RETURN);
            require(changed->skillPoints == 3 && !changed->skills.isLearned("fireball"),
                    "refreshed class skipped skill confirmation");
            press(SDL_SCANCODE_RETURN);
            require(changed->skills.getBaseClass() == BaseClass::Mage && changed->skillPoints == 2 &&
                        changed->skills.isLearned("fireball"),
                    "refreshed skill window did not use the unit's current class");

            ui.clear();
            changed->baseClass = BaseClass::Soldier;
            changed->skillPoints = 3;
            changed->skills = SkillProgression(BaseClass::Soldier, PromotionClass::None);
            ui.push<SkillProgressionWindow>(WindowId::PartySkills, *changed, roster);
            press(SDL_SCANCODE_RETURN);
            changed->skills.setClass(BaseClass::Soldier, PromotionClass::Knight);
            press(SDL_SCANCODE_RETURN);
            require(changed->skills.getPromotion() == PromotionClass::Knight &&
                        changed->skillPoints == 3 && !changed->skills.isLearned("slash"),
                    "stale skill confirmation reverted promotion or spent points");
            changed->baseClass = BaseClass::Mage;
            press(SDL_SCANCODE_RETURN);
            require(changed->skills.getBaseClass() == BaseClass::Soldier &&
                        changed->skills.getPromotion() == PromotionClass::Knight && changed->skillPoints == 3,
                    "inconsistent class data was silently changed by the skill window");
            press(SDL_SCANCODE_ESCAPE);
            require(ui.drainEvents().size() == 1, "inconsistent class data trapped the skill window");

            ui.clear();
            RosterUnit *scout = roster.findById(9910);
            scout->baseClass = BaseClass::Scout;
            scout->skills = SkillProgression(BaseClass::Scout, PromotionClass::None);
            int points = 6;
            for (const char *id : {"slash", "fireball", "valor", "sunder", "venom_strike", "thunder_jolt"})
                require(scout->skills.learnOrUpgrade(id, points), "could not prepare skill equip limit test");
            for (const char *id : {"slash", "fireball", "valor", "sunder", "venom_strike"})
                require(scout->skills.equip(id), "could not fill skill equip slots");
            ui.push<SkillProgressionWindow>(WindowId::PartySkills, *scout, roster);
            press(SDL_SCANCODE_TAB);
            for (int i = 0; i < 5; ++i)
                press(SDL_SCANCODE_DOWN);
            press(SDL_SCANCODE_RETURN);
            require(!scout->skills.isEquipped("thunder_jolt") &&
                        scout->skills.equippedActive().size() == 5,
                    "skill window allowed equipping past the active-slot limit");
        }
        StateMachine<Scene> machine;
        BattleState state(machine, App::getRenderer(),
                          BattleRequest{.mapPath = "assets/maps/1v1_test.tmj"}, {});
        state.onEnter();
        auto ctx = state.makeAttackResolutionContext();
        auto menu = state.makeMenuContext();
        const auto healIt = ctx.skillDB.find("heal");
        const auto koIt = ctx.skillDB.find("debug_oneshot");
        require(healIt != ctx.skillDB.end() && koIt != ctx.skillDB.end(),
                "battle skill database was not initialized");
        ctx.session.init({UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{0, 0}, .team = 2},
                          UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 0}, .team = 2},
                          UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{2, 0}, .team = 0}});
        Unit *actor = ctx.session.getUnitPtrs()[0];
        Unit *ally = ctx.session.getUnitPtrs()[1];
        Unit *player = ctx.session.getUnitPtrs()[2];
        require(ctx.session.getCurrentUnit() == actor, "enemy did not start first");
        ally->setCurrentHp(1);
        const int beforeMp = actor->getCurrentMp();
        ctx.pendingActor = actor;
        menu.attackResolution.pendingSkillId() = healIt->first;
        menu.attackResolution.prepare(actor, ally->getPosition(), ally, &healIt->second, false);
        menu.attackResolution.beginResolution(actor, &healIt->second, true);
        menu.attackResolution.processNextResult();
        require(ally->getCurrentHp() > 1, "enemy skill did not apply its healing");
        menu.attackResolution.processNextResult();
        require(actor->getCurrentMp() == beforeMp - healIt->second.mpCost &&
                    actor->getMajorAction() == MajorAction::Skill &&
                    ctx.pendingResolution == BattleState::PendingResolution::None &&
                    ctx.session.getCurrentUnit() == ally,
                "enemy skill did not charge and advance exactly once");

        ctx.session.init({UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{0, 0}, .team = 2},
                          UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 0}, .team = 2},
                          UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{2, 0}, .team = 0}});
        actor = ctx.session.getUnitPtrs()[0];
        ally = ctx.session.getUnitPtrs()[1];
        SkillProgression learnedHeal(BaseClass::Mage, PromotionClass::None);
        int healPoints = 2;
        require(learnedHeal.learnOrUpgrade("heal", healPoints) &&
                    learnedHeal.learnOrUpgrade("heal", healPoints) && learnedHeal.equip("heal"),
                "could not prepare leveled heal");
        actor->importRosterProgression(healPoints, learnedHeal);
        ally->setCurrentHp(1);
        const HitContext leveledHeal = state.makeHitContext(actor, ally, &healIt->second);
        require(skill_effects::computeHealAmount(leveledHeal) == 17,
                "leveled heal preview did not use the learned power");
        ctx.pendingActor = actor;
        menu.attackResolution.pendingSkillId() = healIt->first;
        menu.attackResolution.prepare(actor, ally->getPosition(), ally, &healIt->second, false);
        menu.attackResolution.beginResolution(actor, &healIt->second, true);
        menu.attackResolution.processNextResult();
        menu.attackResolution.processNextResult();
        require(ally->getCurrentHp() == 18 && actor->getCurrentMp() == 5,
                "leveled heal resolution disagreed with its preview or MP cost");

        ctx.session.init({UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{0, 0}, .team = 2},
                          UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{2, 0}, .team = 2},
                          UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{3, 0}, .team = 0}});
        actor = ctx.session.getUnitPtrs()[0];
        ally = ctx.session.getUnitPtrs()[1];
        player = ctx.session.getUnitPtrs()[2];
        ally->setCurrentHp(1);
        player->setCurrentHp(1);
        SkillData areaHeal = healIt->second;
        areaHeal.area = 1;
        areaHeal.range = 4;
        ctx.pendingActor = actor;
        menu.attackResolution.pendingSkillId() = areaHeal.id;
        menu.attackResolution.prepare(actor, Vec2i{1, 0}, ally, &areaHeal, false);
        menu.attackResolution.beginResolution(actor, &areaHeal, true);
        for (int i = 0; i < 10 && ctx.pendingResolution != BattleState::PendingResolution::None; ++i)
            menu.attackResolution.processNextResult();
        require(ally->getCurrentHp() == 14 && player->getCurrentHp() == 1 &&
                    actor->getCurrentMp() == 5 && actor->getMajorAction() == MajorAction::Skill &&
                    ctx.pendingResolution == BattleState::PendingResolution::None &&
                    ctx.session.getCurrentUnit() == ally,
                "enemy area heal did not resolve safely, charge, and advance once");

        ctx.session.init({UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{0, 0}, .team = 2},
                          UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 0}, .team = 0}});
        actor = ctx.session.getUnitPtrs()[0];
        player = ctx.session.getUnitPtrs()[1];
        actor->applyStatMod(StatKind::Magic, 100, 3);
        player->applyStatMod(StatKind::Evasion, -100, 3);
        const auto debuffIt = ctx.skillDB.find("sunder");
        require(debuffIt != ctx.skillDB.end(), "missing debuff skill");
        const int beforeHp = player->getCurrentHp();
        ctx.pendingActor = actor;
        menu.attackResolution.pendingSkillId() = debuffIt->first;
        menu.attackResolution.prepare(actor, player->getPosition(), player, &debuffIt->second, false);
        menu.attackResolution.beginResolution(actor, &debuffIt->second, true);
        menu.attackResolution.processNextResult();
        menu.attackResolution.processNextResult();
        require(player->getCurrentHp() == beforeHp && !player->isDead(),
                "pure debuff dealt damage");
        menu.attackResolution.processNextResult();

        {
            auto &testSkills = const_cast<std::unordered_map<std::string, SkillData> &>(ctx.skillDB);
            SkillData &jolt = testSkills.at("thunder_jolt");
            const SkillData originalJolt = jolt;
            struct RestoreSkill
            {
                SkillData &skill;
                const SkillData original;
                ~RestoreSkill() { skill = original; }
            } restore{jolt, originalJolt};
            jolt.neverMiss = true;
            jolt.basePower = 10000;
            jolt.statuses = {{.type = StatusType::Stun, .turns = 2, .chance = 100}};
            ctx.session.init({UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{0, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 0}, .team = 0}});
            actor = ctx.session.getUnitPtrs()[0];
            player = ctx.session.getUnitPtrs()[1];
            ctx.pendingActor = actor;
            menu.attackResolution.pendingSkillId() = jolt.id;
            menu.attackResolution.prepare(actor, player->getPosition(), player, &jolt, false);
            menu.attackResolution.beginResolution(actor, &jolt, true);
            for (int i = 0; i < 10 && ctx.pendingResolution != BattleState::PendingResolution::None; ++i)
                menu.attackResolution.processNextResult();
            require(player->isDead() && !player->hasStatus(StatusType::Stun),
                    "lethal damage applied a status rider to the defeated target");
        }

        ctx.session.init({UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{0, 0}, .team = 2},
                          UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 0}, .team = 0}});
        actor = ctx.session.getUnitPtrs()[0];
        player = ctx.session.getUnitPtrs()[1];
        int deaths = 0;
        BattleDefinition events;
        events.events.push_back(BattleEvent{.trigger = BattleTriggerType::OnUnitDeath,
                                           .actions = {BattleEventAction{.type = BattleActionType::PlayAnimation,
                                                                         .text = "death"}}});
        ctx.eventSystem.initialize(events, BattleEventSystem::Callbacks{
                                               .playAnimation = [&deaths](const std::string &) { ++deaths; }});
        ctx.pendingActor = actor;
        menu.attackResolution.pendingSkillId() = koIt->first;
        menu.attackResolution.prepare(actor, player->getPosition(), player, &koIt->second, false);
        menu.attackResolution.beginResolution(actor, &koIt->second, true);
        menu.attackResolution.processNextResult();
        require(!player->isDead(), "KO landed before its visual beat");
        menu.attackResolution.processNextResult();
        require(player->isDead() && state.checkDefeat(), "enemy KO did not trigger battle defeat");
        menu.attackResolution.processNextResult();
        require(deaths == 1 && ctx.pendingResolution == BattleState::PendingResolution::None &&
                    ctx.session.getCurrentUnit() == actor,
                "enemy KO duplicated death or advanced after defeat");
        ctx.session.init({UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{0, 0}, .team = 2},
                          UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 0}, .team = 0},
                          UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{2, 0}, .team = 0}});
        actor = ctx.session.getUnitPtrs()[0];
        player = ctx.session.getUnitPtrs()[1];
        Unit *secondVictim = ctx.session.getUnitPtrs()[2];
        SkillData areaKo = koIt->second;
        areaKo.area = 1;
        areaKo.neverMiss = true;
        deaths = 0;
        ctx.pendingActor = actor;
        menu.attackResolution.pendingSkillId() = areaKo.id;
        menu.attackResolution.prepare(actor, secondVictim->getPosition(), player, &areaKo, false);
        menu.attackResolution.beginResolution(actor, &areaKo, true);
        for (int i = 0; i < 30 && ctx.pendingResolution != BattleState::PendingResolution::None; ++i)
            menu.attackResolution.processNextResult();
        require(player->isDead() && secondVictim->isDead() && deaths == 2 &&
                    ctx.pendingResolution == BattleState::PendingResolution::None && state.checkDefeat(),
                "multi-target KO did not report each death exactly once");

        {
            namespace fs = std::filesystem;
            const fs::path skillFile = fs::temp_directory_path() /
                                       ("trpg-mixed-skill-" +
                                        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".json");
            struct RemoveSkillFixture
            {
                fs::path path;
                ~RemoveSkillFixture() { std::error_code error; fs::remove(path, error); }
            } cleanup{skillFile};
            auto &testSkills = const_cast<std::unordered_map<std::string, SkillData> &>(ctx.skillDB);
            const auto runMixed = [&](const char *recipient, int power, bool miss)
            {
                nlohmann::json definition = {{"id", "test_mixed"}, {"name", "Mixed"},
                                             {"basePower", power}, {"range", 3}, {"neverMiss", !miss},
                                             {"effectTypes", {"damage", "heal"}},
                                             {"healRecipient", recipient}};
                {
                    std::ofstream output(skillFile);
                    output << definition;
                    require(output.good(), "could not write mixed skill fixture");
                }
                testSkills.insert_or_assign("test_mixed", SkillLoader::load(skillFile.string()));
                const SkillData &mixed = testSkills.at("test_mixed");
                ctx.session.init({UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{0, 0}, .team = 2},
                                  UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 0}, .team = 0},
                                  UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{2, 0}, .team = 0}});
                Unit *caster = ctx.session.getUnitPtrs()[0];
                Unit *target = ctx.session.getUnitPtrs()[1];
                caster->setCurrentHp(1);
                target->setCurrentHp(10);
                target->applyStatMod(StatKind::Defense, 100, 3);
                if (miss)
                    target->applyStatMod(StatKind::Evasion, 1000, 3);
                ctx.pendingActor = caster;
                menu.attackResolution.pendingSkillId() = mixed.id;
                menu.attackResolution.prepare(caster, target->getPosition(), target, &mixed, false);
                menu.attackResolution.beginResolution(caster, &mixed, true);
                for (int i = 0; i < 10 && ctx.pendingResolution != BattleState::PendingResolution::None; ++i)
                    menu.attackResolution.processNextResult();
                return std::pair{caster->getCurrentHp(), target->getCurrentHp()};
            };
            require(runMixed("target", 0, false) == std::pair{1, 13}, "mixed skill did not heal its target after damage");
            require(runMixed("caster", 0, false) == std::pair{4, 10}, "mixed skill did not heal its caster after damage");
            require(runMixed("caster", 0, true) == std::pair{1, 10}, "mixed skill healed on a miss");
            require(runMixed("target", 10000, false).second == 0, "mixed skill revived its defeated target");
            const auto lethalCaster = runMixed("caster", 10000, false);
            require(lethalCaster.first > 1 && lethalCaster.second == 0, "lethal hit did not heal its caster");
            runMixed("caster", 0, false);
            SkillData &areaMixed = testSkills.at("test_mixed");
            areaMixed.area = 1;
            ctx.session.init({UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{0, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 0}, .team = 0},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{2, 0}, .team = 0}});
            Unit *areaCaster = ctx.session.getUnitPtrs()[0];
            Unit *firstTarget = ctx.session.getUnitPtrs()[1];
            Unit *secondTarget = ctx.session.getUnitPtrs()[2];
            areaCaster->setCurrentHp(1);
            firstTarget->applyStatMod(StatKind::Defense, 100, 3);
            secondTarget->applyStatMod(StatKind::Defense, 100, 3);
            ctx.pendingActor = areaCaster;
            menu.attackResolution.pendingSkillId() = areaMixed.id;
            menu.attackResolution.prepare(areaCaster, secondTarget->getPosition(), secondTarget, &areaMixed, false);
            menu.attackResolution.beginResolution(areaCaster, &areaMixed, true);
            for (int i = 0; i < 20 && ctx.pendingResolution != BattleState::PendingResolution::None; ++i)
                menu.attackResolution.processNextResult();
            require(areaCaster->getCurrentHp() == 7, "area mixed skill did not heal once per hit");
            bool rejected = false;
            try
            {
                runMixed("invalid", 0, false);
            }
            catch (const std::exception &)
            {
                rejected = true;
            }
            require(rejected, "invalid healing recipient was accepted");
            testSkills.erase("test_mixed");
        }
        state.onExit();

        namespace fs = std::filesystem;
        const fs::path unitFile = fs::temp_directory_path() /
                                  ("trpg-enemy-skill-" +
                                   std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".json");
        struct RemoveFixture
        {
            fs::path path;
            ~RemoveFixture() { std::error_code error; fs::remove(path, error); }
        } cleanup{unitFile};
        {
            std::ifstream input("assets/units/soldier.json");
            require(input.good(), "could not read enemy fixture template");
            nlohmann::json unit = nlohmann::json::parse(input);
            unit["skills"] = nlohmann::json::array({"thunder_jolt"});
            std::ofstream output(unitFile);
            output << unit;
            require(output.good(), "could not write enemy fixture template");
        }

        BattleState live(machine, App::getRenderer(),
                         BattleRequest{.mapPath = "assets/maps/1v1_test.tmj"}, {});
        live.onEnter();
        auto liveCtx = live.makeAttackResolutionContext();
        auto deployment = live.makeDeploymentContext();
        auto liveMenu = live.makeMenuContext();
        TileMapData mapData;
        mapData.width = 5;
        mapData.height = 5;
        mapData.tileWidth = 64;
        mapData.tileHeight = 32;
        mapData.layers.emplace_back();
        liveCtx.grid = Grid(5, 5);
        require(liveCtx.battleMap.buildFrom(mapData), "enemy playback map failed to build");
        liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 0}, .team = 0}});
        actor = liveCtx.session.getUnitPtrs()[0];
        require(liveCtx.session.getCurrentUnit() == actor, "live enemy did not start first");
        PartyContext::instance().markBattleControlsTutorialShown();
        live.update(1.f);
        liveMenu.uiManager.popById(WindowId::BattleDialog);
        liveMenu.uiManager.popById(WindowId::BattleDeploymentConfirm);
        deployment.flowPhase = BattleState::BattleFlowPhase::Combat;
#if defined(_DEBUG)
        liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 0},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 0}, .team = 2}});
        actor = liveCtx.session.getCurrentUnit();
        live.update(0.f);
        live.update(2.f);
        live.update(0.f);
        SDL_Event toggle{};
        toggle.type = SDL_EVENT_KEY_DOWN;
        toggle.key.scancode = SDL_SCANCODE_F12;
        require(SDL_PushEvent(&toggle) && Input::instance().pollEvents(), "could not toggle autoplay");
        require(Input::instance().isKeyPressed(KeyCode::DebugToggle), "autoplay toggle key mapping differs");
        live.handleInput();
        toggle.type = SDL_EVENT_KEY_UP;
        require(SDL_PushEvent(&toggle) && Input::instance().pollEvents(), "could not release autoplay toggle");
        require(liveCtx.pendingResolution == BattleState::PendingResolution::EnemyAction,
                "autoplay bypassed the skill planning and playback pipeline");
        toggle.type = SDL_EVENT_KEY_DOWN;
        require(SDL_PushEvent(&toggle) && Input::instance().pollEvents(), "could not retry autoplay toggle");
        live.handleInput();
        toggle.type = SDL_EVENT_KEY_UP;
        require(SDL_PushEvent(&toggle) && Input::instance().pollEvents(), "could not release autoplay retry");
        require(live.makeHumanTurnContext().controlMode == BattleState::PlayerControlMode::AI,
                "control switched in the middle of an automated action");
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::ResolvingHits; ++i)
            live.update(0.1f);
        require(liveCtx.pendingResolution == BattleState::PendingResolution::ResolvingHits &&
                    liveMenu.attackResolution.pendingSkillId() == "thunder_jolt",
                "autoplay did not choose the available skill");
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::None; ++i)
            live.update(0.1f);
        require(liveCtx.pendingResolution == BattleState::PendingResolution::None &&
                    actor->getMajorAction() == MajorAction::Skill && actor->getCurrentMp() == 4 &&
                    liveCtx.session.getCurrentUnit() == liveCtx.session.getUnitPtrs()[1],
                "autoplay skill did not spend resources and advance exactly once");
        {
            auto &testSkills = const_cast<std::unordered_map<std::string, SkillData> &>(liveCtx.skillDB);
            SkillData &basic = testSkills.at("basic_attack");
            const bool originalNeverMiss = basic.neverMiss;
            basic.neverMiss = true;
            liveCtx.session.init({UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{0, 0}, .team = 0},
                                  UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 0}, .team = 2},
                                  UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 4}, .team = 2}});
            Unit *victim = liveCtx.session.getUnitPtrs()[1];
            victim->setCurrentHp(1);
            int autoplayDeaths = 0;
            BattleDefinition deathEvents;
            deathEvents.events.push_back(BattleEvent{
                .trigger = BattleTriggerType::OnUnitDeath,
                .actions = {BattleEventAction{.type = BattleActionType::PlayAnimation, .text = "death"}}});
            liveCtx.eventSystem.initialize(deathEvents, BattleEventSystem::Callbacks{
                .playAnimation = [&autoplayDeaths](const std::string &) { ++autoplayDeaths; }});
            live.processCurrentTurn();
            for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::None; ++i)
                live.update(0.1f);
            basic.neverMiss = originalNeverMiss;
            require(victim->isDead() && autoplayDeaths == 1,
                    "autoplay basic attack did not report the enemy death exactly once");
        }
        liveCtx.floatingText.clear();
        toggle.type = SDL_EVENT_KEY_DOWN;
        require(SDL_PushEvent(&toggle) && Input::instance().pollEvents(), "could not return to human control");
        live.handleInput();
        toggle.type = SDL_EVENT_KEY_UP;
        require(SDL_PushEvent(&toggle) && Input::instance().pollEvents(), "could not release control toggle");
        liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 0}, .team = 0}});
        actor = liveCtx.session.getUnitPtrs()[0];
#endif
        liveCtx.pendingActor = actor;
        liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
        liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
        liveCtx.turnTimer = 0.f;
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::ResolvingHits; ++i)
            live.update(0.1f);
        require(liveCtx.pendingResolution == BattleState::PendingResolution::ResolvingHits &&
                    liveMenu.attackResolution.pendingSkillId() == "thunder_jolt",
                "live enemy turn did not begin its authored skill");
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::None; ++i)
            live.update(0.1f);
        require(liveCtx.pendingResolution == BattleState::PendingResolution::None &&
                    actor->getCurrentMp() == 4 && actor->getMajorAction() == MajorAction::Skill &&
                    actor->getPosition() == Vec2i{1, 0} &&
                    actor->getMoveRangeLeft() == 0 &&
                    liveCtx.session.getCurrentUnit() == liveCtx.session.getUnitPtrs()[1],
                "live enemy skill did not finish, spend resources, and advance once");
        {
            std::ifstream input("assets/units/soldier.json");
            require(input.good(), "could not read basic-attack fixture template");
            nlohmann::json unit = nlohmann::json::parse(input);
            unit["skills"] = nlohmann::json::array({"thunder_jolt"});
            unit["attack"] = 50;
            std::ofstream output(unitFile);
            output << unit;
            require(output.good(), "could not write basic-attack fixture template");
        }
        liveCtx.grid = Grid(5, 5);
        liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 0}, .team = 0},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{3, 0}, .team = 0}});
        actor = liveCtx.session.getUnitPtrs()[0];
        player = liveCtx.session.getUnitPtrs()[1];
        player->applyStatMod(StatKind::Evasion, -100, 3);
        liveCtx.pendingActor = actor;
        liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
        liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
        liveCtx.turnTimer = 0.f;
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::None; ++i)
            live.update(0.1f);
        require(liveCtx.pendingResolution == BattleState::PendingResolution::None &&
                    actor->getPosition() == Vec2i{0, 0} && actor->getMajorAction() == MajorAction::Attack &&
                    actor->getCurrentMp() == 8 && player->getCurrentHp() < player->getMaxHp(),
                "live enemy did not execute its stronger basic attack");
        {
            std::ifstream input("assets/units/soldier.json");
            require(input.good(), "could not read healing fixture template");
            nlohmann::json unit = nlohmann::json::parse(input);
            unit["skills"] = nlohmann::json::array({"heal"});
            std::ofstream output(unitFile);
            output << unit;
            require(output.good(), "could not write healing fixture template");
        }
        liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 4}, .team = 0}});
        actor = liveCtx.session.getUnitPtrs()[0];
        ally = liveCtx.session.getUnitPtrs()[1];
        ally->setCurrentHp(1);
        liveCtx.pendingActor = actor;
        liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
        liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
        liveCtx.turnTimer = 0.f;
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::ResolvingHits; ++i)
            live.update(0.1f);
        require(liveCtx.pendingResolution == BattleState::PendingResolution::ResolvingHits &&
                    liveMenu.attackResolution.pendingSkillId() == "heal",
                "live enemy turn did not begin its healing skill");
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::None; ++i)
            live.update(0.1f);
        require(ally->getCurrentHp() == 14 && actor->getCurrentMp() == 5 &&
                    actor->getMajorAction() == MajorAction::Skill &&
                    actor->getMoveRangeLeft() == 0 && liveCtx.session.getCurrentUnit() == ally,
                "live enemy healing did not apply, charge, and advance once");
        liveCtx.grid = Grid(5, 5);
        liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 4}, .team = 0}});
        actor = liveCtx.session.getUnitPtrs()[0];
        ally = liveCtx.session.getUnitPtrs()[1];
        ally->setCurrentHp(1);
        liveCtx.pendingActor = actor;
        liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
        liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
        liveCtx.turnTimer = 0.f;
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::ResolvingHits; ++i)
            live.update(0.1f);
        require(liveCtx.pendingResolution == BattleState::PendingResolution::ResolvingHits &&
                    actor->getPosition() == Vec2i{1, 0} &&
                    liveMenu.attackResolution.pendingSkillId() == "heal",
                "live enemy did not move into healing range");
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::None; ++i)
            live.update(0.1f);
        require(ally->getCurrentHp() == 14 && actor->getCurrentMp() == 5 &&
                    actor->getMoveRangeLeft() == 0 && liveCtx.session.getCurrentUnit() == ally,
                "live move-to-heal did not finish, charge, and advance once");
        liveCtx.grid = Grid(5, 5);
        liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 4}, .team = 0}});
        actor = liveCtx.session.getUnitPtrs()[0];
        ally = liveCtx.session.getUnitPtrs()[1];
        ally->setCurrentHp(1);
        liveCtx.pendingActor = actor;
        liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
        liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
        liveCtx.turnTimer = 0.f;
        live.update(0.1f);
        require(live.movementAnimation().isAnimating(), "enemy did not start its planned healing move");
        actor->setCurrentMp(0);
        live.movementAnimation().update(10.f);
        require(ally->getCurrentHp() == 1 && actor->getCurrentMp() == 0 &&
                    actor->getMajorAction() == MajorAction::None && actor->getMoveRangeLeft() == 0 &&
                    liveCtx.session.getCurrentUnit() == ally,
                "enemy executed an unaffordable heal after moving");
        liveCtx.grid = Grid(5, 5);
        liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 4}, .team = 0}});
        actor = liveCtx.session.getUnitPtrs()[0];
        ally = liveCtx.session.getUnitPtrs()[1];
        ally->setCurrentHp(1);
        liveCtx.pendingActor = actor;
        liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
        liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
        liveCtx.turnTimer = 0.f;
        live.update(0.1f);
        require(live.movementAnimation().isAnimating(), "enemy did not start its planned move before death");
        liveCtx.session.applyKo(*actor);
        live.movementAnimation().update(10.f);
        require(actor->isDead() && ally->getCurrentHp() == 1 && actor->getCurrentMp() == 8 &&
                    actor->getMajorAction() == MajorAction::None &&
                    liveCtx.pendingResolution == BattleState::PendingResolution::None &&
                    liveCtx.session.getCurrentUnit() == ally,
                "enemy executed an action after dying during movement");
        liveCtx.grid = Grid(5, 5);
        liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 4}, .team = 0}});
        actor = liveCtx.session.getUnitPtrs()[0];
        ally = liveCtx.session.getUnitPtrs()[1];
        player = liveCtx.session.getUnitPtrs()[2];
        ally->setCurrentHp(1);
        liveCtx.pendingActor = actor;
        liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
        liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
        liveCtx.turnTimer = 0.f;
        live.update(0.1f);
        require(live.movementAnimation().isAnimating(), "enemy did not start its move before target death");
        liveCtx.session.applyKo(*ally);
        live.movementAnimation().update(10.f);
        require(ally->isDead() && actor->getCurrentMp() == 8 &&
                    actor->getMajorAction() == MajorAction::None &&
                    liveCtx.pendingResolution == BattleState::PendingResolution::None,
                "enemy executed a heal after its target died during movement");
        live.update(0.1f);
        require(liveCtx.session.getCurrentUnit() == player,
                "battle did not skip the dead target's next turn");
        liveCtx.grid = Grid(5, 5);
        liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{2, 0}, .team = 0}});
        actor = liveCtx.session.getUnitPtrs()[0];
        ally = liveCtx.session.getUnitPtrs()[1];
        ally->setCurrentHp(1);
        liveCtx.pendingActor = actor;
        liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
        liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
        liveCtx.turnTimer = 0.f;
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::ResolvingHits; ++i)
            live.update(0.1f);
        require(liveCtx.pendingResolution == BattleState::PendingResolution::ResolvingHits &&
                    actor->getPosition() == Vec2i{0, 0} &&
                    liveMenu.attackResolution.pendingSkillId() == "heal",
                "live enemy did not prioritize the more useful heal");
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::None; ++i)
            live.update(0.1f);
        require(ally->getCurrentHp() == 14 && actor->getCurrentMp() == 5 &&
                    actor->getMajorAction() == MajorAction::Skill && liveCtx.session.getCurrentUnit() == ally,
                "live prioritized heal did not resolve and advance once");
        {
            auto &testSkills = const_cast<std::unordered_map<std::string, SkillData> &>(liveCtx.skillDB);
            SkillData &heal = testSkills.at("heal");
            const SkillData originalHeal = heal;
            struct RestoreSkill
            {
                SkillData &skill;
                const SkillData original;
                ~RestoreSkill() { skill = original; }
            } restore{heal, originalHeal};
            heal.area = 1;
            heal.effectTypes.push_back(SkillEffectType::Buff);
            heal.statKey = "defense";
            heal.statAmount = 2;
            heal.buffTurns = 2;
            liveCtx.grid = Grid(5, 5);
            liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                                  UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 0}, .team = 2},
                                  UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{2, 1}, .team = 2},
                                  UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 4}, .team = 0}});
            actor = liveCtx.session.getUnitPtrs()[0];
            ally = liveCtx.session.getUnitPtrs()[1];
            Unit *secondAlly = liveCtx.session.getUnitPtrs()[2];
            ally->setCurrentHp(1);
            secondAlly->setCurrentHp(1);
            liveCtx.pendingActor = actor;
            liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
            liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
            liveCtx.turnTimer = 0.f;
            for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::ResolvingHits; ++i)
                live.update(0.1f);
            require(liveCtx.pendingResolution == BattleState::PendingResolution::ResolvingHits &&
                        liveMenu.attackResolution.pendingSkillId() == "heal" &&
                        liveMenu.attackResolution.pendingAttack().targets().size() >= 2,
                    "live enemy did not plan its area heal");
            for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::None; ++i)
                live.update(0.1f);
            require(ally->getCurrentHp() == 14 && secondAlly->getCurrentHp() == 14 &&
                        ally->activeStatMod(StatKind::Defense) == 2 &&
                        secondAlly->activeStatMod(StatKind::Defense) == 2 &&
                        actor->getCurrentMp() == 5 && liveCtx.session.getCurrentUnit() == ally,
                    "live mixed area heal did not heal and buff both allies or advance once");
        }
        {
            std::ifstream input("assets/units/soldier.json");
            require(input.good(), "could not read area fixture template");
            nlohmann::json unit = nlohmann::json::parse(input);
            unit["skills"] = nlohmann::json::array({"fireball"});
            std::ofstream output(unitFile);
            output << unit;
            require(output.good(), "could not write area fixture template");
        }
        liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{2, 1}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{2, 0}, .team = 0}});
        actor = liveCtx.session.getUnitPtrs()[0];
        ally = liveCtx.session.getUnitPtrs()[1];
        player = liveCtx.session.getUnitPtrs()[2];
        const int allyHp = ally->getCurrentHp();
        liveCtx.pendingActor = actor;
        liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
        liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
        liveCtx.turnTimer = 0.f;
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::ResolvingHits; ++i)
            live.update(0.1f);
        const auto &area = liveMenu.attackResolution.pendingAttack();
        require(liveCtx.pendingResolution == BattleState::PendingResolution::ResolvingHits &&
                    liveMenu.attackResolution.pendingSkillId() == "fireball" &&
                    area.center() != player->getPosition() &&
                    area.targets().size() == 1 && area.targets().front() == player,
                "live enemy area cast did not preserve its safe center");
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::None; ++i)
            live.update(0.1f);
        require(liveCtx.pendingResolution == BattleState::PendingResolution::None &&
                    ally->getCurrentHp() == allyHp && actor->getCurrentMp() == 3 &&
                    actor->getMajorAction() == MajorAction::Skill &&
                    liveCtx.session.getCurrentUnit() == ally,
                "live enemy area cast did not finish safely and advance once");
        liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 3}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 2}, .team = 0}});
        actor = liveCtx.session.getUnitPtrs()[0];
        ally = liveCtx.session.getUnitPtrs()[1];
        player = liveCtx.session.getUnitPtrs()[2];
        liveCtx.pendingActor = actor;
        liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
        liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
        liveCtx.turnTimer = 0.f;
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::ResolvingHits; ++i)
            live.update(0.1f);
        const auto &movedArea = liveMenu.attackResolution.pendingAttack();
        require(liveCtx.pendingResolution == BattleState::PendingResolution::ResolvingHits &&
                    actor->getPosition() != Vec2i{0, 0} &&
                    liveMenu.attackResolution.pendingSkillId() == "fireball" &&
                    movedArea.targets().size() == 1 && movedArea.targets().front() == player,
                "live enemy failed to move and preserve its safe area cast");
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::None; ++i)
            live.update(0.1f);
        require(liveCtx.pendingResolution == BattleState::PendingResolution::None &&
                    ally->getCurrentHp() == allyHp && actor->getCurrentMp() == 3 &&
                    liveCtx.session.getCurrentUnit() == ally,
                "live move-to-area cast did not finish safely and advance once");
        {
            std::ifstream input("assets/units/soldier.json");
            require(input.good(), "could not read buff fixture template");
            nlohmann::json unit = nlohmann::json::parse(input);
            unit["skills"] = nlohmann::json::array({"valor"});
            std::ofstream output(unitFile);
            output << unit;
            require(output.good(), "could not write buff fixture template");
        }
        liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 4}, .team = 0}});
        actor = liveCtx.session.getUnitPtrs()[0];
        ally = liveCtx.session.getUnitPtrs()[1];
        liveCtx.pendingActor = actor;
        liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
        liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
        liveCtx.turnTimer = 0.f;
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::ResolvingHits; ++i)
            live.update(0.1f);
        require(liveCtx.pendingResolution == BattleState::PendingResolution::ResolvingHits &&
                    liveMenu.attackResolution.pendingSkillId() == "valor",
                "live enemy did not choose its buff");
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::None; ++i)
            live.update(0.1f);
        require(actor->hasStatus(StatusType::AttackUp) && actor->getCurrentMp() == 6 &&
                    actor->getMajorAction() == MajorAction::Skill &&
                    liveCtx.session.getCurrentUnit() == ally,
                "live enemy buff failed to apply or advance");
        {
            std::ifstream input("assets/units/soldier.json");
            require(input.good(), "could not read mixed-support fixture template");
            nlohmann::json unit = nlohmann::json::parse(input);
            unit["skills"] = nlohmann::json::array({"heal", "valor"});
            std::ofstream output(unitFile);
            output << unit;
            require(output.good(), "could not write mixed-support fixture template");
        }
        {
            auto &testSkills = const_cast<std::unordered_map<std::string, SkillData> &>(liveCtx.skillDB);
            SkillData &valor = testSkills.at("valor");
            const SkillData originalValor = valor;
            struct RestoreSkill
            {
                SkillData &skill;
                const SkillData original;
                ~RestoreSkill() { skill = original; }
            } restore{valor, originalValor};
            valor.targetAllUnits = true;
            liveCtx.grid = Grid(5, 5);
            liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                                  UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{1, 0}, .team = 2},
                                  UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{0, 1}, .team = 2},
                                  UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 4}, .team = 0}});
            actor = liveCtx.session.getUnitPtrs()[0];
            ally = liveCtx.session.getUnitPtrs()[1];
            actor->setCurrentHp(actor->getMaxHp() - 1);
            ally->setCurrentHp(ally->getMaxHp() - 1);
            liveCtx.pendingActor = actor;
            liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
            liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
            liveCtx.turnTimer = 0.f;
            for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::ResolvingHits; ++i)
                live.update(0.1f);
            require(liveCtx.pendingResolution == BattleState::PendingResolution::ResolvingHits &&
                        liveMenu.attackResolution.pendingSkillId() == "valor",
                    "live enemy replaced its selected global buff with healing");
            for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::None; ++i)
                live.update(0.1f);
            require(actor->hasStatus(StatusType::AttackUp) && ally->hasStatus(StatusType::AttackUp) &&
                        actor->getCurrentHp() == actor->getMaxHp() - 1 && actor->getCurrentMp() == 6 &&
                        liveCtx.session.getCurrentUnit() == ally,
                    "live global buff did not resolve and advance once");
        }
        {
            std::ifstream input("assets/units/soldier.json");
            require(input.good(), "could not read debuff fixture template");
            nlohmann::json unit = nlohmann::json::parse(input);
            unit["skills"] = nlohmann::json::array({"sunder"});
            std::ofstream output(unitFile);
            output << unit;
            require(output.good(), "could not write debuff fixture template");
        }
        liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{2, 0}, .team = 0}});
        actor = liveCtx.session.getUnitPtrs()[0];
        player = liveCtx.session.getUnitPtrs()[1];
        actor->applyStatMod(StatKind::Magic, 100, 3);
        player->applyStatMod(StatKind::Evasion, -100, 3);
        actor->exhaustMovement();
        const int beforeDebuffHp = player->getCurrentHp();
        liveCtx.pendingActor = actor;
        liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
        liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
        liveCtx.turnTimer = 0.f;
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::ResolvingHits; ++i)
            live.update(0.1f);
        require(liveCtx.pendingResolution == BattleState::PendingResolution::ResolvingHits &&
                    liveMenu.attackResolution.pendingSkillId() == "sunder",
                "live enemy did not choose its pure debuff");
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::None; ++i)
            live.update(0.1f);
        require(player->getCurrentHp() == beforeDebuffHp && actor->getCurrentMp() == 5 &&
                    actor->getMajorAction() == MajorAction::Skill &&
                    liveCtx.session.getCurrentUnit() == player,
                "live enemy debuff caused damage or failed to advance");
        {
            auto &testSkills = const_cast<std::unordered_map<std::string, SkillData> &>(liveCtx.skillDB);
            SkillData &sunder = testSkills.at("sunder");
            const SkillData originalSunder = sunder;
            struct RestoreSkill
            {
                SkillData &skill;
                const SkillData original;
                ~RestoreSkill() { skill = original; }
            } restore{sunder, originalSunder};
            sunder.targetAllEnemies = true;
            sunder.neverMiss = true;
            sunder.statuses.front().chance = 100;
            liveCtx.grid = Grid(5, 5);
            liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                                  UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{3, 0}, .team = 0},
                                  UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 0}, .team = 0}});
            actor = liveCtx.session.getUnitPtrs()[0];
            player = liveCtx.session.getUnitPtrs()[1];
            Unit *secondPlayer = liveCtx.session.getUnitPtrs()[2];
            const int playerHp = player->getCurrentHp();
            const int secondPlayerHp = secondPlayer->getCurrentHp();
            actor->exhaustMovement();
            liveCtx.pendingActor = actor;
            liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
            liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
            liveCtx.turnTimer = 0.f;
            for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::ResolvingHits; ++i)
                live.update(0.1f);
            require(liveCtx.pendingResolution == BattleState::PendingResolution::ResolvingHits &&
                        liveMenu.attackResolution.pendingSkillId() == "sunder" &&
                        liveMenu.attackResolution.pendingAttack().targets().size() == 2,
                    "live enemy did not select both targets for its global debuff");
            for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::None; ++i)
                live.update(0.1f);
            require(player->hasStatus(StatusType::ArmorDown) && secondPlayer->hasStatus(StatusType::ArmorDown) &&
                        player->getCurrentHp() == playerHp && secondPlayer->getCurrentHp() == secondPlayerHp &&
                        actor->getCurrentMp() == 5 && liveCtx.session.getCurrentUnit() == player,
                    "live global debuff did not resolve on both targets and advance once");
            liveCtx.grid = Grid(5, 5);
            liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                                  UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{3, 0}, .team = 0},
                                  UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{4, 0}, .team = 0}});
            actor = liveCtx.session.getUnitPtrs()[0];
            player = liveCtx.session.getUnitPtrs()[1];
            secondPlayer = liveCtx.session.getUnitPtrs()[2];
            actor->exhaustMovement();
            liveCtx.pendingActor = actor;
            liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
            liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
            liveCtx.turnTimer = 0.f;
            for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::ResolvingHits; ++i)
                live.update(0.1f);
            require(liveCtx.pendingResolution == BattleState::PendingResolution::ResolvingHits,
                    "live global debuff failed to begin before target invalidation");
            liveCtx.session.applyKo(*secondPlayer);
            for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::None; ++i)
                live.update(0.1f);
            require(player->hasStatus(StatusType::ArmorDown) && secondPlayer->isDead() &&
                        !secondPlayer->hasStatus(StatusType::ArmorDown) && actor->getCurrentMp() == 5 &&
                        liveCtx.session.getCurrentUnit() == player,
                    "live global debuff affected a target that died during playback");
            sunder.targetAllEnemies = false;
            sunder.area = 1;
            liveCtx.grid = Grid(5, 5);
            liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                                  UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{2, 0}, .team = 0},
                                  UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{2, 1}, .team = 0}});
            actor = liveCtx.session.getUnitPtrs()[0];
            player = liveCtx.session.getUnitPtrs()[1];
            secondPlayer = liveCtx.session.getUnitPtrs()[2];
            actor->exhaustMovement();
            liveCtx.pendingActor = actor;
            liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
            liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
            liveCtx.turnTimer = 0.f;
            for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::ResolvingHits; ++i)
                live.update(0.1f);
            require(liveCtx.pendingResolution == BattleState::PendingResolution::ResolvingHits &&
                        liveMenu.attackResolution.pendingSkillId() == "sunder" &&
                        liveMenu.attackResolution.pendingAttack().targets().size() == 2,
                    "live enemy did not select a safe area debuff");
            for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::None; ++i)
                live.update(0.1f);
            require(player->hasStatus(StatusType::ArmorDown) && secondPlayer->hasStatus(StatusType::ArmorDown) &&
                        player->getCurrentHp() == playerHp && secondPlayer->getCurrentHp() == secondPlayerHp &&
                        actor->getCurrentMp() == 5 && liveCtx.session.getCurrentUnit() == player,
                    "live area debuff did not resolve on both targets and advance once");
        }
        {
            std::ifstream input("assets/units/soldier.json");
            require(input.good(), "could not read KO fixture template");
            nlohmann::json unit = nlohmann::json::parse(input);
            unit["skills"] = nlohmann::json::array({"debug_oneshot"});
            std::ofstream output(unitFile);
            output << unit;
            require(output.good(), "could not write KO fixture template");
        }
        liveCtx.session.init({UnitSpawn{.unitFilePath = unitFile.string(), .startPos = Vec2i{0, 0}, .team = 2},
                              UnitSpawn{.unitFilePath = "assets/units/soldier.json", .startPos = Vec2i{2, 0}, .team = 0}});
        actor = liveCtx.session.getUnitPtrs()[0];
        player = liveCtx.session.getUnitPtrs()[1];
        liveCtx.pendingActor = actor;
        liveCtx.pendingResolution = BattleState::PendingResolution::EnemyAction;
        liveCtx.turnState = BattleState::TurnState::WaitingForAnimation;
        liveCtx.turnTimer = 0.f;
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::ResolvingHits; ++i)
            live.update(0.1f);
        require(liveCtx.pendingResolution == BattleState::PendingResolution::ResolvingHits &&
                    liveMenu.attackResolution.pendingSkillId() == "debug_oneshot",
                "live enemy did not choose its KO-only skill");
        for (int i = 0; i < 100 && liveCtx.pendingResolution != BattleState::PendingResolution::None; ++i)
            live.update(0.1f);
        require(player->isDead() && live.checkDefeat() &&
                    actor->getMajorAction() == MajorAction::Skill,
                "live enemy KO did not finish and trigger defeat");
        live.onExit();

        PartyContext &party = PartyContext::instance();
        party.resetForNewGame();
        party.setGold(100);
        party.inventory() = Inventory();
        const int rosterId = party.roster().units().front().instanceId;
        RosterUnit *roster = party.roster().findById(rosterId);
        require(roster != nullptr, "missing roster unit for battle rewards");
        roster->level = 1;
        roster->exp = 20;
        roster->skillPoints = 0;
        BattleState victory(machine, App::getRenderer(),
                            BattleRequest{.mapPath = "assets/maps/test_map.tmj"}, {});
        victory.onEnter();
        auto victoryCtx = victory.makeAttackResolutionContext();
        victoryCtx.session.init({UnitSpawn{.unitFilePath = roster->templatePath, .startPos = Vec2i{0, 0},
                                          .team = 0, .rosterInstanceId = rosterId},
                                 UnitSpawn{.unitFilePath = "assets/units/soldier.json",
                                          .startPos = Vec2i{1, 0}, .team = 2}});
        victory.update(1.f);
        BattleDefinition victoryEvents;
        victoryEvents.events.push_back(BattleEvent{
            .trigger = BattleTriggerType::OnVictory,
            .actions = {BattleEventAction{.type = BattleActionType::PlayAnimation, .text = "observe"}}});
        bool eventBeforeRewards = false;
        victoryCtx.eventSystem.initialize(victoryEvents, BattleEventSystem::Callbacks{
            .playAnimation = [&](const std::string &) {
                eventBeforeRewards = party.gold() == 100 && roster->level == 1 && roster->exp == 20;
            }});
        victoryCtx.session.applyKo(*victoryCtx.session.getUnitPtrs()[1]);
        victory.evaluateBattleResult();
        victory.updatePendingBattleEnd();
        victory.updatePendingBattleEnd();
        const Gear *ring = party.gearCatalog().findByKey("starter_ring");
        const Gear *boots = party.gearCatalog().findByKey("starter_boots");
        require(eventBeforeRewards, "victory event was emitted after rewards were finalized");
        require(ring && boots && party.gold() == 400 && party.inventory().quantity(ring->id) == 1 &&
                    party.inventory().quantity(boots->id) == 1 &&
                    roster->level == 3 && roster->exp == 10 && roster->skillPoints == 2,
                "battle victory failed to award gold, item, XP and level exactly once");
        victory.onExit();

        const int goldBeforeMissing = party.gold();
        const Inventory inventoryBeforeMissing = party.inventory();
        const auto questsBeforeMissing = party.questLog().toJson();
        BattleState missingRosterVictory(machine, App::getRenderer(),
                                         BattleRequest{.mapPath = "assets/maps/1v1_test.tmj"}, {});
        missingRosterVictory.onEnter();
        auto missingCtx = missingRosterVictory.makeAttackResolutionContext();
        constexpr int missingRosterId = 99999;
        missingCtx.session.init({UnitSpawn{.unitFilePath = roster->templatePath, .startPos = Vec2i{0, 0},
                                           .team = 0, .rosterInstanceId = missingRosterId},
                                 UnitSpawn{.unitFilePath = "assets/units/soldier.json",
                                           .startPos = Vec2i{1, 0}, .team = 2}});
        missingRosterVictory.update(1.f);
        missingCtx.session.applyKo(*missingCtx.session.getUnitPtrs()[1]);
        missingRosterVictory.evaluateBattleResult();
        missingRosterVictory.updatePendingBattleEnd();
        require(std::any_of(party.questLog().pendingXp().begin(), party.questLog().pendingXp().end(),
                            [](const QuestLog::PendingXp &xp) { return xp.rosterId == missingRosterId; }),
                "battle experience for a missing roster member was lost");
        missingRosterVictory.onExit();
        party.setGold(goldBeforeMissing);
        party.inventory() = inventoryBeforeMissing;
        require(party.questLog().fromJson(questsBeforeMissing), "could not restore reward fixture state");

        const fs::path directory = fs::temp_directory_path() /
                                   ("trpg-battle-reward-" +
                                    std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        require(fs::create_directory(directory), "could not create isolated battle reward directory");
        struct SaveFixture
        {
            fs::path directory;
            fs::path original = fs::current_path();
            ~SaveFixture()
            {
                std::error_code error;
                fs::current_path(original, error);
                fs::remove(directory / "user.dat", error);
                fs::remove(directory, error);
            }
        } saveFixture{directory};
        fs::current_path(directory);
        SaveManager &saves = SaveManager::instance();
        saves.loadIndex();
        require(saves.saveCampaign(party.roster(), party.party(), party.inventory(), 4, party.gold(),
                                   true, true, party.questLog().toJson()),
                "could not save battle rewards");
        CampaignSave saved;
        require(saves.loadLatestCampaign(saved), "could not load battle rewards");
        party.resetForNewGame();
        require(party.applyCampaign(saved), "could not restore battle rewards");
        roster = party.roster().findById(rosterId);
        require(roster && party.gold() == 400 && party.inventory().quantity(ring->id) == 1 &&
                    party.inventory().quantity(boots->id) == 1 &&
                    roster->level == 3 && roster->exp == 10 && roster->skillPoints == 2,
                "saved battle rewards did not survive campaign reload");
        party.setGold(std::numeric_limits<int>::max() - 100);
        roster->level = 39;
        roster->exp = 3890;
        roster->skillPoints = 0;
        fs::current_path(saveFixture.original);
        BattleState overflowVictory(machine, App::getRenderer(),
                                    BattleRequest{.mapPath = "assets/maps/test_map.tmj"}, {});
        overflowVictory.onEnter();
        auto overflowCtx = overflowVictory.makeAttackResolutionContext();
        overflowCtx.session.init({UnitSpawn{.unitFilePath = roster->templatePath, .startPos = Vec2i{0, 0},
                                             .team = 0, .rosterInstanceId = rosterId},
                                  UnitSpawn{.unitFilePath = "assets/units/soldier.json",
                                             .startPos = Vec2i{1, 0}, .team = 2}});
        overflowVictory.update(1.f);
        overflowCtx.session.applyKo(*overflowCtx.session.getUnitPtrs()[1]);
        overflowVictory.evaluateBattleResult();
        overflowVictory.updatePendingBattleEnd();
        overflowVictory.updatePendingBattleEnd();
        require(party.gold() == std::numeric_limits<int>::max() - 100 &&
                    party.questLog().pendingGold() == std::vector<int>{300},
                "overflowing battle gold was lost or awarded more than once");
        require(roster->level == 40 && roster->exp == 280 && roster->skillPoints == 1,
                "battle victory discarded experience after reaching the level cap");
        overflowVictory.onExit();
        fs::current_path(directory);
        require(saves.saveCampaign(party.roster(), party.party(), party.inventory(), 4, party.gold(),
                                   true, true, party.questLog().toJson()) &&
                    saves.loadLatestCampaign(saved),
                "could not save and reload pending battle gold");
        party.resetForNewGame();
        require(party.applyCampaign(saved) && party.questLog().pendingGold() == std::vector<int>{300},
                "pending battle gold did not survive disk reload");
        roster = party.roster().findById(rosterId);
        require(roster && roster->level == 40 && roster->exp == 280 && roster->skillPoints == 1,
                "level-cap experience did not survive disk reload");
        party.setGold(std::numeric_limits<int>::max() - 300);
        require(party.claimPendingRewards() == 1 && party.gold() == std::numeric_limits<int>::max() &&
                    party.claimPendingRewards() == 0,
                "pending battle gold was not claimed exactly once");
        roster->level = 1;
        roster->exp = 80;
        roster->skillPoints = std::numeric_limits<int>::max();
        fs::current_path(saveFixture.original);
        BattleState xpVictory(machine, App::getRenderer(),
                              BattleRequest{.mapPath = "assets/maps/test_map.tmj"}, {});
        xpVictory.onEnter();
        auto xpCtx = xpVictory.makeAttackResolutionContext();
        xpCtx.session.init({UnitSpawn{.unitFilePath = roster->templatePath, .startPos = Vec2i{0, 0},
                                      .team = 0, .rosterInstanceId = rosterId},
                            UnitSpawn{.unitFilePath = "assets/units/soldier.json",
                                      .startPos = Vec2i{1, 0}, .team = 2}});
        xpVictory.update(1.f);
        xpCtx.session.applyKo(*xpCtx.session.getUnitPtrs()[1]);
        xpVictory.evaluateBattleResult();
        xpVictory.updatePendingBattleEnd();
        require(roster->level == 1 && roster->exp == 80 &&
                    roster->skillPoints == std::numeric_limits<int>::max() &&
                    !party.questLog().pendingXp().empty(),
                "battle XP overflow changed progression or lost the reward");
        xpVictory.onExit();
        fs::current_path(directory);
        require(saves.saveCampaign(party.roster(), party.party(), party.inventory(), 4, party.gold(),
                                   true, true, party.questLog().toJson()) &&
                    saves.loadLatestCampaign(saved),
                "could not save pending battle experience");
        party.resetForNewGame();
        require(party.applyCampaign(saved), "could not reload pending battle experience");
        roster = party.roster().findById(rosterId);
        require(roster && roster->level == 1 && roster->exp == 80 &&
                    roster->skillPoints == std::numeric_limits<int>::max() &&
                    !party.questLog().pendingXp().empty(),
                "battle experience did not survive disk reload");
        roster->skillPoints = 0;
        require(party.claimPendingRewards() == 2 && roster->level == 3 && roster->exp == 70 &&
                    roster->skillPoints == 2 && party.claimPendingRewards() == 0,
                "saved battle experience was not claimed exactly once");
        require(roster->skills.learnOrUpgrade("heal", roster->skillPoints) &&
                    roster->skills.learnOrUpgrade("heal", roster->skillPoints) &&
                    roster->skills.equip("heal"),
                "could not prepare saved combat loadout");
        const int allyRosterId = party.roster().units().at(1).instanceId;
        RosterUnit *savedAlly = party.roster().findById(allyRosterId);
        require(savedAlly != nullptr, "missing ally for saved combat loadout");
        savedAlly->level = 10;
        require(saves.saveCampaign(party.roster(), party.party(), party.inventory(), 4, party.gold(),
                                   true, true, party.questLog().toJson()) &&
                    saves.loadLatestCampaign(saved),
                "could not save combat loadout");
        party.resetForNewGame();
        require(party.applyCampaign(saved), "could not reload combat loadout");
        roster = party.roster().findById(rosterId);
        savedAlly = party.roster().findById(allyRosterId);
        require(roster && savedAlly && roster->skills.levelOf("heal") == 2 &&
                    roster->skills.isEquipped("heal"),
                "saved combat loadout did not survive reload");
        fs::current_path(saveFixture.original);
        BattleState loadoutBattle(machine, App::getRenderer(),
                                  BattleRequest{.mapPath = "assets/maps/1v1_test.tmj"}, {});
        loadoutBattle.onEnter();
        auto loadoutCtx = loadoutBattle.makeAttackResolutionContext();
        auto loadoutMenu = loadoutBattle.makeMenuContext();
        loadoutCtx.session.init({UnitSpawn{.unitFilePath = roster->templatePath, .startPos = Vec2i{0, 0},
                                           .team = 0, .rosterInstanceId = rosterId},
                                 UnitSpawn{.unitFilePath = savedAlly->templatePath, .startPos = Vec2i{1, 0},
                                           .team = 0, .rosterInstanceId = allyRosterId},
                                 UnitSpawn{.unitFilePath = "assets/units/soldier.json",
                                           .startPos = Vec2i{2, 0}, .team = 2}});
        Unit *savedCaster = loadoutCtx.session.getUnitPtrs()[0];
        Unit *savedTarget = loadoutCtx.session.getUnitPtrs()[1];
        const auto savedHeal = loadoutCtx.skillDB.find("heal");
        require(savedHeal != loadoutCtx.skillDB.end() &&
                    std::count(savedCaster->getSkillIds().begin(), savedCaster->getSkillIds().end(), "heal") == 1,
                "reloaded equipped heal was not available in battle");
        const HitContext savedPreview = loadoutBattle.makeHitContext(savedCaster, savedTarget, &savedHeal->second);
        require(savedPreview.basePower == 14 && savedTarget->getMaxHp() > 15 + savedCaster->getMagic(),
                "reloaded skill level did not reach an uncapped battle preview");
        savedTarget->setCurrentHp(1);
        const int savedMp = savedCaster->getCurrentMp();
        loadoutCtx.pendingActor = savedCaster;
        loadoutMenu.attackResolution.pendingSkillId() = savedHeal->first;
        loadoutMenu.attackResolution.prepare(savedCaster, savedTarget->getPosition(), savedTarget,
                                            &savedHeal->second, false);
        loadoutMenu.attackResolution.beginResolution(savedCaster, &savedHeal->second, true);
        loadoutMenu.attackResolution.processNextResult();
        loadoutMenu.attackResolution.processNextResult();
        require(savedTarget->getCurrentHp() == 15 + savedCaster->getMagic() &&
                    savedCaster->getCurrentMp() == savedMp - 3,
                "saved skill level or MP cost was not applied in battle resolution");
        loadoutBattle.onExit();
    }

    void testLegacySaveLoading()
    {
        namespace fs = std::filesystem;
        const auto directory = fs::temp_directory_path() /
                               ("trpg-legacy-save-" +
                                std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        require(fs::create_directory(directory), "could not create isolated legacy save directory");
        struct SaveFixture
        {
            fs::path directory;
            fs::path original = fs::current_path();
            ~SaveFixture()
            {
                std::error_code error;
                fs::current_path(original, error);
                fs::remove(directory / "user.dat", error);
                fs::remove(directory, error);
            }
        } saveFixture{directory};
        const auto legacyQueue = nlohmann::json::parse(R"({
            "v":1,
            "entries":[
                {"slot":0,"kind":0,"label":"legacy campaign","ts":1,"data":{
                    "formatVersion":1,"kind":0,"worldNodeId":4,
                    "roster":[{"instanceId":7,"templatePath":"assets/units/aria.json",
                               "customName":"Aria","recruited":true,"level":3,"exp":25,
                               "equippedGear":{"slots":[null],"accessories":[null]}}],
                    "party":[7],"inventory":{"capacity":20,"stacks":[]}}},
                {"slot":1,"kind":1,"label":"legacy battle","ts":1,"data":{
                    "formatVersion":1,"kind":1,"worldNodeId":4,
                    "roster":[{"instanceId":7,"templatePath":"assets/units/aria.json",
                               "customName":"Aria","recruited":true,"level":3,"exp":25,
                               "equippedGearSlots":[null],"equippedGearAccessories":[null]}],
                    "party":[7],"inventory":{"capacity":20,"stacks":[]},
                    "battle":{"legacyFixture":true}}}
            ]
        })");
        const auto legacyBytes = obfuscate(legacyQueue.dump());
        require(writeWholeFile(directory / "user.dat", std::string(legacyBytes.begin(), legacyBytes.end())),
                "could not write isolated legacy save");
        fs::current_path(directory);
        SaveManager &saves = SaveManager::instance();
        saves.loadIndex();
        fs::current_path(saveFixture.original);
        PartyContext &party = PartyContext::instance();
        party.ensureInitialized();
        CampaignSave legacyCampaign;
        require(saves.loadCampaign(0, legacyCampaign) && party.applyCampaign(legacyCampaign),
                "historical campaign save could not be loaded");
        const RosterUnit *legacyUnit = party.roster().findById(7);
        require(legacyUnit && legacyUnit->baseClass == BaseClass::Mage &&
                    legacyUnit->level == 3 && legacyUnit->exp == 25 &&
                    legacyUnit->skillPoints == 0 && party.party().memberIds() == std::vector<int>{7} &&
                    party.gold() == 0 && legacyCampaign.controlsTutorialShown &&
                    legacyCampaign.battleControlsTutorialShown,
                "historical campaign state or progression defaults changed on load");
        CampaignSave legacyBattle;
        nlohmann::json legacyBattlePayload;
        require(saves.loadBattle(1, legacyBattle, legacyBattlePayload) &&
                    legacyBattle.partyMemberIds == std::vector<int>{7} &&
                    legacyBattle.roster.size() == 1 && legacyBattle.roster[0].baseClass == BaseClass::Mage &&
                    legacyBattle.roster[0].level == 3 && legacyBattle.roster[0].exp == 25 &&
                    legacyBattlePayload.value("legacyFixture", false),
                "historical battle save could not be loaded");
    }

    void testBattleInspectionShowsLiveState()
    {
        require(SDL_Init(SDL_INIT_EVENTS), "SDL initialization failed");
        require(TTF_Init(), "font initialization failed");
        {
            std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
                SDL_CreateSurface(1280, 720, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface);
            require(surface != nullptr, "inspection test surface creation failed");
            std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> backend(
                SDL_CreateSoftwareRenderer(surface.get()), SDL_DestroyRenderer);
            require(backend != nullptr, "inspection test renderer creation failed");
            Renderer renderer(backend.get());
            renderer.setLogicalPresentation(1280, 720, Renderer::PresentationMode::Letterbox);
            std::unique_ptr<Font> font(renderer.loadFont("assets/fonts/PixeloidSans.ttf", 20.f));
            require(font != nullptr, "inspection test font failed to load");

            UnitData data{};
            data.name = "Test";
            data.race = Race::Human;
            data.gender = Gender::Female;
            data.maxHp = 100;
            data.maxMp = 30;
            Unit unit(data, getRaceData(data.race), getGenderData(data.gender), Vec2i{0, 0});
            GearStatModifiers gearStats{};
            gearStats.maxHp = 20;
            gearStats.maxMp = 5;
            Gear gear(ItemDefinition{}, GearSlot::Body, false, WeaponHandedness::OneHanded,
                      false, AccessorySubtype::Ring, gearStats);
            EquipmentLoadout loadout{};
            loadout.slots[static_cast<std::size_t>(GearSlot::Body)] = &gear;
            unit.setResolvedEquipmentLoadout(loadout);
            GearCatalog catalog;
            const auto render = [&]()
            {
                renderer.clear(Color{0, 0, 0, 255});
                UnitDetailWindow window(WindowId::BattleInspect, unit, catalog);
                window.setFont(font.get());
                window.render(&renderer);
                renderer.present();
                const auto *pixels = static_cast<const unsigned char *>(surface->pixels);
                return std::vector<unsigned char>(pixels, pixels + surface->pitch * surface->h);
            };
            const auto healthy = render();
            unit.setCurrentHp(40);
            unit.setCurrentMp(7);
            const auto injured = render();
            require(injured != healthy, "battle inspection hid current HP and MP");
            renderer.clear(Color{0, 0, 0, 255});
            renderer.setBlendMode(Renderer::BlendMode::Blend);
            renderer.setDrawColor(UITheme::PopupBG);
            renderer.fillRect(Rectf{40.f, 32.f, 1200.f, 656.f});
            UnitPortrait::render(&renderer, font.get(), unit, Vec2f{64.f, 50.f},
                                 UnitPortrait::PortraitStyle{.team = unit.getTeam()});
            renderer.present();
            const auto *pixels = static_cast<const unsigned char *>(surface->pixels);
            for (int y = 52; y < 164; ++y)
            {
                for (int x = 65; x < 333; ++x)
                {
                    const std::size_t offset =
                        static_cast<std::size_t>(y * surface->pitch + x * 4);
                    for (int channel = 0; channel < 4; ++channel)
                        require(injured[offset + channel] == pixels[offset + channel],
                                "battle inspection portrait disagrees with the live unit");
                }
            }
            unit.applyStatus(StatusType::Poison, 3, 5);
            const auto poisoned = render();
            require(poisoned != injured, "battle inspection hid the active status");
            unit.applyStatMod(StatKind::Attack, 9, 3);
            require(render() != poisoned, "battle inspection hid the temporary stat modifier");

            UnitData otherData = data;
            otherData.name = "Enemy";
            Unit other(otherData, getRaceData(data.race), getGenderData(data.gender), Vec2i{1, 0});
            UnitPanelWindow panel(WindowId::BattleUnitPanel);
            panel.setFont(font.get());
            panel.setSingle(&unit);
            panel.setCombatHudVisible(true);
            const auto renderQueue = [&]()
            {
                renderer.clear(Color{0, 0, 0, 255});
                panel.render(&renderer);
                renderer.present();
                const auto *pixels = static_cast<const unsigned char *>(surface->pixels);
                std::vector<unsigned char> region;
                for (int y = 10; y < 150; ++y)
                {
                    const auto *begin = pixels + y * surface->pitch + 960 * 4;
                    region.insert(region.end(), begin, begin + 310 * 4);
                }
                return region;
            };
            const auto noQueue = renderQueue();
            panel.setUpcomingTurns({TurnEntry{&unit, 0.f}, TurnEntry{&other, 1.f}});
            const auto queue = renderQueue();
            require(queue != noQueue, "combat HUD did not render the upcoming turns");
            other.kill();
            panel.setUpcomingTurns({TurnEntry{&unit, 0.f}, TurnEntry{&other, 1.f}});
            const auto defeatedTurn = renderQueue();
            panel.setUpcomingTurns({TurnEntry{&unit, 0.f}});
            require(renderQueue() == defeatedTurn, "combat HUD showed a defeated unit as an upcoming turn");
            panel.setUpcomingTurns({});
            require(renderQueue() == noQueue, "combat HUD retained a cleared turn preview");

            RosterUnit scout;
            scout.instanceId = 9911;
            scout.templatePath = "assets/units/soldier.json";
            scout.baseClass = BaseClass::Scout;
            scout.skills = SkillProgression(BaseClass::Scout, PromotionClass::None);
            int points = 6;
            for (const char *id : {"slash", "fireball", "valor", "sunder", "venom_strike", "thunder_jolt"})
                require(scout.skills.learnOrUpgrade(id, points), "could not prepare skill display test");
            for (const char *id : {"slash", "fireball", "valor", "sunder", "venom_strike"})
                require(scout.skills.equip(id), "could not fill skill display slots");
            RosterSystem roster;
            roster.setUnits({scout});
            SkillProgressionWindow skills(WindowId::PartySkills, *roster.findById(9911), roster);
            skills.setFont(font.get());
            const auto press = [&](SDL_Scancode code)
            {
                SDL_Event event{};
                event.type = SDL_EVENT_KEY_DOWN;
                event.key.scancode = code;
                require(SDL_PushEvent(&event), "could not queue skill display input");
                Input &input = Input::instance();
                require(input.pollEvents(), "unexpected quit while testing skill display");
                skills.update(0.016f);
                skills.handleInput(input);
                event.type = SDL_EVENT_KEY_UP;
                require(SDL_PushEvent(&event), "could not release skill display input");
                require(input.pollEvents(), "unexpected quit while releasing skill display input");
                skills.update(0.016f);
                skills.handleInput(input);
            };
            press(SDL_SCANCODE_TAB);
            for (int i = 0; i < 5; ++i)
                press(SDL_SCANCODE_DOWN);
            const auto renderSkillAction = [&]()
            {
                renderer.clear(Color{0, 0, 0, 255});
                skills.render(&renderer);
                renderer.present();
                const auto *pixels = static_cast<const unsigned char *>(surface->pixels);
                std::vector<unsigned char> region;
                for (int y = 292; y < 322; ++y)
                {
                    const auto *begin = pixels + y * surface->pitch + 1086 * 4;
                    region.insert(region.end(), begin, begin + 118 * 4);
                }
                return region;
            };
            const auto fullSlots = renderSkillAction();
            require(roster.findById(9911)->skills.unequip("slash"), "could not free skill display slot");
            require(renderSkillAction() != fullSlots,
                    "skill window did not indicate that active slots were full");
        }
        TTF_Quit();
        SDL_Quit();
    }

    void testGearCategories()
    {
        const auto tabs = GearCategories::buildTabs({GearCategory::Shield, GearCategory::Sword, GearCategory::Shield});
        require(tabs.size() == 3, "tabs not deduplicated");
        require(tabs[0] == GearCategory::All, "All tab not first");
        require(tabs[1] == GearCategory::Sword && tabs[2] == GearCategory::Shield, "tabs not in enum order");
        require(GearCategories::buildTabs({}).size() == 1, "empty stock should only have All");

        require(GearCategories::cycle(0, -1, 3) == 2, "cycle did not wrap backwards");
        require(GearCategories::cycle(2, 1, 3) == 0, "cycle did not wrap forwards");
        require(GearCategories::cycle(0, 1, 0) == 0, "cycle with no tabs");

        require(GearCategories::matches(GearCategory::All, GearCategory::Bow), "All should match everything");
        require(GearCategories::matches(GearCategory::Bow, GearCategory::Bow), "same category should match");
        require(!GearCategories::matches(GearCategory::Bow, GearCategory::Mace), "different category matched");
    }

    void testAudio()
    {
        const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto path = std::filesystem::temp_directory_path() /
                          ("trpg-audio-test-" + std::to_string(suffix) + ".wav");
        struct RemoveFile
        {
            std::filesystem::path path;
            ~RemoveFile()
            {
                std::error_code error;
                std::filesystem::remove(path, error);
            }
        } cleanup{path};
        const unsigned char header[] = {
            'R', 'I', 'F', 'F', 0x64, 0x1f, 0, 0, 'W', 'A', 'V', 'E',
            'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0,
            0x40, 0x1f, 0, 0, 0x40, 0x1f, 0, 0, 1, 0, 8, 0,
            'd', 'a', 't', 'a', 0x40, 0x1f, 0, 0};
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char *>(header), sizeof(header));
        for (int i = 0; i < 8000; ++i)
            file.put(static_cast<char>(128));
        file.close();
        require(file.good(), "could not create test audio");
        AudioManager &audio = AudioManager::instance();
        require(audio.initialize(), "dummy audio initialization failed");
        audio.setVolumes(0.5f, 0.25f);
        require(audio.playEffect(path.string()), "effect playback failed");
        require(audio.playMusic(path.string()), "music playback failed");
        audio.stopMusic();
        require(!audio.playEffect("assets/audio/does_not_exist.wav"), "missing effect was accepted");
        audio.shutdown();
    }
}

int main(int argc, char **argv)
{
    try
    {
        if (argc == 2 && std::string(argv[1]) == "--corrupt-save")
        {
            testCorruptSaveIsNotOverwritten();
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--campaign-loop")
        {
            testCampaignRewardSaveLoad();
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--battle-integration")
        {
            testEnemySkillPlayback();
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--legacy-save")
        {
            testLegacySaveLoading();
            return 0;
        }
        testRepeat();
        testQuests();
        testBattleEventsResetOnInitialize();
        testLargeBattleKeepsUnitPointersValid();
        testFailedCampaignLoadIsAtomic();
        testPurchaseIsAtomic();
        testMalformedCampaignPayloadIsRejected();
        testInvalidProgressionCannotLoad();
        testRosterLoadoutReimportKeepsOnlyInnateAndEquippedSkills();
        testFailedSavePreservesQueue();
        testDeferredRewardRoundTrip();
        testDeferredGoldRoundTrip();
        testDeferredExperienceRoundTrip();
        testInterruptedSavePreservesFile();
        testSkillPointTransactions();
        testSkillLevelDescriptionsMatchCombatPower();
        testSkillEquipmentLimit();
        testShippedUnitSkillReferences();
        testWorldPathUsesCheapestRoute();
        testCamera();
        testTargetSelectionPan();
        testSmallMapCamera();
        testCameraWithOneFittingAxis();
        testTurnFocusAfterViewportExpansion();
        testBattleIntroTimingAndCamera();
        testBattleIntroViewportChange();
        testDeploymentLayoutHandoff();
        testCursorDeadZone();
        testTurnFocusAndTargetTracking();
        testMovementCameraFollow();
        testAllEnemyTargets();
        testEnemySelectsLegalAuthoredOffensiveSkill();
        testEnemyAreaSkillAccountsForFriendlyFire();
        testEnemyTargetTieDoesNotDependOnUnitOrder();
        testEnemyChoosesReachableSkillTarget();
        testEnemyMovesOnlyFarEnoughToCast();
        testEnemyHealsInjuredAllyWhenNoAttackIsAvailable();
        testEnemyBuffsAllyWhenNoAttackIsAvailable();
        testEnemyUsesSafeAreaHealing();
        testEnemyUsesSafeGlobalHealing();
        testEnemyDoesNotSpendMpOnEquivalentOverkill();
        testEnemyMovementTieUsesStableTileOrder();
        testWeightedMovementFindsCheapestRoute();
        testBattleInspectionShowsLiveState();
        testGearCategories();
        testAudio();
        std::cout << "game tests passed\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        AudioManager::instance().shutdown();
        std::cerr << error.what() << '\n';
        return 1;
    }
}
