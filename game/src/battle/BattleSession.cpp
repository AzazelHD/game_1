#include "battle/BattleSession.h"
#include "data/UnitLoader.h"
#include "battle/unit/UnitProgression.h"
#include "engine/core/Log.h"
#include "systems/PartyContext.h"
#include <algorithm>
#include <cassert>

namespace
{
    // The roster is the source of truth for level, exp, learned skills (and
    // unspent points, so mid-battle purchases persist) and the custom name.
    void applyRosterProgression(Unit &unit, const RosterUnit &rosterUnit)
    {
        unit.growToLevel(rosterUnit.level);
        unit.importRosterProgression(rosterUnit.skillPoints, rosterUnit.skills);
        unit.growToLevel(rosterUnit.level);
        unit.setExp(rosterUnit.exp);
        unit.setSkillPoints(rosterUnit.skillPoints);
        if (!rosterUnit.customName.empty())
            unit.setDisplayName(rosterUnit.customName);
    }
}

// ---------------------------------------------------------------------------
// public
// ---------------------------------------------------------------------------

void BattleSession::init(const std::vector<UnitSpawn> &spawns,
                         BattleVictoryRule victoryRule,
                         BattleDefeatRule defeatRule)
{
    m_units.clear();
    m_units.reserve(std::max(spawns.size(), static_cast<std::size_t>(UNIT_CAPACITY)));
    m_unitPtrs.clear();
    m_unitPtrs.reserve(std::max(spawns.size(), static_cast<std::size_t>(UNIT_CAPACITY)));
    m_unitGenerations.clear();
    m_retiredUnitPositions.clear();
    m_criticalUnits.clear();
    m_bossUnits.clear();
    m_result = BattleResult::Ongoing;
    m_victoryRule = victoryRule;
    m_defeatRule = defeatRule;
    m_turnsElapsed = 0;

    for (const auto &spawn : spawns)
    {
        Unit &unit = buildUnit(spawn);
        m_unitPtrs.push_back(&unit);
        m_unitGenerations[&unit] = ++m_nextUnitGeneration;

        if (spawn.isCritical)
            m_criticalUnits.push_back(&unit);
        if (spawn.isBoss)
            m_bossUnits.push_back(&unit);
    }

    m_queue.init(m_unitPtrs);
}

BattleSession::Snapshot BattleSession::snapshot() const
{
    Snapshot result;
    result.units.reserve(m_units.size());
    for (const Unit &unit : m_units)
        result.units.push_back(unit.snapshot());
    result.timeline = m_queue.snapshot(m_unitPtrs);
    result.victoryRule = m_victoryRule;
    result.defeatRule = m_defeatRule;
    result.result = m_result;
    result.turnsElapsed = m_turnsElapsed;
    return result;
}

bool BattleSession::restore(const Snapshot &snapshot)
{
    if (snapshot.units.size() > UNIT_CAPACITY || snapshot.turnsElapsed < 0 ||
        snapshot.timeline.size() > snapshot.units.size() ||
        snapshot.result > BattleResult::Defeat)
        return false;

    BattleSession restored;
    restored.m_units.reserve(UNIT_CAPACITY);
    restored.m_unitPtrs.reserve(UNIT_CAPACITY);
    for (const Unit::Snapshot &unitSnapshot : snapshot.units)
    {
        UnitSpawn spawn{
            .unitFilePath = unitSnapshot.templatePath,
            .startPos = unitSnapshot.position,
            .team = unitSnapshot.data.team,
            .rosterInstanceId = unitSnapshot.rosterInstanceId,
            .isCritical = unitSnapshot.critical,
            .isBoss = unitSnapshot.boss,
            .disappearOnDeath = unitSnapshot.disappearOnDeath,
        };
        Unit &unit = restored.buildUnit(spawn);
        if (!unit.restoreSnapshot(unitSnapshot))
            return false;
        restored.m_unitPtrs.push_back(&unit);
        if (unitSnapshot.critical)
            restored.m_criticalUnits.push_back(&unit);
        if (unitSnapshot.boss)
            restored.m_bossUnits.push_back(&unit);
    }

    if (!restored.m_queue.restore(restored.m_unitPtrs, snapshot.timeline))
        return false;
    restored.m_victoryRule = snapshot.victoryRule;
    restored.m_defeatRule = snapshot.defeatRule;
    restored.m_result = snapshot.result;
    restored.m_turnsElapsed = snapshot.turnsElapsed;

    m_units.swap(restored.m_units);
    m_unitPtrs.swap(restored.m_unitPtrs);
    m_criticalUnits.swap(restored.m_criticalUnits);
    m_bossUnits.swap(restored.m_bossUnits);
    std::swap(m_queue, restored.m_queue);
    std::swap(m_victoryRule, restored.m_victoryRule);
    std::swap(m_defeatRule, restored.m_defeatRule);
    std::swap(m_result, restored.m_result);
    std::swap(m_turnsElapsed, restored.m_turnsElapsed);
    m_unitGenerations.clear();
    m_retiredUnitPositions.clear();
    for (const Unit *unit : m_unitPtrs)
        m_unitGenerations[unit] = ++m_nextUnitGeneration;
    return true;
}

