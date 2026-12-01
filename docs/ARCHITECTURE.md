# TRPG Game Architecture

## Purpose

`game_1` is the tactical RPG game layer that consumes `engine` through public engine headers.

The game owns all domain logic:

- battle rules
- world progression
- AI behavior
- content loading and balancing
- player-facing scene flow

## Scene Flow

1. `BootState`
2. `MainMenuState` (Continue / New Game / Load Game / Options / Quit)
3. `IntroState` (New Game only: narrator script, then tutorial duel via `BattleState`)
4. `WorldMapState` (node graph, node events) → room scenes (`TownRoom`, `TavernRoom`, `ShopRoom`, `PartyRoom`, `JournalRoom`)
5. `BattleState`
6. `ResultState` (or return to world map depending on outcome flow)

## Module Responsibilities

### `scenes/`

- `BootState`: startup setup and first transition.
- `MainMenuState`: top-level navigation, Continue/Load, and settings entry.
- `IntroState`: data-driven narrator shots (`assets/intro/script.json`) leading into the tutorial duel.
- `BattleLoader`: builds a battle from a `BattleRequest`.
- `WorldMapState`: node graph cursor/movement, battle launch requests, FFTA-style node event chooser, and pushing room scenes (town arrival, Party/Quests menu entries, J key).
- `scenes/rooms/`: `RoomScene` base (themed backdrop, corner menu, dialog/confirm overlays, fade out + pop) and the rooms built on it; `RoomText` shares quest/unit text builders.
- `BattleState`: orchestration shell for deployment/combat/render/event integration.
- `ResultState`: outcome display and transition onward.

### `battle/`

#### Core runtime state

- `BattleSession`: owns units, turn queue integration, and victory/defeat checks.

#### Controllers

- `HumanTurnController`: player input phases and tactical action initiation.
- `BattleMenuController`: action/skill/system/inspect menu state and event handling.
- `AttackResolutionController`: selected targets, preview updates, and hit resolution sequencing.
- `DeploymentPhaseController`: pre-combat unit placement lifecycle.
- `DialogueController`: battle-script dialogue sequencing and speaker tracking.
- `MovementAnimationController`: visual movement interpolation independent from logical move commit.

#### Combat and map primitives

- `combat/`: hit formulas (`CombatSystem`), turn queue, pending target sets.
- `map/`: grid occupancy, movement range, map tile data, and pathfinding.
- `unit/`: unit runtime model, progression, `SkillProgression` (skill points/levels), `StatusEffect` (statuses, buffs/debuffs), and template-driven factory construction.
- Player battle skill lists compose template-innate skills with equipped active
  progression skills; reimport replaces the equipped contribution without
  removing innate skills. Saved progression is validated before application.
- `systems/`: deployment, combat animation event queue, `CombatVfxLibrary`,
  `MovementCommitSystem`, and `BattleCameraController` (the single camera
  authority: a **camera dead zone** — a centred rectangle the
  cursor's *walkable floor surface* (anchor lifted by the tile's height level)
  must stay inside, with a minimum-displacement pan the moment it crosses an
  edge, per-axis gated so an axis the board fits on never pans; a map whose
  *drawn* extent (including the art raised tiles reach above their anchors)
  fits the play field is framed centred during normal camera operation
  (`Camera::SmallMapFit::Frame` + `Camera::setMapBoundsTopExtra`), plus the
  cast/target focus beats, which are excursions that **restore the pre-beat
  tactical framing when they end** (they centre on a unit, and the cursor
  usually still sits inside that parked position's dead zone — so without the
  restore the view would stay stuck on the beat's subject); driven from both
  deployment and combat by `BattleState::updateCamera()`). Turns start
  with an eased pan to the active unit. Cursor targeting uses the dead zone on
  both axes, including while hovering over a unit.
  During a player or enemy walk, the camera follows the interpolated unit on
  both axes and eases toward its height-adjusted position. Confirmation frames
  the selected target, including when cycling through an AoE or global skill.
  Ordinary player action playback frames the height-adjusted caster/target
  midpoint. Global skill playback centers each target in turn and waits until
  the camera settles before showing that target's effect. Fitting axes stay
  fixed rather than centering on individual targets, and do not delay playback.
  Debug builds toggle camera markers with P: white viewport center, cyan actor,
  red target, and yellow actor-target line and midpoint.
- `ui/`: battle-specific windows (deployment, inspect, panel).

### `ai/`

- `EnemyAI`: deterministic movement, basic-attack and authored-skill planning;
  animated battle playback revalidates plans and uses shared attack resolution.
  Autoplay uses the same planning and playback path as enemy turns.

### `renderer/`

