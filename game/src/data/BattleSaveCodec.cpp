#include "data/BattleSaveCodec.h"

#include "engine/core/Log.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <unordered_set>

namespace
{
    using Json = nlohmann::json;

    Json vec2iToJson(Vec2i value)
    {
        return Json::array({value.x, value.y});
    }

    Json vec2fToJson(Vec2f value)
    {
        return Json::array({value.x, value.y});
    }

    bool readInt(const Json &value, int &out)
    {
        if (!value.is_number_integer())
            return false;
        if (value.is_number_unsigned())
        {
            const std::uint64_t number = value.get<std::uint64_t>();
            if (number > static_cast<std::uint64_t>(std::numeric_limits<int>::max()))
                return false;
            out = static_cast<int>(number);
            return true;
        }
        const std::int64_t number = value.get<std::int64_t>();
        if (number < std::numeric_limits<int>::min() || number > std::numeric_limits<int>::max())
            return false;
        out = static_cast<int>(number);
        return true;
    }

    bool readFloat(const Json &value, float &out)
    {
        if (!value.is_number())
            return false;
        const double number = value.get<double>();
        if (!std::isfinite(number) ||
            number < -std::numeric_limits<float>::max() ||
            number > std::numeric_limits<float>::max())
            return false;
        out = static_cast<float>(number);
        return true;
    }

    bool readVec2i(const Json &value, Vec2i &out)
    {
        return value.is_array() && value.size() == 2 &&
               readInt(value[0], out.x) && readInt(value[1], out.y);
    }

    bool readVec2f(const Json &value, Vec2f &out)
    {
        return value.is_array() && value.size() == 2 &&
               readFloat(value[0], out.x) && readFloat(value[1], out.y);
    }

    template <typename T>
    bool readEnum(const Json &value, int maxValue, T &out)
    {
        int number = 0;
        if (!readInt(value, number) || number < 0 || number > maxValue)
            return false;
        out = static_cast<T>(number);
        return true;
    }

    Json unitDataToJson(const UnitData &data)
    {
        Json affinities = Json::array();
        for (const ElementAffinity &affinity : data.affinities)
            affinities.push_back(Json{{"element", static_cast<int>(affinity.element)},
                                      {"affinity", static_cast<int>(affinity.affinity)}});
        return Json{
            {"name", data.name},
            {"className", data.className},
            {"spriteSetId", data.spriteSetId},
            {"acquisitionIndex", data.acquisitionIndex},
            {"race", static_cast<int>(data.race)},
            {"gender", static_cast<int>(data.gender)},
            {"level", data.level},
            {"maxHp", data.maxHp},
            {"maxMp", data.maxMp},
            {"attack", data.attack},
            {"defense", data.defense},
            {"magic", data.magic},
            {"magicDefense", data.magicDefense},
            {"moveRange", data.moveRange},
            {"atkRange", data.atkRange},
            {"evasion", data.evasion},
            {"jump", data.jump},
            {"speed", data.speed},
            {"team", data.team},
            {"affinities", std::move(affinities)},
            {"skillIds", data.skillIds},
            {"baseClass", static_cast<int>(data.baseClass)},
            {"promotion", static_cast<int>(data.promotion)}};
    }

    bool unitDataFromJson(const Json &value, UnitData &out)
    {
        if (!value.is_object() || !value.at("affinities").is_array() ||
            !value.at("skillIds").is_array())
            return false;
        UnitData data{};
        data.name = value.at("name").get<std::string>();
        data.className = value.at("className").get<std::string>();
        data.spriteSetId = value.at("spriteSetId").get<std::string>();
        if (!readInt(value.at("acquisitionIndex"), data.acquisitionIndex) ||
            !readEnum(value.at("race"), static_cast<int>(Race::Undead), data.race) ||
            !readEnum(value.at("gender"), static_cast<int>(Gender::None), data.gender) ||
            !readInt(value.at("level"), data.level) ||
            !readInt(value.at("maxHp"), data.maxHp) ||
            !readInt(value.at("maxMp"), data.maxMp) ||
            !readInt(value.at("attack"), data.attack) ||
            !readInt(value.at("defense"), data.defense) ||
            !readInt(value.at("magic"), data.magic) ||
            !readInt(value.at("magicDefense"), data.magicDefense) ||
            !readInt(value.at("moveRange"), data.moveRange) ||
            !readInt(value.at("atkRange"), data.atkRange) ||
            !readInt(value.at("evasion"), data.evasion) ||
            !readInt(value.at("jump"), data.jump) ||
            !readInt(value.at("speed"), data.speed) ||
            !readInt(value.at("team"), data.team) ||
            !readEnum(value.at("baseClass"), static_cast<int>(BaseClass::Duelist), data.baseClass) ||
            !readEnum(value.at("promotion"), static_cast<int>(PromotionClass::Fencer), data.promotion))
            return false;

        for (const Json &entry : value.at("affinities"))
        {
            if (!entry.is_object())
                return false;
            ElementAffinity affinity{};
            if (!readEnum(entry.at("element"), static_cast<int>(Element::Neutral), affinity.element) ||
                !readEnum(entry.at("affinity"), static_cast<int>(Affinity::Absorb), affinity.affinity))
                return false;
            data.affinities.push_back(affinity);
        }
        for (const Json &skill : value.at("skillIds"))
        {
            if (!skill.is_string())
                return false;
            data.skillIds.push_back(skill.get<std::string>());
        }
        out = std::move(data);
        return true;
    }