std::uint64_t BattleSession::unitGeneration(const Unit *unit) const
{
    if (std::find(m_unitPtrs.begin(), m_unitPtrs.end(), unit) == m_unitPtrs.end())
        return 0;
    const auto it = m_unitGenerations.find(unit);
    return it == m_unitGenerations.end() ? 0 : it->second;
}

std::optional<Vec2i> BattleSession::retiredUnitPosition(std::uint64_t generation) const
{
    const auto it = m_retiredUnitPositions.find(generation);
    if (it == m_retiredUnitPositions.end())
        return std::nullopt;
    return it->second;
}

Unit BattleSession::makeUnit(const UnitSpawn &spawn)
{
    UnitData data = UnitLoader::load(spawn.unitFilePath);
    data.team = spawn.team;
    const RaceData &raceData = getRaceData(data.race);
    const GenderData &genderData = getGenderData(data.gender);

    Unit unit(data, raceData, genderData, spawn.startPos);
    unit.setBattleMetadata(spawn.unitFilePath, spawn.isCritical, spawn.isBoss,
                           spawn.disappearOnDeath);
    if (spawn.rosterInstanceId >= 0)
    {
        unit.setRosterInstanceId(spawn.rosterInstanceId);
        PartyContext &partyContext = PartyContext::instance();
        partyContext.ensureInitialized();
        if (const RosterUnit *rosterUnit = partyContext.roster().findById(spawn.rosterInstanceId))
        {
            unit.setResolvedEquipmentLoadout(partyContext.roster().resolveLoadout(*rosterUnit, partyContext.gearCatalog()));
            applyRosterProgression(unit, *rosterUnit);
        }
    }
    else if (spawn.level > 1)
    {
        unit.growToLevel(spawn.level);
    }
    return unit;
}

bool BattleSession::spawnUnit(const UnitSpawn &spawn)
{
    if (m_units.size() >= m_units.capacity())
    {
        LOG_ERROR("BattleSession", "Cannot spawn unit: stable unit storage is full");
        return false;
    }

    Unit &unit = buildUnit(spawn);
    m_unitPtrs.push_back(&unit);
    m_unitGenerations[&unit] = ++m_nextUnitGeneration;
    m_queue.insert(&unit, TurnQueue::scaledCost(TurnQueue::BASE_MOVE_AND_ACTION_COST,
                                               unit.getSpeed()));

    if (spawn.isCritical)
        m_criticalUnits.push_back(&unit);
    if (spawn.isBoss)
        m_bossUnits.push_back(&unit);
    return true;
}

void BattleSession::replaceUnit(Unit *dead, const UnitSpawn &spawn)
{
    assert(dead != nullptr);
    assert(dead->isDead());

    auto it = std::find_if(m_units.begin(), m_units.end(),
                           [dead](const Unit &u)
                           { return &u == dead; });

    assert(it != m_units.end());

    // Remove from critical/boss lists if it was registered
    auto removeFn = [dead](Unit *u)
    { return u == dead; };
    m_criticalUnits.erase(std::remove_if(m_criticalUnits.begin(), m_criticalUnits.end(), removeFn), m_criticalUnits.end());
    m_bossUnits.erase(std::remove_if(m_bossUnits.begin(), m_bossUnits.end(), removeFn), m_bossUnits.end());

    // Remove old unit from timeline before overwriting the slot
    m_queue.remove(dead);

    // Overwrite slot in place — pointer to this slot remains valid
    m_retiredUnitPositions[m_unitGenerations.at(dead)] = dead->getPosition();
    *it = makeUnit(spawn);
    m_unitGenerations[dead] = ++m_nextUnitGeneration;

    // Register new unit in critical/boss lists if needed
    if (spawn.isCritical)
        m_criticalUnits.push_back(&(*it));
    if (spawn.isBoss)
        m_bossUnits.push_back(&(*it));

    // Insert into timeline as if it just moved
    m_queue.insert(&(*it), TurnQueue::scaledCost(TurnQueue::BASE_MOVE_AND_ACTION_COST,
                                                it->getSpeed()));
}

