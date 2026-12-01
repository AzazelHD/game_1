#include "systems/PartyContext.h"

#include "data/SaveManager.h"
#include "engine/core/Log.h"
#include "inventory/Gear.h"
#include "inventory/GearCatalog.h"
#include "world/DefaultWorld.h"

#include <unordered_set>
#include <limits>

namespace
{
    template <typename TGear, typename... TArgs>
    void addDebugGearToCatalogAndInventory(PartyContext &partyContext, ItemId itemId, const char *key,
                                           const std::string &displayName, const char *description,
                                           int goldValue,
                                           TArgs &&...args)
    {
        // The catalog is a persistent dictionary of definitions — it may
        // already hold this item from an earlier session/New Game. Ensure it
        // exists, then always place a copy in the (freshly cleared) inventory.
        if (partyContext.gearCatalog().find(itemId) == nullptr)
        {
            auto gear = std::make_unique<TGear>(ItemDefinition{
                                                    .id = itemId,
                                                    .key = key,
                                                    .displayName = displayName,
                                                    .description = description,
                                                    .goldValue = goldValue,
                                                },
                                                std::forward<TArgs>(args)...);

            if (!partyContext.gearCatalog().add(std::move(gear)))
                return;
        }

        const Gear *catalogGear = partyContext.gearCatalog().find(itemId);
        if (catalogGear)
            (void)partyContext.inventory().add(*catalogGear, 1);
    }
}

PartyContext &PartyContext::instance()
{
    static PartyContext ctx;
    return ctx;
}

bool PartyContext::purchase(const ItemDefinition &item, int price)
{
    if (price <= 0 || m_gold < price || !m_inventory.add(item, 1))
        return false;
    m_gold -= price;
    return true;
}

bool PartyContext::receiveReward(const std::string &key)
{
    const Gear *gear = m_gearCatalog.findByKey(key);
    if (gear && m_inventory.add(*gear, 1))
        return true;
    m_questLog.addPendingReward(key);
    LOG_WARN("PartyContext", "Reward deferred (inventory full or unknown item): %s",
             key.empty() ? "<empty item key>" : key.c_str());
    return false;
}

std::size_t PartyContext::claimPendingRewards()
{
    auto &pending = m_questLog.pendingRewards();
    std::size_t count = 0;
    for (auto it = pending.begin(); it != pending.end();)
    {
        const Gear *gear = m_gearCatalog.findByKey(*it);
        if (gear && m_inventory.add(*gear, 1))
        {
            it = pending.erase(it);
            ++count;
        }
        else
            ++it;
    }
    return count;
}

void PartyContext::ensureInitialized()
{
    if (m_initialized)
        return;

    m_roster.ensureDefaultUnits();
    m_party.ensureDefaultFromRoster(m_roster);
    m_gold = kStartingGold;

    // 1. Shipped starting kit (runs in both Release and Debug)
    seedDefaultStartingInventory();

#if defined(_DEBUG) || !defined(NDEBUG)
    // 2. Debug/test seed (auto-runs in Debug builds only)
    seedDebugInventoryWithTestGear();
#endif

    // 3. Fresh campaign: open the auto quest list so the spine is playable
    //    immediately; tavern-offered quests are picked up from the quest board.
    m_questLog.ensureLoaded();
    m_questLog.acceptAuto();

    m_initialized = true;
}

void PartyContext::resetForNewGame()
{
    // Start a second (or later) campaign in the same running session with a
    // fully fresh state, instead of inheriting the previous game's gold,
    // roster growth, party composition, and inventory. The gear catalog stays
    // (items are definitions the inventory references).
    m_gold = kStartingGold;

    m_roster.setUnits({});
    m_roster.ensureDefaultUnits();
    m_party.setMembers({});
    m_party.ensureDefaultFromRoster(m_roster);

    m_inventory.clear();
    seedDefaultStartingInventory();

#if defined(_DEBUG) || !defined(NDEBUG)
    seedDebugInventoryWithTestGear();
#endif

    m_questLog.fromJson(nlohmann::json::object());
    m_questLog.acceptAuto();

    m_controlsTutorialShown = false;
    m_battleControlsTutorialShown = false;

    m_initialized = true;
}

