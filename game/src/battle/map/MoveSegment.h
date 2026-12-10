#pragma once

#include "engine/math/Vec2.h"

// One animated leg of a committed move. The pathfinder returns tiles; the
// movement commit turns each consecutive pair into a typed segment so the
// animator knows which arc to play.
enum class MoveSegmentKind
{
    WalkFlat,
    Climb,   // toHeight > fromHeight
    Drop,    // toHeight < fromHeight
    GapJump  // spans two tiles (from -> mid -> to), ballistic hump
};

struct MoveSegment
{
    Vec2i from{};
    Vec2i to{};
    MoveSegmentKind kind = MoveSegmentKind::WalkFlat;
};

// Classifies a one-tile step from its height delta. Gap jumps are decided by
// distance in the commit layer and never go through this helper.
[[nodiscard]] inline MoveSegmentKind classifyHeightStep(int fromHeight, int toHeight)
{
    if (toHeight > fromHeight)
        return MoveSegmentKind::Climb;
    if (toHeight < fromHeight)
        return MoveSegmentKind::Drop;
    return MoveSegmentKind::WalkFlat;
}
