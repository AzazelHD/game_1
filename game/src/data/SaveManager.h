#pragma once

#include "battle/unit/SkillProgression.h"
#include "data/UnitLoader.h"
#include "engine/core/Log.h"
#include "inventory/Inventory.h"
#include "systems/PartySystem.h"
#include "systems/RosterSystem.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <ctime>
#include <fstream>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#else
#include <unistd.h>
#endif

// Campaign snapshot captured from / restored into PartyContext. Battle
// snapshots are a separate, richer payload handled by BattleSaveData.
struct CampaignSave
{
    int formatVersion = 1;
    int worldNodeId = 4;
    int nextInstanceId = 0;
    int gold = 0;
    std::vector<RosterUnit> roster;
    std::vector<int> partyMemberIds;
    nlohmann::json inventoryJson;
    nlohmann::json questLogJson; // QuestLog::toJson(); empty object = no quests
    // First-time-tip flags (campaign-lifetime). Default true: a save written
    // before these keys existed (or a save with no keys at all) is a campaign in
    // progress, and re-showing the first-time tips every load is exactly the bug
    // being fixed — a fresh game seeds them false instead.
    bool controlsTutorialShown = true;
    bool battleControlsTutorialShown = true;
    std::string label;
};

enum class SaveKind
{
    Campaign,
    Battle,
};

// One entry in the persistent save queue (newest first).
struct SaveSlotInfo
{
    int slotIndex = -1;            // file number, stable per save data file
    SaveKind kind = SaveKind::Campaign;
    std::string label;             // human-readable (e.g. "2026-09-14 09:41")
    std::uint64_t timestamp = 0;   // unix seconds
    nlohmann::json payload;        // campaign or battle payload for this entry
};

namespace
{
    // Lightweight obfuscation so saved game data is not plaintext or
    // trivially editable. This is not a security boundary — it is a
    // deterrent against casual hex/inventory editing.
    constexpr unsigned char kXorKey = 0x5A;

    constexpr const char *kSaveFilePath = "user.dat";

    std::vector<unsigned char> obfuscate(const std::string &plain)
    {
        std::vector<unsigned char> out(plain.size());
        for (std::size_t i = 0; i < plain.size(); ++i)
            out[i] = static_cast<unsigned char>(plain[i]) ^ kXorKey;
        return out;
    }

    std::string deobfuscate(const std::vector<unsigned char> &data)
    {
        std::string out(data.size(), '\0');
        for (std::size_t i = 0; i < data.size(); ++i)
            out[i] = static_cast<char>(data[i] ^ kXorKey);
        return out;
    }

