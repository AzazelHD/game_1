# Battle HUD v2 — "one card, one carousel, one corner"

Design direction for the framed deployment / battle HUD. Companion:
`UI_MOCKUP_V2.html` at the repo root (open it in a browser).

Status: implemented (Option D), revised after play-testing: the menu is a
compact **corner popup**, not a full-width bottom dock. Phases 1–3 shipped;
the permanent status strip and the card crossfade from phase 4 are still
deferred. **Combat HUD revision:** the battle map now covers the whole window
and the HUD floats over it (see the revision note below); deployment keeps the
framed rails.

> **Revision (current).** The first code pass docked the action/skill menu in a
> full-width band at the bottom of the play field. That read as a second HUD
> band and wasted field space. The shipped layout is instead a small popup
> anchored to the play field's **bottom-right corner**; in the original rail
> design the right rail kept the turn queue at all times. The deployment left
> rail is the finite **±2 carousel**: the full-index pass pinned the card to the
> top and was rejected in play. The analysis and the A/B/C/D comparison below
> are kept as the decision record; sections 3–6 describe the original framed
> shape, which combat no longer uses (see the full-window revision).

> **Revision (full-window combat).** Combat now uses
> `BattleLayoutMode::Fullscreen`: no side rails, the map viewport is the whole
> window, and the HUD floats in design space. Bottom-left is a compact actor
> card; bottom-right is a context surface that is either the action/skill menu
> or the target panel, never both. While choosing a target (`AttackTarget`),
> the panel shows the living unit under the battle cursor and its current HP.
> After Enter locks a target (`AttackConfirm`), it lists every unit in the AoE,
> follows `Q/E` focus, and shows the focused target's prediction. An
> invalid/no-target cast keeps the existing red error flash. During a
> walk/attack/skill (`BattleState::isActionPlaying()`) all HUD, cursor, tile
> highlights and the damage preview are hidden; world VFX and floating damage
> numbers remain. The floating HUD now includes a turn-order preview; its
> readability and placement still need manual verification. The deployment
> right rail is now a large
> selected-unit art placeholder; enemy hover/list/briefing is deferred.
> The rail-based combat diagrams in sections 3–4 are retained as historical
> decision material.

---

## TL;DR

1. **Don't let the rail re-flow unpredictably.** What feels wrong is a row
   disappearing or changing height under the cursor. Freeze the slot heights,
   keep the selected card in the centre slot, and let the ±2 window stop at the
   ends instead of sliding the card around.
2. **The layout fix is to take the action/skill menu out of the
   rail.** The docked menu is ~187 px wide, leaving ~131 px for the label. Every
   `Name (MP:n)` gets ellipsised and the MP cost is the first thing the ellipsis
   eats. The popup gives the label column its own width, with the cost in a
   separate right-aligned column.
3. **One job per surface:** in **deployment**, left rail = *my party*, right
   rail = *the selected-unit showcase*. In **combat** there are no rails: the
   bottom-left card = *me*, bottom-right = *my options or the locked target*.
   The bottom-right corner never shows the menu and target panel at once.
4. **Deployment is a finite carousel on the roster rail**: the selected unit's
   card sits in the centre slot, with up to two previous and two next units as
   compact rows. The window stops at the ends (empty slots, no wrap); the right
   rail is art-only for now.

---

## 1. Why the menu text dies (measured)

At the 1280×720 design canvas:

- Rail width = `clamp(16.5% of window, 180, 320)` → **211 px** at 16:9, and it
  stays ~211 design px at every 16:9 resolution because the canvas scales with
  the window (`renderer/BattleLayout.cpp:30`).
- The menu docks into that rail (`BattleMenuController.cpp:38`) and then:
  - `menuW = dock.w − 2·pad` = 211 − 24 = **187 px**
    (`ui/windows/ButtonMenuWindow.cpp:313`)
  - label column = `menuW − 2·pad − 2·(marker + gap)` ≈ **131 px**
    (`ButtonMenuWindow.cpp:314`, `:371`)
- Skill rows are built as `name + " (MP:" + cost + ")"`
  (`battle/controllers/BattleMenuController.cpp:223`).

131 px fits roughly 13–15 characters of body text. `Fireball (MP:8)` is already
14, and anything longer is ellipsised **including the cost**. The marker gutter
is reserved on both sides even for left-aligned text, which makes it worse.

This is not a tuning problem. A full info card and a full-width menu cannot
share a 211 px column; Option A (card + menu stacked in the left rail) keeps the
same width and keeps the bug. Only moving the menu to a wider surface fixes it.

---

## 2. Why hiding one banner feels weird — and the rule that fixes it

The eye tracks **slots**, not content. The moment a rail's row count or row
height depends on the selection, every change reads as flicker or as a layout
bug, even when it is logically correct. That is why "hide the banner that isn't
used" feels off: you are asking the layout to re-flow on every cursor step.

Three stable alternatives, in order of preference:

