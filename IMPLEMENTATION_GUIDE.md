# Game audit and implementation guide

This is a handoff for a future implementation session. It describes the
current code, risks to verify, and dependency-ordered proposals for the major
remaining work. The user has explicitly requested milestones A, B and C,
including enemy skills. Other features that [`AGENTS.md`](AGENTS.md) marks
deferred still require explicit approval. Proposed names and defaults below
are recommendations, not existing interfaces or approved game rules.

## 1. Starting point and constraints

Read, in order: [`AGENTS.md`](AGENTS.md),
[`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md),
[`docs/ROADMAP.md`](docs/ROADMAP.md), this file, the applicable design
document, and [`QUESTIONS.md`](QUESTIONS.md). The implementation and current
assets are authoritative about current behavior; a design document is not
proof that its aspirational features already exist.

- The game is C++20 and consumes only the public `engine/include/engine`
  surface. Gameplay belongs in `game/src`, not in the engine.
- `game/CMakeLists.txt` explicitly registers game sources and headers; do not
  add source globs. `game/tests/GameTests.cpp` is a framework-free executable.
- `UIManager` owns modal state. A blocking window must prevent tactical input.
  Keep `BattleState` an orchestration shell; put new rules in focused systems.
- Do not overwrite or delete the player's `user.dat`. Tests involving saves
  must use an isolated temporary directory and clean up their own files.
- Preserve existing saves and irreversible skill investments. Validate before
  mutating state; don't silently turn invalid data or failed transactions into
  success. Preserve source, changes and local files you did not create.
- Do not implement extra races, monster recruits, promotion trees, passives,
  reactions, multi-casts or a gamepad backend without explicit approval; see
  `AGENTS.md` section 10. Enemy skills were explicitly requested for milestone C.
- User previously declined a turn-order preview as a current priority. Do not
  treat the stale roadmap entry as an instruction to build it.

### What already exists

The battle loop, movement, basic attacks, player skills and statuses, campaign
quests, inventory and gear, shop, recruitment, save/load, skill-point spending,
and active-skill equipping all have implementations. Progression is therefore
**not** a blank-slate feature. `SkillProgression` currently has class-specific
eligibility, active equip limits and a mixture of one- and three-level skills.
The current active-skill costs include `1, 1, 2`; the older classless design
specifies five levels and a shared pool. Decide which model is wanted before
migrating.

`AudioManager` already supplies an SDL mixer backend and cached audio loading;
the missing work is authored sound/music assets and semantic cue integration.
Some documentation still calls an audio backend or skill power scaling missing.
Reconcile those statements when editing their owning docs.

## 2. Audit findings and immediate safety work

The review is source-based; it is not a complete interactive playthrough.
Treat these as concrete code-path findings, not claims that every scenario was
experienced in game. Items 1, 2, 3 and 6 describe the pre-implementation
baseline; see the in-progress status under milestone A for changes since then.

1. **Campaign load can partially mutate state before failing.**
   [`PartyContext::applyCampaign`](game/src/systems/PartyContext.cpp) applies
   roster, gold and party, clears inventory, then can reject invalid inventory.
   Loading is available from the world map as well as the main menu; inspected
   failure paths do not display an error. A temporary automated reproducer
   confirmed that a failed load changed gold. Reproduce
   with an otherwise valid campaign containing an unknown item or overfull
   inventory; compare *all* campaign state before and after the failed call.
   Make parsing/validation and application transactional: prepare a complete
   candidate including inventory, roster, party, equipment, quest state, gold
   and the caller's world position, validate references, then commit the
   complete load as one logical operation. Failure must preserve the old state
   and report the reason.
2. **A full inventory can consume gold without delivering a shop purchase.**
   [`ShopRoom`](game/src/scenes/rooms/ShopRoom.cpp) spends gold and ignores
   `Inventory::add`'s result. Test an inventory at capacity with sufficient
   gold. A rejected purchase must leave both gold and stock/inventory
   unchanged and visibly explain the failure. A normal purchase must debit
   once and add exactly one item.
3. **A quest item reward can be lost when inventory is full.**
   [`QuestLog`](game/src/systems/QuestLog.cpp) completes a quest and
   [`PartyContext`](game/src/systems/PartyContext.cpp) ignores failed item
   additions. This is a code-path finding; it has not been demonstrated with
   a currently available quest and a naturally full inventory. Do not choose
   overflow behavior silently: resolve question 10.
   Test the capacity boundary, save/load, retries and repeated completion so
   gold and items are neither lost nor duplicated.
4. **Portrait rendering performs repeated texture loads.**
   [`UnitPortrait`](game/src/ui/UnitPortrait.cpp) loads and destroys portrait
   textures during rendering. Confirm impact with a profiler and several
   visible portraits. Reuse a renderer-owned or scene-owned cache with clear
   lifetime and invalidation; release textures before their renderer dies.
   Test repeated renders and missing assets, including a renderer recreation.
5. **Resolution persistence may depend on the display's available modes.**
   [`SettingsManager`](game/src/data/SettingsManager.cpp) stores an index
   into a list that can change with the primary display. Index 5 can mean
   3440x1440 on one display and 3840x2160 on another. An executable portability
   test needs a display-options injection seam; the current singleton detects
   the real display directly. Persist width/height and migrate older index
   saves with a documented, visible fallback when a mode is unavailable.
6. **An interrupted/failed save can damage the save file.**
   [`SaveManager`](game/src/data/SaveManager.h) modifies the slot queue before
   writing and writes by truncating `user.dat` directly. Test failed writes
   and interrupted replacement in a temporary directory. Write a complete
   replacement, verify it, then use an appropriate atomic replacement strategy;
   preserve the previous file and in-memory slot list when writing fails.
7. **Weighted movement used to omit or overprice reachable routes.**
   [`MovementRange`](game/src/battle/map/MovementRange.cpp) now uses a
   least-cost search. A regression verifies the cheapest cost, a destination
   previously omitted, and the corresponding `Pathfinder` cost on one weighted
   grid. Broader movement/animation integration remains to be verified.
8. **Malformed content can silently change meaning.** Unit class, skill
   element/effect, status and quest objective parsers contain fallback paths
   for unknown strings. No current asset was found to exercise these paths.
   Define strict rejection and actionable file/field errors before expanding
   content; test misspelled values without changing intentional defaults for
   omitted optional fields.
9. **Template abilities bypass the equipped-skill list.**
   [`Unit::importRosterProgression`](game/src/battle/unit/Unit.cpp) appends
   equipped skills to template skills instead of replacing them; an empty
   equipped list can still leave template skills available. This conflicts
   with one UI description, but may be intended innate-ability behavior.
   Resolve question 3 before changing it.
10. **Confirmation default is ambiguous.**
    [`ConfirmWindow`](game/src/ui/windows/ConfirmWindow.cpp) initially focuses
    Cancel, while a comment says Confirm was intended. This affects purchase,
    hiring and quest confirmations. Cancel may be a deliberate safe default;
    resolve question 14 before changing it. Test the first Enter and
    directional navigation through the real modal event path.
11. **Renderer resources may outlive SDL shutdown.**
    The engine [`App` destructor](../engine/src/engine/core/App.cpp) calls
    `SDL_Quit` in its destructor body, before member-owned scene and window
    destructors run. Those destructors can own textures and renderer resources.
    The ordering is source-confirmed; an actual crash or visible failure has
    not been reproduced. Add a lifecycle test that records SDL video state
    during scene/resource destruction, then fix in the engine only if verified.
    Follow engine API/ownership rules and rebuild both engine and game.

The asset review parsed 33 JSON files and found no malformed JSON, duplicate
skill/quest ID, or missing unit-to-skill reference in that static check.
Automated tests now check shipped unit-to-skill references, skill-point
transactions, active-skill equip limits and weighted world-map routing. The
shop, quest overflow, display-mode and interrupted-write scenarios have source
evidence but have not been exercised end to end; the cases above are test
specifications, not completed executable tests.

**Review limits:** This is a risk-focused audit, not a proof of correctness
for every branch. Not every controller, scene, window, save migration or
map/tileset contract was exhaustively inspected; no full campaign playthrough,
interactive visual check or portrait performance profile was performed.
Do not silently fix design-dependent behavior as if it were a defect.

### Reproducers for the two confirmed domain defects

These were run temporarily against the checkpoint and failed as described.
They were not left in the normal test target because this audit did not change
production rules and a permanently failing default suite would obscure other
failures. Restore each reproducer as a normal regression test when fixing it;
then verify the expected red -> green transition. Neither test writes a save.

For the campaign test, register `PartyContext.cpp` and `PartySystem.cpp` in
`game_tests`, include `data/SaveManager.h` and `systems/PartyContext.h`, and
call the test last because the currently broken implementation mutates the
singleton:

```cpp
void testFailedApplyCampaignIsAtomic()
{
    PartyContext &ctx = PartyContext::instance();
    ctx.ensureInitialized();
    ctx.resetForNewGame();
    ctx.setGold(777);
    const auto beforeGold = ctx.gold();
    const auto beforeUnits = ctx.roster().units();
    const auto beforeParty = ctx.party().memberIds();
    const auto beforeInventory = ctx.inventory().toJson();

    CampaignSave bad;
    bad.gold = 1234;
    RosterUnit incoming;
    incoming.instanceId = 9001;
    incoming.templatePath = "assets/units/aria.json";
    incoming.customName = "Replacement";
    bad.roster.push_back(incoming);
    bad.partyMemberIds = {9001};
    bad.inventoryJson = {
        {"capacity", 65536},
        {"stacks", nlohmann::json::array({
            nlohmann::json{{"itemId", 65535u}, {"quantity", 1u}}
        })}
    };

    require(!ctx.applyCampaign(bad), "invalid inventory unexpectedly loaded");
    require(ctx.gold() == beforeGold, "failed campaign load changed gold");
    require(ctx.roster().units().size() == beforeUnits.size() &&
                ctx.roster().units().front().instanceId == beforeUnits.front().instanceId,
            "failed campaign load changed roster");
    require(ctx.party().memberIds() == beforeParty, "failed campaign load changed party");
    require(ctx.inventory().toJson() == beforeInventory,
            "failed campaign load changed inventory");
}
```

The original weighted movement reproducer below is historical; a permanent
regression now runs in `game_tests`. It uses a different small grid and checks
the corresponding `Pathfinder` path as well. To recreate the original, register `MovementRange.cpp` in `game_tests`
and include `battle/map/MovementRange.h` and `engine/data/TileMapData.h`.
`GameTests.cpp` already includes `Grid`, `BattleMap`, `Unit` and the `require`
helper:

```cpp
void testWeightedMovementRange()
{
    Grid grid(4, 3);
    TileMapData data;
    data.width = 4;
    data.height = 3;
    data.tileWidth = 48;
    data.tileHeight = 24;
    TileLayerData heightLayer;
    heightLayer.name = "h1";
    heightLayer.type = LayerType::Tile;
    heightLayer.width = 4;
    heightLayer.height = 3;
    heightLayer.tiles.resize(12, 0);
    data.layers.push_back(heightLayer);
    BattleMap map;
    require(map.buildFrom(data), "could not build weighted movement test map");
    grid.getTile(Vec2i{1, 0}).moveCost = 3;
    grid.getTile(Vec2i{2, 0}).moveCost = 100;
    grid.getTile(Vec2i{0, 2}).moveCost = 100;
    const std::vector<Unit *> noUnits;
    const auto result = MovementRange::compute(
        grid, map, Vec2i{0, 0}, 4, 0, noUnits, 1);
    require(result.reachable.count(Vec2i{2, 1}) == 1,
            "weighted movement missed a destination reachable at cost 3");
    require(result.costs.at(Vec2i{2, 1}) == 3,
            "weighted movement returned a nonminimal cost");
}
```

The right-first path reaches the junction at cost 4; the down-first path
reaches it at cost 2 and the destination at cost 3. A correct cost-ordered
search must update a tile when a cheaper path is found. Check
[`Pathfinder`](game/src/battle/map/Pathfinder.cpp), animation paths, occupancy
and actual cost deduction too: fixing highlighting alone is insufficient.

## 3. Verification workflow

Use the Visual Studio wrapper in the same `cmd.exe` process as CMake:

```bat
call H:\Coding\Games\TRPG\engine\tools\vsenv.bat cmake --build H:\Coding\Games\TRPG\game_1\build\debug --config Debug --parallel 4
ctest --test-dir H:\Coding\Games\TRPG\game_1\build\debug -C Debug --output-on-failure
```

For the supported Release/install flow, follow `AGENTS.md` section 8 and
rebuild/install the matching engine before building the game. An isolated
Release build using the development engine package is useful, but is not
proof that the installed-engine flow works. Never install dependencies merely
to run an already-configured build.

For each behavioral change:

1. Write a focused test of the externally observable rule and run it first;
   confirm the expected failure, not a setup/compile failure.
2. Make the smallest production change; rerun the test and the game suite.
3. Build Debug and Release with the relevant engine package. Test failures
   must remain visible; do not disable a failing test or hide it with a
   success-shaped fallback.
4. Exercise the actual UI/campaign if applicable; report manual checks
   separately from automated results. Existing camera/inspection checks are
   in [`TEST.md`](TEST.md).
5. Update the relevant schema, architecture, changelog, and TODO when behavior
   or data changes. Avoid marking manual QA complete without performing it.

## 4. Milestone A: campaign reliability first

**Current implementation note:** the later work on the milestone C branch
includes headless battle victory/reward/save-load coverage and partial enemy
skills, including healing and safe empty area centers. Statements below
describing those as entirely absent are historical baseline descriptions;
see `CONTINUE_TOMORROW.md` for current verified status and remaining gaps.

**Goal:** No failed load, purchase, or reward can silently destroy campaign
state. This is the recommended prerequisite for deeper progression.

**In progress (not a completed checkpoint):** campaign application now stages
inventory, roster, party and quest state; purchases reject failed inventory
additions; and undeliverable item rewards are persisted as pending and retried
on the world map or after selling an item. Save writes use a same-directory
temporary file and replacement; failed writes/deletions restore the in-memory
queue, and an unreadable/corrupt queue disables writes. Automated Debug and
isolated Release builds and tests pass, including Release against a freshly
installed engine package in the session directory. The standard Release preset
fails against the stale shared engine installation. Power-loss durability is
not yet verified. An isolated campaign test covers victory/defeat, quest
completion, gating, partial reward delivery and save/load, and invalid world
nodes are rejected. Battle reward integration, broader legacy compatibility and
interactive UI still need the checks below. Milestones B and C are in progress,
including partial enemy skill planning and playback.

### A1. Atomic campaign load

1. Inspect `CampaignSave` and `SaveManager` in
   [`SaveManager.h`](game/src/data/SaveManager.h), the exact state owned by
   [`PartyContext`](game/src/systems/PartyContext.h), and all load callers.
   Map every mutation currently performed by `applyCampaign`.
2. Add a test with distinguishable original roster, party, inventory, gold,
   quest state and world node. Attempt a load with an invalid inventory item
   and separately with an over-capacity inventory. Assert failure and
   byte-for-byte/equivalent domain state preservation.
3. Construct and validate temporary candidate state using the existing item
   catalog and existing serialization rules. Validate party references,
   equipment IDs and other cross-references before committing. Define and
   surface a useful failure to the UI; do not manufacture a blank campaign.
4. Commit all candidate state only after validation succeeds. Ensure owning
   objects and non-owning equipment references remain valid after any move or
   swap; don't retain pointers into a temporary catalog.
5. Test a valid round-trip with recruited units, equipment, learned/equipped
   skills, inventory, gold, quests and world position; test older supported save
   versions, malformed JSON, unknown IDs, duplicate party IDs and capacity
   errors. The test must never touch a real save.
6. Separately test saving to a temporary directory with simulated write and
   replacement failures. Never truncate the previous save before the new data
   is safely written, and do not advance the in-memory slot queue on failure.

### A2. Atomic shop and reward delivery

1. Reproduce full-inventory and insufficient-gold purchase failures. A failed
   purchase must change neither money nor inventory; a success changes both
   exactly once. Preserve current price rules unless explicitly changed.
2. Move transaction ownership to the appropriate campaign/inventory layer
   rather than duplicating gold/inventory rollback in multiple windows. Check
   the complete operation before mutating, or use a tested transaction that
   reverses all partial changes. UI consumes an explicit result and displays
   it. Test buy, sell, cancellation and repeated confirm.
3. After question 10 is answered, choose one reward policy. For deferred
   rewards, represent pending rewards in campaign state and the save format;
   claiming must be atomic and idempotent. For an alternative policy, specify
   equivalent no-loss and no-double-grant guarantees before coding.
4. Exercise quest and battle rewards, missing catalog entries, multiple rewards
   that partly fit, full inventory and reload between award and claim.

### A3. Complete campaign regression

1. Add headless domain tests for new game -> accept quest -> battle result ->
   reward -> save -> load -> next accessible node. Use real catalogs and
   deterministic fixtures; isolate filesystem writes.
2. Test victory, defeat, retry, repeated event delivery, missing content and
   both quest types. Assert rewards are granted once and gated nodes unlock
   only when their prerequisites are satisfied.
3. Manually run the same path through the room UI and battle. Record exact
   build, save path, steps and results rather than marking it verified by
   inference from unit tests.

## 5. Milestone B: finish the chosen progression model

**Gate:** Questions 1-5. Do not replace current behavior merely because an
older design says something different. Preserve existing learned skills,
equipped slots, levels, unspent points and unit identity on migration.

### B1. Establish and test the current contract

1. Trace `RosterUnit` and `RosterSystem`,
   [`SkillProgression`](game/src/battle/unit/SkillProgression.h),
   [`SkillProgressionWindow`](game/src/ui/windows/SkillProgressionWindow.cpp),
   battle unit creation/import, and `SaveManager` in both directions. Record
   current templates' granted skills and exactly how an empty equipped set is
   handled before proposing a migration.
2. Add tests for multi-level XP awards, one point per actual level gained,
   no double-award on reload, permanent spending, unaffordable/maxed upgrades,
   equip limits and restoring learned/equipped state. Existing focused tests
   in `GameTests.cpp` already cover point spending and the active equip limit.
3. Confirm whether the starting level grants an initial point and what occurs
   at the level cap; do not infer these from the prose alone.

### B2. Shared pool, if approved

1. Keep skill IDs stable. Update `ProgressionSkillDefinition`,
   `availableProgressionSkills`, `canLearnOrUpgrade` and `equip` together;
   remove class restrictions only when the chosen rules say to do so.
2. Write tests that the same authored skill is available to two different
   eligible units, no points are refunded or spent during migration, and old
   equipped skills remain valid. Also test unknown IDs and missing catalog
   entries with explicit diagnostics.
3. Make the skill list navigable when the entire pool exceeds the visible
   panel: bounded scrolling, selected row visible, keyboard parity and modal
   cancel/confirmation. Reuse existing UI primitives and follow `UIManager`.
4. Decide template-granted versus equipped skill semantics before changing
   the battle import. Test learned-but-unequipped, empty equipment, duplicate
   template IDs, enemy templates and a save/load round-trip.

### B3. Five-level skills, if approved

1. For each skill, author five explicit level effects and costs; the proposed
   cost schedule is `1, 1, 2, 2, 3`, not an already implemented rule. Do not
   pretend that all buffs support numeric power scaling.
2. Extend progression metadata and `SkillLoader`/combat data only as needed.
   Validate `maxLevel`, cost count, nonnegative costs, effect definitions and
   stable IDs at load; reject/report invalid definitions.
3. Share one computed effect with damage preview, actual resolution and AI;
   don't implement separate arithmetic in UI. Test levels 1/3/5, exactly
   enough and one-point-short purchases, max-level rejection, MP costs and
   status duration/chance if those are approved as level effects.
4. Migrate existing levels without retroactively refunding/spending points.
   Test old saves at each previous level and ensure new saves round-trip.
   Show next level, actual cost and effect before irreversible confirmation.

### B4. Aptitudes and nature, if approved

1. Define explicit numeric ranges, distributions, growth rounding and
   visibility before implementation. Generate values once when a recruit is
   created, not when a template or battle unit is reconstructed.
2. Persist the generated values on the roster unit; all previews, level-up
   calculations and battle units consume the same saved identity. Introduce a
   save version/migration policy, including deterministic defaults for old
   saves, without rerolling existing units.
3. Test a fixed seed, distinct recruits, save/reload equality, repeated battle
   creation, equipment changes, multiple level-ups and preview-versus-actual
   stats. Include limits and rounding boundaries.

### B5. Promotions, passives and reactions

These are separate, explicitly deferred features. Only plan them after the
user decides scope and actual effects. A promotion changes growth/slots/cap;
changing a past unit must not recompute historical levels with a new growth
curve. Passives need a single stat/effect calculation shared by preview and
resolution. Reactions need explicit trigger ordering, recursion/chain limits,
dead-unit rules, cost rules and deterministic tests. Add save migration and
UI only after those semantics are specified.

## 6. Milestone C: enemy tactical skills

**Gate:** Explicit permission and question 6. Current enemies use basic
attacks; the existence of enemy skill IDs does not mean they cast them.

1. Trace [`EnemyAI`](game/src/ai/EnemyAI.cpp),
   [`EnemyTurnController`](game/src/battle/controllers/EnemyTurnController.cpp),
   player targeting in
   [`PendingAttackController`](game/src/battle/combat/PendingAttackController.cpp)
   and resolution in
   [`AttackResolutionController`](game/src/battle/controllers/AttackResolutionController.cpp).
   Current `EnemyAI::planTurn` creates `EnemyTurnPlan`;
   `BattleState` executes movement and calls `EnemyAI::resolveAttack`, then
   applies damage through `BattleSession`. Player skills currently resolve via
   `AttackResolutionController`; enemies do not already use that entry point.
   Document the full plan -> move -> action -> wait lifecycle before extending
   it.
2. Represent a planned action as a typed choice with the skill ID, legal cast
   center/target and movement destination. Never store pointers into temporary
   candidate lists. Keep an explicit basic-attack/no-action fallback.
3. Generate candidates using the same real movement costs, height, line of
   sight, range, global target rules, occupancy and available MP as the
   player's corresponding action. Never commit MP or a major action during
   candidate evaluation.
4. Score candidates deterministically: consider useful damage, healing, status
   effects, affected allies/enemies and position. Exact weights and friendly-fire
   policy require approval. Define stable tie-breaks so tests are repeatable.
5. At execution time revalidate the destination, target, caster state and MP;
   use the existing attack/skill resolution and animation pipeline so effects,
   deaths, events, camera and costs are applied once. If a candidate became
   invalid, choose a legal fallback rather than silently casting.
6. Tests: in-range attack vs skill; out-of-range movement then cast;
   insufficient MP; dead/invalid target; height/LOS blockers; area containing
   allies; heal versus damage; global target rules; no valid target; MP and
   major-action cost exactly once; turn progression; preview/result parity.
7. Add one authored encounter only after rules pass; run player/enemy movement,
   cast, hit/death animation, victory and defeat in-game. Keep behavior
   deterministic enough to reproduce a reported problem.

## 7. Milestone D: battle consumables, if wanted

**Gate:** Question 7; define actual item effects, targeting, turn cost and
defeat/retry persistence first.

1. Extend existing item definitions with typed consumable effects and stable
   IDs; update loaders/catalog and schema with strict validation. Do not infer
   use from a display name or turn equipment into consumables.
2. Add an Item action through the existing battle menu event flow, then a
   modal inventory list showing quantity and disabled reasons. Cancel returns
   to the prior battle phase without consuming anything.
3. Reuse the relevant targeting/preview rules. Validate quantity, target,
   action availability and current battle state again on confirmation.
4. Commit inventory consumption and action cost exactly once when the effect
   is committed. A rejected/cancelled action consumes neither. Decide and
   test rollback behavior on defeat, retry, scene exit and save/load.
5. Test no items, zero quantity, invalid/dead/full-health target, cancellation,
   duplicate confirmation, effect failure, item removal and return to normal
   turn flow. Add a minimal authored item and a manual end-to-end check.

## 8. Milestone E: a complete playable slice

1. Agree on the campaign endpoint and author a small, connected set of
   encounters that demonstrate movement, terrain, range/height, skills,
   statuses, recruitment, shops and quests. No unsupported race or mechanic
   should be implied as complete.
2. Add data-validation tests for every shipped battle, map, unit, skill,
   quest, item and referenced asset: valid IDs, unique IDs, reachable map
   paths, spawn/deployment positions, objective targets, rewards and gates.
   Avoid only testing one sample file.
3. Establish deterministic battle fixtures for victory/defeat, boss death,
   reinforcement waves, turn-start status death, multiple allied/enemy
   units and same-time queue ordering. Balance separately from correctness.
4. Perform a full fresh-game playthrough and an interrupted save/load
   playthrough. Record exact issues, steps and expected/observed results.
5. Add production presentation incrementally: authored sprite/portrait sets,
   room backgrounds and VFX with fallbacks; sound assets and semantic cues via
   the existing `AudioManager::playEffect` / `playMusic`. Check missing assets,
   mute/volume settings, scene transition lifetimes and device failure.

## 9. Optional battle save/resume

Only if question 9 requires it: choose stable save boundaries first. Inventory,
roster, RNG if relevant, map identity, unit identity/HP/MP/status/position,
turn queue order and timing, objective/event progress, spawned units and
current actor must all round-trip. Do not serialize raw pointers, renderer
objects or half-completed UI/animation state. Validate content and references
before replacing the live session. Add save-version migration and tests for
turn ordering, one-shot events, no duplicate rewards, invalid saves and
resume after a status effect. Verify actual player-facing save/load entry
points; existing serialization helpers alone do not constitute a resume flow.

## 10. Definition of done for each future milestone

- Every approved rule is reflected in both the gameplay path and preview/UI.
- Regression tests cover success, failure, cancellation, repeat and save/load
  boundaries; Debug and Release compile and tests pass.
- Real assets and error states have been exercised in-game; unperformed manual
  checks remain explicitly open.
- Existing saves are migrated or rejected with an actionable explanation; no
  player data, items, gold or spent points disappear silently.
- Architecture, data schemas, changelog and backlog agree with the code.

## 11. Detailed next major feature: progression and loadouts

This expands milestone B, not a second implementation of it. Recommended
ordering: finish the data-loss fixes in milestone A first, then make the
existing progression model coherent and usable before expanding it. The game
already grants skill points, supports buying/equipping skills, and persists
those fields; do not rebuild this system from zero.

**In progress:** saved progression is checked for unknown skills, invalid
levels, mismatched equipped categories and slot overflows before campaign
application. Legacy saves with no class field require a readable unit template.
Battle loadout imports recompose innate and equipped skills without retaining
previously unequipped skills. The progression window now shows a selected skill
description, active-slot usage and whether the skill is innate, and scrolls
long lists. The full UI and battle progression loop still need verification.

### 11.1 Scope and decision record

**Player goal:** earn points through play, understand what an irreversible
purchase does, equip a predictable combat loadout, save, load and see exactly
the same build in the next battle.

**Recommended first delivery:** harden the present class-restricted, one- or
three-level model without inventing balance rules. Keep existing prices,
eligibility, automatic equip when a slot is available, and two-step purchase
confirmation. Make the actual battle skills match the chosen, explicitly
documented treatment of template skills. Make long lists usable. Do not silently
remove template abilities from existing units until question 3 is answered.

**Later, separately approved design change:** the classless shared skill pool
and five-level schedule described by `docs/design/UNIT_PROGRESSION.md`. That
document conflicts with current implementation, so it is a proposal, not
evidence that those rules are already approved or implemented. Do not create
levels 4/5 with invented effects just to reach five rows in the UI. Aptitudes,
nature, promotion, passive/reaction effects, new races and skill respec are
outside the first delivery; the deferred items in `AGENTS.md` remain gated.

Three alternatives for starting skills must be decided, not blended:

1. **Innate plus equipped:** template skills remain available independently of
   the five active slots. Label them as innate in the UI and prevent duplicates.
2. **Equipped only:** only learned/equipped skills are usable. First define
   how legacy units keep their previously available template abilities when
   those abilities were never learned or exceed the slot cap.
3. **Hybrid:** only explicitly authored innate skills bypass slots, while
   legacy template `skillIds` require a versioned migration and explicit data.

The current implementation is closest to alternative 1; retain it unless the
owner chooses otherwise. For any alternate choice, show the migration impact
and obtain approval before modifying saves or availability.

### 11.2 Map the existing end-to-end path

1. A persistent `RosterUnit` in `game/src/systems/RosterSystem.h` owns
   `instanceId`, level, EXP, `skillPoints` and `SkillProgression`.
   `instanceId`, not a vector index or unit name, identifies the unit.
2. `SkillProgression.cpp` owns the static `kSkills` definitions, eligibility,
   costs, learned levels and three equipped sets. `restore` directly accepts
   persisted data; validation is a separate concern, not guaranteed by
   `restore`. Some definitions have max level one and some three.
3. `SkillProgressionWindow` locates the roster unit by ID, selects Learn or
   Equip, requires a second Enter for a purchase and auto-equips if there is
   room. Its rows currently render sequentially without an evident scroll
   viewport; confirm clipping before changing it. It calls
   `availableProgressionSkills` with the current class and promotion.
4. `BattleSession` imports roster progression into battle units;
   `Unit::importRosterProgression` appends equipped active IDs to the
   template's skill IDs and deduplicates. Consequently an empty equipped set
   does not clear template actions. Enemies and scripted units may have no
   roster progression; preserve their authored skill lists.
5. `CombatSystem::hitContextFor` already incorporates `powerPerLevel` for a
   learned skill; `DamagePreview` and battle resolution must continue to agree.
   Buff/debuff level effects are not automatically defined by that field.
6. `SaveManager.h` serializes learned levels and active/passive/reaction
   equipped sets; legacy saves without the progression object follow a
   different loading path. `BattleState::applyVictoryRewards` updates roster
   EXP, levels and skill points; check its current level-cap behavior and
   writeback before changing it. `Unit::levelUp` also changes a unit's own
   points, so test the actual reward path for double-awards rather than
   assuming these are interchangeable.

### 11.3 Implementation sequence and independent checkpoints

**P1 — characterization and safe validation**

1. Trace the actual campaign version handling in `SaveManager.h`,
   `PartyContext::captureCampaign`/`applyCampaign`, and their callers. Record
   the exact supported legacy payloads and whether initial skills/points are
   granted by constructors or reward paths. Tests must use an isolated
   temporary save directory, never the player's `user.dat`.
2. In `game/tests/GameTests.cpp`, add fixtures for two distinct roster IDs,
   different class recipes, template-only skills, learned-but-unequipped skills
   and a unit with a full active set. Assert `canLearnOrUpgrade` and
   `learnOrUpgrade` agree about eligibility, balance and maximum level.
3. For each failure—unknown skill, ineligible skill, insufficient points,
   max level and invalid equip—snapshot points, learned levels and all equip
   sets and assert they are unchanged. Test exact cost for each existing
   level and no duplicate equip consumption.
4. Define validation for corrupted restored data before changing load code:
   unknown IDs, negative/too-high levels, duplicate/unknown equipped IDs,
   equipped-but-unlearned entries, excess slots and mismatched categories.
   Prefer a clear error and no campaign mutation; do not silently discard a
   legitimate old build. Milestone A's atomic candidate commit is a prerequisite.
5. Add a valid save/load test with distinct units, spent and unspent points,
   all equip sets, and a legacy fixture. Compare by stable ID and set
   membership, not unordered container iteration order. Repeat loading to
   demonstrate that no extra skill points or auto-grants appear.

**P2 — clear and usable player flow**

1. Run the existing Learn/Equip window and capture its available viewport,
   row height, keyboard controls and pending confirmation behavior. Reuse an
   existing game scroll/list primitive if it supports focus visibility; only
   add a narrow helper if it cannot.
2. Keep a single selection and a first-visible index. After Up/Down,
   list rebuild or mode change, clamp both and bring the selected row into the
   visible region. Render only visible rows or use the existing clipping API.
   Empty lists and a roster unit removed while the window is open must be safe.
3. Show unit name, points, selected skill's current level, next cost, current
   and next effect, equipped/innate state, slot usage and why an action is
   disabled. A preview must describe the real effect; do not claim buffs scale
   when no such rule exists. Clearly identify when an ability comes from a
   template rather than an equipped skill.
4. Keep Learn -> review -> confirm/cancel transactional: changing focus/mode or
   pressing Back cancels pending confirmation, not the current build. On
   confirm, look up the unit and skill again and validate current points and
   eligibility before mutation. Prevent repeat input from double-spending.
5. Verify the event goes through the existing `UIManager` modal flow. Test
   both keyboard and whatever mouse behavior already exists; don't promise new
   mouse navigation without implementing it. Ensure no tactical input leaks
   through a blocking window. Record manual checks at multiple resolutions.

**P3 — one authoritative loadout**

1. After question 3, define availability for player roster units, named/scripted
   units and enemies separately. Test empty, partial and full loadouts,
   duplicate template/equipped IDs, unequip, and missing skill definitions.
2. Centralize loadout composition at the battle-unit construction boundary,
   rather than having the menu, preview and combat each construct their own
   skill lists. Preserve the existing enemy/template path. Never retain a
   pointer into a roster vector across structural mutation.
3. Exercise the real chain: recruit or use a roster fixture -> spend -> equip
   -> snapshot/save/load -> construct battle unit -> inspect skill menu ->
   resolve skill -> return to campaign -> repeat. Assert learned level, MP
   cost, damage/heal preview, actual resolved result and point balance match.

**P4 — shared pool/five levels only if approved**

1. Remove eligibility consistently from listing, purchase and equip; do not
   change only the UI. Keep old IDs and learned/equipped sets, and preserve
   class fields as long as other game systems and older saves require them.
2. Decide initial levels and exactly which skills receive five authored
   effects. For a `1,1,2,2,3` schedule, verify successive costs and total 9;
   a skill with no approved level effects must not silently gain levels.
   Keep area/range unchanged unless separately specified.
3. Centralize a computed skill view by `(skill ID, learned level)` and use it
   for preview, battle and later AI. If the selected design adds accuracy,
   MP, status chance or duration scaling, express and validate those fields
   explicitly; `powerPerLevel` alone cannot represent them.
4. Keep every legacy learned level, equipped ID, point balance and paid
   investment unchanged. If old level-three prices differ from the new
   schedule, do not retroactively recalculate spending. Add a versioned
   migration only if the stored representation actually changes.
5. Test minimum/maximum levels, every threshold/cost, two different classes,
   old and new saves, unavailable definitions, preview versus effect and
   auto-equip at four/five slots. Test action cancel and reloading after each
   irreversible purchase.

**Acceptance:** no balance changes in P1-P3 without an approved decision;
all old legitimate builds remain intact, player-facing descriptions match
combat, every failure leaves the prior state unchanged, tests pass in Debug and
Release, and manual UI/save checks are reported separately.

## 12. Detailed third major feature: enemy tactical skills

This expands milestone C. Enemy skill casting was deferred in `AGENTS.md`
section 10, but the user explicitly requested milestone C. The enemy skill
list already exists on authored unit data.

**In progress:** the live enemy turn has an experimental offensive skill
selector and shares player skill playback. Selection tests pass, but full
turn-resolution, event, camera and interactive coverage is still outstanding.
The detailed baseline and acceptance steps below remain useful; see
`CONTINUE_TOMORROW.md` for current limitations and the next work.

### 12.1 Intended first playable scope

Recommend deterministic choice among: basic attack, one authored offensive
skill, move then action, or no legal action. Once this works, add supportive
and multi-target evaluation as separate, tested slices rather than promising
every effect at once. Enemies use their own authored `skillIds`, real MP and
the same range/height/LOS rules as the player. Current enemies do not have
roster skill levels, so authored base power is the existing behavior.

Keep the current policy of exhausting enemy movement even when staying still
unless question 8 is decided; changing its turn cost is independent work.
Do not grant AI access to all progression skills, add enemy-only effects, or
make battle results depend on preview random rolls.

**Critical existing constraints:**

- `EnemyAI::planTurn` selects one hostile target and moves toward it; it
  stores a `Unit*` and destination. `BattleState` drives the walk and later
  calls `resolveEnemyAttack`; the latter invokes `EnemyAI::resolveAttack`
  with the basic attack and applies its result through `BattleSession`.
- Player skills use `AttackResolutionController::prepare`, then
  `beginResolution` and `processNextResult`. Its `finishResolution` spends MP,
  sets the major action, emits death events and returns to a **human** action
  menu. It is not currently a drop-in enemy resolution API. Simply invoking
  it for AI risks opening a player menu or advancing the turn twice.
- `PendingAttackController` builds target sets: all-enemy uses caster team;
  all-unit includes all living units; splash currently includes allies and
  caster. Single-target legality is checked in human targeting, not by this
  helper. Preserve existing rules or explicitly design a change.
- Movement range now uses least-cost search for weighted tiles; verify the
  actual movement commit and animation with nonuniform costs before relying on
  weighted routes for AI planning. A Manhattan estimate is not proof of reachability.

### 12.2 Proposal for boundaries and data flow

1. Introduce a small game-owned action description containing action kind
   (basic/skill/wait), stable skill ID where applicable, destination tile,
   cast-center tile and enough stable target identity to revalidate. Prefer
   values and stable IDs over pointers captured by delayed callbacks; if unit
   IDs do not yet exist at this layer, document and test lifetime guarantees
   before adding an appropriate session-owned handle.
2. Extract only the genuinely shared legality/target/effect logic from the
   player pipeline into a focused battle/combat component. Keep UI preview,
   modal selection and camera choreography with their current controllers.
   Make actor team an input, not a hardcoded player/enemy assumption.
3. Keep planning pure: enumerate legal destinations (including staying put),
   then legal action centers/targets from each destination using real grid,
   collision, movement, height, LOS, area and MP rules. Do not change actor
   position or consume RNG, MP, HP, movement or turn state to evaluate a
   candidate. For each action, compute impacted units exactly as execution
   will; use stable iteration/tie-breaking rather than unordered-set order.
4. Produce a deterministic score from expected utility, not a random hit
   roll. Start with one offensive skill: capped expected damage to opponents
   minus friendly-fire cost, compared with basic attack; avoid divide-by-zero
   for dead or zero-max-HP units. Weights and tie-breaking are proposals for
   balance, not approved rules. Keep a deterministic basic/no-action fallback
   and retain any desired existing target behavior where equivalent.
5. Immediately before executing, recheck actor alive, action unused, actual
   movement result, chosen skill exists on actor, MP, target/center and
   geometry. A failed walk, death, spawn or other event can invalidate a plan.
   On failure choose a documented safe fallback (replan once or wait), without
   spending MP for a cast that never commits; avoid infinite replanning.
6. Use a single logical commit point per cast for MP and major action. Refactor
   the current end-of-resolution accounting carefully: existing player code
   spends MP in `finishResolution`, not when selection begins. Both actor
   paths must charge exactly once; cancel before commit charges nothing.
   Preserve existing player UX unless an intentional change is approved.
7. Let resolution report an explicit outcome to its caller. Human completion
   returns to the action menu; AI completion emits the appropriate events,
   evaluates result, and finishes/advances its turn once. Ensure victory,
   defeat, multi-target death and interrupted animation don't duplicate
   events, MP charges or turns.

### 12.3 Implementation checkpoints and tests

**E1 — establish the reference behavior**

1. Characterize existing enemy attack, movement animation, wait, victory and
   defeat using deterministic fixtures. Include `takeTurn`/autoplay debug
   paths: `EnemyAI::takeTurn` separately plans and resolves synchronously.
   Decide whether they must use the same new executor; do not leave them
   silently divergent.
2. Characterize player single, area, global, heal and status resolution before
   extracting shared code. Test MP/action cost and on-death event counts.
   Check existing test seams before introducing new ones; random hit/damage
   rolls need an injectable deterministic source or naturally guaranteed
   outcomes, not time-dependent assertions.

**E2 — shared pure legality**

1. Build fixtures with known map tiles, differing heights, a blocking wall,
   allies and opponents. Test direct and area centers at min/max range,
   out-of-range, blocked LOS, height boundary and invalid/dead occupants.
2. For every planned candidate assert it is accepted by the execution
   legality function from the same hypothetical destination. Assert no state
   changes while enumerating candidates. Do not call UI-oriented preview
   functions as a substitute for shared rules.
3. Test global enemy/all-unit and splash behavior against current player
   semantics, including empty area centers and the caster in the splash.
   Global effects need no invented cast-center restrictions.

**E3 — deterministic offensive planning**

1. Test a reachable target where basic wins, one where a skill wins, exact MP,
   insufficient MP, no valid skill ID, no target and already-used action.
2. Test move-then-cast, stay-and-cast, occupied destinations, unreachable
   paths and large-map candidate bounds. Define tie order explicitly, e.g.
   action kind, skill ID, center coordinates, destination coordinates, then
   stable target identity; use the approved order consistently.
3. Verify planner output is identical for equivalent input regardless of
   insertion order, and that evaluation never advances combat RNG.

**E4 — execution and integration**

1. Add an actor-neutral resolution completion seam before hooking AI into
   player playback. Test each caller's distinct finish behavior.
2. Wire the plan through animated movement and cast/hit playback; maintain
   existing battle camera, blocking UI, event system, audio/VFX and
   `BattleSession` victory/defeat ownership. Don't turn `BattleState` into
   a second rules engine.
3. Test stale target, insufficient MP after plan, actor killed before cast,
   target moved/died, failed destination, duplicate completion and cancellation.
   Check resources, action flags, damage/status application, event counts,
   result state and turn queue after each.
4. Ensure debug/autoplay paths either use the same executor with controlled
   pacing or clearly report unsupported actions; never apply consequences twice.

**E5 — support and area/global skills, separately gated**

1. Once offensive single-target play works, define which supportive effects
   can target allies/self, when healing is useful, status refresh rules and
   friendly-fire policy. Avoid selecting a no-op heal on a full-health ally.
2. Test affected units and expected utility for mixed-team splash, enemy-only
   global and all-unit global effects; handle repeated/dead targets and a
   final target dying while playback is pending.
3. Add a small authored encounter only after rules pass, with a skill user
   whose intent is visible. Verify walk, cast, target effect, damage numbers,
   camera, defeat/victory and no stuck turn in-game.

**Acceptance:** player behavior remains equivalent, AI casts only legal
authored actions and pays exactly once, deterministic tests pass, actual UI and
animations are manually checked, and `docs/ARCHITECTURE.md`,
`docs/DATA_SCHEMAS.md`, `docs/ROADMAP.md`, `docs/TODO.md` and
`docs/CHANGELOG.md` reflect only verified completed behavior.
