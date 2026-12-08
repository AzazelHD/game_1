#pragma once

#include "config/BattleCatalog.h"
#include "battle/unit/Unit.h"
#include "battle/combat/TurnQueue.h"
#include "battle/combat/CombatSystem.h"

#include <vector>
#include <string>
#include <cstdint>
#include <optional>
#include <unordered_map>

enum class BattleResult
{
    Ongoing,
    Victory,
    Defeat,
};

// Describes one unit's spawn — loaded from the battle JSON.
struct UnitSpawn
{
    std::string unitFilePath; // path to unit JSON
    Vec2i startPos;
    int team = 0;
    int rosterInstanceId = -1;     // player roster identity; -1 for non-roster spawns
    int level = 1;                 // template level for non-roster spawns (enemies)
    bool isCritical = false;       // defeat if this unit dies
    bool isBoss = false;           // victory if this unit dies
    bool disappearOnDeath = false; // if true, slot is freed and can be reused
};

// BattleSession owns all runtime data for one battle:
// units, turn queue, and battle result.
//
// BattleState owns a BattleSession and delegates all game logic to it.
// BattleState itself handles rendering and input only.
//
// Lifecycle:
//   init(spawns)  — load units from JSON, build TurnQueue, mark critical units
//   update(dt)    — advance turn logic (called by BattleState::update)
//   getResult()   — check if battle is over
//
// Mid-battle spawns (reinforcements, summons):
//   spawnUnit(spawn) rejects additions that would invalidate existing
//   non-owning Unit pointers.
class BattleSession
{
public:
    struct Snapshot
    {
        std::vector<Unit::Snapshot> units;
        std::vector<TurnQueue::SnapshotEntry> timeline;
        BattleVictoryRule victoryRule{};
        BattleDefeatRule defeatRule{};
        BattleResult result = BattleResult::Ongoing;
        int turnsElapsed = 0;
    };

    // Load all units from spawn list and initialise the turn queue.
    // Reserves at least UNIT_CAPACITY slots upfront for mid-battle spawns.
    // TurnQueue holds non-owning Unit* pointers — m_units must never reallocate.
    void init(const std::vector<UnitSpawn> &spawns,
              BattleVictoryRule victoryRule = {},
              BattleDefeatRule defeatRule = {});

    Snapshot snapshot() const;
    bool restore(const Snapshot &snapshot);

    // Constructs a Unit from a spawn without adding it to m_units.
    // Used by replaceUnit() to overwrite an existing slot in place.
    Unit makeUnit(const UnitSpawn &spawn);

    // Spawn a new unit mid-battle (reinforcement, summon, etc.).
    // Inserts the unit into m_units and re-inserts it into the turn queue.
    // Returns false if stable storage is full.
    bool spawnUnit(const UnitSpawn &spawn);

    // Replaces a disappeared unit's slot with a new spawn.
    // Used for wave missions — reuses the same memory slot so
    // TurnQueue pointers stay valid.
    void replaceUnit(Unit *dead, const UnitSpawn &spawn);

    // Current battle result.
    BattleResult getResult() const { return m_result; }
    BattleVictoryRule m_victoryRule{};
    BattleDefeatRule m_defeatRule{};
    int m_turnsElapsed = 0;

    // Read-only access for rendering.
    const std::vector<Unit> &getUnits() const { return m_units; }
    // Non-owning pointer view for consumers that need Unit* (HumanTurnController,
    // BattleRendererContext) — valid as long as m_units never reallocates
    // (guaranteed by the UNIT_CAPACITY reserve).
    std::vector<Unit *> &getUnitPtrs() { return m_unitPtrs; }
    const std::vector<Unit *> &getUnitPtrs() const { return m_unitPtrs; }
    std::uint64_t unitGeneration(const Unit *unit) const;
    std::optional<Vec2i> retiredUnitPosition(std::uint64_t generation) const;
    const std::vector<TurnEntry> &getPreview() const { return m_queue.getPreview(); }
    Unit *getCurrentUnit() { return m_queue.getCurrentUnit(); }
    Unit *getCurrentUnit() const { return m_queue.getCurrentUnit(); }
    // Pass-through for callers that grant a unit the next turn outright —
    // see TurnQueue::forceNext.
    void forceNext(Unit *unit) { m_queue.forceNext(unit); }
    // Pass-through for callers that need to advance the turn without going
    // through applyResult() (e.g. skipping a dead unit's turn).
    void advanceTurn(float timeCost)
    {
        m_queue.advance(timeCost);
        ++m_turnsElapsed;
    }

    // Applies a resolved hit's damage/heal to `target`. Does NOT advance the
    // turn queue — this game allows multiple actions/targets (e.g. an AoE
    // hitting several units) within a single turn, with turn advancement
    // happening later as its own explicit step (advanceTurn(), already used
    // by BattleState::advanceToNextUnit()). Bundling both into one call, as
    // the old applyResult() did, would advance the queue once per target hit.
    void applyDamage(Unit &target, const CombatResult &result);

    // Kills `target` outright for a Ko-effect skill. Deliberately a separate
    // entry point from applyDamage() so a KO never flows through the damage
    // path (and so no damage number is ever reported for it), but it still runs
    // the same result evaluation, so a KO can end the battle exactly like a
    // killing blow does.
    void applyKo(Unit &target);

    // Re-evaluates victory/defeat against the current board state. Cheap and
    // idempotent, so it is safe to call from both of the only two moments that
    // can resolve a battle: a unit dying, and a new turn starting.
    void checkResult() { checkBattleResult(); }

private:
    static constexpr int UNIT_CAPACITY = 16; // max units per battle incl. reinforcements

    std::vector<Unit> m_units;      // owns all units — never reallocates after init()
    std::vector<Unit *> m_unitPtrs; // parallel pointer view, kept in sync in init()/spawnUnit()
    std::unordered_map<const Unit *, std::uint64_t> m_unitGenerations;
    std::unordered_map<std::uint64_t, Vec2i> m_retiredUnitPositions;
    std::uint64_t m_nextUnitGeneration = 0;
    TurnQueue m_queue;
    BattleResult m_result = BattleResult::Ongoing;

    // Non-owning pointers into m_units — safe because m_units never reallocates.
    std::vector<Unit *> m_criticalUnits; // defeat immediately if any of these die
    std::vector<Unit *> m_bossUnits;     // victory immediately if any of these die

    // Shared unit construction logic used by both init() and spawnUnit().
    Unit &buildUnit(const UnitSpawn &spawn);

    // Win/lose condition checks — called inside applyResult().
    void checkBattleResult();

    // True if all units on a given team are dead.
    bool allTeamDead(int team) const;

    bool evaluateVictory() const;
    bool evaluateDefeat() const;
    bool allEnemiesDead() const;
};

// Returns the first live unit at `pos`, or nullptr. With enemiesOnly=true,
// only units whose team is non-zero (enemy/neutral) are considered.
inline Unit *unitAt(const std::vector<Unit *> &units, Vec2i pos, bool enemiesOnly = false)
{
    for (Unit *u : units)
        if (u && !u->isDead() && u->getPosition() == pos &&
            (!enemiesOnly || u->getTeam() != 0))
            return u;
    return nullptr;
}
