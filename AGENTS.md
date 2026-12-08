# Agent instructions — game_1

`game_1` contains the TRPG's gameplay, scenes, systems, and content. It consumes
the reusable, gameplay-agnostic engine through public headers; game rules and
content belong here, never in the engine.

## Critical rules

- Keep the engine/game boundary: game code uses only public engine headers.
  Do not put gameplay concepts in the engine or duplicate engine primitives.
- `game/CMakeLists.txt` is the explicit source/header registry. Add files there;
  do not use source globs.
- Keep `BattleState` orchestration-focused. `UIManager` owns modal state and
  input blocking. Follow the world/native render-pass contracts in the
  [architecture guide](docs/architecture/ARCHITECTURE.md).
- Preserve player data. Never overwrite or delete `user.dat`; save tests must
  use isolated temporary directories.
- Follow the user's answers in [DECISIONS](docs/decisions/DECISIONS.md).
  Design documents are proposals, not approval. In particular, do not extend
  enemy skill use until its documented conflict is resolved.
- Use C++20 and the existing naming, formatting, and error-reporting patterns.
  Do not commit or push unless explicitly asked.

## Build and test

- Debug: `tools\build_debug.bat`
- Release: `tools\build_release.bat`
- Tests: `ctest --test-dir build/debug -C Debug --output-on-failure`

The test target is framework-free and is registered by `game/CMakeLists.txt`.
Run the relevant build and tests after code changes; report unperformed manual
checks separately.

Avoid redundant builds, including in autopilot mode: batch related edits, use
incremental builds and the smallest relevant test selection, and reuse results
when the tested files and build inputs have not changed. Do not restart a
running build; wait for its result. Build Debug or Release as appropriate,
not both automatically. Run another build or broader suite only when subsequent
changes or a specific verification need justify it. Report checks that were not
performed.

## Documentation and Graphify

Start at the [documentation index](docs/README.md). Consult the documents that
match the task:

- [Architecture](docs/architecture/ARCHITECTURE.md) for ownership, battle
  flow, and rendering contracts.
- [Engine API](docs/reference/ENGINE_API.md) for reusable engine capabilities;
  use the [engine architecture](../engine/docs/architecture/ARCHITECTURE.md)
  for engine internals.
- [Data schemas](docs/reference/DATA_SCHEMAS.md) for content and save formats.
- [Decisions](docs/decisions/DECISIONS.md) for user intent and code/intent gaps.
- [Roadmap](docs/project/ROADMAP.md), [TODO](docs/project/TODO.md), and
  [manual tests](docs/qa/MANUAL_TESTS.md) for status and verification.
- Files under `docs/design/` describe proposals unless DECISIONS says otherwise.

Update the responsible docs when code or data contracts change. Do not mark
manual checks complete without performing them or alter project status during
documentation-only work. After significant architecture, source-structure, or documentation-structure
changes, refresh Graphify with the existing workflow; trivial wording changes
do not require regeneration. Markdown is excluded, so a refresh updates the
code graph rather than indexing prose. Do not hand-edit `graphify-out/` or
change Graphify configuration solely to include documentation.
