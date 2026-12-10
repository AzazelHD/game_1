#pragma once

// Central, designer-facing tuning knobs for the battle camera, cursor marker and
// framed layout. Everything here is a plain constant: edit, rebuild, look.
// See docs/TUNING.md for the full "where do I change X" map (fonts, windows, ...).

namespace Tuning
{
    namespace Cursor
    {
        // World units the red marker floats above the floor diamond's top vertex.
        constexpr float kHoverOffset = 50.0f;
        constexpr float kTriangleHalfWidth = 8.0f;
        constexpr float kTriangleHeight = 20.0f;

        // Hold-to-move: pause after the first step, then seconds between steps.
        constexpr float kRepeatDelay = 0.35f;
        constexpr float kRepeatInterval = 0.12f;
    }

    namespace Camera
    {
        enum class TargetOrder { NearestCaster, MapOrder };
        constexpr TargetOrder kTargetOrder = TargetOrder::NearestCaster;
        // Dead zone: centred share of the play field the cursor may roam without
        // moving the camera. Margin per side = (1 - fraction) / 2. Higher = pans
        // later; lower = pans earlier. X and Y are independent.
        constexpr float kDeadZoneFractionX = 0.40f;
        constexpr float kDeadZoneFractionY = 0.30f;
        constexpr float kDeadZoneTopMarginFraction = 0.03f;
        constexpr float kDeadZoneOffsetX = 0.0f;
        constexpr float kDeadZoneOffsetY = -0.02f;
        constexpr bool kIncludeEmptyAimTile = false;
        constexpr bool kIncludeOverviewStop = false;

        // Extra world units reserved ABOVE the cursor tile's floor so the floating
        // marker stays on screen. Tracks the marker's real reach (the marker is
        // drawn kHoverOffset above the floor), so lowering kHoverOffset shrinks
        // the top gap too. Reserving less than this clips the marker whenever the
        // cursor sits on the dead zone's top edge. Also feeds the map's top
        // scroll bound (BattleState::computeCameraTopExtra).
        constexpr float kMarkerHeadroom = Cursor::kHoverOffset;

        // Pan smoothing time constant, seconds (~90% of the way in 2.3x this).
        // Smaller = snappier, larger = floatier.
        constexpr float kEaseTau = 0.15f;

        // Duration of the ease-in/ease-out pan to a selected target. The time
        // interpolates from short to long by on-screen distance, so nearby
        // targets arrive quickly and cross-map pans keep their weight. Cycling
        // between targets with Q/E uses the faster cycle time, and the
        // target-all overview uses its own (long) beat.
        constexpr float kPanShortSeconds = 0.15f;
        constexpr float kPanLongSeconds = 0.40f;
        constexpr float kPanCycleSeconds = 0.12f;
        constexpr float kPanOverviewSeconds = 0.40f;
        constexpr float kPanShortDistancePixels = 0.0f;
        constexpr float kPanLongDistancePixels = 320.0f;

        // Movement-follow smoothing. The vertical axis is deliberately heavier
        // than horizontal so a hop's rise/fall reads on the sprite instead of
        // being cancelled by the camera tracking the arc.
        //
        // Vertical height uses an exponential smoothing constant:
        //   cameraY += (targetY - cameraY) * (1 - exp(-K * dt))
        // K is in 1/seconds; its time constant is 1/K.
        constexpr float kFollowTauHorizontal = 0.08f;
        constexpr float kFollowSmoothingK = 5.0f;

        constexpr float kFocusSettlePixels = 6.0f;
        constexpr float kFocusMinimumDelaySeconds = 0.1f;
        constexpr float kCasterHoldSeconds = 0.5f;
        constexpr float kTargetHoldSeconds = 0.2f;
        constexpr float kBattleIntroPauseSeconds = 0.2f;
        constexpr float kBattleIntroPanSeconds = 1.0f;

        // Follow time of scripted glides (cast / dialogue), seconds.
        constexpr float kGlideSeconds = 0.2f;

        // Screen pixels of slack kept around the map so unit sprites at the edges
        // are not clipped when the map is larger than the viewport.
        // Vertical needs far more than horizontal (sprites stand tall above
        // their tile).
        constexpr float kMapEdgeMarginX = 48.0f;
        constexpr float kMapEdgeMarginY = 112.0f;
    }

    namespace Layout
    {
        // Side rails (actor card / turn queue): share of window width, clamped.
        constexpr float kRailFraction = 0.165f;
        constexpr int kRailMin = 180;
        constexpr int kRailMax = 320;

        // Window height (px) that corresponds to 1 device px per source texel;
        // artScale = floor(windowH / this). 360 => 2x at 720p.
        constexpr float kBaselineViewH = 360.0f;
    }

    namespace Rails
    {
        constexpr float kContentInset = 16.0f;

        // Battle action/skill corner popup: width limits, height cap and inset
        // from the play field's bottom-right corner (design px).
        constexpr float kActionMenuMinWidth = 220.0f;
        constexpr float kActionMenuMaxWidth = 360.0f;
        constexpr float kActionMenuMaxHeight = 420.0f;
        constexpr float kActionMenuMargin = 14.0f;

        // Unit card: minimum top margin and inner padding. Actor and target
        // cards append their own rows below the core block.
        constexpr float kCardTop = 54.0f;
        // Space below the core block reserved when centring, so every card in
        // both rails starts at the same y (actor rows or prediction row).
        constexpr float kCardFooterReserve = 50.0f;
        constexpr float kCardPadding = 14.0f;