| Instead of | Do | Why it reads as intentional |
|---|---|---|
| Hiding one row | **Fixed slot heights; the selected card keeps the centre slot**; the ±2 window stops at the ends | Stepping swaps only the neighbour rows; the card stays put |
| Fading one optional line | **Collapse a whole group** behind a header with a count (`OBJECTIVES · 2`) | The change is explained by the header |
| Removing a list when a menu opens | **Put the menu on a different surface** (corner popup) | The rail keeps its identity |

The deployment carousel below is the first rule. The corner popup is the third.

---

## 3. The layout

### Deployment — roster carousel + enemy index

```
┌───────────────────┬──────────────────────────┬───────────────────┐
│ PARTY ROSTER 3/5  │                          │ DEPLOYMENT    3/3 │
│  Soldier    Lv 5  │                          │ ┌───────────────┐ │
│  Elf Archer Lv 6  │                          │ │  Captain Lv 9 │ │
│ ┌───────────────┐ │        play field        │ │  HP ▓▓▓▓▓ 90  │ │
│ │    Aria Lv 7  │ │                          │ │  MP ▓▓░░░ 16  │ │
│ │  HP ▓▓▓▓▓ 48  │ │                          │ └───────────────┘ │
│ │  MP ▓▓░░░ 22  │ │                          │  Archer     Lv 6  │
│ │  XP ▓░░░░ 35% │ │                          │  Bandit     Lv 5  │
│ └───────────────┘ │                          │  Captain    Lv 9  │
│  Elin Duelist Lv 6│                          │                   │
│  Super Unit Lv 20 │                          │ WIN  Defeat all   │
│ Q E cycle · Enter │                          │ LOSE Aria falls   │
└───────────────────┴──────────────────────────┴───────────────────┘
   finite carousel (±2)                       focused card + index
```

- **Left rail is a finite carousel.** The selected unit's card always occupies
  the centre slot, with up to two previous and two next units as compact rows.
  The window stops at the first/last unit (empty slots, no wrap), so the card
  stays put while Q/E swaps the neighbours.
- Placed units stay in the carousel, greyed with a check (`placed` already
  exists on `RosterCarouselEntry`).
- **Right rail is the enemy side**: the focused enemy's card above the full
  speed-sorted list; the focus persists when the cursor leaves the enemy.
- The briefing sits in the right rail's **footer** (WIN / LOSE), so the eye
  always finds it at the bottom.
- Card sprite shrinks a step when the window is tight (`fittedSpriteArea`
  already does this); the neighbours drop from ±2 to ±1/0 only if the body
  cannot fit them.

The earlier full-index version was tried and rejected in play: it pinned the
card to the top and made the roster feel like a database. The carousel keeps
the selected unit in context and makes Q/E feel like moving through a party.

### Battle — me | the world | my options

**Free cursor**

```
┌───────────────────┬──────────────────────────┬───────────────────┐
│ ARIA              │                          │ TURN ORDER        │
│ ┌───────────────┐ │                          │ ▸ Aria       now  │
│ │    Aria Lv 7  │ │        play field        │   Bandit          │
│ │  HP ▓▓▓▓▓     │ │                          │   Dorn            │
│ │  MP ▓▓▓░░     │ │                          │   Aria            │
│ └───────────────┘ │                          │   Archer          │
│ MOVE 3 · ACTION 1 │                          │                   │
│ Arrows move       │  ┌────────────────────┐  │                   │
│ Enter menu        │  │ Choose an action…  │  │                   │
└───────────────────┴──┴────────────────────┴──┴───────────────────┘
                          status strip
```