bool PartyContext::applyCampaign(const CampaignSave &campaign)
{
    if (!world::isDefaultWorldNode(campaign.worldNodeId))
    {
        LOG_ERROR("PartyContext", "Cannot load campaign: unknown world node %d", campaign.worldNodeId);
        return false;
    }
    Inventory loaded;
    if (!loaded.fromJson(campaign.inventoryJson, [this](ItemId itemId) -> const ItemDefinition *
                         { return m_gearCatalog.findItem(itemId); }))
    {
        LOG_ERROR("PartyContext", "Cannot load campaign: inventory is invalid");
        return false;
    }

    std::unordered_set<int> rosterIds;
    for (const RosterUnit &unit : campaign.roster)
    {
        if (unit.skillPoints < 0 || !unit.skills.isValid())
        {
            LOG_ERROR("PartyContext", "Cannot load campaign: invalid progression for roster ID %d", unit.instanceId);
            return false;
        }
        if (unit.instanceId < 0 || unit.instanceId == std::numeric_limits<int>::max() ||
            !rosterIds.insert(unit.instanceId).second)
        {
            LOG_ERROR("PartyContext", "Cannot load campaign: invalid or duplicate roster ID %d", unit.instanceId);
            return false;
        }
        for (const auto &id : unit.equippedGear.slots)
        {
            if (id && !m_gearCatalog.find(*id))
            {
                LOG_ERROR("PartyContext", "Cannot load campaign: unknown equipped item %u", static_cast<unsigned>(*id));
                return false;
            }
        }
        for (const auto &id : unit.equippedGear.accessories)
        {
            if (id && !m_gearCatalog.find(*id))
            {
                LOG_ERROR("PartyContext", "Cannot load campaign: unknown equipped item %u", static_cast<unsigned>(*id));
                return false;
            }
        }
    }
    std::unordered_set<int> partyIds;
    for (int id : campaign.partyMemberIds)
    {
        if (rosterIds.count(id) == 0 || !partyIds.insert(id).second)
        {
            LOG_ERROR("PartyContext", "Cannot load campaign: invalid or duplicate party ID %d", id);
            return false;
        }
    }

    RosterSystem roster;
    roster.setUnits(campaign.roster);
    PartySystem party;
    if (campaign.partyMemberIds.empty())
        party.ensureDefaultFromRoster(roster);
    else
        party.setMembers(campaign.partyMemberIds);

    QuestLog quests = m_questLog;
    if (campaign.questLogJson.is_object())
    {
        if (!quests.fromJson(campaign.questLogJson))
        {
            LOG_ERROR("PartyContext", "Cannot load campaign: quest data is invalid");
            return false;
        }
    }
    else if (campaign.questLogJson.is_null())
    {
        if (!quests.fromJson(nlohmann::json::object()))
        {
            LOG_ERROR("PartyContext", "Cannot initialize legacy quest data");
            return false;
        }
        quests.acceptAll();
    }
    else
    {
        LOG_ERROR("PartyContext", "Cannot load campaign: quest data is not an object");
        return false;
    }

    m_roster = std::move(roster);
    m_party = std::move(party);
    m_inventory = std::move(loaded);
    m_questLog = std::move(quests);
    m_gold = campaign.gold;
    restoreTutorialFlags(campaign.controlsTutorialShown, campaign.battleControlsTutorialShown);

    m_initialized = true;
    return true;
}

std::vector<QuestDefinition> PartyContext::completeQuestsForNode(int nodeId, bool victorious)
{
    m_questLog.ensureLoaded();

    std::vector<QuestDefinition> completed;
    const std::vector<std::string> ids = m_questLog.completeByNode(nodeId, victorious);
    for (const std::string &id : ids)
    {
        const QuestDefinition *quest = m_questLog.find(id);
        if (!quest)
            continue;
        completed.push_back(*quest);

        // Gold
        if (quest->reward.gold > 0)
            addGold(quest->reward.gold);

        // Gear drops — one copy per declared key.
        for (const std::string &key : quest->reward.items)
            receiveReward(key);
    }

    // Party XP — shared across the current party (mirrors battle victory).
    if (!completed.empty())
    {
        const int totalXp = [&completed]()
        {
            int sum = 0;
            for (const QuestDefinition &q : completed)
                sum += q.reward.xp;
            return sum;
        }();
        if (totalXp > 0)
        {
            for (int memberId : m_party.memberIds())
            {
                if (RosterUnit *unit = m_roster.findById(memberId))
                    unit->exp += totalXp;
            }
        }
    }

    return completed;
}