        // Card proportions. Everything below the padding is derived from the
        // card's inner width, so the portrait grows with the rail instead of
        // sitting at a fixed pixel size (see cardMetrics() in
        // battle/ui/UnitPanelWindow.cpp). kSpriteAreaRatio is the height of the
        // sprite stage, kSpriteWidthRatio the sprite diameter, both as a share
        // of the inner width. Reduce kSpriteWidthRatio to leave breathing room.
        constexpr float kSpriteAreaRatio = 0.95f;
        constexpr float kSpriteWidthRatio = 0.88f;
        constexpr float kSpriteTopInset = 4.0f;

        // Text block under the sprite: name, level, HP, MP and the EXP bar.
        constexpr float kNameGap = 8.0f;
        constexpr float kNameHeight = 24.0f;
        constexpr float kLevelGap = 4.0f;
        constexpr float kLevelHeight = 16.0f;
        constexpr float kStatGap = 4.0f;
        constexpr float kStatHeight = 22.0f;
        constexpr float kExpGap = 8.0f;
        constexpr float kExpBarHeight = 2.0f;
        constexpr float kCardBottomPadding = 10.0f;

        // Sprite walk-cycle loop (hops per second, hop height in px).
        constexpr float kWalkCycleHz = 1.6f;
        constexpr float kWalkBobPx = 6.0f;

        // Black overlay alpha for an already-deployed unit's portrait (the
        // combat unit card). Deployment cards/index rows grey placed units with
        // the neutral team colour instead.
        constexpr int kPlacedPortraitDarken = 140;

        // Turn queue. kQueueTop is the margin kept free above and below the
        // list; the list itself is centred vertically in the rail. The head
        // row (the acting unit) gets a soft gold glow, and every row that
        // belongs to the acting unit is tinted gold.
        constexpr float kQueueTop = 54.0f;
        constexpr float kQueueRowMinHeight = 26.0f;
        constexpr float kQueueRowMaxHeight = 44.0f;
        constexpr float kQueueSpriteDiameter = 22.0f;
        constexpr int kQueueEntryLimit = 15;
        constexpr int kQueueGlowLayers = 3;
        constexpr float kQueueGlowSpread = 2.0f;
        constexpr int kQueueGlowAlpha = 18;
        constexpr int kQueueActingFillAlpha = 40;

        // Deployment left rail: a finite carousel of the party roster. The
        // selected unit is a card in the centre slot, with up to two previous
        // and two next units as compact rows; the window stops at the ends
        // (empty slots, no wrap), so the card stays put. The right rail shows a
        // large selected-unit art placeholder (the enemy list and briefing are
        // not rendered there in the current pass).
        // Vocabulary: a CARD is the full unit info block (sprite, name, level,
        // HP, MP, XP); an INDEX ROW is the compact one-line form (sprite,
        // name, level, placed mark).
        namespace Deployment
        {
            // Rail heading ("PARTY ROSTER", "UNIT"): top offset and height.
            constexpr float kTitleTop = 18.0f;
            constexpr float kTitleHeight = 20.0f;
            // Gap from the heading down to the rail body, and the gap between
            // carousel slots.
            constexpr float kTitleToBodyGap = 10.0f;
            constexpr float kCardToIndexGap = 10.0f;

            // Sprite stage height of the deployment card, as a share of its
            // inner width. The card shrinks down to kMinCardSpriteRatio when
            // the rail is short (many index rows).
            constexpr float kCardSpriteAreaRatio = 0.85f;
            constexpr float kMinCardSpriteRatio = 0.30f;

            // Fixed-height index row: height, gap, sprite diameter as a share
            // of the height, and the black alpha over a placed unit's sprite.
            constexpr float kIndexRowHeight = 30.0f;
            constexpr float kIndexRowGap = 2.0f;
            constexpr float kIndexSpriteRatio = 0.66f;
            constexpr int kIndexPlacedDarken = 90;
            constexpr float kIndexHintHeight = 16.0f;

            // Briefing block (WIN / LOSE). Kept for the deferred rail content;
            // the current right rail is art only.
            constexpr float kBriefingLineHeight = 18.0f;
            constexpr float kBriefingIndent = 10.0f;
            constexpr float kBriefingGap = 6.0f;
        }
    }

    // Full-window combat HUD. The battle map covers the whole window and these
    // design-space cards float over it: a compact actor card bottom-left and a
    // target list bottom-right. The action/skill menu uses the same bottom-right
    // corner when open; the two never share the screen.
    namespace CombatHud
    {
        // Distance from the design-canvas edges.
        constexpr float kMargin = 16.0f;

        // Compact actor card, bottom-left.
        constexpr float kActorWidth = 300.0f;
        constexpr float kActorHeight = 132.0f;

        // Target panel, bottom-right.
        constexpr float kTargetWidth = 320.0f;
        constexpr float kTargetMaxHeight = 300.0f;
        constexpr int kTargetMaxRows = 5;
        constexpr float kTargetPad = 10.0f;
        constexpr float kTargetHeaderHeight = 22.0f;
        constexpr float kTargetRowHeight = 38.0f;
        constexpr float kTargetPredictionHeight = 42.0f;
        constexpr float kTargetFooterHeight = 18.0f;
    }
}