    bool readWholeFile(const std::filesystem::path &path, std::vector<unsigned char> &out)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open())
            return false;
        file.seekg(0, std::ios::end);
        const std::streamsize size = file.tellg();
        file.seekg(0, std::ios::beg);
        if (size < 0)
            return false;
        out.resize(static_cast<std::size_t>(size));
        if (size > 0 && !file.read(reinterpret_cast<char *>(out.data()), size))
            return false;
        return true;
    }

    bool writeWholeFile(const std::filesystem::path &path, const std::string &bytes)
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if (!file.is_open())
            return false;
        file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        file.close();
        return static_cast<bool>(file);
    }

    bool writeAtomically(const std::filesystem::path &path, const std::string &bytes,
                         bool (*writer)(const std::filesystem::path &, const std::string &))
    {
        const auto directory = path.has_parent_path() ? path.parent_path() : std::filesystem::path(".");
        std::filesystem::path temporary;
#if defined(_WIN32)
        wchar_t name[MAX_PATH]{};
        if (GetTempFileNameW(directory.c_str(), L"trg", 0, name) == 0)
            return false;
        temporary = name;
#else
        std::string pattern = (directory / "trpg-save-XXXXXX").string();
        std::vector<char> name(pattern.begin(), pattern.end());
        name.push_back('\0');
        const int fd = mkstemp(name.data());
        if (fd < 0)
            return false;
        if (close(fd) != 0)
        {
            std::error_code ignored;
            std::filesystem::remove(name.data(), ignored);
            return false;
        }
        temporary = name.data();
#endif
        bool success = writer(temporary, bytes);
        if (success)
        {
            std::vector<unsigned char> written;
            success = readWholeFile(temporary, written) && written.size() == bytes.size() &&
                      std::equal(written.begin(), written.end(), bytes.begin(),
                                 [](unsigned char a, char b) { return a == static_cast<unsigned char>(b); });
        }
        if (success)
        {
#if defined(_WIN32)
            success = MoveFileExW(temporary.c_str(), path.c_str(),
                                  MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
            std::error_code error;
            std::filesystem::rename(temporary, path, error);
            success = !error;
#endif
        }
        if (!success)
        {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
        }
        return success;
    }

    // ItemId serializer/parser helpers (uint16 -> JSON).
    nlohmann::json optIdToJson(const std::optional<ItemId> &id)
    {
        return id.has_value() ? nlohmann::json(id.value()) : nlohmann::json(nullptr);
    }

    bool optIdFromJson(const nlohmann::json &value, std::optional<ItemId> &out)
    {
        if (value.is_null())
        {
            out.reset();
            return true;
        }
        if (!value.is_number_unsigned())
            return false;
        const auto id = value.get<std::uint64_t>();
        if (id > UINT16_MAX)
            return false;
        out = static_cast<ItemId>(id);
        return true;
    }

    bool readNonnegativeInt(const nlohmann::json &value, int &out)
    {
        if (!value.is_number_integer() ||
            (!value.is_number_unsigned() && value.get<std::int64_t>() < 0))
            return false;
        const auto numeric = value.get<std::uint64_t>();
        if (numeric > static_cast<std::uint64_t>(std::numeric_limits<int>::max()))
            return false;
        out = static_cast<int>(numeric);
        return true;
    }

    bool readCampaignNumbers(const nlohmann::json &j, CampaignSave &out)
    {
        if ((j.contains("worldNodeId") && !readNonnegativeInt(j.at("worldNodeId"), out.worldNodeId)) ||
            (j.contains("gold") && !readNonnegativeInt(j.at("gold"), out.gold)))
            return false;
        if (j.contains("party"))
        {
            const auto &party = j.at("party");
            if (!party.is_array())
                return false;
            for (const auto &value : party)
            {
                int id = 0;
                if (!readNonnegativeInt(value, id))
                    return false;
                out.partyMemberIds.push_back(id);
            }
        }
        return true;
    }

    template <typename T>
    bool readEnum(const nlohmann::json &value, T last, T &out)
    {
        if (!value.is_number_integer())
            return false;
        if (!value.is_number_unsigned() && value.get<std::int64_t>() < 0)
            return false;
        const auto numeric = value.get<std::uint64_t>();
        if (numeric > static_cast<std::uint64_t>(last))
            return false;
        out = static_cast<T>(numeric);
        return true;
    }

    // M4 progression persistence. learned = { skillId: level }, equipped =
    // { active: [], passive: [], reaction: [] }.
    nlohmann::json skillsToJson(const SkillProgression &skills)
    {
        nlohmann::json j = nlohmann::json::object();
        j["baseClass"] = static_cast<int>(skills.getBaseClass());
        j["promotion"] = static_cast<int>(skills.getPromotion());

        nlohmann::json learned = nlohmann::json::object();
        for (const auto &[id, level] : skills.learnedSkills())
            learned[id] = level;
        j["learned"] = std::move(learned);

        auto listOf = [](const std::unordered_set<std::string> &set)
        {
            nlohmann::json arr = nlohmann::json::array();
            for (const std::string &id : set)
                arr.push_back(id);
            return arr;
        };
        j["equipped"] = nlohmann::json::object({
            {"active", listOf(skills.equippedActive())},
            {"passive", listOf(skills.equippedPassive())},
            {"reaction", listOf(skills.equippedReaction())},
        });
        return j;
    }

    // Populates a RosterUnit's baseClass + skills from a roster entry.
    // Accepts both v4 entries (with the "skills" object) and v3 entries
    // (no progression fields) — the latter derive class from the template and
    // start at zero points with nothing learned.
    bool rosterSkillsFromJson(const nlohmann::json &entry, RosterUnit &u)
    {
        if (entry.contains("baseClass"))
        {
            if (!readEnum(entry.at("baseClass"), BaseClass::Duelist, u.baseClass))
                return false;
        }
        else
        {
            try
            {
                u.baseClass = UnitLoader::load(u.templatePath).baseClass;
            }
            catch (const std::exception &error)
            {
                LOG_ERROR("SaveManager", "Cannot read legacy unit template %s: %s", u.templatePath.c_str(), error.what());
                return false;
            }
        }

        if (!entry.contains("skills"))
        {
            u.skills.setClass(u.baseClass, PromotionClass::None);
            return true;
        }

        const nlohmann::json &s = entry.at("skills");
        if (!s.is_object() || (s.contains("learned") && !s.at("learned").is_object()) ||
            (s.contains("equipped") && !s.at("equipped").is_object()))
            return false;
        std::unordered_map<std::string, int> learned;
        if (s.contains("learned") && s.at("learned").is_object())
        {
            for (auto it = s.at("learned").begin(); it != s.at("learned").end(); ++it)
            {
                int level = 0;
                if (!readNonnegativeInt(it.value(), level) || level == 0)
                    return false;
                learned[it.key()] = level;
            }
        }

        auto readSet = [](const nlohmann::json &arr, std::unordered_set<std::string> &set)
        {
            if (!arr.is_array())
                return false;
            for (const auto &item : arr)
                if (!item.is_string() || !set.insert(item.get<std::string>()).second)
                    return false;
            return true;
        };
        std::unordered_set<std::string> active;
        std::unordered_set<std::string> passive;
        std::unordered_set<std::string> reaction;
        if (s.contains("equipped") && s.at("equipped").is_object())
        {
            const nlohmann::json &e = s.at("equipped");
            if (!readSet(e.value("active", nlohmann::json::array()), active) ||
                !readSet(e.value("passive", nlohmann::json::array()), passive) ||
                !readSet(e.value("reaction", nlohmann::json::array()), reaction))
                return false;
        }

        BaseClass classFromSave = u.baseClass;
        PromotionClass promoFromSave = PromotionClass::None;
        if ((s.contains("baseClass") && !readEnum(s.at("baseClass"), BaseClass::Duelist, classFromSave)) ||
            (s.contains("promotion") && !readEnum(s.at("promotion"), PromotionClass::Fencer, promoFromSave)))
            return false;
        u.skills.restore(classFromSave, promoFromSave, learned, active, passive, reaction);
        u.baseClass = classFromSave;
        return u.skills.isValid();
    }

    bool campaignFromJson(const nlohmann::json &j, CampaignSave &out)
    try
    {
        if (!j.contains("roster"))
            return false;

        out = CampaignSave{};
        out.formatVersion = j.value("formatVersion", 1);
        out.label = j.value("label", std::string());
        if (!readCampaignNumbers(j, out))
            return false;
        out.controlsTutorialShown = j.value("controlsTutorialShown", true);
        out.battleControlsTutorialShown = j.value("battleControlsTutorialShown", true);

        for (const nlohmann::json &entry : j.at("roster"))
        {
            RosterUnit u;
            if (!entry.contains("instanceId") || !readNonnegativeInt(entry.at("instanceId"), u.instanceId))
                return false;
            u.templatePath = entry.value("templatePath", std::string());
            u.customName = entry.value("customName", std::string());
            u.recruited = entry.value("recruited", true);
            if ((entry.contains("exp") && !readNonnegativeInt(entry.at("exp"), u.exp)) ||
                (entry.contains("level") && !readNonnegativeInt(entry.at("level"), u.level)) || u.level == 0)
                return false;
            if (u.instanceId < 0 || u.instanceId == std::numeric_limits<int>::max() || u.templatePath.empty())
                return false;

            if (entry.contains("skillPoints") && !readNonnegativeInt(entry.at("skillPoints"), u.skillPoints))
                return false;
            if (!rosterSkillsFromJson(entry, u))
                return false;

            if (entry.contains("equippedGear"))
            {
                const nlohmann::json &gear = entry.at("equippedGear");
                if (gear.contains("slots"))
                {
                    const auto &arr = gear.at("slots");
                    for (std::size_t i = 0; i < arr.size() && i < u.equippedGear.slots.size(); ++i)
                        if (!optIdFromJson(arr[i], u.equippedGear.slots[i]))
                            return false;
                }
                if (gear.contains("accessories"))
                {
                    const auto &arr = gear.at("accessories");
                    for (std::size_t i = 0; i < arr.size() && i < u.equippedGear.accessories.size(); ++i)
                        if (!optIdFromJson(arr[i], u.equippedGear.accessories[i]))
                            return false;
                }
            }
            out.roster.push_back(std::move(u));
        }

        if (j.contains("inventory"))
            out.inventoryJson = j.at("inventory");
        if (j.contains("questLog"))
            out.questLogJson = j.at("questLog");

        for (const RosterUnit &u : out.roster)
            out.nextInstanceId = std::max(out.nextInstanceId, u.instanceId + 1);
        return true;
    }
    catch (const nlohmann::json::exception &error)
    {
        LOG_ERROR("SaveManager", "Invalid campaign payload: %s", error.what());
        return false;
    }

    bool battleFromJson(const nlohmann::json &j, CampaignSave &out, nlohmann::json &battleOut)
    try
    {
        if (!j.contains("roster") || !j.contains("battle"))
            return false;

        out = CampaignSave{};
        out.formatVersion = j.value("formatVersion", 1);
        out.label = j.value("label", std::string());
        if (!readCampaignNumbers(j, out))
            return false;

        for (const nlohmann::json &entry : j.at("roster"))
        {
            RosterUnit u;
            if (!entry.contains("instanceId") || !readNonnegativeInt(entry.at("instanceId"), u.instanceId))
                return false;
            u.templatePath = entry.value("templatePath", std::string());
            u.customName = entry.value("customName", std::string());
            u.recruited = entry.value("recruited", true);
            if ((entry.contains("exp") && !readNonnegativeInt(entry.at("exp"), u.exp)) ||
                (entry.contains("level") && !readNonnegativeInt(entry.at("level"), u.level)) || u.level == 0)
                return false;
            if (u.instanceId < 0 || u.instanceId == std::numeric_limits<int>::max() || u.templatePath.empty())
                return false;
            if (entry.contains("skillPoints") && !readNonnegativeInt(entry.at("skillPoints"), u.skillPoints))
                return false;
            if (!rosterSkillsFromJson(entry, u))
                return false;
            if (entry.contains("equippedGearSlots"))
            {
                const auto &arr = entry.at("equippedGearSlots");
                for (std::size_t i = 0; i < arr.size() && i < u.equippedGear.slots.size(); ++i)
                    if (!optIdFromJson(arr[i], u.equippedGear.slots[i]))
                        return false;
            }
            if (entry.contains("equippedGearAccessories"))
            {
                const auto &arr = entry.at("equippedGearAccessories");
                for (std::size_t i = 0; i < arr.size() && i < u.equippedGear.accessories.size(); ++i)
                    if (!optIdFromJson(arr[i], u.equippedGear.accessories[i]))
                        return false;
            }
            out.roster.push_back(std::move(u));
        }
        if (j.contains("inventory"))
            out.inventoryJson = j.at("inventory");
        if (j.contains("questLog"))
            out.questLogJson = j.at("questLog");
        out.controlsTutorialShown = j.value("controlsTutorialShown", true);
        out.battleControlsTutorialShown = j.value("battleControlsTutorialShown", true);
        for (const RosterUnit &u : out.roster)
            out.nextInstanceId = std::max(out.nextInstanceId, u.instanceId + 1);

        battleOut = j.at("battle");
        return true;
    }
    catch (const nlohmann::json::exception &error)
    {
        LOG_ERROR("SaveManager", "Invalid battle payload: %s", error.what());
        return false;
    }

    std::string formatSaveLabel(std::uint64_t timestamp)
    {
        std::time_t t = static_cast<std::time_t>(timestamp);
        std::tm local{};
#if defined(_WIN32)
        localtime_s(&local, &t);
#else
        localtime_r(&t, &local);
#endif
        char buf[40] = {};
        std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &local);
        return std::string(buf);
    }
}