    Json bonusesToJson(const StatBonuses &bonuses)
    {
        return Json{{"speed", bonuses.speed},
                    {"attack", bonuses.attack},
                    {"defense", bonuses.defense},
                    {"magic", bonuses.magic},
                    {"magicDef", bonuses.magicDef},
                    {"evasion", bonuses.evasion},
                    {"moveRange", bonuses.moveRange},
                    {"atkRange", bonuses.atkRange},
                    {"maxHp", bonuses.maxHp},
                    {"maxMp", bonuses.maxMp}};
    }

    bool bonusesFromJson(const Json &value, StatBonuses &out)
    {
        if (!value.is_object())
            return false;
        StatBonuses bonuses;
        if (!readInt(value.at("speed"), bonuses.speed) ||
            !readInt(value.at("attack"), bonuses.attack) ||
            !readInt(value.at("defense"), bonuses.defense) ||
            !readInt(value.at("magic"), bonuses.magic) ||
            !readInt(value.at("magicDef"), bonuses.magicDef) ||
            !readInt(value.at("evasion"), bonuses.evasion) ||
            !readInt(value.at("moveRange"), bonuses.moveRange) ||
            !readInt(value.at("atkRange"), bonuses.atkRange) ||
            !readInt(value.at("maxHp"), bonuses.maxHp) ||
            !readInt(value.at("maxMp"), bonuses.maxMp))
            return false;
        out = bonuses;
        return true;
    }

    Json skillProgressionToJson(const SkillProgression &skills)
    {
        Json learned = Json::object();
        for (const auto &[id, level] : skills.learnedSkills())
            learned[id] = level;
        auto names = [](const std::unordered_set<std::string> &values)
        {
            Json result = Json::array();
            for (const std::string &value : values)
                result.push_back(value);
            return result;
        };
        return Json{
            {"baseClass", static_cast<int>(skills.getBaseClass())},
            {"promotion", static_cast<int>(skills.getPromotion())},
            {"learned", std::move(learned)},
            {"equippedActive", names(skills.equippedActive())},
            {"equippedPassive", names(skills.equippedPassive())},
            {"equippedReaction", names(skills.equippedReaction())}};
    }

    bool readStringSet(const Json &value, std::unordered_set<std::string> &out)
    {
        if (!value.is_array())
            return false;
        for (const Json &entry : value)
            if (!entry.is_string() || !out.insert(entry.get<std::string>()).second)
                return false;
        return true;
    }

    bool skillProgressionFromJson(const Json &value, SkillProgression &out)
    {
        if (!value.is_object() || !value.at("learned").is_object())
            return false;
        BaseClass baseClass{};
        PromotionClass promotion{};
        if (!readEnum(value.at("baseClass"), static_cast<int>(BaseClass::Duelist), baseClass) ||
            !readEnum(value.at("promotion"), static_cast<int>(PromotionClass::Fencer), promotion))
            return false;

        std::unordered_map<std::string, int> learned;
        for (auto it = value.at("learned").begin(); it != value.at("learned").end(); ++it)
        {
            int level = 0;
            if (it.key().empty() || !readInt(it.value(), level) || level <= 0)
                return false;
            learned.emplace(it.key(), level);
        }
        std::unordered_set<std::string> active;
        std::unordered_set<std::string> passive;
        std::unordered_set<std::string> reaction;
        if (!readStringSet(value.at("equippedActive"), active) ||
            !readStringSet(value.at("equippedPassive"), passive) ||
            !readStringSet(value.at("equippedReaction"), reaction))
            return false;

        SkillProgression skills;
        skills.restore(baseClass, promotion, learned, active, passive, reaction);
        if (!skills.isValid())
            return false;
        out = std::move(skills);
        return true;
    }

