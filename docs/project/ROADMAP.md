# TRPG Game (game_1) - Roadmap

## Mission

Deliver a stable tactical RPG vertical slice on top of the shared engine while keeping gameplay systems modular and testable.

## Current Vertical Slice Status

The core path is implemented in code (status 2026-12-07; what shipped and when
is in `CHANGELOG.md`):

- App boot and scene flow (`BootState` -> `MainMenuState` -> `IntroState` (New Game tutorial duel) -> `WorldMapState` -> `BattleState` -> `ResultState`)
- Deployment phase with roster selection and forced/critical unit handling
- Combat phase with turn queue, movement, attacks, skills, status effects,
  targeting, confirmation, and resolution
- Event hooks (`BattleEventSystem`) for dialogue/reward/spawn/end-battle actions
- Tactical UI stack (action, skill, system, inspect, confirm, unit panel, damage preview)
- Campaign economy, quests, town services, roster/skill progression, and
  campaign save/load including the world-map position
- One-time battle save/resume from the title screen, plus interactive
  post-battle and quest loot claiming
- Persisted graphics/audio settings and a game-side SDL mixer backend
- Battle rendering split into world logical pass and native UI/effects pass

These are implemented systems, not a claim that the full playthrough has been
recently verified. Manual gameplay and visual checks remain in
[`TODO`](TODO.md) and [`MANUAL_TESTS`](../qa/MANUAL_TESTS.md).

## Where the rest went

This file used to duplicate the module map, engineering rules, deferred list and doc
index. Those now have single homes:

- Module ownership / battle flow / render pipeline:
  [`ARCHITECTURE`](../architecture/ARCHITECTURE.md)
- Agent rules and documentation index: [`AGENTS.md`](../../AGENTS.md) and
  [`docs/README.md`](../README.md)
- Live work items and verification: [`TODO`](TODO.md),
  [`MILESTONES`](../archive/MILESTONES.md)
- What shipped, when: [`CHANGELOG`](CHANGELOG.md)

## Roadmap — Remaining Work (living plan)

The priorities below distinguish gaps in the playable loop from optional
design choices and content. User direction and unresolved implementation
conflicts are recorded in
[`DECISIONS`](../decisions/DECISIONS.md).

### Current core priorities

1. **Reliability and save fidelity** — complete the current manual regression
   checklist and validate campaign load, quest rewards, and victory/defeat
   end to end. Campaign saves include the world node. The title-screen battle
   resume flow consumes its save before restoring and prevents another save
   during that resumed battle; automated snapshot/consumption coverage passes.
   Manual play verification remains open.
2. **Readable turn economy** — the floating combat HUD shows a turn-order
   preview estimated at full move+action cost. Its readability remains
   unverified in-game. `TurnQueue` charges an action-only turn when an enemy
   attacks without moving and a wait when it does neither; preserve that rule
   from the answer to question 8.
3. **Enemy action scope** — current enemy AI plans basic attacks or waits, as
   required by question 6. Enemy skill planning remains deferred; generic skill
   resolution is not an approval to add it to AI.
4. **Battle consumables** — no battle-item action is implemented. The answer
   to question 7 defers consumable use for now and asks that future items reuse
   the shared action, targeting, and turn-cost model.
5. **Enough encounters and progression to validate the loop** — expand and
   balance enemy archetypes, maps, objectives, skills and rewards, and verify
   progression across a complete campaign path. Passive/reaction skills and
   promotions remain design-dependent rather than prerequisites by default.

### Category A — Campaign loop & economy

- **Gold / currency** — **(M1 — shipped 2026-09-12)** campaign purse in
  `PartyContext` (starting kit `kStartingGold`, victory rewards, save v2,
  shown in the Party window + victory overlay). Shop selling and quest rewards
  are also implemented.
- **Item drops** — **(M1 — shipped 2026-09-12)** per-battle drop tables via
  `BattleRewards.items` (gear keys resolved by `GearCatalog::findByKey`).
  Battle and quest rewards now remain queued until each item is claimed,
  replaced for an unequipped item, or discarded in the world-map loot window.
  More drop item variety can come with new catalog content.
- **Battle reward summary screen** — **(M1 — shipped 2026-09-12)** victory
  overlay now lists gold / XP / level-ups / drops.
- **Shop** — **(M3 — shipped 2026-09-13)** buy + sell flow in the new
  `ShopWindow` (`ShopStock` stock table by gear key; buy = `goldValue * 2`,
  sell = `goldValue`; per-line confirm; live purse; refresh after each
  transaction).
- **Tavern / town hub** — **(M3 — shipped 2026-09-13)** a `NodeType::Town`
  ("Riverwatch") on the world map offering: quest pickup (`offeredAtTavern`
  quests via the quest board), recruit candidates (`TavernData` +
  `RosterSystem::recruit`, party capped at 6), and NPC lore/banter dialogue
  (`TavernData` + `lore.json`).
- **Quest system** — **(M2 — shipped 2026-09-13)** main quests + side quests:
  `QuestCatalog` (id, title, brief, objective), quest journal UI, active/complete
  quest state, and completion hooks via `BattleEventSystem` (`OnVictory`,
  `OnDefeat`, `OnUnitDeath`). Gated world-map progression (main quest unlocks
  regions).