// Owns the single-slot-with-queue save system.
//
// File (single, loose in the working directory):
//   user.dat — the full save queue: metadata plus every save's payload,
//              obfuscated (not a security boundary).
//
// Layout after deobfuscation:
//   {
//     "v": 1,
//     "entries": [
//      { "slot": 0, "kind": 0, "label": "2026-09-14 09:41", "ts": 123, "data": { ... } }
//     ]
//   }
//
// Battle save semantics (FFTA-style):
//   - A battle save stores campaign state AND a full mid-battle snapshot.
//   - Only one battle save may exist at a time. Writing a new battle save
//     replaces the previous one.
//   - Loading a battle save reconstructs the battle, then that battle save
//     is consumed (removed). The campaign save beneath it remains, so
//     quitting after a battle-load returns the player to the world map.
class SaveManager
{
public:
    static SaveManager &instance();

    // ── Save queue metadata ───────────────────────────────────────────────
    // Loads the whole user.dat queue (metadata + payloads) on first call.
    void loadIndex();
    const std::vector<SaveSlotInfo> &slots() const { return m_slots; }
    bool hasSave() const { return !m_slots.empty(); }

    // Most recent campaign save (battle saves excluded). Used as the
    // fallback target when a battle save is consumed.
    int latestCampaignSlot() const;