    Json unitSnapshotToJson(const Unit::Snapshot &unit)
    {
        Json growth = Json::array();
        for (float value : unit.growthAccumulators)
            growth.push_back(value);
        Json statMods = Json::array();
        for (const TemporaryStatMod &mod : unit.statMods)
            statMods.push_back(Json{{"stat", static_cast<int>(mod.stat)},
                                    {"amount", mod.amount},
                                    {"turnsRemaining", mod.turnsRemaining}});
        Json statuses = Json::array();
        for (const ActiveStatus &status : unit.statuses)
            statuses.push_back(Json{{"type", static_cast<int>(status.type)},
                                    {"turnsRemaining", status.turnsRemaining},
                                    {"damagePerTick", status.damagePerTick}});
        Json actions = Json::array();
        for (ActionType action : unit.actions)
            actions.push_back(static_cast<int>(action));
        Json skills = Json::array();
        for (SkillType skill : unit.skills)
            skills.push_back(static_cast<int>(skill));
        return Json{
            {"data", unitDataToJson(unit.data)},
            {"innateSkillIds", unit.innateSkillIds},
            {"bonuses", bonusesToJson(unit.bonuses)},
            {"currentHp", unit.currentHp},
            {"currentMp", unit.currentMp},
            {"exp", unit.exp},
            {"skillPoints", unit.skillPoints},
            {"growthAccumulators", std::move(growth)},
            {"position", vec2iToJson(unit.position)},
            {"facing", static_cast<int>(unit.facing)},
            {"waitTime", unit.waitTime},
            {"moveRangeLeft", unit.moveRangeLeft},
            {"majorAction", static_cast<int>(unit.majorAction)},
            {"state", static_cast<int>(unit.state)},
            {"rosterInstanceId", unit.rosterInstanceId},
            {"statMods", std::move(statMods)},
            {"statuses", std::move(statuses)},
            {"actions", std::move(actions)},
            {"skills", std::move(skills)},
            {"skillProgression", skillProgressionToJson(unit.skillProgression)},
            {"templatePath", unit.templatePath},
            {"critical", unit.critical},
            {"boss", unit.boss},
            {"disappearOnDeath", unit.disappearOnDeath}};
    }