void PartyContext::seedDefaultStartingInventory()
{
    // Shipped placeholder starting kit for campaign start (Release & Debug)
    addDebugGearToCatalogAndInventory<Sword>(*this, 1, "starter_sword", "Starter Sword", "A reliable basic sword.", 120, GearStatModifiers{.attack = 3});
    addDebugGearToCatalogAndInventory<Shield>(*this, 2, "starter_shield", "Starter Shield", "A simple wooden shield.", 80, GearStatModifiers{.defense = 2});
    addDebugGearToCatalogAndInventory<Chest>(*this, 3, "starter_leather_armor", "Starter Leather Armor", "Light protective body armor.", 100, GearStatModifiers{.maxHp = 4, .defense = 1});
    addDebugGearToCatalogAndInventory<Shoes>(*this, 4, "starter_boots", "Starter Boots", "Simple travel boots.", 60, GearStatModifiers{.evasion = 1, .speed = 1});

    if (m_gearCatalog.find(5) == nullptr)
    {
        auto gear = std::make_unique<Amulet>(ItemDefinition{
                                                 .id = 5,
                                                 .key = "starter_ring",
                                                 .displayName = "Starter Copper Ring",
                                                 .description = "A simple copper ring.",
                                                 .goldValue = 50,
                                             },
                                             AccessorySubtype::Ring, GearStatModifiers{.magicDefense = 1}, GearSpecialEffect::None);
        (void)m_gearCatalog.add(std::move(gear));
    }
    if (const Gear *catalogGear = m_gearCatalog.find(5))
        (void)m_inventory.add(*catalogGear, 1);
}

void PartyContext::seedDebugInventoryWithTestGear()
{
    addDebugGearToCatalogAndInventory<Sword>(*this, 1001, "debug_sword_iron", "Debug Iron Sword", "Test item for equip flow validation.", 150, GearStatModifiers{.attack = 4, .speed = 1});
    addDebugGearToCatalogAndInventory<Mace>(*this, 1002, "debug_mace_steel", "Debug Steel Mace", "Test item for dual-wield in offhand.", 180, GearStatModifiers{.attack = 5, .defense = 1});
    addDebugGearToCatalogAndInventory<Shield>(*this, 1003, "debug_shield_wood", "Debug Wood Shield", "Test item for equip flow validation.", 90, GearStatModifiers{.defense = 3, .magicDefense = 1});
    addDebugGearToCatalogAndInventory<Helmet>(*this, 1004, "debug_helmet_steel", "Debug Steel Helmet", "Test item for equip flow validation.", 140, GearStatModifiers{.maxHp = 5, .defense = 2});
    addDebugGearToCatalogAndInventory<Chest>(*this, 1005, "debug_chest_leather", "Debug Leather Chest", "Test item for equip flow validation.", 130, GearStatModifiers{.maxHp = 8, .defense = 3});
    addDebugGearToCatalogAndInventory<Gloves>(*this, 1006, "debug_gloves_iron", "Debug Iron Gloves", "Test item for equip flow validation.", 70, GearStatModifiers{.attack = 1, .speed = 1});
    addDebugGearToCatalogAndInventory<Shoes>(*this, 1007, "debug_shoes_leather", "Debug Leather Shoes", "Test item for equip flow validation.", 75, GearStatModifiers{.defense = 1, .magicDefense = 0, .evasion = 2, .speed = 3});

    if (m_gearCatalog.find(1008) == nullptr)
    {
        auto gear = std::make_unique<Amulet>(ItemDefinition{
                                                 .id = 1008,
                                                 .key = "debug_amulet_rune",
                                                 .displayName = "Debug Rune Amulet",
                                                 .description = "Test item for equip flow validation.",
                                                 .goldValue = 300,
                                             },
                                             AccessorySubtype::Necklace, GearStatModifiers{.magic = 3, .magicDefense = 2}, GearSpecialEffect::None);
        (void)m_gearCatalog.add(std::move(gear));
    }
    if (const Gear *catalogGear = m_gearCatalog.find(1008))
        (void)m_inventory.add(*catalogGear, 1);

    addDebugGearToCatalogAndInventory<Bow>(*this, 1009, "debug_bow_oak", "Debug Oak Bow", "Two-handed ranged test weapon.", 160, GearStatModifiers{.attack = 4, .speed = 2});

    if (m_gearCatalog.find(1010) == nullptr)
    {
        auto gear = std::make_unique<Amulet>(ItemDefinition{
                                                 .id = 1010,
                                                 .key = "debug_ring_ruby",
                                                 .displayName = "Debug Ruby Ring",
                                                 .description = "Test accessory for slot validation.",
                                                 .goldValue = 320,
                                             },
                                             AccessorySubtype::Ring, GearStatModifiers{.maxHp = 6, .defense = 1}, GearSpecialEffect::None);
        (void)m_gearCatalog.add(std::move(gear));
    }
    if (const Gear *catalogGear = m_gearCatalog.find(1010))
        (void)m_inventory.add(*catalogGear, 1);
}