    // Removes a save (any kind) from the queue and rewrites user.dat.
    bool deleteSave(int slotIndex);

    // ── Campaign save ─────────────────────────────────────────────────────
    // The first-time-tip flags are part of the campaign, so they are written
    // with it and must be supplied by the caller (no default that could
    // silently re-arm the tips).
    bool saveCampaign(const RosterSystem &roster, const PartySystem &party,
                      const Inventory &inventory, int worldNodeId, int gold,
                      bool controlsTutorialShown, bool battleControlsTutorialShown,
                      const nlohmann::json &questLogJson = nlohmann::json::object());

    // Loads the newest campaign save. Returns false when none exists or
    // the file is corrupt.
    bool loadLatestCampaign(CampaignSave &out) const;

    // Loads a specific campaign save by its queue entry's slotIndex.
    // Returns false when the slot is not a campaign save or is corrupt.
    bool loadCampaign(int slotIndex, CampaignSave &out) const;

    // ── Battle save ───────────────────────────────────────────────────────
    // Replaces the current battle save (if any) with a fresh one.
    bool saveBattle(const CampaignSave &campaign, const nlohmann::json &battlePayload);

    // Loads a battle save entry's campaign + battle payload. Does not
    // consume the entry. Use takeBattleSave() for player-initiated resumption.
    bool loadBattle(int slotIndex, CampaignSave &out, nlohmann::json &battleOut) const;

