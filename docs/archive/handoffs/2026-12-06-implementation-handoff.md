# Historical handoff: three game milestones

This handoff records the state and request at the time it was written. It is
archival context, not current authorization. Consult the current
[`DECISIONS`](../../decisions/DECISIONS.md) and
[`AGENTS.md`](../../../AGENTS.md) before acting; in particular, the later
answer to question 6 supersedes the older request for enemy skill work.

The original request was to continue implementation autonomously from the
game repository state described below.
The user requested three cumulative checkpoints: campaign reliability,
progression/loadouts, and enemy tactical skills. None should be represented as
complete until its acceptance checks have actually been met. Preserve all
existing work and user data; do not overwrite or delete the player's
`user.dat`. Read [`AGENTS.md`](../../../AGENTS.md),
[`IMPLEMENTATION_GUIDE`](../../development/IMPLEMENTATION_GUIDE.md),
[`DECISIONS`](../../decisions/DECISIONS.md), and the
relevant game documentation before changing behavior. Treat the current source
and assets as authoritative over older aspirational plans.

## Checkpoint and current state

- Game repository: `H:\Coding\Games\TRPG\game_1`.
- Branch `checkpoint-major-1-campaign`, commit `fed164c`, contains campaign
  reliability work in progress.
- Branch `checkpoint-major-2-progression`, commit `6d290c2`, contains that
  campaign checkpoint plus progression/loadout work in progress.
- Branch `checkpoint-major-3-enemy-skills` is based on `6d290c2`; commit
  `ca369ef` contains the first partial enemy-skills implementation and
  `a5d4fd2` includes later in-progress reliability and integration work. Inspect
  `git status` and `git log` first for subsequent work.
- The engine repository is separate and has its own uncommitted audit work;
  do not stage, overwrite, or revert it as part of game checkpoints.
- No new checkpoint has been pushed. Do not push without a request.

### Campaign work already present

`PartyContext::applyCampaign` validates staged state before applying it;
failed shop purchases do not spend gold, overflowing sales do not remove items;
undeliverable item rewards and battle gold persist in
a pending queue; save writes use a verified temporary replacement and failed
writes/deletions restore the in-memory queue; malformed payloads and corrupt
queues are rejected; and relevant failures surface to the player. Tests include
isolated corrupt-save and quest-reward/save/load scenarios.

Still needed: finish the milestone A checklist in
[`IMPLEMENTATION_GUIDE`](../../development/IMPLEMENTATION_GUIDE.md),
including broader legacy compatibility and separately manual
campaign/save/shop/quest flows. Isolated tests cover victory and reach quests,
including repeat delivery, reload, gating, and atomic rejection of negative
gold or XP rewards. A headless battle victory test now verifies
rewards and roster progression survive a save/reload; this is not a manual
playthrough. Do not claim power-loss durability or interactive verification
without evidence.

An isolated, separate-process test loads representative version-1 campaign
and battle entries from an obfuscated save queue using the historical field
layout. It checks roster progression defaults, party IDs, and legacy tutorial
defaults; it does not prove compatibility with every historical save variant
or reconstruct a complete battle snapshot.

### Progression work already present

Loading validates persisted skill levels, known skills, categories, duplicates,
active-slot limits, and the numeric range and type of class, promotion, unit
level, experience, skill levels and points. Roster IDs, party IDs, gold and
world-node IDs are checked before integer conversion. Battle units rebuild their template-innate plus equipped
skills on import, avoiding stale equipped abilities. The progression window has
descriptions, current and next skill power, active-slot information, innate
indicators and scrolling. In equip mode, a learned, unequipped skill shows
"Slots full" when no active slot is available. Tests
cover invalid saves and two builds surviving disk save/load into actual
`BattleSession`-created units from their real templates.
The saved level-two Slash is also checked in the combat hit context. A
headless integration test saves and reloads an equipped level-two Heal, then
checks its availability, uncapped preview, actual healing, and MP cost in
battle. A separate headless integration test drives the actual skill window through
SDL input and `UIManager`: it covers learn confirmation and cancellation,
held-key repeats, auto-equipping, equip/unequip, active-slot limits, close
events, and stale confirmations after a class or promotion change. A software
renderer test also checks that the full-slot and available-slot row displays
differ. Such
changes cancel confirmation and refresh the list without overwriting the
roster. This does not verify the full visual layout, scrolling, or a full
interactive playthrough.

Preserve the current class-restricted rules, authored one- and three-level
skills, costs, auto-equip behavior, existing investments and innate abilities;
do not adopt the older classless/five-level proposal by accident. Complete the
milestone B integration/legacy coverage and manually verify the UI and battle
loadouts. Battle construction now restores promoted class identity and levels
above the unpromoted cap. Promotion timing is not saved: reconstruction grows
to the unpromoted cap before restoring promotion, then grows further, so it
cannot reproduce the actual historical timing of an earlier promotion.
Do not tick unfinished items.

### Enemy skills: partial implementation, not accepted

The current working changes add `EnemyAI::chooseOffensiveSkill`, using
authored skill IDs, MP, action state, range and preview damage. They compare
against the basic attack, consider area/global affected units and subtract
friendly-fire utility. When a useful ranged skill is available, the enemy may
stay in place; it can also move to enable a cast. The live
battle path reuses `AttackResolutionController` playback, with enemy-specific
turn completion instead of reopening the human menu. Single-target healing of
an injured ally is considered when no immediate attack is available. The AI
can also use a useful single-target buff or debuff and avoids obvious
no-op refreshes. It considers empty area centers, including after movement, and revalidates
the center before casting. KO-only skills use hit chance and target HP for
utility, matching their lethal-on-hit resolution. Tests cover targeting,
friendly fire and headless live movement, skill/heal/area/KO playback, defeat
and victory rewards.