    bool unitSnapshotFromJson(const Json &value, Unit::Snapshot &out)
    {
        if (!value.is_object() || !value.at("growthAccumulators").is_array() ||
            value.at("growthAccumulators").size() != out.growthAccumulators.size() ||
            !value.at("innateSkillIds").is_array() || !value.at("statMods").is_array() ||
            !value.at("statuses").is_array() || !value.at("actions").is_array() ||
            !value.at("skills").is_array())
            return false;
        Unit::Snapshot unit;
        if (!unitDataFromJson(value.at("data"), unit.data) ||
            !bonusesFromJson(value.at("bonuses"), unit.bonuses) ||
            !readInt(value.at("currentHp"), unit.currentHp) ||
            !readInt(value.at("currentMp"), unit.currentMp) ||
            !readInt(value.at("exp"), unit.exp) ||
            !readInt(value.at("skillPoints"), unit.skillPoints) ||
            !readVec2i(value.at("position"), unit.position) ||
            !readEnum(value.at("facing"), static_cast<int>(IsoDirection::NorthWest), unit.facing) ||
            !readInt(value.at("waitTime"), unit.waitTime) ||
            !readInt(value.at("moveRangeLeft"), unit.moveRangeLeft) ||
            !readEnum(value.at("majorAction"), static_cast<int>(MajorAction::Defend), unit.majorAction) ||
            !readEnum(value.at("state"), static_cast<int>(UnitState::Dead), unit.state) ||
            !readInt(value.at("rosterInstanceId"), unit.rosterInstanceId) ||
            !value.at("templatePath").is_string() ||
            !value.at("critical").is_boolean() ||
            !value.at("boss").is_boolean() ||
            !value.at("disappearOnDeath").is_boolean() ||
            !skillProgressionFromJson(value.at("skillProgression"), unit.skillProgression))
            return false;
        unit.templatePath = value.at("templatePath").get<std::string>();
        unit.critical = value.at("critical").get<bool>();
        unit.boss = value.at("boss").get<bool>();
        unit.disappearOnDeath = value.at("disappearOnDeath").get<bool>();

        for (const Json &skill : value.at("innateSkillIds"))
        {
            if (!skill.is_string())
                return false;
            unit.innateSkillIds.push_back(skill.get<std::string>());
        }
        for (std::size_t i = 0; i < unit.growthAccumulators.size(); ++i)
            if (!readFloat(value.at("growthAccumulators")[i], unit.growthAccumulators[i]) ||
                unit.growthAccumulators[i] < 0.0f || unit.growthAccumulators[i] >= 1.0f)
                return false;
        for (const Json &entry : value.at("statMods"))
        {
            if (!entry.is_object())
                return false;
            TemporaryStatMod mod;
            if (!readEnum(entry.at("stat"), static_cast<int>(StatKind::Evasion), mod.stat) ||
                !readInt(entry.at("amount"), mod.amount) ||
                !readInt(entry.at("turnsRemaining"), mod.turnsRemaining) ||
                mod.turnsRemaining <= 0)
                return false;
            unit.statMods.push_back(mod);
        }
        for (const Json &entry : value.at("statuses"))
        {
            if (!entry.is_object())
                return false;
            ActiveStatus status;
            if (!readEnum(entry.at("type"), static_cast<int>(StatusType::AttackDown), status.type) ||
                !readInt(entry.at("turnsRemaining"), status.turnsRemaining) ||
                !readInt(entry.at("damagePerTick"), status.damagePerTick) ||
                status.turnsRemaining <= 0 || status.damagePerTick < 0)
                return false;
            unit.statuses.push_back(status);
        }
        for (const Json &entry : value.at("actions"))
        {
            ActionType action{};
            if (!readEnum(entry, static_cast<int>(ActionType::Wait), action))
                return false;
            unit.actions.push_back(action);
        }
        for (const Json &entry : value.at("skills"))
        {
            SkillType skill{};
            if (!readEnum(entry, static_cast<int>(SkillType::Foo_Undead), skill))
                return false;
            unit.skills.push_back(skill);
        }
        out = std::move(unit);
        return true;
    }

    Json sessionToJson(const BattleSession::Snapshot &session)
    {
        Json units = Json::array();
        for (const Unit::Snapshot &unit : session.units)
            units.push_back(unitSnapshotToJson(unit));
        Json timeline = Json::array();
        for (const TurnQueue::SnapshotEntry &entry : session.timeline)
            timeline.push_back(Json{{"unitIndex", entry.unitIndex},
                                    {"timeUntilTurn", entry.timeUntilTurn}});
        return Json{
            {"units", std::move(units)},
            {"timeline", std::move(timeline)},
            {"victoryType", static_cast<int>(session.victoryRule.type)},
            {"turnsToSurvive", session.victoryRule.turnsToSurvive},
            {"defeatType", static_cast<int>(session.defeatRule.type)},
            {"result", static_cast<int>(session.result)},
            {"turnsElapsed", session.turnsElapsed}};
    }

    bool sessionFromJson(const Json &value, BattleSession::Snapshot &out)
    {
        if (!value.is_object() || !value.at("units").is_array() ||
            !value.at("timeline").is_array())
            return false;
        BattleSession::Snapshot session;
        for (const Json &entry : value.at("units"))
        {
            Unit::Snapshot unit;
            if (!unitSnapshotFromJson(entry, unit))
                return false;
            session.units.push_back(std::move(unit));
        }
        std::unordered_set<std::size_t> timelineUnits;
        for (const Json &entry : value.at("timeline"))
        {
            if (!entry.is_object())
                return false;
            std::uint64_t index = 0;
            if (!entry.at("unitIndex").is_number_unsigned() ||
                !readFloat(entry.at("timeUntilTurn"), session.timeline.emplace_back().timeUntilTurn))
                return false;
            index = entry.at("unitIndex").get<std::uint64_t>();
            if (index >= session.units.size() ||
                !timelineUnits.insert(static_cast<std::size_t>(index)).second ||
                session.timeline.back().timeUntilTurn < 0.0f)
                return false;
            session.timeline.back().unitIndex = static_cast<std::size_t>(index);
        }
        if (!readEnum(value.at("victoryType"), static_cast<int>(VictoryConditionType::SurviveTurns),
                      session.victoryRule.type) ||
            !readInt(value.at("turnsToSurvive"), session.victoryRule.turnsToSurvive) ||
            !readEnum(value.at("defeatType"), static_cast<int>(DefeatConditionType::CriticalUnitDied),
                      session.defeatRule.type) ||
            !readEnum(value.at("result"), static_cast<int>(BattleResult::Defeat), session.result) ||
            !readInt(value.at("turnsElapsed"), session.turnsElapsed) ||
            session.turnsElapsed < 0 || session.victoryRule.turnsToSurvive < 0)
            return false;
        out = std::move(session);
        return true;
    }

