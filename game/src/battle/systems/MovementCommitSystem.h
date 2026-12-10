#pragma once

#include "battle/map/MoveSegment.h"
#include "engine/math/Vec2.h"

#include <vector>

class BattleSession;
class Grid;
class BattleMap;
class Unit;

// Outcome of MovementCommitSystem::commitMovement(). `valid` is false when the
// move cannot happen (no unit, out of grid, destination unreachable). When
// valid && teleport, the move is confirmed but there is no walking path
// (TeleportMovement gear effect — the caller skips the walk animation).
//
// `segments` is the typed path the animator plays. Gap jumps appear as one
// segment whose from/to are two tiles apart; every other segment is a normal
// one-tile step classified by its height delta.
struct MovementCommitResult
{
    bool valid = false;
    bool teleport = false;
    int cost = 0;
    std::vector<MoveSegment> segments;
};

// MovementCommitSystem validates a unit's move to a destination and computes
// the typed path to walk.
//
// It uses the same walkability rules MovementRange used (height/jump
// restriction, enemy-blocks/ally-passes-through occupancy, gap jumps), so
// Pathfinder reconstructs a path to the chosen destination. Occupied
// destinations are rejected even for teleporting units.
// Teleporting units skip path reconstruction — the move commits instantly.
class MovementCommitSystem
{
public:
    static MovementCommitResult commitMovement(BattleSession &session,
                                               const Grid &grid,
                                               const BattleMap &map,
                                               Unit *unit,
                                               Vec2i destination);
};
