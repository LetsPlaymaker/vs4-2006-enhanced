# Engine notice

The engine of VS4 v.2006 Enhanced (the folder `engine/` in the source: the recompiler, the runtime,
the installer and the in-game menu) is based on **OpenGP**:

> OpenGP, Copyright (C) 2026 the OpenGP contributors.
> Licensed under the GNU General Public License, version 3 or (at your option) any later version.
> Original source: <https://github.com/OpenGP-dev/OpenGP>

It was modified for VS4 v.2006 Enhanced in 2026: support for Virtua Striker 4 Ver.2006 was added
(its patches, the players' names, names on shirts, time limits, match length, camera, ball, time of
day and the other settings, the game as a library the launcher runs), the support for other games
and their cabinet hardware was removed, and the names were changed. Version 1.1 added the main
menu and league, the added countries, the announcer's calls and save states (`runtime/save_states.*`,
`runtime/hw/state.h` and the state of each part of the hardware).

The modified engine is under the same licence, the GNU General Public License, version 3 or later
(`LICENSE`). Its complete source code is in this project's repository.

Parts of the engine are based on other work, each under its own licence: see
`THIRD-PARTY-NOTICES.md`.
