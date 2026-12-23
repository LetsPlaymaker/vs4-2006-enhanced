# VS4 v.2006 Enhanced

**for Virtua Striker 4 Ver.2006**

> **Fan project. Not affiliated with or endorsed by SEGA. Virtua Striker is a trademark of SEGA.
> Requires your own copy of the game.**

Play **Virtua Striker 4 Ver.2006** on a Windows PC or a Steam Deck, from your own disc image, with widescreen,
high resolutions, free play, screens that wait for you, longer matches and the players' names of the 2006 squads (or your own).
Since 1.1: a main menu with a **league** of 2 to 8 teams, **15 more countries** and **save states**.
Since 1.2: **faster and smoother** (less work per frame, no more hitches) and better on a Steam Deck.
Since 1.3: **exhibition, penalties, tournament and the SEGA Cup** in the main menu, extra time and penalties,
**line-up and substitutions** as in football, a **through pass**, one-two and player switch, offside on or off.
Since 1.4: an **in-match menu** with **instant replay** (free camera), **replays saved as videos**, abandon match,
**suspensions**, a high through pass, each player's **overall** on the line-ups, the match display's parts on or off and
**FIFA / PES button layouts**.
Since 1.5: **RANDOM SELECTION** (squads drawn from the world's players, with a superstar each) and
**SCENARIOS** (19 famous matches of 2004 to 2008, taken up in the second half) (see [CHANGELOG.md](CHANGELOG.md)).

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
4. Pick a preset (**Recommended** or **Original**; on a Steam Deck **Steam Deck**) and press **Play**. The game runs in the same
   program; with **Start directly** on, the next start goes straight into it (hold Shift for the
   launcher).

When its window opens, the launcher asks GitHub whether there is a newer version and says so
(it downloads nothing itself; turn it off on the Info page).

[docs/guide.md](docs/guide.md) explains the settings, controls, the names file and the known
limits. **Steam Deck**: see [Steam Deck](docs/guide.md#steam-deck) in the guide for how to set it up there.

## Your game files

- **Required:** *Virtua Striker 4 Ver.2006*, the Export release (`GVSJ8P`), as `.iso` or `.gcm`.
  Everything is built from it, the 15 added countries too (their kits are on its disc).
- **Optional:** *Virtua Striker 2002* (GameCube, USA), as `.iso`, `.gcm` or `.ciso`, in the same
  folder as the game's image. What it adds: the announcer calls 10 of the added countries by name
  (Bolivia, Honduras, Liberia, Morocco, Peru, Qatar, Tahiti, Thailand, Tonga, United Arab Emirates):
  their calls are taken from it each time the game starts, the league's screens get its league
  background, and the Sound page's *Music* offers 2002 (its music in the team select, the highlights,
  after a win or a loss and in the attract) and *Half-time music* its half-time pieces by the score. Without it, these 10 play without their name being called and the league's screens
  show the stadium picture; everything else is the same. (Austria, Egypt, Hungary, Kuwait and Wales are
  called either way: Austria's and Egypt's calls lie unused on the game's disc, the others are made
  of the game's own words.)
- **Optional:** *Virtua Striker 4* (2005, Export, Rev A) as a decrypted GameCube-format image
  (`.iso`, `.gcm` or `.bin`), in the same folder. It had 11 of the added countries as teams; what
  it adds: the announcer's own calls of 9 of them (Honduras, Hungary, Kuwait, Morocco, Peru, Qatar,
  Tonga, United Arab Emirates, Wales: ahead of Virtua Striker 2002's and of the made ones), the
  original select panels, list flags and kit icons of 11 (also Austria and Egypt), and the choice 2005 of *Music* on the Sound
  page (its title and team select music) and of *Ad boards* on the Game page (its boards round the pitch).
  Without it, all teams are there just the same.

## Requirements

- Windows 10 (1809 or later) or 11, 64-bit, or a Steam Deck (LCD or OLED) with Proton.
- A processor with at least 4 cores. As a guide (an estimate, measured on a Ryzen 5 5600X only): a
  Ryzen 5 3600 or Core i5-9400 and newer run the game smoothly; a Ryzen 5 2600 or Core i5-8400 should
  still keep up.
- A graphics card with Vulkan (with a current driver). As a guide: the automatic resolution goes up to
  4× on an RTX 3060 and up to 8× on an RTX 5070 Ti, and lower by itself if the card does not keep up.
  No guarantee for other cards.
- About 1 GB free for the compiler and the build.

## Portable

Everything stays in the folder: settings, controls, names, saves, logs, crash reports, the built
game, the compiler and the graphics driver's shader cache (in `user/gpu-cache`, with an NVIDIA
card). Nothing goes into AppData, your profile or the registry. **Delete the folder to remove
everything.**

One exception we cannot control: AMD's and Intel's graphics drivers keep their own shader cache
for every program, possibly in AppData, and have no setting to move it.

## Download

The package is on the [Releases](../../releases) page: `VS4-2006-Enhanced-v1.5-windows-x64.zip`.

**Updating from 1.0 or 1.1:** unpack the new package over your old folder (overwrite the files). Your
settings, controls, names (`user/`) and the downloaded compiler stay; the launcher builds the game
again once.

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