- **Story & narrative dialogue** — scripted pre-battle / mid-battle /
  post-battle beats on top of the existing `DialogueController` +
  `BattleEventSystem` scaffolding (currently used by trigger-driven lines).
- **Save fidelity** — **(M1 gold portion — shipped 2026-09-12; format v2)** and
  **(M2 quest portion — shipped 2026-09-13; format v3)**: gold, roster
  equipment, inventory, EXP persist; the campaign save now also persists quest
  state (`questLog`) and world-map position. Battle save/resume is wired into
  the title-screen load flow and is one-time-use; manual interruption and
  resume verification remains open. Future meta-systems will need their own
  persistence.

### Category B — Progression & combat depth

- **Unit ability progression** — per-level skill unlocks / ability points,
  growth preview, level-up notification + spending UI; promotions later.
  `SkillProgression` now carries the real active-skill catalog + class recipes
  and `RosterUnit` owns points/skills (M4). **(M5 slice 3 shipped
  2026-09-16): skill power scaling** — damage/heal skills grow by
  `powerPerLevel` per learned level (`makeHitContext` reads the skill's
  progression level; enemies without progression fight at authored power),
  and the real active skills now level to 3 (costs 1/1/2 pts). Remaining:
  passive/reaction combat effects and the promotion class tree. The victory
  screen lists level-ups. ([`UNIT_PROGRESSION`](../design/UNIT_PROGRESSION.md)
  is a proposal, not current direction.)
- **Status effect pipeline** — **(M5 slice 1 shipped 2026-09-15)**
  `StatusType`/`ActiveStatus`/`StatusEffectApply` model, `Unit` apply/tick
  (DoT stacking, turn locks, sleep-breaks-on-damage), skill JSON `statuses`
  riders applied on landed/supportive casts, turn-start ticks + skips, turn
  banner + unit-detail status display. **(slice 2 shipped 2026-09-16)**
  buffs & debuffs as statuses: `Barrier`/`AttackUp` (+25% base stat) and
  `ArmorDown`/`AttackDown` (−10% total stat) folded into `tempMod()`;
  skills `valor`/`weaken` migrated, new `barrier`/`sunder`. Remaining (later
  M5 slices): more content statuses, cursed terrain.
- **Battle variety** — **(terrain part shipped 2026-09-15)** `TileClass`
  `GrassAtk`/`GrassMag`/`GrassEva` flags are now consumed by combat
  (`CombatSystem::applyTileBonuses`) and actually placed on the 1v1 test map.
  **(M5 slice 4 shipped 2026-09-16): boss battle + scripted waves** — new
  `boss_arena` map, Bandit Chief boss + Raider reinforcements, `KillBoss`
  victory rule, turn-gated one-shot wave events (`BattleEvent.minTurn`/`once`),
  `EnemyDefinition.level` honoured via `UnitSpawn.level`. Remaining: more
  maps and balance pass. Enemy-skill code exists but conflicts with question 6;
  see the current core priorities above.
- **Skill meta** — passive/reaction effects and multi-cast chains remain design
  choices; active skill equip/learning and some status riders already exist.

### Category C — Presentation & platform

- **Sprites** — replace placeholder circles with real unit art (idle/walk/
  attack/damage frames, facing-aware) + map props + portraits.
- **Animation / VFX** — real action & skill animation pipeline beyond the
  current `CombatAnimationSystem` rings/diamonds; hit-stop, screen shake,
  projected damage numbers.
- **Audio** — the game-side `AudioManager` uses SDL mixer and supports cached
  music/effects and volume settings. Sound assets and gameplay/UI cue wiring
  remain; an engine-side backend is not required by the current implementation.
- **UI polish & onboarding** — portraits, transitions, save prompts, and a
  short controls tutorial for the battle flow (battle controls tutorial
  shipped 2026-09-24; shown once per new game at first combat start).
- **Gamepad support** — engine `GamepadCode` is a stub; optional later.

### Recommended first milestones (dependency-ordered)

1. **M1 — Rewards + economy + save fidelity** — **shipped 2026-09-12**: gold,
   drops, battle reward summary, and save/load for these systems. Unlocks
   everything money-related and makes the campaign persist.
2. **M2 — Quest spine (main + side)** — **shipped 2026-09-13**: catalog +
   journal + quest-gated nodes + completion hooks.
3. **M3 — Town hub** — **shipped 2026-09-13**: shop (buy/sell), tavern
   (recruit + quests + lore), town nodes on the world map.
4. **M4 — Progression** — **shipped 2026-09-14**: +1 skill point/level-up,
   `SkillProgressionWindow` Learn/Equip panel, real active-skill unlocks,
   battle import of learned/equipped skills, save format v4.
5. **M5 — Combat depth** — **(slices 1–4 shipped)**: status effects pipeline
   (poison/burn/stun/sleep DoT + turn locks + skill riders, slice 1),
   buffs/debuffs as statuses (slice 2), skill power scaling per level
   (slice 3), boss battle + scripted waves + enemy leveling (slice 4).
   Remaining work: more content and balance. Enemy skills remain deferred by
   the current decision; enemy AI uses basic attacks only.
6. **M6 — Presentation/platform**: sprites, VFX, audio, onboarding polish.

Presentation work can proceed alongside the core priorities above.
