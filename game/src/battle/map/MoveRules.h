#pragma once

#include "battle/map/BattleMap.h"
#include "battle/map/Grid.h"
#include "config/MovementTuning.h"
#include "engine/math/Vec2.h"

#include <cstdlib>

// Occupancy as seen by the movement rules for one queried tile.
enum class MoveOccupancy
{
    Empty,
    Ally, // traversable, never a final destination
    Enemy
};

// Shared movement predicates. MovementRange (preview) and MovementCommitSystem
// (actual path) use these so the two always agree on what a gap jump is.
namespace MoveRules
{
    [[nodiscard]] inline int heightAt(const BattleMap &map, Vec2i tile)
    {
        return map.at(tile.x, tile.y).height;
    }

    [[nodiscard]] inline bool standableTerrain(const BattleMap &map, Vec2i tile)
    {
        return map.isValid(tile.x, tile.y) && !map.at(tile.x, tile.y).impassable;
    }

    [[nodiscard]] inline bool stepHeightAllowed(int fromHeight, int toHeight, int jump)
    {
        return std::abs(toHeight - fromHeight) <= jump;
    }

    // The ordinary one-tile traversal test. Used by the gap rules to decide
    // whether the MID tile is already crossable (in which case no gap edge is
    // generated).
    [[nodiscard]] inline bool canWalkNormally(const Grid &grid, const BattleMap &map,
                                              Vec2i from, Vec2i to, int jump,
                                              MoveOccupancy occupancy)
    {
        if (!grid.isValid(to) || !standableTerrain(map, to))
            return false;
        if (!stepHeightAllowed(heightAt(map, from), heightAt(map, to), jump))
            return false;
        return occupancy != MoveOccupancy::Enemy;
    }

    [[nodiscard]] inline bool gapJumpEnabled(int jump)
    {
        return jump >= Tuning::Movement::kGapJumpMinStat;
    }

    // A gap jump may only land level or one level down; never climb.
    [[nodiscard]] inline bool gapDestinationHeightAllowed(int originHeight, int destHeight)
    {
        return destHeight == originHeight || destHeight == originHeight - 1;
    }

    [[nodiscard]] inline bool gapMidRiseAllowed(int originHeight, int midHeight)
    {
        return midHeight <= originHeight + Tuning::Movement::kGapJumpMaxMidRise;
    }

    [[nodiscard]] inline bool gapMidBlocks(MoveOccupancy occupancy)
    {
        return occupancy == MoveOccupancy::Enemy && Tuning::Movement::kEnemyOnMidBlocksJump;
    }
}
