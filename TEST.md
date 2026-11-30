# Tests needing feedback

Mark each successful check with `[x]`. If something fails, leave it unchecked
and describe what happened when you send feedback.

## Battle opening

- [ ] Deploy a unit far from the unit that will act first, then start battle.
      The camera starts from the last deployment view without jumping or flashing.
- [ ] The opening has a short pause, a "Battle!" banner during the camera pan,
      and another short pause after the pan. Controls do not affect the battle
      until the opening finishes.
- [ ] When the first turn begins, the camera stays at the position reached by
      the opening pan, without a blink or sudden correction.
- [ ] Repeat on a small map and near a map edge; the map stays properly framed
      and the opening does not jump.
- [ ] Resize the window during the opening pan; the camera settles correctly on
      the first unit in the new viewport without a jump at the first turn.

## Battle unit inspection

- [ ] Inspect an injured unit that has spent MP: its current HP and MP match
      the battle display, rather than appearing full.
- [ ] Inspect a unit with equipment and an active status or temporary stat
      effect: its equipment, status and stats reflect its current battle state.
- [ ] Inspect an enemy as well as an ally; their displayed stats do not receive
      race or gender bonuses twice.