- `BattleRenderer`: battle draw pipeline, overlays, and map/unit presentation.
  Culling and the backdrop use the live camera viewport (the play field), not a
  fixed design size.
- `BattleRendererContext`: read-only render input contract.
- `BattleLayout`: battle layout — `BattleLayoutMode::Framed` computes the
  deployment side-rail width and centred `playRect`;
  `BattleLayoutMode::Fullscreen` sets `railW = 0` and makes the play rect the
  whole output for combat. Both modes compute the integer `artScale` (device px
  per source texel) and the continuous `worldScale` (the exact ratio the output
  height implies) from the native output size. `BattleState` folds
  `worldScale / artScale` into the battle camera's zoom, so tiles keep a
  constant size relative to the window at resolutions between integer art-scale
  steps. Rebuilt on resize and when the deployment→combat phase flips by
  `BattleState`. On deployment completion the layout handoff preserves the
  last rendered map position; an opening banner accompanies the camera pan to
  the first queued unit before dialogue and turns resume.
- `BattleWorldProjection`: shared height-adjusted isometric tile positions for
  camera framing, and tile-to-screen anchors for world VFX and floating damage
  text.
- `config/UiTuning.h`: designer-facing constants (`Tuning::Camera`,
  `Tuning::Cursor`, `Tuning::Layout`, `Tuning::Rails`, `Tuning::CombatHud`) —
  dead-zone fractions per axis, cursor marker headroom, ease/glide times,
  map-edge margin, marker size, rail sizing, and floating combat card sizes.
  See `TUNING.md` for the full "where do I change X" map.
- Camera pan eligibility uses `Camera::getPanAxes()` on a copy with zero margin,
  matching `Camera::clampToBounds(Frame)`: sprite padding alone does not make
  an otherwise fitting map pan. Overflowing axes retain padded bounds. The
  dead-zone footprint is the floor diamond lifted by tile height,
  padded by the marker headroom above and the tile-art overhang below so the top
  and bottom gaps match.

### `data/`

- `SettingsManager`: load/save/apply graphics/audio settings.
- `UnitLoader`: unit JSON to runtime data.
- `SkillLoader`: skill JSON to runtime data and directory bulk load.
- `SaveManager`: campaign saves (format v4: gold, roster, equipment, inventory, EXP, skill progression, quest log) and save-slot listing. Writes verify a temporary replacement before changing the save file; an unreadable queue blocks writes.
- `QuestData` / `QuestLoader`: quest JSON to runtime data.
- `ShopStock`: shop stock table (`assets/shop/stock.json`).
- `TavernData`: recruit candidates and lore (`assets/tavern/*.json`).

### `events/`

- `BattleEventSystem`: trigger-to-action dispatcher (`OnTurnStart`, `OnUnitDeath`, `OnVictory`, etc.).

### `config/`

- `BattleCatalog`: static battle definitions and per-map rules/events.
- `GameConstants`: game-wide constants for viewport and related values.

### `ui/`

- `UIManager`: single stack owner for windows and input/render blocking behavior.
- shared widgets/helpers: cursor, damage preview, floating text, theme, scaling, key repeat, unit portrait, confirm dialogs.
- `ui/windows/`: `ButtonMenuWindow`, `ConfirmWindow`, `DialogWindow`, `InventoryWindow`, `PartyWindow`, `ShopWindow` (category tabs), `ListPanelWindow`, `SkillProgressionWindow`, `UnitDetailWindow`.
- `ui/kit/`: `RoomTheme` (navy/warm palettes), `PanelKit` (frame/header/tabs/scrollbar helpers), `RoomBackdrop` (gradient + title banner).

### `settings/`

- `SettingsState`, `GraphicsSettings`, `AudioSettings`, `SettingsRowWindow`: menu flows for user configuration.

### `systems/`

- `RosterSystem`: recruitable/player-owned units, persistent equipped ItemIds,
  and atomic equip/unequip transactions.
- `PartySystem`: active party subset used in world/battle flows.
- `PartyContext`: campaign-lifetime owner of roster, party, gold, shared Inventory,
  and GearCatalog; stages campaign loads and owns purchase/reward transactions.
- `QuestLog`: active/completed quest state and undelivered item rewards, persisted
  in the campaign save.
- `AudioManager`: owns the SDL mixer, caches loaded effects/music, and exposes
  overlapping one-shot effects and looping music. Master and music volume
  settings apply live. Scenes/controllers should choose semantic cues and call
  the manager; widgets do not own audio devices or sound assets. No sounds are
  assigned yet. Failed device, load, or playback operations are logged.

### `inventory/`

