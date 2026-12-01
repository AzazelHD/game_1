#include "battle/systems/BattleCameraController.h"
#include "battle/combat/PendingAttackController.h"
#include "battle/map/BattleMap.h"
#include "battle/map/Grid.h"
#include "battle/unit/Unit.h"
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
#include "ui/UIKeyRepeat.h"
#include "ui/UITheme.h"
#include "ui/UnitPortrait.h"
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
        const auto questFile = directory / "assets" / "quests" / "reward.json";
        {
            std::ofstream fixture(questFile);
            fixture << R"({"id":"reward_test","title":"Reward test","objective":{"type":"victory","nodeId":2},"reward":{"gold":80,"xp":20,"items":["starter_sword","starter_shield","unknown_item"]},"unlocks":[7]})";
        }
        fs::current_path(directory);
        PartyContext &ctx = PartyContext::instance();
        ctx.ensureInitialized();
        const int firstId = ctx.roster().units().at(0).instanceId;
        const int secondId = ctx.roster().units().at(1).instanceId;
        RosterUnit *first = ctx.roster().findById(firstId);
        RosterUnit *second = ctx.roster().findById(secondId);
        first->skillPoints = 5;
        require(first->skills.learnOrUpgrade("slash", first->skillPoints) &&
                    first->skills.learnOrUpgrade("slash", first->skillPoints) &&
                    first->skills.equip("slash"), "could not prepare first saved build");
        second->baseClass = BaseClass::Mage;
        second->skills.setClass(BaseClass::Mage, PromotionClass::None);
        second->skillPoints = 3;
        require(second->skills.learnOrUpgrade("heal", second->skillPoints) && second->skills.equip("heal"),
                "could not prepare second saved build");
        ctx.inventory() = Inventory(1);
        const ItemDefinition *sword = ctx.gearCatalog().findItem(1);
        require(sword && ctx.inventory().add(*sword, 1), "could not fill campaign inventory");
        const int beforeGold = ctx.gold();
        const int beforeXp = ctx.roster().units().front().exp;
        require(!ctx.questLog().isNodeUnlocked(7), "quest gate started unlocked");
        require(ctx.completeQuestsForNode(2, false).empty(), "defeat completed victory quest");
        require(ctx.completeQuestsForNode(2, true).size() == 1, "victory did not complete quest");
        require(ctx.questLog().isNodeUnlocked(7), "quest gate did not unlock");
        require(ctx.gold() == beforeGold + 80 && ctx.roster().units().front().exp == beforeXp + 20,
                "quest gold or XP not awarded once");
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
                    first->skills.isEquipped("slash") && second->skillPoints == 2 &&
                    second->skills.levelOf("heal") == 1 && second->skills.isEquipped("heal"),
                "distinct saved builds changed during campaign reload");
        UnitData firstTemplate;
        firstTemplate.skillIds = {"valor"};
        Unit battleUnit(firstTemplate, RaceData{}, GenderData{}, Vec2i{0, 0});
        battleUnit.importRosterProgression(first->skillPoints, first->skills);
        require(battleUnit.getSkillIds() == std::vector<std::string>{"valor", "slash"} &&
                    battleUnit.getSkillProgression().levelOf("slash") == 2,
                "reloaded build did not reach the battle unit");
        require(ctx.inventory().remove(1, 1) && ctx.claimPendingRewards() == 1 &&
                    ctx.inventory().quantity(1) == 1, "first pending reward was not delivered");
        require(ctx.inventory().remove(1, 1) && ctx.claimPendingRewards() == 1 &&
                    ctx.inventory().quantity(2) == 1, "second pending reward was not delivered");
        require(ctx.questLog().pendingRewards() == std::vector<std::string>{"unknown_item"} &&
                    ctx.claimPendingRewards() == 0,
                "unknown reward was lost or duplicated");
        fs::current_path(oldDirectory);
#if defined(_DEBUG)
        if (std::FILE *log = engine_log::latestRunFile())
            std::fclose(log);
        fs::remove(directory / "latest_debug_run.txt");
#endif
        fs::remove(directory / "user.dat");
        fs::remove(questFile);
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
        enemy.setCurrentMp(jolt.mpCost);
        require(EnemyAI::chooseOffensiveSkill(enemy, &anotherTarget, grid, map, units, skills, basic) != nullptr,
                "enemy could not use skill with exactly enough MP");
        enemy.setMajorAction(MajorAction::Attack);
        require(EnemyAI::chooseOffensiveSkill(enemy, &anotherTarget, grid, map, units, skills, basic) == nullptr,
                "enemy selected skill after using its action");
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
    }

    void testBattleInspectionShowsLiveState()
    {
        require(SDL_Init(0), "SDL initialization failed");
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
        testRepeat();
        testQuests();
        testFailedCampaignLoadIsAtomic();
        testPurchaseIsAtomic();
        testMalformedCampaignPayloadIsRejected();
        testInvalidProgressionCannotLoad();
        testRosterLoadoutReimportKeepsOnlyInnateAndEquippedSkills();
        testFailedSavePreservesQueue();
        testDeferredRewardRoundTrip();
        testInterruptedSavePreservesFile();
        testSkillPointTransactions();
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
