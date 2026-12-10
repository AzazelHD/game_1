#include "battle/systems/MovementCommitSystem.h"

#include "battle/BattleSession.h"
#include "battle/map/BattleMap.h"
#include "battle/map/Grid.h"
#include "battle/map/MoveRules.h"
#include "battle/map/MovementRange.h"
#include "battle/map/Pathfinder.h"
#include "battle/unit/Unit.h"
#include "config/MovementTuning.h"
#include "engine/math/MathUtils.h"
#include "inventory/Gear.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

namespace
{
    using OccupancyMap = std::unordered_map<Vec2i, int, Vec2iHash>;

    [[nodiscard]] MoveOccupancy occupancyAt(const OccupancyMap &unitTeamAt, int team, Vec2i tile)
    {
        const auto it = unitTeamAt.find(tile);
        if (it == unitTeamAt.end())
            return MoveOccupancy::Empty;
        return it->second == team ? MoveOccupancy::Ally : MoveOccupancy::Enemy;
    }

    [[nodiscard]] bool isGapStep(Vec2i from, Vec2i to)
    {
        return manhattanDistance(from, to) == 2;
    }

    [[nodiscard]] PathRules makeRules(const Grid *grid, const BattleMap *map, int jump, int team,
                                      const OccupancyMap &unitTeamAt, bool allowGap)
    {
        PathRules rules;
        rules.getNeighbors = [grid, map, jump, team, &unitTeamAt, allowGap](Vec2i from) -> std::vector<Vec2i>
        {
            static const Vec2i dirs[4] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            std::vector<Vec2i> out;

            const auto occupancy = [&unitTeamAt, team](Vec2i tile)
            { return occupancyAt(unitTeamAt, team, tile); };

            const int fromHeight = MoveRules::heightAt(*map, from);
            for (const Vec2i &d : dirs)
            {
                const Vec2i to{from.x + d.x, from.y + d.y};
                if (!grid->isValid(to) || !MoveRules::standableTerrain(*map, to))
                    continue;
                if (!MoveRules::stepHeightAllowed(
                        fromHeight, MoveRules::heightAt(*map, to), jump))
                    continue;
                if (occupancy(to) == MoveOccupancy::Enemy)
                    continue; // enemy fully blocks; allies may be traversed
                out.push_back(to);
            }

            if (!allowGap || !MoveRules::gapJumpEnabled(jump))
                return out;

            for (const Vec2i &d : dirs)
            {
                const Vec2i mid{from.x + d.x, from.y + d.y};
                const Vec2i dest{from.x + d.x * 2, from.y + d.y * 2};
                if (!grid->isValid(dest))
                    continue;
                if (!MoveRules::gapDestinationHeightAllowed(
                        fromHeight, MoveRules::heightAt(*map, dest)))
                    continue;
                // Normal pathing already covers a walkable MID tile.
                if (MoveRules::canWalkNormally(*grid, *map, from, mid, jump, occupancy(mid)))
                    continue;
                if (!MoveRules::gapMidRiseAllowed(
                        fromHeight, MoveRules::heightAt(*map, mid)))
                    continue;
                if (MoveRules::gapMidBlocks(occupancy(mid)))
                    continue;
                if (!MoveRules::standableTerrain(*map, dest))
                    continue;
                if (occupancy(dest) == MoveOccupancy::Enemy)
                    continue; // allies may be crossed as intermediates
                out.push_back(dest);
            }
            return out;
        };

        rules.moveCost = [grid](Vec2i from, Vec2i to) -> int
        {
            return isGapStep(from, to) ? Tuning::Movement::kGapJumpCost
                                       : grid->getMoveCost(from, to);
        };
        return rules;
    }

    [[nodiscard]] int tilePathCost(const Grid &grid, const std::vector<Vec2i> &path)
    {
        int cost = 0;
        for (std::size_t i = 1; i < path.size(); ++i)
            cost += isGapStep(path[i - 1], path[i])
                        ? Tuning::Movement::kGapJumpCost
                        : grid.getMoveCost(path[i - 1], path[i]);
        return cost;
    }

    [[nodiscard]] bool pathUsesGap(const std::vector<Vec2i> &path)
    {
        for (std::size_t i = 1; i < path.size(); ++i)
            if (isGapStep(path[i - 1], path[i]))
                return true;
        return false;
    }

    [[nodiscard]] std::vector<MoveSegment> toSegments(const BattleMap &map,
                                                      const std::vector<Vec2i> &path)
    {
        std::vector<MoveSegment> segments;
        segments.reserve(path.size() - 1);
        for (std::size_t i = 1; i < path.size(); ++i)
        {
            MoveSegment segment;
            segment.from = path[i - 1];
            segment.to = path[i];
            segment.kind = isGapStep(segment.from, segment.to)
                               ? MoveSegmentKind::GapJump
                               : classifyHeightStep(MoveRules::heightAt(map, segment.from),
                                                    MoveRules::heightAt(map, segment.to));
            segments.push_back(segment);
        }
        return segments;
    }
} // namespace

MovementCommitResult MovementCommitSystem::commitMovement(BattleSession &session,
                                                          const Grid &grid,
                                                          const BattleMap &map,
                                                          Unit *unit,
                                                          Vec2i destination)
{
    MovementCommitResult result;

    if (!unit || !grid.isValid(destination))
        return result;

    for (const Unit *other : session.getUnitPtrs())
        if (other && other != unit && !other->isDead() && other->getPosition() == destination)
            return result;

    const Vec2i start = unit->getPosition();
    const bool teleporting = unit->hasGearSpecialEffect(GearSpecialEffect::TeleportMovement);

    if (teleporting)
    {
        const auto reachable = MovementRange::compute(grid, map, start, unit->getMoveRangeLeft(),
                                                       unit->getTeam(), session.getUnitPtrs(),
                                                       unit->getJump(),
                                                       MovementRangeOptions{.ignoreUnitCollisionAlongPath = true});
        const auto cost = reachable.costs.find(destination);
        if (cost == reachable.costs.end())
            return result;
        result.valid = true;
        result.teleport = true;
        result.cost = cost->second;
        return result;
    }

    OccupancyMap unitTeamAt;
    for (Unit *u : session.getUnitPtrs())
        if (u && !u->isDead())
            unitTeamAt[u->getPosition()] = u->getTeam();

    const int team = unit->getTeam();
    const int jump = unit->getJump();

    const PathRules mixedRules = makeRules(&grid, &map, jump, team, unitTeamAt, true);
    std::vector<Vec2i> path =
        Pathfinder::findPath(grid, PathRequest{start, destination}, mixedRules);

    // Tie-break: at equal cost, prefer a path made only of normal steps.
    if (path.size() >= 2 && pathUsesGap(path))
    {
        const PathRules normalRules = makeRules(&grid, &map, jump, team, unitTeamAt, false);
        const std::vector<Vec2i> normalPath =
            Pathfinder::findPath(grid, PathRequest{start, destination}, normalRules);
        if (normalPath.size() >= 2 &&
            tilePathCost(grid, normalPath) <= tilePathCost(grid, path))
            path = normalPath;
    }

    if (path.size() < 2)
        return result;

    const int cost = tilePathCost(grid, path);
    if (cost < 0 || cost > unit->getMoveRangeLeft())
        return result;

    result.segments = toSegments(map, path);
    result.cost = cost;
    result.valid = true;
    return result;
}
