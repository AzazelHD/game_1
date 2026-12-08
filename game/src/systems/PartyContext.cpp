#include "systems/PartyContext.h"

#include "data/SaveManager.h"
#include "battle/unit/UnitProgression.h"
#include "engine/core/Log.h"
#include "inventory/Gear.h"
#include "inventory/GearCatalog.h"
#include "world/DefaultWorld.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <unordered_set>

namespace
{
    enum class ExperienceResult
    {
        Applied,
        Invalid,
        PointsFull,
        ExperienceFull
    };

    ExperienceResult applyExperience(RosterUnit &unit, std::int64_t amount)
    {
        const int maxLevel = unit.skills.getPromotion() == PromotionClass::None ? 40 : 50;
        if (amount <= 0 || unit.level < 1 || unit.level > maxLevel || unit.exp < 0 || unit.skillPoints < 0)
            return ExperienceResult::Invalid;
        if (amount > std::numeric_limits<std::int64_t>::max() - unit.exp)
            return ExperienceResult::ExperienceFull;
        int level = unit.level;
        int points = unit.skillPoints;
        std::int64_t experience = static_cast<std::int64_t>(unit.exp) + amount;
        while (level < maxLevel && experience >= expNeededForLevel(level))
        {
            if (points == std::numeric_limits<int>::max())
                return ExperienceResult::PointsFull;
            experience -= expNeededForLevel(level);
            ++level;
            ++points;
        }
        if (experience > std::numeric_limits<int>::max())
            return ExperienceResult::ExperienceFull;
        unit.level = level;
        unit.skillPoints = points;
        unit.exp = static_cast<int>(experience);
        return ExperienceResult::Applied;
    }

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

bool PartyContext::addGold(int amount)
{
    if (amount < 0 || m_gold < 0 || amount > std::numeric_limits<int>::max() - m_gold)
    {
        LOG_ERROR("PartyContext", "Cannot add gold: invalid amount or capacity exceeded");
        return false;
    }
    m_gold += amount;
    return true;
}

bool PartyContext::purchase(const ItemDefinition &item, int price)
{
    if (price <= 0 || m_gold < price || !m_inventory.add(item, 1))
        return false;
    m_gold -= price;
    return true;
}

bool PartyContext::sell(ItemId itemId, int price)
{
    if (price <= 0 || m_gold < 0 || price > std::numeric_limits<int>::max() - m_gold ||
        !m_inventory.remove(itemId, 1))
        return false;
    m_gold += price;
    return true;
}

bool PartyContext::receiveReward(const std::string &key)
{
    const Gear *gear = m_gearCatalog.findByKey(key);
    m_questLog.addPendingReward(key);
    if (!gear)
    {
        LOG_WARN("PartyContext", "Queued unavailable loot for review: %s",
                 key.empty() ? "<empty item key>" : key.c_str());
        return false;
    }
    return true;
}

bool PartyContext::claimPendingLoot(std::size_t index, std::optional<ItemId> discardItem)
{
    auto &pending = m_questLog.pendingRewards();
    if (index >= pending.size())
        return false;

    const Gear *loot = m_gearCatalog.findByKey(pending[index]);
    if (!loot)
    {
        LOG_ERROR("PartyContext", "Cannot claim unavailable loot: %s",
                  pending[index].empty() ? "<empty item key>" : pending[index].c_str());
        return false;
    }

    if (!discardItem)
    {
        if (!m_inventory.add(*loot, 1))
            return false;
    }
    else
    {
        const Gear *discarded = m_gearCatalog.find(*discardItem);
        if (!discarded || !m_inventory.has(*discardItem, 1) ||
            m_inventory.quantity(*discardItem) <= equippedItemCount(*discardItem) ||
            !m_inventory.remove(*discardItem, 1))
            return false;

        if (!m_inventory.add(*loot, 1))
        {
            if (!m_inventory.add(*discarded, 1))
                LOG_ERROR("PartyContext", "Failed to roll back an interrupted loot replacement");
            return false;
        }
    }

    pending.erase(pending.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

bool PartyContext::discardPendingLoot(std::size_t index)
{
    auto &pending = m_questLog.pendingRewards();
    if (index >= pending.size())
        return false;
    pending.erase(pending.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

std::uint32_t PartyContext::equippedItemCount(ItemId itemId) const
{
    std::uint32_t count = 0;
    for (const RosterUnit &unit : m_roster.units())
    {
        for (const std::optional<ItemId> &equipped : unit.equippedGear.slots)
            if (equipped && *equipped == itemId)
                ++count;
        for (const std::optional<ItemId> &equipped : unit.equippedGear.accessories)
            if (equipped && *equipped == itemId)
                ++count;
    }
    return count;
}

bool PartyContext::grantExperience(int rosterId, int amount)
{
    if (rosterId < 0 || amount <= 0)
    {
        LOG_ERROR("PartyContext", "Cannot grant invalid experience reward: roster ID %d, amount %d", rosterId, amount);
        return false;
    }
    RosterUnit *unit = m_roster.findById(rosterId);
    const auto &pending = m_questLog.pendingXp();
    const bool earlierPending = std::any_of(pending.begin(), pending.end(),
                                             [rosterId](const QuestLog::PendingXp &xp)
                                             { return xp.rosterId == rosterId; });
    if (unit && !earlierPending && applyExperience(*unit, amount) == ExperienceResult::Applied)
        return true;
    m_questLog.pendingXp().push_back({rosterId, amount});
    LOG_WARN("PartyContext", "Experience deferred for roster ID %d: %d XP", rosterId, amount);
    return false;
}

std::size_t PartyContext::claimPendingRewards()
{
    auto &pendingXp = m_questLog.pendingXp();
    std::size_t count = 0;
    std::unordered_set<int> blocked;
    for (auto it = pendingXp.begin(); it != pendingXp.end();)
    {
        RosterUnit *unit = m_roster.findById(it->rosterId);
        if (blocked.count(it->rosterId) == 0 && unit &&
            applyExperience(*unit, it->amount) == ExperienceResult::Applied)
        {
            it = pendingXp.erase(it);
            ++count;
        }
        else
        {
            blocked.insert(it->rosterId);
            ++it;
        }
    }
    auto &pendingGold = m_questLog.pendingGold();
    for (auto it = pendingGold.begin(); it != pendingGold.end();)
    {
        if (m_gold >= 0 && *it <= std::numeric_limits<int>::max() - m_gold)
        {
            m_gold += *it;
            it = pendingGold.erase(it);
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

std::vector<QuestDefinition> PartyContext::completeQuestsForNode(int nodeId, bool victorious,
                                                                 std::string *error)
{
    if (error)
        error->clear();
    m_questLog.ensureLoaded();

    std::vector<QuestDefinition> completed;
    QuestLog stagedQuests = m_questLog;
    const std::vector<std::string> ids = stagedQuests.completeByNode(nodeId, victorious);
    std::int64_t totalGold = 0;
    std::int64_t totalXp = 0;
    for (const std::string &id : ids)
    {
        const QuestDefinition *quest = stagedQuests.find(id);
        if (!quest)
            continue;
        if (quest->reward.gold < 0 || quest->reward.xp < 0)
        {
            LOG_ERROR("PartyContext", "Cannot complete quest %s: negative gold or XP reward", id.c_str());
            if (error)
                *error = "A quest has an invalid negative reward.";
            return {};
        }
        completed.push_back(*quest);
        totalGold += quest->reward.gold;
        totalXp += quest->reward.xp;
    }

    if (totalGold > static_cast<std::int64_t>(std::numeric_limits<int>::max()) - m_gold)
    {
        LOG_ERROR("PartyContext", "Cannot complete quests: gold reward exceeds campaign capacity");
        if (error)
            *error = "Gold reward exceeds campaign capacity.";
        return {};
    }

    RosterSystem stagedRoster = m_roster;
    if (totalXp > 0)
    {
        for (int memberId : m_party.memberIds())
        {
            RosterUnit *unit = stagedRoster.findById(memberId);
            if (!unit)
            {
                LOG_ERROR("PartyContext", "Cannot complete quests: missing roster ID %d", memberId);
                if (error)
                    *error = "A party member is missing from the roster.";
                return {};
            }
            auto &pending = stagedQuests.pendingXp();
            const bool earlierPending = std::any_of(pending.begin(), pending.end(),
                                                     [memberId](const QuestLog::PendingXp &xp)
                                                     { return xp.rosterId == memberId; });
            if (earlierPending)
            {
                std::int64_t remaining = totalXp;
                while (remaining > 0)
                {
                    const int batch = static_cast<int>(std::min<std::int64_t>(remaining, std::numeric_limits<int>::max()));
                    pending.push_back({memberId, batch});
                    remaining -= batch;
                }
                continue;
            }
            const ExperienceResult result = applyExperience(*unit, totalXp);
            if (result != ExperienceResult::Applied)
            {
                LOG_ERROR("PartyContext", "Cannot complete quests: XP or progression capacity for roster ID %d", memberId);
                if (error)
                {
                    if (result == ExperienceResult::PointsFull)
                        *error = "A party member cannot hold more skill points.";
                    else if (result == ExperienceResult::ExperienceFull)
                        *error = "A party member cannot hold more experience.";
                    else
                        *error = "A party member has invalid progression.";
                }
                return {};
            }
        }
    }

    m_questLog = std::move(stagedQuests);
    m_gold += static_cast<int>(totalGold);
    for (int memberId : m_party.memberIds())
    {
        RosterUnit *unit = m_roster.findById(memberId);
        const RosterUnit *staged = stagedRoster.findById(memberId);
        if (unit && staged)
        {
            unit->level = staged->level;
            unit->exp = staged->exp;
            unit->skillPoints = staged->skillPoints;
        }
    }
    for (const QuestDefinition &quest : completed)
        for (const std::string &key : quest.reward.items)
            receiveReward(key);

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
