// game_1/src/ui/Cursor.h
#pragma once
//
// Cursor — player-controlled tile selector on the battle map.
//
// Owns its grid position and movement logic. Rendering is handled by
// BattleState::drawScene() so the cursor is drawn in the correct
// per-cell painter's order alongside tiles and overlays.
//
// Movement:
//   Arrow keys or WASD move the cursor one tile per press.
//   Position is clamped to grid bounds (Fire Emblem style — no wrap).
//   A repeat delay is applied so holding a key moves at a steady rate
//   rather than at raw key-repeat speed.
//
// The cursor does NOT know about BattleMap or terrain — it only tracks
// a grid position. BattleState queries the position each frame.

#include "engine/math/Vec2.h"

class Cursor
{
public:
    // Update cursor position from input. Call once per frame.
    // cols/rows are the grid dimensions used for clamping.
    void update(int cols, int rows, float dt);

    [[nodiscard]] Vec2i getPosition() const { return m_pos; }
    void setPosition(Vec2i pos) { m_pos = pos; }

private:
    Vec2i m_pos = {0, 0};

    // Hold-to-repeat: the first step fires on press, then after
    // Tuning::Cursor::kRepeatDelay one step per kRepeatInterval while held.
    // A direction change counts as a fresh press.
    Vec2i m_heldDelta = {0, 0};
    float m_nextStepIn = 0.0f;

    // Returns the movement delta this frame based on current input state.
    [[nodiscard]] Vec2i readMovementInput() const;
};