**Menu open — corner popup (play field's bottom-right corner)**

```
┌───────────────────┬──────────────────────────┬───────────────────┐
│ ARIA              │      play field          │ TURN ORDER        │
│ ┌───────────────┐ │                          │ ▸ Aria       now  │
│ │    Aria Lv 7  │ │                          │   Bandit          │
│ │  HP ▓▓▓▓▓     │ │                          │   Dorn            │
│ └───────────────┘ │                          │   Aria            │
│ MOVE 3 · ACTION 1 │                          │   Archer          │
│                   │                          │                   │
│                   │             ┌───────────┐│                   │
│                   │             │Slash   3MP││                   │
│                   │             │▸Fireball 8││                   │
│                   │             │Meteor 30MP││                   │
│                   │             │Heal    5MP││                   │
│                   │             │Tab info   ││                   │
└───────────────────┴─────────────┴───────────┴┴───────────────────┘
```

- The menu is a **compact popup anchored to the play field's bottom-right
  corner**, not a rail and not a full-width band. It grows leftward/upward with
  its content (~220–360 design px wide), label left, cost right. No ellipsis,
  no `(MP:n)` suffix.
- There is **no detail column**. Tab toggles the highlighted skill's
  description in the top battle text, and it clears when the menu closes. Action
  rows have no descriptions.
- The popup is **modal and transient** — the field is untouched when it is
  closed, so there is no permanent battlefield loss and no camera change.
- **The right rail is never covered and never changes job.** It keeps the turn
  queue while you choose, and becomes the target card only while aiming.
- A **permanent 28 px status strip** at the field's bottom edge was part of the
  original sketch, but it is not implemented yet; hints live in the popup footer
  (skills) and the wandering `topBattleText` line.

**Targeting**

```
┌───────────────────┬──────────────────────────┬───────────────────┐
│ ARIA · FIREBALL   │                          │ TARGET            │
│ ┌───────────────┐ │      play field          │ ┌───────────────┐ │
│ │    Aria Lv 7  │ │     [target tile]        │ │  Bandit Lv 5  │ │
│ │  HP ▓▓▓▓▓     │ │                          │ │  HP ▓▓░░░ 27  │ │
│ └───────────────┘ │                          │ │  HIT 85%  -18 │ │
│ Range 4 · Fire    │                          │ └───────────────┘ │
│ Arrows aim        │  ┌────────────────────┐  │                   │
│ Enter confirm     │  │ Fireball · Bandit  │  │                   │
└───────────────────┴──┴────────────────────┴──┴───────────────────┘
```

- Left = me + the chosen skill; right = the target + prediction. A true
  two-sided "duel" read instead of the right rail changing personality.
- The queue yields to the target card *during targeting only*. That is a
  deliberate mode, and the header/positions stay put, so it reads as a state,
  not as a glitch.

---

## 4. Before / after

| State | Today | v2 |
|---|---|---|
| Deployment left | 3-slot carousel (2 of 5 units hidden) | finite ±2 carousel; selected card in the centre slot |
| Deployment right | briefing + enemy banners, hover expands one | card + full enemy index; briefing in the footer |
| Battle free cursor | left card + right queue | same (status strip still deferred) |
| Battle menu | right rail becomes menu; queue disappears | compact corner popup; queue stays |
| Battle targeting | left card + right target card | left actor+skill, right target+prediction |
| Long skill name | ellipsised with its MP cost | full name + cost column, never truncated |

---

## 5. Why not A / B / C

| | A Mirrored | B Context Rail | C Minimal HUD | **D Anchor + Dock** |
|---|---|---|---|---|
| Fixes menu truncation | no (same 187 px) | no (same 187 px) | yes | **yes** |
| Queue visible while choosing | no (same rail) | no | yes | **yes** |
| Layout stability | medium | medium | n/a | **high** |
| Field space | medium | medium | best | medium |
| Effort | low–med | low | high | **medium** |
| Risk | low | low | high | medium |

A and B keep the menu in the one place that is provably too narrow. C fixes it
but buys the width with floating-panel placement logic over the field. D gets
the width from a surface that is already modal, so nothing permanent is lost.
The shipped D uses a **corner popup** rather than a bottom band: same width
budget, no second HUD band, and the rail stays the turn queue.

---

## 6. Implementation plan (phased)

**Phase 1 — stop the bleeding (shipped).**
- Added `std::string cost` to `ButtonMenuWindow::Item`; the popup renders
  label left, cost right, instead of `Name (MP:n)`.
- `BattleMenuController` builds the cost metadata; skill labels are just the
  skill name.
- Result: skill names and MP costs have their own columns and are no longer
  eaten by the ellipsis.

**Phase 2 — corner popup (shipped).**
- Added `ButtonMenuConfig::cornerPopup`;
  `BattleState::playFieldInUiSpace()` returns the design-space play rect.
- `ButtonMenuWindow::DockStyle::Corner` sizes the panel to its longest label
  and cost, clamps it to `Rails::kActionMenuMinWidth`–`kActionMenuMaxWidth`,
  caps its height, and anchors it to the play field's bottom-right corner. The
  list scrolls when long.
- Rows are label left, cost right; there is no detail column. The skill menu
  adds a `Tab: info    Esc: back` footer; Tab keeps the description in
  `topBattleText` and it clears on close/cancel.
- The right rail is untouched: the turn queue renders while the menu is open.
- Renders through the existing native UI pass; no world-pass or camera changes.

**Phase 3 — deployment carousel + enemy index (shipped).**
- `UnitPanelWindow::renderRoster`: finite ±2 carousel; the selected card keeps
  the centre slot, so stepping swaps the neighbours without moving it. Reuses
  `kIndexRowHeight`, `kIndexRowGap`, `kIndexSpriteRatio`.
- `renderDeploymentRail`: focused-enemy card + speed-sorted index; the focus
  persists between frames and the briefing moves to the footer.
- `setRoster(entries, selectedIndex)` is unchanged — the data already carries
  everything (name, level, HP/MP/XP, `placed`); no `RosterSystem` changes.
- `DeploymentSystem::cycleSelection` stays finite (stops at the ends).

**Phase 4 — polish (partial).**
- Shipped: the highlighted row uses `UITheme::SelectedBG` + gold accent; placed
  rows use the neutral accent with a check.
- Deferred: the 120 ms card crossfade and the permanent status strip.

Save-file impact: none (presentation only). No new gameplay state.

---

## 7. Open questions for the next pass

- Popup width at very long skill names: cap at ~360 px and ellipsise, or let it
  grow to the rail? (Shipped: cap + ellipsis fallback; the min width already
  fits ordinary names.)
- Should the carousel neighbours show HP bars, or just name + level + placed
  state? (Rows get noisy fast; name + level + check is what shipped.)
- Do we want the enemy index sorted by speed (as today) or by threat/position?
  (Today's speed sort matches the turn queue — keep it.)