    // Loads a battle payload into memory and durably removes its queue entry
    // before returning it. A resumed battle can therefore never make the same
    // save available again after a crash or interrupted reconstruction.
    bool takeBattleSave(int slotIndex, CampaignSave &out, nlohmann::json &battleOut);

    // Removes a battle save entry from the queue (called after a battle
    // save is explicitly discarded).
    bool consumeBattleSave(int slotIndex);

    // Returns the index of the battle save, or -1 if none exists.
    int battleSaveSlot() const;

private:
    SaveManager() = default;
    SaveManager(const SaveManager &) = delete;
    SaveManager &operator=(const SaveManager &) = delete;

    int allocateNewSlot();
    bool writeFile();

    std::vector<SaveSlotInfo> m_slots;
    bool m_indexLoaded = false;
    bool m_indexValid = false;

    static constexpr int kMaxSlots = 8;
};

inline SaveManager &SaveManager::instance()
{
    static SaveManager s;
    return s;
}

inline void SaveManager::loadIndex()
{
    if (m_indexLoaded)
        return;
    m_indexLoaded = true;
    m_slots.clear();

    std::error_code fileError;
    const bool exists = std::filesystem::exists(kSaveFilePath, fileError);
    if (fileError)
    {
        LOG_ERROR("SaveManager", "Unable to inspect save file: %s", fileError.message().c_str());
        return;
    }
    if (!exists)
    {
        m_indexValid = true;
        return;
    }
    std::vector<unsigned char> raw;
    if (!readWholeFile(kSaveFilePath, raw))
    {
        LOG_ERROR("SaveManager", "Unable to read save file; writes are disabled");
        return;
    }

    const std::string text = deobfuscate(raw);
    try
    {
        const nlohmann::json j = nlohmann::json::parse(text);
        if (!j.is_object() || !j.contains("entries") || !j.at("entries").is_array())
        {
            LOG_ERROR("SaveManager", "Invalid save queue; writes are disabled");
            return;
        }

        for (const nlohmann::json &entry : j.at("entries"))
        {
            SaveSlotInfo info;
            info.slotIndex = entry.value("slot", -1);
            info.kind = entry.value("kind", 0) == 1 ? SaveKind::Battle : SaveKind::Campaign;
            info.label = entry.value("label", std::string());
            info.timestamp = entry.value("ts", 0ULL);
            if (info.slotIndex >= 0 && entry.contains("data"))
            {
                info.payload = entry.at("data");
                m_slots.push_back(std::move(info));
            }
            else
            {
                m_slots.clear();
                LOG_ERROR("SaveManager", "Invalid save entry; writes are disabled");
                return;
            }
        }
        m_indexValid = true;
    }
    catch (const nlohmann::json::exception &error)
    {
        m_slots.clear();
        LOG_ERROR("SaveManager", "Invalid save data; writes are disabled: %s", error.what());
    }
}

