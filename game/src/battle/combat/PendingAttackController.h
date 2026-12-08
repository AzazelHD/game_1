#pragma once

#include "engine/math/Vec2.h"
#include "battle/map/MovementRange.h"
#include "battle/map/RangeRule.h"

#include <vector>
#include <unordered_set>
#include <optional>

class Unit;
class Grid;
class BattleMap;
struct SkillData;

class PendingAttackController
{
public:
    // Builds the target/tile set from the skill area (or a single direct target).
    // Uses the skill's RangeRule + map geometry so AoE splash respects height
    // and line-of-sight rules.
    void begin(Unit *active, Vec2i targetPos, Unit *directTarget,
               const SkillData *skill, const RangeRule &rule,
               const Grid &grid, const BattleMap &battleMap,
               const std::vector<Unit *> &units);

    void cycleFocus(int delta);
    void clear();

    bool empty() const { return m_targets.empty(); }
    Vec2i center() const { return m_center; }
    Unit *focusedTarget() const;
    const std::vector<Unit *> &targets() const { return m_targets; }
    const std::unordered_set<Vec2i, Vec2iHash> &tiles() const { return m_tiles; }
    std::optional<Vec2f> focusedTargetCenter(const BattleMap &map, int tileWidth, int tileHeight) const;
    std::optional<Vec2f> cameraTarget(const BattleMap &map, int tileWidth, int tileHeight) const;

private:
    std::vector<Unit *> m_targets;
    std::unordered_set<Vec2i, Vec2iHash> m_tiles;
    Vec2i m_center{0, 0};
    int m_focus = 0;
    bool m_showOverview = false;
    bool m_overviewInCycle = false;
    bool m_global = false;
};
