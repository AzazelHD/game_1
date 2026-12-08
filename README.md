# game_1 — TRPG Game Layer

`game_1` contains the TRPG's gameplay rules, scenes, systems, and content. It
consumes the reusable `engine` through its public API; gameplay-specific code
belongs here.

## Build

From this directory, run `tools\build_debug.bat`. For Release, installation,
and verification details, see the build instructions in [AGENTS.md](AGENTS.md).

## Documentation

Start at the [documentation index](docs/README.md).

## User data

The game stores saves in `user.dat` in its working directory. Do not overwrite
or delete a player's save. `tools\clear_saves.bat` removes save files and must
not be used without explicit authorization.