inline int SaveManager::latestCampaignSlot() const
{
    for (const SaveSlotInfo &info : m_slots)
        if (info.kind == SaveKind::Campaign)
            return info.slotIndex;
    return -1;
}

inline int SaveManager::battleSaveSlot() const
{
    for (const SaveSlotInfo &info : m_slots)
        if (info.kind == SaveKind::Battle)
            return info.slotIndex;
    return -1;
}

inline int SaveManager::allocateNewSlot()
{
    int maxSlot = -1;
    for (const SaveSlotInfo &info : m_slots)
        maxSlot = std::max(maxSlot, info.slotIndex);
    return maxSlot + 1;
}

inline bool SaveManager::saveCampaign(const RosterSystem &roster, const PartySystem &party,
                                      const Inventory &inventory, int worldNodeId, int gold,
                                      bool controlsTutorialShown, bool battleControlsTutorialShown,
                                      const nlohmann::json &questLogJson)
{
    loadIndex();
    if (!m_indexValid)
        return false;
    nlohmann::json j;
    j["formatVersion"] = 4;
    j["kind"] = 0;
    j["worldNodeId"] = worldNodeId;
    j["gold"] = gold;

    // Roster
    nlohmann::json rosterJson = nlohmann::json::array();
    for (const RosterUnit &u : roster.units())
    {
        nlohmann::json entry;
        entry["instanceId"] = u.instanceId;
        entry["templatePath"] = u.templatePath;
        entry["customName"] = u.customName;
        entry["recruited"] = u.recruited;
        entry["exp"] = u.exp;
        entry["level"] = u.level;
        entry["skillPoints"] = u.skillPoints;
        entry["baseClass"] = static_cast<int>(u.baseClass);
        entry["skills"] = skillsToJson(u.skills);

        nlohmann::json gearJson;
        nlohmann::json slots = nlohmann::json::array();
        for (const auto &slot : u.equippedGear.slots)
            slots.push_back(optIdToJson(slot));
        gearJson["slots"] = std::move(slots);

        nlohmann::json acc = nlohmann::json::array();
        for (const auto &a : u.equippedGear.accessories)
            acc.push_back(optIdToJson(a));
        gearJson["accessories"] = std::move(acc);

        entry["equippedGear"] = std::move(gearJson);
        rosterJson.push_back(std::move(entry));
    }
    j["roster"] = std::move(rosterJson);

    // Party
    j["party"] = party.memberIds();

    // Inventory
    j["inventory"] = inventory.toJson();

    // Quest log (M2): active + completed quest ids.
    j["questLog"] = questLogJson;

    // First-time-tip flags: campaign-lifetime, so a load must not replay them.
    j["controlsTutorialShown"] = controlsTutorialShown;
    j["battleControlsTutorialShown"] = battleControlsTutorialShown;

    // Queue bookkeeping — newest first.
    const int slot = allocateNewSlot();
    SaveSlotInfo info;
    info.slotIndex = slot;
    info.kind = SaveKind::Campaign;
    const std::uint64_t now = static_cast<std::uint64_t>(std::time(nullptr));
    info.label = formatSaveLabel(now);
    info.timestamp = now;
    info.payload = std::move(j);

    const auto previousSlots = m_slots;
    m_slots.insert(m_slots.begin(), std::move(info));
    while (static_cast<int>(m_slots.size()) > kMaxSlots)
    {
        // Drop the oldest (unless it is the sole battle save — that is
        // protected by the single-battle-save model).
        const SaveSlotInfo &oldest = m_slots.back();
        if (oldest.kind == SaveKind::Battle)
            break;
        m_slots.pop_back();
    }
    if (writeFile())
        return true;
    m_slots = previousSlots;
    return false;
}