This is an experimental slice, **not** a finished tactical planner or verified
end-to-end behavior. In particular:

1. Review the uncommitted or latest checkpoint diff carefully before building on
   it. Validate playback, MP/action charging, on-death event counts, victory/
   defeat and exactly-once turn advancement with real integration tests.
   Headless integration exercises the `BattleState` animation/turn pipeline,
   including skipping targets that die during playback, one death event
   per target killed by an area action, and actor/target death or MP loss
   during movement; other invalidation cases remain.
   Manually check the camera and VFX.
2. The planner compares basic attacks, offensive skills, healing and pure buffs
   across reachable destinations and centers. The provisional scoring values
   each useful buff/debuff or damage-skill rider at one HP, adjusting
   offensive riders for hit and rider chance, and compares capped healing
   with expected damage.
   Live tests cover basic attacks, move-to-heal, prioritizing a heal,
   area healing, and preserving a chosen global buff over a competing heal.
   Planned action and skill identity are revalidated before playback; tests
   also reject a stale area center or a target that has moved out of the
   affected area. Equivalent offensive skills select the same ID when their
   authored order changes. Extend
   and verify remaining mixed effects and edge cases without changing RNG state.
3. Single-target healing and buffs, immediate area healing/buffs and global
   all-unit healing/buffs are planned. Multi-target support scores net
   allied versus hostile benefit, including beneficial healing riders.
   Single-target and area healing or buffs are compared within their
   respective categories; area choices compare legal centers with stable ties.
   Tests cover selection, geometry and automatically planned area-heal playback.
   Pure area/global debuffs also use
   the offensive utility and friendly-fire rules; their selection is tested,
   with headless area and global playback tests. Combined healing and
   beneficial buffs are scored together for single, area, and global targets;
   a headless area cast covers their shared playback. Offensive healing can
   heal each affected target or the caster after a successful hit; recipients
   are not revived. Other mixed offensive/supportive combinations need review.
   Decide and document appropriate utility
   and target legality using existing player semantics; test useful healing,
   no-op avoidance, friendly fire, global effects and mixed-team splash.
   The shared resolution path avoids damage for pure debuffs; headless
   integration tests cover selection and execution.
4. Debug/autoplay now uses the animated enemy planning and execution path,
   including authored skills. The separate `EnemyAI::takeTurn` helper remains
   synchronous and basic-only, but has no game call sites.
5. `MovementRange::compute` uses least-cost search; a regression exercises a
   weighted route through the actual battle walk, occupancy, budget deduction,
   animation and completion callback. Movement commit rechecks the budget and
   occupied destinations instead of trusting a stale preview. A corridor test
   checks teleporting through an enemy but not onto it, spending the correct
   movement and invoking completion once. Another test occupies a previewed
   destination before commit and checks that movement is rejected and the turn
   resumes. Interactive movement coverage remains open.
6. Preserve the existing policy that enemy movement is exhausted even when
   staying, unless the user explicitly changes that design.
7. Quest and battle rewards use the same staged progression arithmetic.
   Quest overflow rejects completion with an error when there is no earlier
   pending XP; quest XP earned behind pending XP is queued in order. Battle XP is stored as
   ordered per-unit batches if the roster entry is missing or experience or
   skill-point capacity is exceeded.
   The victory overlay indicates pending XP. Batch accumulation avoids integer
   overflow and the display uses decimal addition; pending XP survives saves.
   Victory events now run before rewards are calculated, and battle-event
   initialization clears prior turn and once-fired state. Existing tests cover
   event ordering, overflow, claiming and a disk round trip; a real
   victory-triggered XP action and extreme event totals still need a full
   end-to-end test. No shipped asset currently uses that trigger.
8. Initial battle units now reserve enough stable storage for large spawn
   lists; reinforcements are rejected and logged when storage is full, without
   marking their spawn tile occupied. A regression covers pointer stability
   and the capacity boundary.

Read sections 6 and 12 of
[`IMPLEMENTATION_GUIDE`](../../development/IMPLEMENTATION_GUIDE.md) for the
detailed intended steps and acceptance criteria. Some statements there describe the baseline
before the partial enemy changes above; reconcile documentation with verified
behavior as work progresses.

## Verification and safety

Full Debug and isolated installed-engine Release builds and CTest runs
passed 5/5 tests each through checkpoint `7636085`, including mixed area
heal/buff playback, dead-target skipping, and per-target death events. The
AddressSanitizer suite also passed 5/5 at that checkpoint; its build emitted
the expected MSVC incremental-link warning. The integration test exercises
overflowing battle gold through disk save/reload and exactly-once claiming.
An intermittent use-after-free in the headless test fixture was reproduced
with AddressSanitizer: clearing the UI manager freed a battle-owned panel.
The fixture now removes only blocking windows; 20 sanitizer repetitions and
30 Debug repetitions of the integration test passed after this correction.
These tests do not establish that the unfinished milestone is complete.
No manual campaign, progression, or enemy-skill playthrough was performed.
After `a5d4fd2`, the Debug test target was rebuilt and the full Debug suite
passed 5/5; the game executable, Release, ASan and visual checks were not
repeated. After the full-slot display, turn preview, and autoplay changes,
the Debug and isolated Release game and test targets built, and both CTest
suites passed 5/5. These runs do not replace interactive checks.

After adding mixed offensive healing, the Debug test target and isolated
Release game and test targets built; both CTest suites passed 5/5. Tests cover
target and caster healing, misses, lethal hits, per-hit area healing, invalid
recipient values, and AI selection. No interactive playthrough was performed.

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
