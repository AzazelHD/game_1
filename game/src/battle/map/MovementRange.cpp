#include "MovementRange.h"
#include "Grid.h"
#include "battle/map/BattleMap.h"
#include "battle/unit/Unit.h"
#include <queue>
#include <unordered_map>
#include <cstdlib> // for std::abs

MovementRange::Result MovementRange::compute(
    const Grid &grid,
    const BattleMap &battleMap,
    Vec2i start,
    int movementPoints,
    int team,
    const std::vector<Unit *> &allUnits,
    int jump,
    MovementRangeOptions options)
{
    Result result;
    std::unordered_map<Vec2i, int, Vec2iHash> bestCosts;

    struct Node
    {
        Vec2i pos;
        int costSoFar;
    };
    auto moreExpensive = [](const Node &a, const Node &b) { return a.costSoFar > b.costSoFar; };
    std::priority_queue<Node, std::vector<Node>, decltype(moreExpensive)> q(moreExpensive);
    q.push({start, 0});
    bestCosts.emplace(start, 0);

    // Quick lookup: which unit (by team) is on each tile
    std::unordered_map<Vec2i, int, Vec2iHash> unitTeamAt; // position -> team
    for (const Unit *u : allUnits)
    {
        if (u && !u->isDead())
            unitTeamAt[u->getPosition()] = u->getTeam();
    }

    static const Vec2i dirs[4] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

    auto canEnter = [&](Vec2i from, Vec2i to, int remaining) -> bool
    {
        if (!grid.isValid(to))
            return false;

        // Height restriction – uses unit's jump stat
        if (std::abs(battleMap.at(to.x, to.y).height - battleMap.at(from.x, from.y).height) > jump)
            return false;

        // Normal movement follows the existing enemy-blocks/ally-passes
        // contract. Teleport movement may traverse occupied tiles but can
        // never land on one (filtered when adding to Result below).
        auto it = unitTeamAt.find(to);
        if (!options.ignoreUnitCollisionAlongPath && it != unitTeamAt.end())
        {
            int occTeam = it->second;
            if (occTeam != team) // enemy unit blocks completely
                return false;
            // Ally unit – can pass through but not stop (handled later)
        }

        // Movement cost
        const int cost = grid.getMoveCost(from, to);
        return cost <= remaining;
    };

    while (!q.empty())
    {
        Node cur = q.top();
        q.pop();
        if (cur.costSoFar != bestCosts.at(cur.pos))
            continue;

        for (const Vec2i &d : dirs)
        {
            Vec2i next = {cur.pos.x + d.x, cur.pos.y + d.y};

            if (!canEnter(cur.pos, next, movementPoints - cur.costSoFar))
                continue;

            const int stepCost = grid.getMoveCost(cur.pos, next);
            const int totalCost = cur.costSoFar + stepCost;
            const auto previous = bestCosts.find(next);
            if (previous != bestCosts.end() && previous->second <= totalCost)
                continue;
            bestCosts[next] = totalCost;

            // Occupied tiles are never landing destinations. In normal mode
            // enemies were rejected above and allies may be traversed only.
            auto it = unitTeamAt.find(next);
            if (it == unitTeamAt.end())
            {
                result.reachable.insert(next);
                result.costs[next] = totalCost;
            }

            q.push({next, totalCost});
        }
    }

    // Remove the starting tile from the result set
    result.reachable.erase(start);
    result.costs.erase(start);
    return result;
}
