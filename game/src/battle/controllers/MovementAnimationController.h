#pragma once

#include "battle/map/MoveSegment.h"
#include "config/MovementTuning.h"
#include "engine/math/Vec2.h"

#include <cstddef>
#include <functional>
#include <vector>

class Unit;

// Plays back a committed move as typed tile-to-tile segments:
//
//   WalkFlat   — plain glide, no vertical motion.
//   Climb      — fly on one parabola through both endpoints. The apex sits
//                above the higher endpoint so the sprite clears the ledge;
//                horizontal motion is linear, so it shares the parabola's
//                clock.
//   GapJump    — the same parabola over a two-tile span (one segment).
//   Drop       — horizontal motion starts immediately; height holds at the
//                origin briefly, then falls with gravity-like acceleration.
//                A drop is a fall, not a jump.
//
// Purely visual — the unit's logical position/occupancy is committed by the
// caller BEFORE playback starts. This class only tracks an interpolated tile
// position + elevation for rendering, and fires a completion callback on
// arrival. Elevation is in the same "tile height" units GameTile::height uses.
class MovementAnimationController
{
public:
    // segments must be non-empty and heights must be segments.size() + 1,
    // aligned node-for-node: heights[i] is the height of segments[i].from and
    // heights.back() is the height of the final .to.
    void begin(Unit *unit, std::vector<MoveSegment> segments, std::vector<int> heights,
               std::function<void()> onComplete);

    void update(float dt);

    [[nodiscard]] bool isAnimating() const { return m_unit != nullptr; }
    [[nodiscard]] Unit *animatingUnit() const { return m_unit; }

    // Fractional tile-space position. Project with Camera::tileToScreen
    // (Vec2f overload); the horizontal curve is already applied.
    [[nodiscard]] Vec2f getVisualTilePos() const;

    // Effective elevation in tile-height units. Exceeds both endpoints at the
    // peak of a jump's parabola.
    [[nodiscard]] float getVisualHeight() const;

    // Base elevation (arc removed). The camera follows this so the jump arc
    // stays visible on the sprite instead of being cancelled by the view.
    [[nodiscard]] float getCameraHeight() const;

private:
    [[nodiscard]] const MoveSegment &currentSegment() const { return m_segments[m_index]; }
    [[nodiscard]] int fromHeight() const { return m_heights[m_index]; }
    [[nodiscard]] int toHeight() const { return m_heights[m_index + 1]; }
    [[nodiscard]] float currentSegmentDuration() const;
    [[nodiscard]] float segmentProgress() const;
    void finish();

    Unit *m_unit = nullptr;
    std::vector<MoveSegment> m_segments;
    std::vector<int> m_heights;
    std::size_t m_index = 0;
    float m_segmentElapsed = 0.0f;
    std::function<void()> m_onComplete;
};
