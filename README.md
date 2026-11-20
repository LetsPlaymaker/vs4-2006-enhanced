# VS4 v.2006 Enhanced

**for Virtua Striker 4 Ver.2006**

> **Fan project. Not affiliated with or endorsed by SEGA. Virtua Striker is a trademark of SEGA.
> Requires your own copy of the game.**

Play **Virtua Striker 4 Ver.2006** on a Windows PC, from your own disc image, with widescreen,
high resolutions, free play, screens that wait for you, longer matches and the players' names of the 2006 squads (or your own).

The game's code is recompiled into a native PC program. The game is built from **your** disc image on **your** computer:
nothing from the game is part of this package, and nothing from your image leaves your computer.

The game's name is only used to say which game it plays: no logos or artwork from the game are
used, and the icon is this project's own.

## Getting started

1. Unpack the package into a folder you can write to (your Documents, not Program Files).
2. Start **vs4-2006-enhanced.exe**.
3. Choose your disc image: *Virtua Striker 4 Ver.2006*, the Export release (game ID `GVSJ8P`), as
   `.iso` or `.gcm`. The launcher checks it and builds the game. The first time it also downloads
   the compiler (about 190 MB); building takes a few minutes.
4. Pick a preset (**Recommended** or **Original**) and press **Play**. The game runs in the same
   program; with **Start directly** on, the next start goes straight into it (hold Shift for the
   launcher).

When its window opens, the launcher asks GitHub whether there is a newer version and says so
(it downloads nothing itself; turn it off on the Info page).

[docs/guide.md](docs/guide.md) explains the settings, controls, the names file and the known
limits.

## Requirements

- Windows 10 (1809 or later) or 11, 64-bit.
- A processor with at least 4 cores. As a guide (an estimate, measured on a Ryzen 5 5600X only): a
  Ryzen 5 3600 or Core i5-9400 and newer run the game smoothly; a Ryzen 5 2600 or Core i5-8400 should
  still keep up.
- A graphics card with Vulkan (with a current driver). As a guide: an RTX 3060 runs the automatic resolution
  (up to 4×) smoothly; other cards may need a lower resolution. No guarantee for other cards.
- About 1 GB free for the compiler and the build.

## Portable

Everything stays in the folder: settings, controls, names, saves, logs, crash reports, the built
game, the compiler and the graphics driver's shader cache (in `user/gpu-cache`, with an NVIDIA
card). Nothing goes into AppData, your profile or the registry. **Delete the folder to remove
everything.**

One exception we cannot control: AMD's and Intel's graphics drivers keep their own shader cache
for every program, possibly in AppData, and have no setting to move it.

## Download

The package is on the [Releases](../../releases) page: `VS4-2006-Enhanced-v1.0-windows-x64.zip`.

## Licence

GPL-3.0-or-later (`LICENSE`). The engine is based on OpenGP (GPL-3.0-or-later); see
`licenses/ENGINE-NOTICE.md`. `NOTICE.md` says who made what, and `THIRD-PARTY-NOTICES.md` and
`licenses/` list the code of others it contains.

## Building it

You need Windows, CMake 3.25+, Ninja, Python 3, and
[llvm-mingw](https://github.com/mstorsjo/llvm-mingw) `20260922` (ucrt, x86_64; the version
`engine/cmake/package.cmake` pins).

```powershell
git clone https://github.com/LetsPlaymaker/vs4-2006-enhanced.git
cd vs4-2006-enhanced
$env:VS4E_LLVM_MINGW = "C:/path/to/llvm-mingw-20260922-ucrt-x86_64"   # forward slashes
cmake --preset package-windows
cmake --build --preset package-windows
cmake --install build/package-windows        # -> out/VS4-2006-Enhanced-windows-x64
```

Working on the engine itself (its tests, and the game as a program of its own, from a `main.dol`
in `engine/orig/GVSJ8P/sys/`): see `engine/docs/building.md`.

Nothing from the game may ever be committed: no disc images, no `main.dol`, no textures, no
recompiled code (`engine/tools/check_game_data.py` checks).
