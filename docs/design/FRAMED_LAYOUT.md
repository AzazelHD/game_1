# Framed Battle Layout — Persistent Rails + Crisp Play Field

Status: **deployment framed** (rails + crisp play field, carousel + selected-unit
art); **combat is now full-window** (no side rails, floating HUD cards over the
map — see the revision note below and `BATTLE_HUD_V2.md`); **themed backdrop
shipped (Tier 0/1)**; **camera dead zone shipped** (both phases, height-aware
walkable-surface test, minimum-displacement pan, holds still on a board that
fits); M2–M5 feature slices shipped, with manual checks still open.
Scope: battle scene presentation (layout + render pipeline + HUD rails)
Author: opencode (planning session)
Doc type: implementation record + remaining plan (was `FRAMED_LAYOUT_PLAN.md`)

The camera details below describe current implementation, not settled intent.
Question 13 in [DECISIONS](../decisions/DECISIONS.md) asks for dead-zone behavior
only during manual cursor movement and direct focus for programmatic actions.

---

## Revision — combat moved to full-window

The persistent side rails remain the **deployment** composition: the left rail
is the finite party carousel and the right rail is a large placeholder showcase
of the selected unit. Combat now switches `BattleLayoutMode` to **Fullscreen**:
the world viewport is the whole window and the HUD floats over it in design
space — a compact actor card bottom-left and a target panel bottom-right
(action/skill menu shares that corner and never appears at the same time).
There is no native rail overlay during combat. The rail-based combat
description in sections 2–4 below is the original M1 plan and is kept as the
decision record; it is superseded for combat by `BATTLE_HUD_V2.md`.

---

## 1. Goal

Give the **deployment** screen a deliberate **framed composition**: persistent
side rails carrying game information, and a **crisp** battlefield between them —
matching a "modern old-school TRPG" look (Hades / Slay the Spire / Darkest
Dungeon / tactical-RPG sidebars) while keeping the existing FFTA-style mechanics
untouched.

This originally replaced the "everything floats over the map" HUD. Combat has
since moved back to a full-window battlefield with floating HUD cards; the
framed layout is retained for deployment, where the roster and unit showcase
benefit from dedicated space.

---

## 2. Locked design decisions (deployment)

1. **Rails are permanent during deployment.** They are a designed layout element,
   not leftover space, so they exist at *every* resolution during placement.
   Combat uses the full window instead (no rails).
2. **Play field is integer art scale.** The world renders at a whole number of
   device pixels per source texel → crisp, no shimmer, no visible scaling ratio.
   The battle camera's zoom carries `worldScale / artScale` (the exact ratio for
   the output height) on top, so tiles keep a constant size *relative to the
   window* at resolutions that sit between integer steps (a 900p window draws
   each tile 1.25× a 720p one, matching its 1.25× larger window, instead of
   shrinking and showing more map).
3. **No black bars.** The rails occupy the side regions; the world fills the
   middle. Full window usage.
4. **One rule for deployment rail content:** *left = who I can place; right =
   who I am looking at.*
   - **Left rail** = **Party carousel**: the selected unit as a full card in the
     centre slot, with up to two previous and two next units as compact rows.
   - **Right rail** = **Selected-unit art showcase** (large placeholder
     portrait + name/level). Enemy hover does nothing here for now; the old
     enemy list/briefing is deferred.
   - The original combat rail rule (left actor / right turn queue-or-target) is
     superseded by the floating full-window HUD.
5. **Rail sizing (deployment only):** ratio-based, ~**16.5% of window width**
   each side, clamped to **[180, 320] px**, scaled by the UI scale. They shrink
   to the floor rather than disappear during deployment; combat sets
   `railW = 0`.

---

## 3. Target layout (deployment)

```
┌───────────┬──────────────────────────────────┬───────────┐
│  RAIL     │                                  │  RAIL     │
│  PARTY    │        PLAY FIELD                │  SELECTED │
│  CAROUSEL │   (integer art scale, crisp)     │  UNIT ART │
│           │                                  │           │
└───────────┴──────────────────────────────────┴───────────┘
```

Combat uses the **whole window** as the play field; its HUD is described in
`BATTLE_HUD_V2.md`.

- During deployment, `playRect` = window minus both rails; this is the **world
  viewport**. During combat, `playRect` = the whole window.
- Deployment rails are drawn at **native resolution** (crisp,
  resolution-independent); combat has no native rail overlay.
