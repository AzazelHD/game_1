# Rooms UI Redesign — Plan & Progress Tracker

Mark `[x]` only when implemented AND Debug/Release builds + tests verified. Everything must be ticked at the end.

## Problem
Town, tavern, shop, party and journal are popup windows stacked over the world map (all logic lives in
`game\src\scenes\WorldMapState.cpp`, ~1970 lines). Goal: each game state becomes its own full-screen
"room" scene with an art-ready layout (art area stays clear, compact menu in a bottom corner), plus big
centered windows for dense tasks (buy/sell with category tabs).

## Decisions
- Abstract `RoomScene` extends `Scene`, pushed on the StateMachine over `WorldMapState`, `pop()` to return.
  Owns `UIManager`, `RoomTheme`, `RoomBackdrop`, corner `ButtonMenuWindow` (`DockStyle::Corner`), fade, Back handling.
- Concrete rooms (`TownRoom`, `TavernRoom`, `ShopRoom`, `PartyRoom`, `JournalRoom`) take their logic out of `WorldMapState`.
- Placeholder art = gradient + room title; a future image replaces the gradient draw in `RoomBackdrop`.
- Themes for comparison: **Tavern = Dark Navy**, **Shop = Warm Fantasy**; Town/Party/Journal default Navy (one `ThemeId` switch).
- Shop buy/sell: category tabs (All, Helmet, Chest, Gloves, Swords, Bows, ...) cycled with Q/E.
- Save/Load deferred (stays in `WorldMapState`).
- Gameplay stays in game_1; no engine changes (engine has unrelated uncommitted Camera changes — leave alone).
- Compose existing primitives (`Insets`, `HorizontalLayout`, `VerticalLayout`, `TextWrap`, `FocusGroup`); explicit CMake registration.

## Checklist

### 1. UI kit (`game\src\ui\kit\`)
- [x] `RoomTheme` with Navy and Warm Fantasy palettes + `ThemeId`
- [x] `PanelKit`: bevelled frame, header bar, divider, tab strip, scrollbar, gold/price chip
- [x] `RoomBackdrop`: gradient, vignette, title banner, art-area rect
- [x] Register new sources in `game\CMakeLists.txt`
- [x] `ButtonMenuWindow` optional theme so corner rows match the room

### 2. Room base
- [x] `RoomScene` (UIManager, backdrop, corner menu helper, fade in/out, Back → pop)
- [ ] `RoomDef` (id, title, subtitle, ThemeId, art rect) (not needed: id/title/subtitle/theme are RoomScene constructor args; art rect lives in RoomBackdrop)
- [x] Dialog helper for Talk lines
- [x] Resume hook so `WorldMapState` refreshes after a room pops (verify `StateMachine::pop` behavior) (verified: pop does not call onEnter on the revealed state and world-map state is preserved, so no hook is needed)

### 3. Rooms
- [x] `TownRoom` (Tavern, Shop, Party, Journal, Talk, Leave); wired from the world-map town node
- [x] `TavernRoom` (navy): Quest Board, Recruit, Talk, Leave; quest/recruit logic moved from `WorldMapState`
- [x] `ShopRoom` (warm): Buy, Sell, Trade (disabled), Leave; buy/sell/confirm logic moved
- [x] `PartyRoom`: roster/details, equipment, Leave
- [x] `JournalRoom`: moved from `openJournal`

### 4. Big centered windows
- [x] Shared large centered panel frame (scrollable list + detail pane)
- [x] `ShopWindow` restyle: category tabs cycled with Q/E, detail pane, gold in header
- [x] Category list derived from `Gear` categories present in stock / inventory
- [x] Recruit list/inspect restyled on the same frame
- [x] Quest board/detail restyled on the same frame
- [x] Party detail restyled on the same frame
- [x] Journal restyled on the same frame

### 5. Cleanup
- [x] Remove moved members, windows and event routing from `WorldMapState.h/.cpp`
- [x] Prune unused `WindowId` / `ActionId` entries
- [x] Verify no stale `m_*Window` pointers remain in `startBattle`

### 6. Verification
- [x] Focused tests: shop category filter and Q/E tab cycling
- [ ] Focused test: room pop returns to world map state (not added: needs a window/renderer; only GearCategory logic is unit-tested)
- [x] Debug build + `ctest` pass
- [x] Isolated Release build + `ctest` pass
- [ ] Manual in-game check of each room (only claim if actually done) (NOT done: no manual in-game check has been performed)

### 7. Documentation
- [x] [`docs/architecture/ARCHITECTURE.md`](../../architecture/ARCHITECTURE.md) (rooms module)
- [x] [`docs/project/TODO.md`](../../project/TODO.md)
- [x] [`docs/project/CHANGELOG.md`](../../project/CHANGELOG.md)
- [ ] [`docs/reference/TUNING.md`](../../reference/TUNING.md) (theme constants) (skipped: theme colours live in RoomTheme.h; no tunable gameplay values added)
- [x] `AGENTS.md` module list
- [x] Graphify refresh (`graphify update H:\Coding\Games\TRPG\game_1`)

## Change log (fill in during implementation)
| Step | Files touched | Notes |
|---|---|---|
| 1 | ui/kit/*, ButtonMenuWindow, GearCategory, CMake | Theme, panel kit, backdrop, palette hook |
| 2 | ShopWindow, ListPanelWindow | Tabbed shop; generic list + detail window |
| 3 | scenes/rooms/* | RoomScene, RoomText, Town/Tavern/Shop/Party/Journal rooms |
| 4 | WorldMapState.h/.cpp, WindowId.h, ButtonMenuWindow.cpp | Rewired to rooms; removed hub/tavern/shop/journal logic and unused ids |
| 5 | tests/GameTests.cpp | GearCategory tests |
| 6 | docs, AGENTS.md, graphify-out | Docs and graph refreshed |

## Risks / notes
- Only the top scene gets input, so a pushed room won't leak Back/Accept to `WorldMapState`.
- Gold, roster and quests live in singletons (`PartyContext`, `QuestLog`), so pop needs no result plumbing.
- Preserve the user's pre-existing uncommitted `game_1` work.
- Release uses the isolated build dir; do not overwrite the installed engine.
