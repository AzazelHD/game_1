# Questions for the next session

These are decisions, not instructions to implement anything yet. References
distinguish the existing game from older design pitches. Recommendations are
proposals, not decisions you have already made.

## 1. Unit skills and identity

1. **Shared skill pool or class restrictions?** The current
   [`SkillProgression`](game/src/battle/unit/SkillProgression.cpp) restricts
   skills by base class. [`UNIT_PROGRESSION.md`](docs/design/UNIT_PROGRESSION.md)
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
   trees in [`RACES.md`](docs/design/RACES.md)? Which concrete passive and
   reaction effects should be implemented first?

## 2. Battle rules

6. **Enemy skills:** Should enemies use the same skills, targeting restrictions,
   MP costs and turn costs as players? Should they be allowed to heal allies,
   use area/global effects that also hit allies, and cast when no attack is
   available? Recommendation: reuse player rules and begin with deterministic,
   explainable scoring, not separate enemy-only damage rules.
7. **Battle consumables:** Should the battle menu include items? If yes, which
   initial items exist, who can use them, what range and target rules apply,
   and does use consume the major action? Do used items remain consumed after
   defeat or retry?
8. **Enemy waiting:** An enemy that does not change tile currently exhausts
   movement and can pay a movement-weight turn cost. Should staying still
   count as waiting instead? This is a balance decision; the previous request
   was to check the maths without changing the rule.
9. **Battle saves:** Is saving and resuming mid-battle required for the
   intended slice? If yes, may the player save only at stable player-turn
   boundaries, or must saves include animations, dialogue and pending actions?
   Recommendation: stable boundaries only for the first version.

## 3. Campaign and presentation

10. **Full inventory:** When a purchase or quest/battle reward cannot fit, should
    the game reject the transaction, send overflow to storage, or defer the
    reward? How should the player be notified? Recommendation: reject a
    purchase without charging; preserve rewards until they can be claimed.
11. **Content scope:** What is the smallest complete campaign path you want
    to ship first: number of battles, required side quests, and expected
    party/skill progression? This determines what can be balanced and tested
    as a finished slice.
12. **Art and sound:** Which should be the first production-quality assets:
    unit sprites, room backgrounds/portraits, combat effects, music, or UI
    sounds? Should visual polish be gated behind a complete playable loop?
13. **Camera feedback:** After running [`TEST.md`](TEST.md), does the opening
    still blink? For skill playback, which specific skills should force
    full two-axis focus, and which should retain stable/dead-zone framing?
14. **Confirm dialog defaults:** Confirmation dialogs currently select Cancel
    initially, although an old code comment suggests Confirm was intended.
    Should the safe default remain Cancel for purchases, recruitment and
    quests, or should some dialogs default to Confirm?