    Json mapToJson(const BattleMap::Snapshot &map)
    {
        Json tiles = Json::array();
        for (const GameTile &tile : map.tiles)
            tiles.push_back(Json{{"col", tile.col},
                                 {"row", tile.row},
                                 {"height", tile.height},
                                 {"classFlags", tile.classFlags},
                                 {"impassable", tile.impassable}});
        return Json{{"cols", map.cols}, {"rows", map.rows}, {"tiles", std::move(tiles)}};
    }

    bool mapFromJson(const Json &value, BattleMap::Snapshot &out)
    {
        if (!value.is_object() || !value.at("tiles").is_array())
            return false;
        BattleMap::Snapshot map;
        if (!readInt(value.at("cols"), map.cols) || !readInt(value.at("rows"), map.rows) ||
            map.cols <= 0 || map.rows <= 0 ||
            static_cast<std::uint64_t>(map.cols) * static_cast<std::uint64_t>(map.rows) !=
                value.at("tiles").size())
            return false;
        for (const Json &entry : value.at("tiles"))
        {
            if (!entry.is_object() || !entry.at("classFlags").is_number_unsigned() ||
                !entry.at("impassable").is_boolean())
                return false;
            GameTile tile;
            if (!readInt(entry.at("col"), tile.col) ||
                !readInt(entry.at("row"), tile.row) ||
                !readInt(entry.at("height"), tile.height))
                return false;
            const std::uint64_t flags = entry.at("classFlags").get<std::uint64_t>();
            if (flags > std::numeric_limits<std::uint32_t>::max())
                return false;
            tile.classFlags = static_cast<std::uint32_t>(flags);
            tile.impassable = entry.at("impassable").get<bool>();
            const std::size_t expected = map.tiles.size();
            if (tile.col != static_cast<int>(expected % static_cast<std::size_t>(map.cols)) ||
                tile.row != static_cast<int>(expected / static_cast<std::size_t>(map.cols)))
                return false;
            map.tiles.push_back(tile);
        }
        out = std::move(map);
        return true;
    }

    Json eventsToJson(const BattleEventSystem::Snapshot &events)
    {
        Json variables = Json::object();
        for (const auto &[key, value] : events.variables)
            variables[key] = value;
        return Json{{"variables", std::move(variables)},
                    {"firedOnce", events.firedOnce},
                    {"turn", events.turn}};
    }

    bool eventsFromJson(const Json &value, BattleEventSystem::Snapshot &out)
    {
        if (!value.is_object() || !value.at("variables").is_object() ||
            !value.at("firedOnce").is_array())
            return false;
        BattleEventSystem::Snapshot events;
        for (auto it = value.at("variables").begin(); it != value.at("variables").end(); ++it)
        {
            int variable = 0;
            if (!readInt(it.value(), variable))
                return false;
            events.variables.emplace(it.key(), variable);
        }
        std::unordered_set<int> fired;
        for (const Json &entry : value.at("firedOnce"))
        {
            int index = 0;
            if (!readInt(entry, index) || index < 0 || !fired.insert(index).second)
                return false;
            events.firedOnce.push_back(index);
        }
        if (!readInt(value.at("turn"), events.turn) || events.turn < 0)
            return false;
        out = std::move(events);
        return true;
    }
}

