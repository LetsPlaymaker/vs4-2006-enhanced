# Notices

> **Fan project. Not affiliated with or endorsed by SEGA. Virtua Striker is a trademark of SEGA.
> Requires your own copy of the game.**

**VS4 v.2006 Enhanced** is free software: you can redistribute it and/or modify it under the terms
of the GNU General Public License, version 3 or (at your option) any later version (`LICENSE`).

## Who made what

- **VS4 v.2006 Enhanced**, Copyright (C) 2026 LetsPlaymaker: the launcher, the package, and the
  engine's support for Virtua Striker 4 Ver.2006 (its patches, the players' names, names on
  shirts, time limits, match length, camera, ball, time of day and the other settings).
- **The engine** (`engine/`: the recompiler, the runtime, the installer and the in-game menu) is
  based on OpenGP, Copyright (C) 2026 the OpenGP contributors, GPL-3.0-or-later, and modified for
  this project. `licenses/ENGINE-NOTICE.md` says where it comes from and what was changed.
- Parts of the runtime are based on the Dolphin emulator (GPL-2.0-or-later); each such file says
  which.

`THIRD-PARTY-NOTICES.md` lists all the third-party code the program contains, and `licenses/`
holds their licences: SDL3, Dear ImGui, toml++, the menu's typeface (M PLUS Rounded 1c, SIL Open
Font License) and others.

## Data

- The 15 added countries' flags (`engine/games/vs4/flags_data.h`) are scaled down from the national
  flags on Wikimedia Commons (public domain), each file named there.
- The scenarios' flags (`engine/games/vs4/flags_big_data.h`) likewise, each file named there.
- Their squads (`engine/games/vs4/new_teams.h`) and the players' names of 2006
  (`names_wm2006.toml`) are facts (names, positions, shirt numbers) from public squad lists (for the
  added countries: the tournaments' squads named in `CHANGELOG.md` and national-football-teams.com).
- The announcer's calls, pictures and music that *Virtua Striker 2002* and the 2005 release of
  *Virtua Striker 4* add are read from the player's own images at start-up; nothing of them is in
  this package.

## The icon

Drawn by `tools/make_icon.py` from simple shapes (a ball on a pitch); no artwork from any game.

## The game

Virtua Striker 4 is not part of this program or its package. You need your own disc image of
Virtua Striker 4 Ver.2006; the game is built from it on your computer. The game's name is used here
only to name the game this project plays; no logo, lettering or artwork from the game is used.
