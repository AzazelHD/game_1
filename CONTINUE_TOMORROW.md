# Prompt: Continue the three major game milestones

Continue implementation autonomously from the current game repository state.
The user requested three cumulative checkpoints: campaign reliability,
progression/loadouts, and enemy tactical skills. None should be represented as
complete until its acceptance checks have actually been met. Preserve all
existing work and user data; do not overwrite or delete the player's
`user.dat`. Read `AGENTS.md`, `IMPLEMENTATION_GUIDE.md`, `QUESTIONS.md`, and the
relevant game documentation before changing behavior. Treat the current source
and assets as authoritative over older aspirational plans.

## Checkpoint and current state

- Game repository: `H:\Coding\Games\TRPG\game_1`.
- Branch `checkpoint-major-1-campaign`, commit `fed164c`, contains campaign
  reliability work in progress.
- Branch `checkpoint-major-2-progression`, commit `6d290c2`, contains that
  campaign checkpoint plus progression/loadout work in progress.
- Branch `checkpoint-major-3-enemy-skills` is based on `6d290c2` and contains
  the latest partial enemy-skills work. Inspect `git status` and `git log`
  first, rather than assuming whether the latest changes were committed.
- The engine repository is separate and has its own uncommitted audit work;
  do not stage, overwrite, or revert it as part of game checkpoints.
- No new checkpoint has been pushed. Do not push without a request.

### Campaign work already present

`PartyContext::applyCampaign` validates staged state before applying it;
failed shop purchases do not spend gold; undeliverable item rewards persist in
a pending queue; save writes use a verified temporary replacement and failed
writes/deletions restore the in-memory queue; malformed payloads and corrupt
queues are rejected; and relevant failures surface to the player. Tests include
isolated corrupt-save and quest-reward/save/load scenarios.

Still needed: finish the milestone A checklist in `IMPLEMENTATION_GUIDE.md`,
including broader legacy compatibility and a real battle reward-to-campaign
integration test. Verify atomic replacement failure behavior and, separately,
manual campaign/save/shop/quest flows. Do not claim power-loss durability or
interactive verification without evidence.

### Progression work already present

Loading validates persisted skill levels, known skills, categories, duplicates,
and active-slot limits. Battle units rebuild their template-innate plus equipped
skills on import, avoiding stale equipped abilities. The progression window has
descriptions, active-slot information, innate indicators and scrolling. Tests
cover invalid saves and two builds surviving a disk save/load into a unit.

Preserve the current class-restricted rules, authored one- and three-level
skills, costs, auto-equip behavior, existing investments and innate abilities;
do not adopt the older classless/five-level proposal by accident. Complete the
milestone B integration/legacy coverage and manually verify the UI and battle
loadouts. Do not tick unfinished items.

### Enemy skills: partial implementation, not accepted

The current working changes add `EnemyAI::chooseOffensiveSkill`, using
authored skill IDs, MP, action state, range and preview damage. They compare
against the basic attack, consider area/global affected units and subtract
friendly-fire utility. When a useful ranged skill is available, the enemy may
stay in place; otherwise it retains its previous movement behavior. The live
battle path reuses `AttackResolutionController` playback, with enemy-specific
turn completion instead of reopening the human menu. Selection tests cover
several eligibility and friendly-fire cases.

This is an experimental slice, **not** a finished tactical planner or verified
end-to-end behavior. In particular:

1. Review the uncommitted or latest checkpoint diff carefully before building on
   it. Validate playback, MP/action charging, on-death event counts, victory/
   defeat and exactly-once turn advancement with real integration tests.
   The current automated tests primarily exercise selection, not the full
   `BattleState` animation/turn pipeline. Manually check the camera and VFX.
2. The current planner picks the existing best target, scores skill casts from
   the current position, and otherwise moves toward that target before choosing
   again. It does not enumerate and score legal destination/target/area-center
   combinations, and area centers are limited to the chosen target's tile.
   Make choices deterministic across insertion orders and account for
   geometry, occupancy, reachability, enemy/friendly utility and target
   revalidation. Avoid consuming combat RNG during planning.
3. Supportive skills, healing, buffs, pure debuffs and KO-only skills are not
   planned by the current selector. Decide and document appropriate utility
   and target legality using existing player semantics; test useful healing,
   no-op avoidance, friendly fire, global effects and mixed-team splash.
4. `EnemyAI::takeTurn` and debug/autoplay still use the synchronous basic-only
   path. Ensure these paths share correct execution or explicitly report and
   document their limitations rather than silently diverging.
5. Account for the pre-existing weighted movement defect before relying on
   weighted reachable destinations. `MovementRange::compute` marks tiles
   visited on the first BFS visit despite variable movement costs. A temporary
   regression on a 4x2 flat grid with start `(0,0)`, movement budget 4, and
   `grid.getTile({1,0}).moveCost = 2` demonstrated that `(2,1)` was not
   reported at its cheapest cost of 3, and `(3,1)` should be reachable at
   cost 4. The deliberately failing test was removed so the suite stays green;
   recreate it before fixing this defect, and check `Pathfinder` consistency.
6. Preserve the existing policy that enemy movement is exhausted even when
   staying, unless the user explicitly changes that design.

Read sections 6 and 12 of `IMPLEMENTATION_GUIDE.md` for the detailed intended
steps and acceptance criteria. Some statements there describe the baseline
before the partial enemy changes above; reconcile documentation with verified
behavior as work progresses.

## Verification and safety

Latest full build and CTest runs after the partial enemy changes: Debug passed
3/3 tests, and an isolated installed-engine Release configuration passed 3/3.
These tests do not establish that the unfinished milestone is complete.
No manual campaign, progression, or enemy-skill playthrough was performed.

The ordinary game Release preset previously used stale shared installed engine
headers. Do not overwrite the shared install to conceal that problem. This
session used a freshly installed engine under the session workspace and the
isolated Release build below; inspect/recreate that temporary setup if it no
longer exists. Run MSVC setup and CMake in the same `cmd.exe` process:

```bat
call H:\Coding\Games\TRPG\engine\tools\vsenv.bat cmake --build H:\Coding\Games\TRPG\game_1\build\debug --config Debug --parallel 4
ctest --test-dir H:\Coding\Games\TRPG\game_1\build\debug -C Debug --output-on-failure
```

Isolated Release build used in this session:

```bat
call H:\Coding\Games\TRPG\engine\tools\vsenv.bat cmake --build C:\Users\diego\.copilot\session-state\8452f3a7-841c-4e78-ba1c-90e36ce16efe\files\game-installed-release --config Release --parallel 4
ctest --test-dir C:\Users\diego\.copilot\session-state\8452f3a7-841c-4e78-ba1c-90e36ce16efe\files\game-installed-release -C Release --output-on-failure
```

Use isolated temporary directories for save tests. Run focused red/green tests
for new behavior, then Debug and Release builds/tests, review the final diff,
and accurately report any unavailable interactive checks. Complete and commit
each milestone on its cumulative checkpoint branch, including the required
Copilot co-author trailer. Do not label an in-progress checkpoint as complete.
