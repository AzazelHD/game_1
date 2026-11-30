#pragma once

#include "engine/math/Vec2.h"

#include <optional>

class Camera;
#ifdef _DEBUG
class Renderer;
namespace battleworld { struct AnchorContext; }
#endif

// Camera focus choreography for one battle frame.
//
// BattleState owns the Camera and supplies a Context snapshot every frame; this
// controller only decides WHERE the camera looks and HOW it gets there. Map
// bounds and which axes can pan at all come from the Camera itself. Pan
// eligibility uses the unpadded map, matching SmallMapFit::Frame.
//
//   Free            - cursor dead-zone panning. Walking units are followed
//                     on both axes where the map is larger than the viewport.
//
//                     The test uses the tile's FLOOR SURFACE, not its grid
//                     anchor: height layers are Y offsets, so an elevated
//                     tile's floor renders height * halfTileHeight above its
//                     anchor, mirroring the diamond BattleRenderer draws for
//                     the cursor. The footprint is padded symmetrically with
//                     what is drawn around it: Tuning::Camera::kMarkerHeadroom
//                     above (the floating marker) and half a tile below (the
//                     tile art hangs under the diamond), so the top and bottom
//                     gaps match. Dead zone fractions and easing live in
//                     config/UiTuning.h.
//
// Player target confirmation centres the focused unit; confirmed actions
// frame the midpoint of the caster and selected tile. Global skills frame
// each target during playback.
//
// Dialogue beats glide to the speaker. Free-mode dead-zone tracking restores
// pre-beat framing.
//
// An axis the unpadded map does not overflow stays framed, except while a
// turn-focus pan eases back to its framed position after a viewport change.
//
// update() returns true when the frame used a hard snap, so BattleState can
// neutralise its between-frame render interpolation for a clean cut.
class BattleCameraController
{
public:
    enum class Phase
    {
        Free,
        ResolutionCast,
        ResolutionTrack
    };

    struct Context
    {
        Phase phase = Phase::Free;
        bool dialogueActive = false;
        Vec2i speakerTile{-1, -1};
        Vec2i cursorTile{-1, -1};
        int cursorTileHeight = 0; // elevation level of the cursor's tile (0 = ground)
        Vec2i casterTile{-1, -1};
        Vec2i focusTile{-1, -1}; // current hit target / blast tile
        bool stayOnCaster = false;
        bool centerCursor = false;
        bool frameActionMidpoint = false;
        std::optional<Vec2f> centerOnIso;
        bool quickCenter = false;
        int casterHeight = 0;
        int focusHeight = 0;
        bool followMovement = false;
        Vec2f followTile{0.0f, 0.0f};
        float followHeight = 0.0f;
        Vec2f tileSize{0.0f, 0.0f};
    };

    bool update(float dt, Camera &camera, Vec2f viewSize, const Context &ctx);
    bool isCenteredOn(const Camera &camera, Vec2f viewSize, Vec2f iso) const;

    // Centres the camera on the cursor's floor surface in one step (clamped to
    // the map). Called on scene entry, where update() does not run during the
    // fade-in, so the battle opens on the cursor rather than the map origin.
    void frameCursor(Camera &camera, Vec2f viewSize, const Context &ctx);
    void startTurnFocus(Vec2i tile, int height, bool cancelOnCursorChange = true);
    void startBattleIntro(Camera &camera, Vec2f viewSize, Vec2f tileSize, Vec2i tile, int height);
    void updateBattleIntro(float dt, Camera &camera);
    bool isBattleIntroActive() const;
    bool isBattleIntroBannerVisible() const;
#ifdef _DEBUG
    void renderDebug(Renderer &renderer, const battleworld::AnchorContext &ctx,
                     std::optional<Vec2i> actor, std::optional<Vec2i> target) const;
#endif

private:
    bool updateTrack(Camera &camera, Vec2f viewSize, const Context &ctx, float dt);
    void trackScriptedBeat(const Camera &camera, const Context &ctx);
    void returnToBeat(Camera &camera, Vec2f viewSize, const Context &ctx, float dt);
    void resetBeatState();

    std::optional<Vec2i> m_lastSnappedTile;
    bool m_inScriptedBeat = false;
    bool m_returningToBeat = false;
    Vec2f m_beatOffset{0.0f, 0.0f};
    std::optional<Vec2i> m_turnFocus;
    int m_turnFocusHeight = 0;
    bool m_cancelTurnFocusOnCursorChange = true;
    std::optional<Vec2f> m_lastMovementIso;
    std::optional<Vec2f> m_selectionTarget;
    Vec2f m_selectionStart{0.0f, 0.0f};
    float m_selectionElapsed = 0.0f;
    bool m_battleIntroActive = false;
    float m_battleIntroElapsed = 0.0f;
    float m_battleIntroPanStart = 0.0f;
    float m_battleIntroScale = 1.0f;
    Vec2f m_battleIntroViewport{0.0f, 0.0f};
    Vec2f m_battleIntroIso{0.0f, 0.0f};
    Vec2f m_battleIntroStart{0.0f, 0.0f};
    Vec2f m_battleIntroTarget{0.0f, 0.0f};
};
