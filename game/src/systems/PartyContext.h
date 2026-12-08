#pragma once

#include "systems/PartySystem.h"
#include "systems/RosterSystem.h"
#include "systems/QuestLog.h"
#include "inventory/GearCatalog.h"
#include "inventory/Inventory.h"

#include <cstddef>
#include <optional>
#include <string>

struct CampaignSave;

// Starting purse for a fresh campaign (New Game). Earned gold comes from
// battle rewards; this only seeds the initial kit.
inline constexpr int kStartingGold = 300;

class PartyContext
{
public:
    static PartyContext &instance();

    void ensureInitialized();

    // Fully resets the singleton back to fresh-campaign state (gold, roster,
    // party, inventory) so a New Game started later in the same session does
    // not inherit earlier progress. The gear catalog dictionary persists.
    void resetForNewGame();

    // Replaces roster + party + inventory contents with a loaded campaign.
    // Assumes ensureInitialized() has run (so the gear catalog exists to
    // resolve inventory ItemIds).
    bool applyCampaign(const CampaignSave &campaign);

    // Shipped campaign starting kit (placeholder items for new game; runs in Release and Debug)
    void seedDefaultStartingInventory();

    // DEBUG/TEST ONLY: explicit test gear seeding for equipment flow validation.
    // Auto-runs in Debug builds only; never ships in Release.
    void seedDebugInventoryWithTestGear();

    RosterSystem &roster() { return m_roster; }
    PartySystem &party() { return m_party; }
    Inventory &inventory() { return m_inventory; }
    const Inventory &inventory() const { return m_inventory; }
    GearCatalog &gearCatalog() { return m_gearCatalog; }
    const GearCatalog &gearCatalog() const { return m_gearCatalog; }
    QuestLog &questLog() { return m_questLog; }
    const QuestLog &questLog() const { return m_questLog; }

    int gold() const { return m_gold; }
    void setGold(int gold) { m_gold = gold; }
    bool addGold(int amount);
    bool spendGold(int amount)
    {
        if (amount < 0 || m_gold < amount)
            return false;
        m_gold -= amount;
        return true;
    }
    bool purchase(const ItemDefinition &item, int price);
    bool sell(ItemId itemId, int price);
    // Queues gear loot for the player's post-reward claim flow. Returns false
    // when the key is unavailable, but still preserves it for explicit discard.
    bool receiveReward(const std::string &key);
    bool claimPendingLoot(std::size_t index, std::optional<ItemId> discardItem = std::nullopt);
    bool discardPendingLoot(std::size_t index);
    std::uint32_t equippedItemCount(ItemId itemId) const;
    bool grantExperience(int rosterId, int amount);
    // Applies deferred XP and gold only. Item loot remains queued for the
    // interactive claim flow and is never delivered automatically.
    std::size_t claimPendingRewards();

    // Completes any active quest gated on nodeId (victory or arrival) and
    // applies its rewards (gold, gear drops, party XP) to this campaign.
    // Returns the newly-completed quest definitions (for journal/toast UI).
    std::vector<QuestDefinition> completeQuestsForNode(int nodeId, bool victorious,
                                                       std::string *error = nullptr);

    // First-time controls tutorial: shown once when the player picks up their
    // first tavern quest. Fresh games start un-shown; a load restores whatever
    // the campaign had (see restoreTutorialFlags), so tips never replay.
    bool controlsTutorialShown() const { return m_controlsTutorialShown; }
    void markControlsTutorialShown() { m_controlsTutorialShown = true; }

    // First-time battle controls tutorial: shown once at the start of the
    // first combat, same lifetime rules as above.
    bool battleControlsTutorialShown() const { return m_battleControlsTutorialShown; }
    void markBattleControlsTutorialShown() { m_battleControlsTutorialShown = true; }

    // Restores both first-time-tip flags from a campaign save. Set, not OR:
    // loading must not inherit flags from a campaign played earlier in the
    // session.
    void restoreTutorialFlags(bool controlsShown, bool battleShown)
    {
        m_controlsTutorialShown = controlsShown;
        m_battleControlsTutorialShown = battleShown;
    }

private:
    bool m_initialized = false;
    bool m_controlsTutorialShown = false;
    bool m_battleControlsTutorialShown = false;
    int m_gold = 0;
    RosterSystem m_roster;
    PartySystem m_party;
    Inventory m_inventory;
    GearCatalog m_gearCatalog;
    QuestLog m_questLog;
};
