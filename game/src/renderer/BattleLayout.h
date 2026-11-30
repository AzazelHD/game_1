#pragma once

#include "engine/math/Rect.h"
#include "engine/math/Vec2.h"

class Camera;

// Battle layout modes:
//   - Framed     — permanent side rails with a crisp play field between them
//                  (deployment; see docs/design/FRAMED_LAYOUT.md).
//   - Fullscreen — the world viewport is the whole window; the combat HUD
//                  floats over it instead of occupying side rails.
//
// In both modes the world renders into playRect at a whole number of device
// pixels per source texel (artScale), so it stays crisp with no shimmer at any
// window size.
enum class BattleLayoutMode
{
    Framed,
    Fullscreen
};

struct BattleLayout
{
    Vec2i output{0, 0};         // native output size this layout was built for
    BattleLayoutMode mode = BattleLayoutMode::Framed;
    int railW = 0;              // width of each side rail (native px)
    Recti playRect{0, 0, 0, 0}; // world viewport (native px)
    int artScale = 2;           // integer device px per source texel
    float worldScale = 2.0f;    // continuous device px per source texel implied by
                                // the window height (worldScale >= artScale); the
                                // camera folds the remainder into its zoom so
                                // tiles keep their size relative to the window
                                // at resolutions between art-scale steps
};

// Builds the layout for a native output size. Framed mode sizes railW from a
// share of the window with a floor/ceiling; fullscreen mode sets railW = 0 and
// playRect to the whole output. artScale keeps the battlefield at the same
// physical size relative to the window at every resolution while remaining a
// whole number (crisp), and worldScale carries the exact ratio for the camera
// to fold in.
BattleLayout computeBattleLayout(int outW, int outH,
                                 BattleLayoutMode mode = BattleLayoutMode::Framed);

void preserveBattleLayoutView(Camera &camera, const Camera &previous,
                              const BattleLayout &oldLayout, const BattleLayout &newLayout);

// The play field expressed in the letterboxed design canvas (designW x designH)
// that UI windows draw in, clamped to the canvas. UI anchored to this rect
// stays out of the side rails.
Rectf playRectInDesignSpace(const BattleLayout &layout, float designW, float designH);

// The right rail in the same design canvas. Unclamped: on windows wider than
// the canvas aspect the rail extends past designW, which is where it really is.
Rectf rightRailInDesignSpace(const BattleLayout &layout, float designW, float designH);
