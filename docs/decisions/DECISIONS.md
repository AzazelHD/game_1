# Questions for the next session

These are decisions, not instructions to implement anything yet. References
distinguish the existing game from older design pitches. Recommendations are
proposals, not decisions you have already made.

## Current implementation alignment (reviewed 2026-12-07)

These are code-status notes, not changes to the answers below. When code and an
answer differ, do not treat the implementation as approval to change the
recorded intent.

- **Question 6 — enemy skills:** `EnemyAI` currently plans basic attacks or
  waits; it does not plan or execute authored skills. Generic skill resolution
  remains available for shared combat behavior and future extension. This
  matches the current answer; [EnemyAI.cpp](../../game/src/ai/EnemyAI.cpp).
- **Question 8 — movement cost:** `TurnQueue` derives turn cost from whether a
  unit actually moved and acted, including action-only and wait costs. This
  matches the requested cost rule;
  [TurnQueue.cpp](../../game/src/battle/combat/TurnQueue.cpp).
- **Question 9 — battle resume:** the title screen lists battle saves, consumes
  one before restoration, and restores the snapshot into a resumed battle.
  Saving is limited to stable player-control states, exits to the title screen,
  and resumed battles cannot be saved again. Automated save/restore and
  one-time-consumption checks pass; manual play verification remains open.
  [SaveManager.h](../../game/src/data/SaveManager.h),
  [BattleState.cpp](../../game/src/scenes/BattleState.cpp).
- **Question 10 — reward claiming:** battle and quest item rewards remain
  queued until the player claims, replaces an unequipped item, or discards each
  offer through the world-map loot window. Full-inventory shop purchases remain
  atomic and explain the capacity failure. Automated domain and battle tests
  pass; manual UI verification remains open.
  [PartyContext.cpp](../../game/src/systems/PartyContext.cpp),
  [LootClaimWindow.cpp](../../game/src/ui/windows/LootClaimWindow.cpp).
- **Question 13 — camera:** the current camera uses the dead zone for cursor
  navigation and manual tile selection, with direct target/focus paths for
  confirmation, movement and scripted beats. Regression tests cover the mode
  split; manual visual verification remains open;
  [BattleCameraController.cpp](../../game/src/battle/systems/BattleCameraController.cpp).
- **Question 14 — confirmation defaults:** each confirmation now specifies its
  initial choice. Save deletion, purchases, recruitment and quest acceptance
  default to Cancel; starting battle and saving settings default to Confirm.
  Combat actions already confirmed by target selection do not add another
  dialog; [ConfirmWindow.cpp](../../game/src/ui/windows/ConfirmWindow.cpp).

## 1. Unit skills and identity

1. **Shared skill pool or class restrictions?** The current
   [`SkillProgression`](../../game/src/battle/unit/SkillProgression.cpp) restricts
   skills by base class. [`UNIT_PROGRESSION.md`](../design/UNIT_PROGRESSION.md)
   says every unit can learn from the same pool and there is no class/job
   system. Should we migrate existing units to a shared pool, or retain
   classes? Recommendation: shared pool if the design document still
   represents your intent; preserve every already learned skill on migration.
2. **Skill levels and costs:** Current active skills have up to three levels
   and costs `1, 1, 2`; the design describes five levels and costs
   `1, 1, 2, 2, 3`. Should all applicable active skills use five levels?
   Which improvements besides power should levels 4 and 5 provide? Should
   existing level-3 skills keep their levels and points spent unchanged?
3. **Starting abilities:** Should each unit retain its template abilities
   independently of learned/equipped skills, or should the equipped list be
   the complete set of usable active skills? What should an empty equipped
   list mean?
4. **Aptitudes and nature:** Should recruits roll permanent stat aptitudes and
   a nature, as proposed in the design? If yes, should those values be shown
   before recruitment, and what ranges and growth effects are acceptable?
   Recommendation: generate once, display before purchase, and save the exact
   results rather than rerolling on load.
5. **Promotion, passives and reactions:** Are these in scope for the next
   playable milestone, or still deferred? If promotion is wanted, should it
   be classless as in `UNIT_PROGRESSION.md`, rather than the older class
   trees in [`RACES.md`](../design/RACES.md)? Which concrete passive and
   reaction effects should be implemented first?

Answer 1–5:

I'm still deciding the final unit progression and identity systems. Do not make any design changes or migrations yet.

