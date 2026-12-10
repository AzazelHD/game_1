#pragma once

// Movement pathfinding + animation knobs.
//
// Values marked CHOSEN had no equivalent in the project and were picked to
// feel consistent with the existing hop/physics tuning; edit here, rebuild,
// look.

namespace Tuning::Movement
{
    // ── Gap jump pathfinding ────────────────────────────────────────────────
    // Minimum unit jump stat needed to clear a two-tile gap.
    constexpr int kGapJumpMinStat = 3;
    // Movement points charged for a gap-jump edge (spans two tiles).
    constexpr int kGapJumpCost = 2; // CHOSEN
    // Highest allowed MID top (tile height) above the origin, in height
    // levels. A wall higher than this cannot be jumped over.
    constexpr int kGapJumpMaxMidRise = 1; // CHOSEN
    // Whether an enemy standing on the MID tile cancels the jump. Allies never
    // block it.
    constexpr bool kEnemyOnMidBlocksJump = true; // CHOSEN

    // ── Jump playback (one parabola through the real endpoints) ─────────────
    constexpr float kWalkDuration = 0.15f;
    // Base air time for a jump; taller climbs stay airborne a little longer.
    constexpr float kHopDuration = 0.35f;
    constexpr float kHopDurationPerLevel = 0.05f;
    // Apex sits above the HIGHER endpoint so the sprite clears the ledge corner
    // instead of clipping it. Taller climbs get extra clearance.
    constexpr float kHopClearance = 0.40f;         // CHOSEN
    constexpr float kHopClearancePerLevel = 0.15f; // CHOSEN

    // ── Drop playback (walk off the edge, then fall) ────────────────────────
    // A drop is not a jump: horizontal motion starts immediately.
    constexpr float kDropBaseDuration = 0.45f;
    constexpr float kDropDurationPerLevel = 0.10f; // CHOSEN
    // Height holds at the origin until this share of the segment.
    constexpr float kDropXDelay = 0.25f;           // CHOSEN
    // Gravity-like acceleration: height = y0 + delta * v^exponent.
    constexpr float kDropEaseExponent = 2.0f;      // CHOSEN
}
