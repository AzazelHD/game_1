#include "battle/combat/PendingAttackController.h"

#include <algorithm>
#include <cstdlib>

#include "battle/unit/Unit.h"
#include "config/UiTuning.h"
#include "battle/map/Grid.h"
#include "battle/map/BattleMap.h"
#include "battle/map/AttackRange.h"
#include "data/SkillLoader.h" // SkillData
#include "renderer/BattleWorldProjection.h"

void PendingAttackController::begin(Unit *active, Vec2i targetPos, Unit *directTarget,
                                    const SkillData *skill, const RangeRule &rule,
                                    const Grid &grid, const BattleMap &battleMap,
                                    const std::vector<Unit *> &units)
{
    m_targets.clear();
    m_tiles.clear();
    m_center = targetPos;
    m_focus = 0;

    if (!active)
        return;

    if (skill && skill->targetsAll())
    {
        for (Unit *u : units)
            if (u && !u->isDead() && (skill->targetAllUnits || u->getTeam() != active->getTeam()))
                m_targets.push_back(u);
    }
    else if (skill && skill->area > 0)
    {
        // AoE hits everyone in range regardless of team — including the
        // caster themself if they're standing in the blast. Only
        // single-target (area == 0) is restricted to enemies, and that
        // restriction lives in HumanTurnController's targeting instead.
        const std::unordered_set<Vec2i, Vec2iHash> splashTiles =
            AttackRange::computeSplashTiles(grid, battleMap, targetPos, rule);
        for (Unit *u : units)
        {
            if (!u || u->isDead())
                continue;
            if (splashTiles.count(u->getPosition()))
                m_targets.push_back(u);
        }
    }
    else if (directTarget)
    {
        m_targets.push_back(directTarget);
    }

    if (skill && (skill->area > 0 || skill->targetsAll()))
    {
        const Vec2i origin = active->getPosition();
        const bool hasAimTarget = !skill->targetsAll() &&
            std::any_of(m_targets.begin(), m_targets.end(),
                        [targetPos](const Unit *u) { return u->getPosition() == targetPos; });
        const auto priority = [&](const Unit *u)
        {
            if (hasAimTarget && u->getPosition() == targetPos)
                return 0;
            if (!hasAimTarget && u->getTeam() != active->getTeam())
                return 0;
            return 1;
        };
        std::stable_sort(m_targets.begin(), m_targets.end(), [&](const Unit *a, const Unit *b)
        {
            const Vec2i pa = a->getPosition();
            const Vec2i pb = b->getPosition();
            if (priority(a) != priority(b))
                return priority(a) < priority(b);
            const int da = std::abs(pa.x - origin.x) + std::abs(pa.y - origin.y);
            const int db = std::abs(pb.x - origin.x) + std::abs(pb.y - origin.y);
            if (Tuning::Camera::kTargetOrder == Tuning::Camera::TargetOrder::NearestCaster && da != db)
                return da < db;
            if (pa.y != pb.y)
                return pa.y < pb.y;
            return pa.x < pb.x;
        });
        if (skill->targetsAll() && directTarget)
        {
            const auto selected = std::find(m_targets.begin(), m_targets.end(), directTarget);
            if (selected != m_targets.end())
                m_focus = static_cast<int>(selected - m_targets.begin());
        }
    }

    for (Unit *u : m_targets)
        m_tiles.insert(u->getPosition());
}

std::optional<Vec2f> PendingAttackController::focusedTargetCenter(const BattleMap &map, int tileWidth, int tileHeight) const
{
    const Unit *unit = focusedTarget();
    if (unit)
        return battleworld::tileSurfaceIso(map, unit->getPosition(), tileWidth, tileHeight);
    return std::nullopt;
}

void PendingAttackController::cycleFocus(int delta)
{
    if (m_targets.empty())
        return;
    const int count = static_cast<int>(m_targets.size());
    m_focus = (m_focus + delta + count) % count;
}

void PendingAttackController::clear()
{
    m_targets.clear();
    m_tiles.clear();
    m_center = Vec2i{0, 0};
    m_focus = 0;
}

Unit *PendingAttackController::focusedTarget() const
{
    if (m_targets.empty())
        return nullptr;
    const int idx = std::clamp(m_focus, 0, static_cast<int>(m_targets.size()) - 1);
    return m_targets[idx];
}