For now:

- Keep the existing skill progression and class restrictions.
- Do not migrate units to a shared skill pool.
- Do not change skill levels, costs, or progression.
- Do not change how starting abilities and equipped skills work.
- Do not introduce aptitude rolls, natures, promotions, passives, or reactions.

The existing design documents represent proposals, not finalized decisions.

Keep the current implementation stable and avoid building additional systems around assumptions that might change later.

## 2. Battle rules

6. **Enemy skills:** Should enemies use the same skills, targeting restrictions,
   MP costs and turn costs as players? Should they be allowed to heal allies,
   use area/global effects that also hit allies, and cast when no attack is
   available? Recommendation: reuse player rules and begin with deterministic,
   explainable scoring, not separate enemy-only damage rules.

Answer 6:

Enemies should eventually follow the same fundamental combat rules as player units.

However, for the current implementation, keep enemy behavior simple:

- Enemies can only perform basic attacks.
- They should respect the same movement, range, targeting and turn-cost rules as players.
- Do not implement enemy-specific damage or combat exceptions.
- Do not implement enemy skill usage yet.

In the future, enemies should be able to use the same skills as players, including healing, buffs, debuffs and area-of-effect abilities. For example, an enemy could use an area skill that damages player units while healing enemy units.

Keep the architecture extensible for this future behavior, but do not implement it now.

7. **Battle consumables:** Should the battle menu include items? If yes, which
   initial items exist, who can use them, what range and target rules apply,
   and does use consume the major action? Do used items remain consumed after
   defeat or retry?

Answer 7:

Do not implement battle consumables yet. Available items and consumables will depend on the individual quest or battle.

However, keep future item usage in mind when designing the combat action system.

Eventually, both player units and enemies should have access to an "Items" action or skill that allows them to use consumables, such as healing potions.

Item usage should follow the same general action, targeting and turn-cost rules as other skills.

Do not introduce a separate, incompatible combat system for consumables.

8. **Enemy waiting:** An enemy that does not change tile currently exhausts
   movement and can pay a movement-weight turn cost. Should staying still
   count as waiting instead? This is a balance decision; the previous request
   was to check the maths without changing the rule.

Answer 8:

An enemy should be able to attack without moving. If it attacks from its current position, its turn cost should only be the cost of the attack or skill, not movement.

Moving should only consume movement-related turn cost when the enemy actually changes tiles.

If an enemy cannot perform a useful action, it should be allowed to wait/end its turn without paying a movement cost.

Do not force enemies to move simply to avoid wasting their turn. Their AI should prioritize sensible positioning and attacking over unnecessary movement.

For now, keep enemy behavior simple and focus on basic attacks.

9. **Battle saves:** Is saving and resuming mid-battle required for the
   intended slice? If yes, may the player save only at stable player-turn
   boundaries, or must saves include animations, dialogue and pending actions?
   Recommendation: stable boundaries only for the first version.

Answer 9:

I want to allow saving in the middle of a battle, but with a strict one-time-use restriction to prevent save-scumming and repeated RNG manipulation.

The intended behavior is:

1. The player can save during an ongoing battle.
2. Saving immediately exits the battle and returns the player to the title screen.
3. The battle save preserves the complete battle state, allowing the player to resume exactly where they left off.
4. When the player loads that battle save, it becomes permanently consumed and is deleted.
5. The player cannot load the same battle save again after successfully loading it.

The save must preserve everything necessary to resume the battle correctly, including unit positions, HP, MP, statuses, turn order, current turn, objectives, map state and RNG state.

Do not allow the player to save again during the resumed battle if that would allow repeated save/load cycles. The one-time restriction must be preserved across the entire battle session.

Use a safe and reliable mechanism to consume the save when loading, so crashes or interrupted loading cannot accidentally create reusable saves.

The purpose is to let players interrupt a battle and continue later, without allowing them to repeatedly reload unfavorable outcomes.

## 3. Campaign and presentation

10. **Full inventory:** When a purchase or quest/battle reward cannot fit, should
    the game reject the transaction, send overflow to storage, or defer the
    reward? How should the player be notified? Recommendation: reject a
    purchase without charging; preserve rewards until they can be claimed.

Answer 10:

For battle and quest rewards, use an interactive loot-claiming system.

After a battle, present the available loot to the player.

The player should be able to:

