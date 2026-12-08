# UI Design Options — Deployment & Battle

Three directions for the framed battle UI (left rail, play field, right rail).
Each covers **deployment** and **battle**. Vocabulary: **card** = full unit info,
**banner** = compact row (sprite left, name right).

## Where we are today

| Phase | Left rail | Right rail |
|-------|-----------|------------|
| Deployment | 3-slot roster carousel (card + 2 banners) | Title, objectives, enemy banners (hover → card) |
| Battle, free cursor | Actor card | Turn queue |
| Battle, menu open | Actor card | Action/Skills menu |
| Battle, targeting | Actor card | Target card |

Pain points: the right rail changes role constantly (queue / menu / target /
enemies), and the left/right rails can look unequal in weight.

---

## Option A — "Mirrored Rails" (symmetry, refined current design)

Left = **your side**, right = **their side**, always. Same structure on both
sides so the eye never has to relearn the layout.

**Deployment**
- Left: roster carousel (selected card centred, neighbours as banners, ▲/▼ hints, `Q/E` hint in the footer).
- Right: enemy banners, same row height as the roster banners; hover expands to a card in the same slot as the roster's selected card.
- Briefing (title + objectives) moves to a thin strip at the top of the play field instead of the rail, so both rails share identical headers/footers.

**Battle**
- Left: actor card (top) + action menu (below it, same rail).
- Right: target card when targeting, otherwise the turn queue.
- The menu always stays under the actor, so "who + what they can do" is one column.

**Pros:** strongest symmetry, very predictable; small change from today.
**Cons:** left rail gets tall (card + menu); long skill lists need scrolling in a short space.

---

## Option B — "Context Rail" (one smart rail, one quiet rail)

The left rail is the **anchor** and rarely changes; the right rail is the
**context** that swaps by state, with a consistent header slot.

**Deployment**
- Left: roster carousel.
- Right: header "Deployment" + objectives; below, enemy banners. Hovering an enemy swaps the whole lower area to that enemy's card (not just one row), so there is no layout jumping.

**Battle**
- Left: actor card only. Stable, never overlapped.
- Right (header slot always reserved, so 1v1 targets align):
  - Free cursor / enemy turn → turn queue (current unit on top, glowing yellow; repeats of the active unit tinted yellow).
  - Menu open → action/skills menu with the skill description pinned at the bottom.
  - Targeting → target card.

**Pros:** closest to what is already built; the left rail is calm; menus get a whole rail of height.
**Cons:** right rail does the most work; queue is hidden while choosing actions.

---

## Option C — "Minimal HUD" (rails only when needed)

Maximise the battlefield; rails shrink to slim strips and expand on demand.

**Deployment**
- Left: slim strip of roster portraits (all units, selected one enlarged); the card for the selected unit pops out over the play-field edge.
- Right: slim strip of enemy portraits; hovered enemy pops out as a card.
- Objectives shown once as a centred overlay when deployment starts, then collapse to a small "Objectives" chip.

**Battle**
- Left: compact actor strip (portrait, HP/MP bars); full card on demand (e.g. hold a key).
- Right: turn queue as a thin vertical strip of portraits (current on top).
- Action menu floats next to the active unit on the field (as a radial or small list), target card appears beside the target.

**Pros:** biggest battlefield; modern, cinematic feel; no camera pressure from wide rails.
**Cons:** floating elements can cover tiles and need collision/placement logic; largest rework; weakest at showing full unit info.

---

## Comparison

| | A Mirrored | B Context Rail | C Minimal HUD |
|---|---|---|---|
| Effort | Low–medium | Low (mostly done) | High |
| Symmetry | Best | Medium | n/a |
| Battlefield space | Medium | Medium | Best |
| Menu room | Tight | Best | Medium (floating) |
| Risk | Low | Low | High |

## Recommendation

**Option B**, with one borrowing from A: reserve identical header/footer bands
on both rails (already done for deployment) and use the same banner row height
for roster and enemies. It keeps the current work, gives menus full rail
height, and fixes the "right rail overloaded" feeling by making the header slot
and card positions constant. Revisit C only if more battlefield space is needed.

## Open questions

- Should the turn queue stay visible while choosing an action (A) or yield to the menu (B)?
- Is the briefing better in the rail (B) or as a field strip (A)?
- Do we want a keyboard key to peek the full card of any unit in battle?