void BattleSession::applyDamage(Unit &target, const CombatResult &result)
{
    if (!result.hit)
        return;

    if (result.absorbed)
        target.heal(result.damage);
    else
        target.takeDamage(result.damage);

    // A landed attack wakes a sleeping unit — Sleep only persists against DoT
    // ticks (Unit::tickStatuses applies damage without breaking sleep).
    if (result.damage > 0)
        target.removeStatus(StatusType::Sleep);

    // Single funnel for every point where HP can drop, so a death can never
    // slip past the result evaluation. Covers player attacks, enemy attacks,
    // and AoE hits on multiple targets. Idempotent and cheap, so calling it
    // per-target is fine.
    checkBattleResult();
}

void BattleSession::applyKo(Unit &target)
{
    // Bypasses applyDamage() on purpose: a KO has no damage value, so it must
    // not wake a sleeping unit or be reported as a hit for any amount. It still
    // ends up in the same single result funnel.
    target.kill();
    checkBattleResult();
}

// ---------------------------------------------------------------------------
// private
// ---------------------------------------------------------------------------

Unit &BattleSession::buildUnit(const UnitSpawn &spawn)
{
    UnitData data = UnitLoader::load(spawn.unitFilePath);
    data.team = spawn.team;
    const RaceData &raceData = getRaceData(data.race);
    const GenderData &genderData = getGenderData(data.gender);

    m_units.emplace_back(data, raceData, genderData, spawn.startPos);
    m_units.back().setBattleMetadata(spawn.unitFilePath, spawn.isCritical, spawn.isBoss,
                                     spawn.disappearOnDeath);
    if (spawn.rosterInstanceId >= 0)
    {
        m_units.back().setRosterInstanceId(spawn.rosterInstanceId);
        PartyContext &partyContext = PartyContext::instance();
        partyContext.ensureInitialized();
        if (const RosterUnit *rosterUnit = partyContext.roster().findById(spawn.rosterInstanceId))
        {
            m_units.back().setResolvedEquipmentLoadout(partyContext.roster().resolveLoadout(*rosterUnit, partyContext.gearCatalog()));
            applyRosterProgression(m_units.back(), *rosterUnit);
        }
    }
    else if (spawn.level > 1)
    {
        m_units.back().growToLevel(spawn.level);
    }
    return m_units.back();
}

void BattleSession::checkBattleResult()
{
    if (m_result != BattleResult::Ongoing)
        return;

    // Defeat checked before victory, same priority order as the old
    // critical-unit-first logic.
    if (evaluateDefeat())
    {
        m_result = BattleResult::Defeat;
        return;
    }

    if (evaluateVictory())
    {
        m_result = BattleResult::Victory;
        return;
    }
}

bool BattleSession::evaluateDefeat() const
{
    switch (m_defeatRule.type)
    {
    case DefeatConditionType::CriticalUnitDied:
        for (const Unit *u : m_criticalUnits)
            if (u->isDead())
                return true;
        return false;
    case DefeatConditionType::AllAlliesDead:
    default:
        return allTeamDead(0); // players are always team 0
    }
}

bool BattleSession::evaluateVictory() const
{
    switch (m_victoryRule.type)
    {
    case VictoryConditionType::KillBoss:
        for (const Unit *u : m_bossUnits)
            if (u->isDead())
                return true;
        return false;
    case VictoryConditionType::SurviveTurns:
        return m_turnsElapsed >= m_victoryRule.turnsToSurvive;
    case VictoryConditionType::KillAll:
    default:
        return allEnemiesDead();
    }
}

bool BattleSession::allTeamDead(int team) const
{
    for (const auto &u : m_units)
    {
        if (u.getTeam() == team && !u.isDead())
            return false;
    }
    return true;
}

// Enemies are team >= 2 in this codebase (see EnemyDefinition::team default
// and BattleCatalog's entries), NOT team 1 — allTeamDead(1) was always
// vacuously true (no unit ever has team==1), meaning the old KillAll check
// would have reported victory instantly, the moment any BattleSession-backed
// battle started. This mirrors BattleState::countAliveEnemies()'s convention.
bool BattleSession::allEnemiesDead() const
{
    for (const auto &u : m_units)
    {
        if (u.getTeam() >= 2 && !u.isDead())
            return false;
    }
    return true;
}