- Choose which loot items to claim.
- If the inventory is full, open the inventory and allow the player to select an existing item to discard in exchange for the new loot.
- Alternatively, discard the offered loot.
- If multiple loot items are available, repeat this process for each item until all loot has been claimed or the player chooses to discard the remaining loot.

Never automatically discard existing inventory items.

For shop purchases, use a simpler approach:

- If the player has sufficient inventory space, allow the purchase normally.
- If the inventory is full, reject the purchase and clearly explain that there is not enough space.
- Do not charge the player or remove any items.
- The player can make room in their inventory and try again.

Avoid introducing complicated inventory-management dialogs into shops.

11. **Content scope:** What is the smallest complete campaign path you want
    to ship first: number of battles, required side quests, and expected
    party/skill progression? This determines what can be balanced and tested
    as a finished slice.

Answer 11:

Keep the initial playable campaign scope small and straightforward.

Do not spend time designing a large campaign or extensive progression structure yet.

Prioritize a complete playable gameplay loop:

- Start a game.
- Access the campaign/world.
- Recruit or manage units where supported.
- Prepare the party.
- Enter a battle.
- Complete battle objectives.
- Receive rewards and loot.
- Return to the campaign and continue.

Use a small amount of content sufficient to test all these systems together.

Choose reasonable placeholder content and progression values. Keep the content easy to expand later.

Do not overengineer campaign progression or introduce unnecessary systems just to increase the amount of content.

12. **Art and sound:** Which should be the first production-quality assets:
    unit sprites, room backgrounds/portraits, combat effects, music, or UI
    sounds? Should visual polish be gated behind a complete playable loop?

Answer 12:

Defer production-quality art and sound for now.

Continue using the existing assets, placeholders and temporary effects.

Prioritize functional gameplay, engine stability, UI behavior and a complete playable loop.

Do not spend development time creating or replacing production-quality sprites, portraits, backgrounds, music or sound effects at this stage.

Keep asset loading and resource management flexible enough to replace placeholders with final assets later.

13. **Camera feedback:** After running [`MANUAL_TESTS.md`](../qa/MANUAL_TESTS.md), does the opening
    still blink? For skill playback, which specific skills should force
    full two-axis focus, and which should retain stable/dead-zone framing?

Answer 13:

I want to change the camera dead-zone behavior.

The dead zone should ONLY apply when the player is manually moving the cursor to inspect or select tiles.

Examples:

- Deploying units and choosing deployment tiles.
- Selecting movement destinations.
- Selecting attack targets or tiles.
- Selecting tiles for skill targeting.

When the camera is focused on a unit, target, or cinematic event, the dead zone must be ignored.

Examples:

- Following a unit while it moves.
- Focusing on a unit selected as a target.
- Playing skill animations and combat cinematics.
- Any scripted camera focus or movement.

In these situations, the camera should actively follow or center on the requested focus target instead of waiting for it to leave the dead zone.

Camera movement should remain smooth and avoid unnecessary snapping or visual blinking.

The important distinction is:

- Manual cursor control = use the dead zone.
- Programmatic camera focus = ignore the dead zone.

The camera should switch behavior according to the current interaction mode, not simply according to whether a unit is selected.

Keep the existing behavior that prevents camera movement when the map fits entirely inside the viewport, unless an explicit camera animation or focus operation requires otherwise.

14. **Confirm dialog defaults:** Confirmation dialogs currently select Cancel
    initially, although an old code comment suggests Confirm was intended.
    Should the safe default remain Cancel for purchases, recruitment and
    quests, or should some dialogs default to Confirm?

Answer 14:

Confirmation dialog defaults should depend on the type and consequences of the action.

Use Cancel as the default for actions involving:

- Spending currency, including purchases.
- Recruiting units.
- Discarding or destroying items.
- Permanent or irreversible decisions.
- Abandoning quests or other significant progress.
- Overwriting or deleting saves.

Use Confirm as the default for routine combat actions, such as:

- Executing a selected skill.
- Confirming an attack.
- Committing a selected combat action.

The goal is to prevent accidental permanent or costly decisions while keeping combat fast and responsive.

Also, do not introduce unnecessary confirmation dialogs for every action. If the player has already explicitly selected a target and pressed the confirmation button, that may be sufficient confirmation to execute the action.

Update the outdated code comments to reflect the actual intended behavior. Do not assume every dialog should default to Cancel or Confirm; make the default an explicit property of each dialog or action.