inline bool SaveManager::loadLatestCampaign(CampaignSave &out) const
{
    const int slot = latestCampaignSlot();
    if (slot < 0)
        return false;
    return loadCampaign(slot, out);
}

inline bool SaveManager::loadCampaign(int slotIndex, CampaignSave &out) const
{
    for (const SaveSlotInfo &info : m_slots)
    {
        if (info.slotIndex == slotIndex)
        {
            if (info.kind != SaveKind::Campaign)
                return false;
            return campaignFromJson(info.payload, out);
        }
    }
    return false;
}

inline bool SaveManager::saveBattle(const CampaignSave &campaign, const nlohmann::json &battlePayload)
{
    loadIndex();
    if (!m_indexValid)
        return false;
    const auto previousSlots = m_slots;
    // Remove any existing battle save first (single-battle-save model).
    const int existing = battleSaveSlot();
    if (existing >= 0)
    {
        m_slots.erase(std::remove_if(m_slots.begin(), m_slots.end(),
                                     [existing](const SaveSlotInfo &s)
                                     { return s.slotIndex == existing; }),
                      m_slots.end());
    }

    nlohmann::json j;
    j["formatVersion"] = 4;
    j["kind"] = 1;
    j["worldNodeId"] = campaign.worldNodeId;
    j["gold"] = campaign.gold;

    nlohmann::json rosterJson = nlohmann::json::array();
    for (const RosterUnit &u : campaign.roster)
    {
        nlohmann::json entry;
        entry["instanceId"] = u.instanceId;
        entry["templatePath"] = u.templatePath;
        entry["customName"] = u.customName;
        entry["recruited"] = u.recruited;
        entry["exp"] = u.exp;
        entry["level"] = u.level;
        entry["skillPoints"] = u.skillPoints;
        entry["baseClass"] = static_cast<int>(u.baseClass);
        entry["skills"] = skillsToJson(u.skills);
        nlohmann::json slots = nlohmann::json::array();
        for (const auto &slot : u.equippedGear.slots)
            slots.push_back(optIdToJson(slot));
        entry["equippedGearSlots"] = std::move(slots);
        nlohmann::json acc = nlohmann::json::array();
        for (const auto &a : u.equippedGear.accessories)
            acc.push_back(optIdToJson(a));
        entry["equippedGearAccessories"] = std::move(acc);
        rosterJson.push_back(std::move(entry));
    }
    j["roster"] = std::move(rosterJson);
    j["party"] = campaign.partyMemberIds;
    j["inventory"] = campaign.inventoryJson;
    j["questLog"] = campaign.questLogJson;
    j["controlsTutorialShown"] = campaign.controlsTutorialShown;
    j["battleControlsTutorialShown"] = campaign.battleControlsTutorialShown;
    j["battle"] = battlePayload;

    const int slot = allocateNewSlot();
    SaveSlotInfo info;
    info.slotIndex = slot;
    info.kind = SaveKind::Battle;
    const std::uint64_t now = static_cast<std::uint64_t>(std::time(nullptr));
    info.label = formatSaveLabel(now);
    info.timestamp = now;
    info.payload = std::move(j);

    m_slots.insert(m_slots.begin(), std::move(info));
    if (writeFile())
        return true;
    m_slots = previousSlots;
    return false;
}