nlohmann::json BattleSaveCodec::encode(const BattleSnapshot &snapshot)
{
    Json tips = Json::array();
    for (bool shown : snapshot.tutorialTips)
        tips.push_back(shown);
    return Json{
        {"schemaVersion", snapshot.schemaVersion},
        {"mapPath", snapshot.mapPath},
        {"returnWorldNodeId", snapshot.returnWorldNodeId},
        {"tutorial", snapshot.tutorial},
        {"session", sessionToJson(snapshot.session)},
        {"map", mapToJson(snapshot.map)},
        {"events", eventsToJson(snapshot.events)},
        {"randomState", snapshot.randomState},
        {"pendingRewardXp", snapshot.pendingRewardXp},
        {"cursorPosition", vec2iToJson(snapshot.cursorPosition)},
        {"cameraOffset", vec2fToJson(snapshot.cameraOffset)},
        {"worldZoom", snapshot.worldZoom},
        {"cameraRotation", snapshot.cameraRotation},
        {"moveStartPosition", vec2iToJson(snapshot.moveStartPosition)},
        {"moveStartPointsLeft", snapshot.moveStartPointsLeft},
        {"canUndoLastMove", snapshot.canUndoLastMove},
        {"selectedSkillId", snapshot.selectedSkillId},
        {"battleTutorialPending", snapshot.battleTutorialPending},
        {"tutorialDeployTipShown", snapshot.tutorialDeployTipShown},
        {"tutorialTips", std::move(tips)},
        {"topBattleText", snapshot.topBattleText}};
}

bool BattleSaveCodec::decode(const nlohmann::json &value, BattleSnapshot &out)
{
    try
    {
        if (!value.is_object() || !value.at("tutorialTips").is_array() ||
            value.at("tutorialTips").size() != out.tutorialTips.size())
            return false;

        BattleSnapshot snapshot;
        if (!readInt(value.at("schemaVersion"), snapshot.schemaVersion) ||
            snapshot.schemaVersion != 1 ||
            !value.at("mapPath").is_string() ||
            !readInt(value.at("returnWorldNodeId"), snapshot.returnWorldNodeId) ||
            snapshot.returnWorldNodeId < 0 ||
            !value.at("tutorial").is_boolean() ||
            !sessionFromJson(value.at("session"), snapshot.session) ||
            !mapFromJson(value.at("map"), snapshot.map) ||
            !eventsFromJson(value.at("events"), snapshot.events) ||
            !value.at("randomState").is_string() ||
            !value.at("pendingRewardXp").is_array() ||
            !readVec2i(value.at("cursorPosition"), snapshot.cursorPosition) ||
            !readVec2f(value.at("cameraOffset"), snapshot.cameraOffset) ||
            !readFloat(value.at("worldZoom"), snapshot.worldZoom) ||
            snapshot.worldZoom <= 0.0f ||
            !readInt(value.at("cameraRotation"), snapshot.cameraRotation) ||
            snapshot.cameraRotation < 0 || snapshot.cameraRotation > 3 ||
            !readVec2i(value.at("moveStartPosition"), snapshot.moveStartPosition) ||
            !readInt(value.at("moveStartPointsLeft"), snapshot.moveStartPointsLeft) ||
            snapshot.moveStartPointsLeft < 0 ||
            !value.at("canUndoLastMove").is_boolean() ||
            !value.at("selectedSkillId").is_string() ||
            !value.at("battleTutorialPending").is_boolean() ||
            !value.at("tutorialDeployTipShown").is_boolean() ||
            !value.at("topBattleText").is_string())
            return false;
        snapshot.mapPath = value.at("mapPath").get<std::string>();
        snapshot.tutorial = value.at("tutorial").get<bool>();
        snapshot.randomState = value.at("randomState").get<std::string>();
        for (const Json &xp : value.at("pendingRewardXp"))
        {
            int amount = 0;
            if (!readInt(xp, amount) || amount <= 0)
                return false;
            snapshot.pendingRewardXp.push_back(amount);
        }
        snapshot.canUndoLastMove = value.at("canUndoLastMove").get<bool>();
        snapshot.selectedSkillId = value.at("selectedSkillId").get<std::string>();
        snapshot.battleTutorialPending = value.at("battleTutorialPending").get<bool>();
        snapshot.tutorialDeployTipShown = value.at("tutorialDeployTipShown").get<bool>();
        snapshot.topBattleText = value.at("topBattleText").get<std::string>();
        if (snapshot.mapPath.empty() || snapshot.randomState.empty())
            return false;
        for (std::size_t i = 0; i < snapshot.tutorialTips.size(); ++i)
        {
            if (!value.at("tutorialTips")[i].is_boolean())
                return false;
            snapshot.tutorialTips[i] = value.at("tutorialTips")[i].get<bool>();
        }
        out = std::move(snapshot);
        return true;
    }
    catch (const nlohmann::json::exception &error)
    {
        LOG_ERROR("BattleSaveCodec", "Invalid battle snapshot: %s", error.what());
        return false;
    }
}