- **Shipped (Tier 0/1):** the *map's sky is drawn across the whole window*, so
  the battlefield reads as an island floating on the themed backdrop; the rails
  are a **vignette + hairline** over that sky rather than opaque panels, derived
  from `BattleDefinition`'s background colours. The diagram above is the logical
  zoning, not a literal panel split.
- **Next (Tier 2):** drifting parallax layers (clouds / embers / snow) between
  the sky and the world blit, inside `BattleState::renderBackdrop`.

---

## 4. Current state (starting point)

- Battle world + UI are rendered into a fixed **1280×720 logical canvas**
  (`BattleState::onEnter` → `renderer.setLogicalPresentation(VIEW_W, VIEW_H, Letterbox)`),
  then blitted to the window with **NEAREST** at whatever ratio.
  `GameConstants::VIEW_W/VIEW_H = 1280/720`. World scale `m_scale = 2`
  (2 logical px per source texel).
- **Already landed this session** (prerequisites):
  - `BattleState::buildInterpolatedCamera` snaps the render offset to the pixel
    grid (`round(offset * z) / z`) — removes fractional-position seams/jitter.
  - `BattleCameraController` drives a **camera dead zone**: a centred rectangle
    covering 80% of the play field that the cursor's *walkable floor surface*
    (anchor lifted by the tile's height level) must stay inside; crossing an
    edge pans the camera by exactly the minimum needed to put it back (no
    follow-cam, no recentering), and the camera holds perfectly still on a
    board that
    fits the play field; a scripted beat (dialogue/cast glide, hit snap) is an
    excursion the controller **undoes when it ends** — it remembers the offset
    the beat started from and eases back to it (re-aimed by the dead zone for
    the live cursor), because the cursor usually still sits inside the parked
    position's dead zone and would otherwise leave the view stuck on the beat's
    subject; engine `Camera` bounds are diamond-exact, honor a
    screen-space margin, and take the art reach above the top tile anchors
    (`Camera::setMapBoundsTopExtra`, reported by `BattleLoader`) so raised rows
    are never cut off and a fitting board is framed (`SmallMapFit::Frame`) on
    what is **drawn**, not on the anchor box.
- **Known-soft resolutions** ([`TODO`](../project/TODO.md)): non-integer window ratios
  (1366×768, 1600×900, 1920×1080) still show uneven NEAREST texels while moving.
  **This plan resolves that** by rendering the world at native, integer scale.

---

## 5. Architecture — the crux (coordinate spaces)

The hard part is that today **everything shares one 1280×720 letterbox space**.
The new model introduces distinct spaces; being explicit about them is what keeps
this clean rather than patchwork.

### 5.1 Play-field render (crisp, native)
- Render the world directly to the **native output target**, restricted to
  `playRect`.
- Camera: `viewportSize = playRect.size`, `renderScale = S` where **S is an
  integer** (device px per source texel). Offset snapped to whole device pixels
  (generalizes the existing snap).
- Result: source texels → exactly `S×S` device px; camera translates by whole
  device px. No shimmer at any window size.
- `S` is the **world zoom**: fixed integer (default candidate `S = 2`), possibly
  a later user setting stepped in integers.

### 5.2 Rails (native)
- New rail layer drawn at native resolution, anchored to window edges.
- Actor card (left) and Turn queue / Target card (right).
- Reuse existing unit-panel logic — `UnitPanelWindow` already has
  `setSingle` / `setDuel` / `clearPanels` and `BattleState::syncUnitPanelWindow`
  already drives actor/target states. The actor card shows a debug-circle
  portrait, name, level/EXP bar, HP/MP, status badges, and current action/skill.
  The right rail lists up to 15 upcoming units vertically; a selected target
  replaces the list with its portrait, level, HP, and predicted DMG/ACC when the
  confirm preview is active. An attack keeps the actor on the left and target on
  the right as a compact duel. Banners use a flat, frameless portrait treatment.
  Deployment puts the selected roster unit on the left and the cursor tile's
  occupant on the right; an empty tile shows an "ENEMY FORCES" scouting list
  (name + level) instead of tile data or turn-order content. Rail presentation knobs live in `game/src/config/UiTuning.h`.

### 5.3 Menus / dialogs / tile-anchored overlays
- Screen-anchored menus (action/skill/system/inspect) can remain letterboxed
  initially — flagged as a follow-up migration.
- **Tile-anchored** overlays **must** move into play-field space:
  - `DamagePreview` (currently native pass via `toNativeRect`).
  - `FloatingTextSystem` + `CombatAnimationSystem` (world pass — fine once the
    camera viewport = playRect, but they must project through the play-field
    camera, not the old letterbox).
  - `BattleWorldProjection::tileFeetAnchor` (camera-based → follows automatically
    once the render camera is correct).
  - `DebugRenderer::flush` (camera-based → follows).
- **Audit list** of native-pass code that assumes `VIEW_W/H == output` and must
  use the real output size / play rect: `renderInvalidFlashVignette`,
  `renderEndOverlay`, `renderTopBattleText`, `renderDeploymentHud`,
  `renderUIStack`, screen-transition fade, `drawBackground`.

### 5.4 Recommended implementation approach
- **Approach A (recommended): native world pass + clip/draw into `playRect`.**
  - Engine adds: output-size getter, a clip-rect (or sub-rect target) so the
    world can't bleed under the rails, and `Camera::getViewportSize()`.
  - World renderer culls against the live viewport/play rect instead of
    `GameConstants::VIEW_W/H`.
- **Approach B (alternative): reuse the logical pass** with the canvas sized to
  `playRect` and blitted 1:1 into the play rect (add a target-rect to
  `endLogicalPass`). More reuse, but the "fixed logical resolution" model and the
  new variable play rect fight each other; less clean long-term.

---

## 6. Engine changes (no gameplay logic in engine — API only)

1. `Renderer`: expose **output size** (`SDL_GetRenderOutputSize`) and/or the
   presentation transform, so game code can compute layout.
2. `Renderer`: a **clip rect** (or sub-rect render target) so the world pass is
   confined to `playRect`.
3. `Camera`: `getViewportSize()` (for culling against the live rect).
4. Optional: a "target rect" variant of `endLogicalPass` if Approach B is chosen.
5. Keep the existing **NEAREST** scale mode; the whole point is native rendering
   removes the upscale, so presentation filtering becomes moot for the world.

---

## 7. Game changes

1. **Layout module** (new, e.g. `game/src/renderer/BattleLayout.{h,cpp}` or a small
   struct on `BattleState`): compute `railWidth`, `playRect`, `railRects` from
   output size + UI scale. Recompute on window/resolution change.
2. **`BattleState`**: size the camera to `playRect`, set integer `renderScale`,
   snap offset to device px; drive the world pass into `playRect`.
3. **World renderer (`BattleRenderer`/`BattleRendererContext`)**: cull and draw
   the background against the live play rect; consume the play-field camera.
4. **Tile-anchored overlays**: `DamagePreview`, floating text, VFX → play-field
   space.
5. **Rail layer**: new renderer/window for the Actor card + Turn queue / Target
   card, reusing `UnitPanelWindow` state and `BattleState::syncUnitPanelWindow`.
6. **Native-pass audit**: replace `VIEW_W/H` assumptions with output size /
   play rect where they are not UI-layout constants.
7. **Deployment, tutorial, end overlay, system/inspect menus**: verify they
   coexist with the rails (tutorial currently hides panels during dialogs — the
   rails should follow the same rule).

---

## 8. Milestones

- **M1 — Layout + crisp play field, stub rails.** ✅ *Implemented.* `BattleLayout`
  computes the rails/play rect/integer art scale; the world renders at native
  integer scale inside `playRect` (blitted 1:1); the rails are drawn as solid
  native panels with placeholder headers. *Result: the framed look + no shimmer
  at any size.* Rebuilt live on window resize.
- **M2 — Rail content.** ✅ *Implemented.* Actor card on the left; right rail
  shows up to 15 upcoming turns from top to bottom, or a target card (including
  predicted damage/accuracy while the cast preview is active). Actor and target
  remain side-by-side during a strike. Portraits currently use the generated
  circle/initial placeholder for visual debugging. Deployment marks placed
  roster portraits with a translucent dark overlay instead of a red X. Rail
  sizing/tuning lives in `game/src/config/UiTuning.h`; see
  [`TUNING`](../reference/TUNING.md).
- **M3 — Tile-anchored overlay migration.** DamagePreview / floating text / VFX
  into play-field space.
- **M4 — Polish.** Ornamental frame, ambient rail backdrop, queue→target→duel
  transitions, rail show/hide with dialogs.
- **M5 (optional) — Menu/dialog migration** to native edge-anchored layout;
  world-zoom user setting.

---

## 9. Open decisions

- World zoom `S`: **settled** — the largest whole multiple at or below the 720p
  baseline ratio (`floor(outH / 360)`, so 2× at 720p/900p and 3× at 1080p) for
  the world buffer and the sizes baked into it. Rounding to the nearest multiple
  magnified the battlefield 50% at 900p and read as a zoom-in; instead the exact
  ratio (`worldScale = outH / 360`) is folded into the camera zoom, so tiles hold
  the same size relative to the window at every resolution. A user zoom setting
  can still scale `S` in integers later (M5).
- Rail width policy confirm (ratio 18%, clamp 200–340px, UI-scaled).
- Whether menus stay letterboxed long-term (M5) or migrate immediately.
- Rail backdrop art vs. plain panels for M1 (recommend plain panels first).
- Minimum supported window size (recommend keeping 1280×720 usable).

---

## 10. Risks & mitigations

- **Coordinate-space regressions** (biggest): tile-anchored overlays or culling
  left in the old space → misaligned previews/effects. *Mitigate:* do M1+M3
  together for anything tile-anchored; keep a per-space audit checklist.
- **UI layout assumptions**: much code assumes `VIEW_W/H`. *Mitigate:* phase the
  menu migration (M5); audit non-layout uses first.
- **Window/resolution changes**: play rect changes → must recompute layout,
  camera viewport, and clip. *Mitigate:* single `recomputeLayout()` path invoked
  on resize and on resolution change (already have `SettingsManager::applyGraphics`).
- **Rail width on small windows**: 200px floor at 1280×720 leaves ~880px play.
  *Mitigate:* floor + optional collapse/cinematic mode later.
- **Engine boundary**: only API additions in `engine/`; all layout/rails logic in
  `game/src/`.

---

## 11. Verification (after implementation)

1. **Build**: engine Debug + game Debug (and Release for the FINAL flow).
2. **Resolutions**: 1280×720, 1366×768, 1600×900, 1920×1080, 2560×1440,
   3840×2160 — world crisp (no shimmer while the camera moves), rails always
   present, no black bars.
3. **Window modes**: windowed, borderless, native; maximize → floating smaller
   resolution still lays out correctly.
4. **Camera**: node 7 large map — dead-zone pan (minimum displacement), clamping,
   corners; a unit at each
   corner stays framed inside `playRect` (not under a rail).
5. **Rails**: actor card tracks the active unit; turn queue order correct; target
   card swaps in on aim/resolve; enemy turns show enemy-left / your-unit-right.
6. **Overlays**: damage preview + floating text align with the unit (play-field
   space); invalid-flash vignette and screen transition cover the full window.
7. **Flows**: deployment, tutorial duel (panels hidden during dialogs), end
   overlay, system/inspect menus all coexist with the rails.
8. **Smoke**: Boot → Main Menu → World Map → Deployment → Combat → Attack →
   Victory → Return.
9. Delete stale saves only if a save-affecting change occurs (this plan should
   not).

---

## 12. Files likely touched

Engine:
- `engine/include/engine/renderer/Renderer.h`, `engine/src/engine/renderer/Renderer.cpp`
  (output size, clip/sub-rect, presentation transform access).
- `engine/include/engine/renderer/Camera.h` (+`.cpp` if needed) — `getViewportSize`.

Game:
- `game/src/scenes/BattleState.cpp/.h` — camera setup, world pass, native-pass audit.
- New `game/src/renderer/BattleLayout.{h,cpp}` (or equivalent) — layout math.
- `game/src/renderer/BattleRenderer.cpp/.h`, `BattleRendererContext.h` — viewport culling, background.
- `game/src/renderer/BattleWorldProjection.*` — confirm play-field space.
- `game/src/battle/ui/UnitPanelWindow.*`, `game/src/battle/controllers/BattleMenuController.*`
  — rail content hooks.
- `game/src/ui/DamagePreview.*`, `FloatingTextSystem`, `CombatAnimationSystem` — space alignment.
- `game/src/config/GameConstants.h` — possibly play-field/rail constants.
- `game/CMakeLists.txt` — wire any new source.
- Docs: [`CHANGELOG`](../project/CHANGELOG.md), [`TODO`](../project/TODO.md),
  [`ARCHITECTURE`](../architecture/ARCHITECTURE.md) (ownership/render contract).

---

## 13. Non-goals (this plan)

- No gameplay/mechanic changes (no rules, balance, AI, turn logic).
- No new art assets required for M1 (stub rails are solid panels).
- No audio, no gamepad, no monster units, no promotions (see
  [`DECISIONS`](../decisions/DECISIONS.md)).
- Not switching the world to linear filtering (crisp integer scale is the goal).