inline bool SaveManager::loadBattle(int slotIndex, CampaignSave &out, nlohmann::json &battleOut) const
{
    for (const SaveSlotInfo &info : m_slots)
    {
        if (info.slotIndex == slotIndex)
        {
            if (info.kind != SaveKind::Battle)
                return false;
            return battleFromJson(info.payload, out, battleOut);
        }
    }
    return false;
}

inline bool SaveManager::takeBattleSave(int slotIndex, CampaignSave &out, nlohmann::json &battleOut)
{
    loadIndex();
    if (!m_indexValid)
        return false;

    auto it = std::find_if(m_slots.begin(), m_slots.end(),
                           [slotIndex](const SaveSlotInfo &info)
                           { return info.slotIndex == slotIndex && info.kind == SaveKind::Battle; });
    if (it == m_slots.end())
        return false;

    CampaignSave campaign;
    nlohmann::json battle;
    if (!battleFromJson(it->payload, campaign, battle))
        return false;

    const auto previousSlots = m_slots;
    m_slots.erase(it);
    if (!writeFile())
    {
        m_slots = previousSlots;
        return false;
    }

    out = std::move(campaign);
    battleOut = std::move(battle);
    return true;
}

inline bool SaveManager::consumeBattleSave(int slotIndex)
{
    return deleteSave(slotIndex);
}

inline bool SaveManager::deleteSave(int slotIndex)
{
    loadIndex();
    if (!m_indexValid)
        return false;
    auto it = std::find_if(m_slots.begin(), m_slots.end(),
                           [slotIndex](const SaveSlotInfo &s)
                           { return s.slotIndex == slotIndex; });
    if (it == m_slots.end())
        return false;
    const auto previousSlots = m_slots;
    m_slots.erase(it);
    if (!writeFile())
    {
        m_slots = previousSlots;
        return false;
    }
    return true;
}

inline bool SaveManager::writeFile()
{
    nlohmann::json j = nlohmann::json::object();
    j["v"] = 1;
    nlohmann::json entries = nlohmann::json::array();
    for (const SaveSlotInfo &info : m_slots)
    {
        nlohmann::json entry;
        entry["slot"] = info.slotIndex;
        entry["kind"] = info.kind == SaveKind::Battle ? 1 : 0;
        entry["label"] = info.label;
        entry["ts"] = info.timestamp;
        entry["data"] = info.payload;
        entries.push_back(std::move(entry));
    }
    j["entries"] = std::move(entries);

    const std::string plain = j.dump();
    const std::vector<unsigned char> encoded = obfuscate(plain);
    return writeAtomically(kSaveFilePath,
                           std::string(reinterpret_cast<const char *>(encoded.data()), encoded.size()),
                           writeWholeFile);
}