- `Inventory`: shared player item quantities and capacity rules.
- `GearCatalog`: stable campaign-owned `ItemId` to Gear-definition resolver.
- `EquippedGearIds`: persistent per-roster slot references; resolved into
  temporary Gear-pointer loadouts for UI and battle Units.

### `world/`

- `DefaultWorld`: default grid dimensions and valid node IDs shared by map construction and campaign validation.
- `WorldGraph`, `WorldPathfinding`: node graph representation and shortest-path traversal.

## Battle Flow Ownership

1. `BattleState` enters deployment mode.
2. `DeploymentPhaseController` validates placement and starts combat.
3. `BattleSession` drives active unit and queue state.
4. `HumanTurnController` or `EnemyAI` chooses actions.
5. `AttackResolutionController` resolves hit sequence and state transitions.
6. `BattleEventSystem` emits side effects (dialogue, rewards, spawns, end battle).

## UI and Input Contract

- `UIManager` is the only authority for blocking/stacked windows.
- Controllers and states should react to drained `UIEvent`s, not poll window internals.
- If `UIManager::hasBlockingWindow()` is true, tactical input should not progress combat state.

## Data Assets

Primary content assets live under `game/assets`:

- maps (`.tmj`, `.tmx`)
- unit templates (`assets/units/*.json`)
- skills (`assets/skills/*.json`)
- quests (`assets/quests/*.json`), shop (`assets/shop/`), tavern (`assets/tavern/`), town talk (`assets/town/`), intro script (`assets/intro/`)
- visuals/audio/fonts/sprites

See `DATA_SCHEMAS.md` for map/unit/skill structures.

## Render Pipeline (coordinate spaces)

Battle rendering uses two coordinate spaces, deliberately kept separate:

- **World / play field** — the battlefield renders into a `Renderer` **world
  buffer** sized to the layout's `playRect` (native pixels) and is blitted
  **1:1**, so the art stays pixel-crisp. During deployment the play rect is the
  framed middle band; during combat it is the **whole window**. The `Camera`
  viewport follows the play rect and its render scale is an **integer**
  device-px-per-texel (`BattleLayout::artScale`, the largest whole multiple at
  or below the 720p baseline ratio, so tiles are never magnified past it); the
  camera's zoom also carries the layout's resolution compensation
  (`worldScale / artScale`), so the world occupies the same fraction of the
  window at every resolution rather than shrinking between art-scale steps (a
  900p window draws tiles 1.25× a 720p one, matching its 1.25× larger window).
  All world draws (tiles, units, cursor, VFX, floating text, debug) go through
  the camera into this pass via `beginLogicalPass()` / `endLogicalPass()`.
- **Design / UI** — menus, dialogs, HUD text and screen-anchored effects are
  laid out in the 1280×720 (`GameConstants::VIEW_*`) design space and mapped to
  the window by the renderer's letterbox transform, exactly as before. The
  full-window combat HUD (`UnitPanelWindow`: bottom-left actor card,
  bottom-right target panel) renders here, through `UIManager`, so its text
  stays crisp and it floats over the world without stealing a rail. While
  aiming, the target panel shows the unit under the battle cursor and its HP;
  after selection it shows the locked targets and damage prediction.
- **Rails / backdrop** — the map's sky is drawn across the **whole window** in
  raw native pixels, between `endWorldPass()` and `blitWorldBuffer()`, so the
  world composites over a continuous themed backdrop (the island floating on
  the sky). In **framed deployment** the side rails are a **vignette + hairline**
  layered over that sky via `beginNativeOverlay()` / `endNativeOverlay()`, and
  the native deployment carousel/art are drawn in that overlay. In
  **full-window combat** `railW == 0`, so there is no native rail overlay — the
  floating design-space HUD is the only chrome. Tier 2 parallax layers slot
  between the sky and the world blit.

`BattleLayout` (game) owns the mode/rail/play-rect/art-scale math; the engine
exposes only the primitives (`Renderer::getOutputSize`, `setWorldBufferSize`,
`begin/endNativeOverlay`, `Camera::getViewportSize`). See
`design/FRAMED_LAYOUT.md` for the deployment composition and
`design/BATTLE_HUD_V2.md` for the floating combat HUD revision.

## Current Gaps and Follow-Ups

1. Full smoke and regression test pass needs manual execution (see "Manual verify" items in `TODO.md`).
2. Combat VFX uses placeholder visuals (`CombatAnimationSystem` + `CombatVfxLibrary`); real sprite art is pending.
3. Enemy skill planning and playback need interactive verification; mixed
   offensive healing supports target or caster recipients, but other mixed
   offensive/supportive combinations need further review.
4. The game-side audio backend exists, but authored sounds and gameplay cues
   remain to be integrated.
