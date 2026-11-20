# Working on the engine

The engine (this folder) is the recompiler, the runtime, the installer and the in-game menu. The
project around it (`../`) builds the package players use; this page is for working on the engine
on its own: its tests, and the game as a program of its own.

Nothing from the game is ever committed: no disc images, no `main.dol`, no textures, no recompiled
code. `tools/check_game_data.py` checks the tracked files.

## What you need

- Windows 10 or 11, 64-bit
- **Visual Studio 2022 or later** (Community or Build Tools) with "Desktop development with C++"
  (the MSVC libraries and the Windows SDK)
- **LLVM** 16 or later, for clang-cl (`LLVM-<version>-win64.msi` from the
  [LLVM releases](https://github.com/llvm/llvm-project/releases), or Visual Studio's "C++ Clang
  Compiler for Windows"). MSVC's `cl` is not supported: recompiled code relies on weak symbols.
- **CMake** 3.25+ and **Ninja** (`winget install Kitware.CMake Ninja-build.Ninja`)
- **Python** 3.9+

## The game's executable

The game is built only when its executable has been extracted; without it you still get the
recompiler, the runtime and the tests.

1. Put your disc image of Virtua Striker 4 Ver.2006 (Export, `GVSJ8P`, `.iso` or `.gcm`) in
   `ISO/` or `private/` in this folder. Both are gitignored.
2. Run `python tools\setup.py`. It extracts `orig/GVSJ8P/sys/main.dol` (gitignored) and checks its
   SHA-1 (`e8cda0ec26c4dca37a8173462b3d33c81436059f`); an executable of another release is
   reported and not written.

A compressed image (`.rvz`, `.gcz`, `.wia`, `.ciso`) must be converted first: in Dolphin,
right-click the game, choose **Convert File** and pick ISO.

## Building

In PowerShell, in this folder:

```powershell
. .\tools\devshell.ps1           # enters the VS x64 environment and puts clang-cl on PATH
cmake --preset clang-cl
cmake --build --preset clang-cl
ctest --test-dir build\clang-cl
```

`tools/devshell.ps1` looks for LLVM in `$env:VS4E_LLVM`, then `%LOCALAPPDATA%\Programs\LLVM`, then
`C:\Program Files\LLVM`, then the Clang of a Visual Studio installation.

The first configure downloads SDL3, glslang and Dear ImGui at pinned versions.

## Running the game on its own

```
build\clang-cl\games\vs4\vs4e-game.exe [--iso PATH] [--data-dir PATH] [--timeout SECONDS] ...
```

`--help` lists every option and the exit codes. The useful ones for working on it:

| Option | Effect |
|--------|--------|
| `--data-dir PATH` | Where saves, settings, logs and screenshots go (default `user/`) |
| `--resolution auto\|1-8` | Internal resolution: N times the native 640x528 |
| `--preset recommended\|original`, `--set KEY=VALUE` | Settings for this start only |
| `--headless` | Render without a window (for screenshots) |
| `--no-video` | Do not render at all |
| `--screenshot FRAME`, `--screenshot-every N` | Save frames to `user/screenshots/`; F12 does the same while playing |
| `--efb-dump FRAME` | Save the EFB of a frame (colour, alpha, depth) just before its copy |
| `--timeout SECONDS` | Quit after this long; default: never with a window, 20 seconds otherwise |
| `--input SCRIPT`, `--input-file PATH` | Play scripted input |
| `--test-menu` | Start in the game's test menu |
| `--no-audio`, `--volume PERCENT`, `--audio-dump PATH` | Sound |
| `--game-log` | Print the game's own debug messages |
| `--verbose` | Hardware accesses, the SDK's messages, a status line every 5 s |

Environment variables for debugging:

| Variable | Effect |
|----------|--------|
| `VS4E_LOG_DI=<n>` | log the first *n* disc interface commands |
| `VS4E_LOG_MEDIABOARD=1` | log media board commands |
| `VS4E_LOG_NETWORK=1` | log the game's sockets on the media board's network |
| `VS4E_LOG_EXI=<n>`, `VS4E_LOG_SI=<n>` | log the first *n* EXI / SI transfers |
| `VS4E_LOG_JVS=1` | log the JVS I/O protocol |
| `VS4E_GPU_DEBUG=1` | the GPU API's validation (needs the Vulkan SDK's validation layers) |
| `VS4E_GX_DUMP=<n>` | every draw, texture, EFB copy and clear of frame *n* |
| `VS4E_TEXTURE_DUMP=<dir>` | each decoded texture's first level as a PNG in *dir* |
| `VS4E_EFB_SYNC=1` | CPU reads of the EFB wait for the GPU |
| `VS4E_FRAME_LOG=1` | each frame's duration, time in draws and vertex count |
| `VS4E_LOG_INTERP=1` | each guest address where code falls back to the interpreter, once |
| `VS4E_PROFILE=START,SECONDS` | samples every thread, then prints each busy thread's hottest functions |
| `VS4E_CHECK_HLE=1` | runs the game's own version of each SDK function the engine replaces too, and prints any difference |
| `VS4E_NO_CRASH_DIALOG=1` | no message box after a crash (the report is still written) |
| `VS4E_LAUNCHER=1` | set by the launcher for the game it starts: messages go to the log, not to message boxes |

After a crash, `user/crash-report.txt` has the faulting address and a backtrace of
`module+offset` entries; `llvm-symbolizer --obj=<the exe or dll> --relative-address <offset>`
resolves them.

## Build options

| Option | Default | Effect |
|--------|---------|--------|
| `VS4E_BUILD_TESTS` | `ON` | Build the test suite |
| `VS4E_BUILD_GAMES` | `ON` | Build the game if `orig/GVSJ8P/sys/main.dol` is present |
| `VS4E_GENERATED_DEBUG_INFO` | `OFF` | Debug info for recompiled game code (large and slow) |
| `VS4E_BUILD_VIDEO` | `ON` | Build the renderer |
| `VS4E_TRACE_CALLS` | `OFF` | Track each guest thread's call stack in recompiled code (slower) |
| `VS4E_PACKAGE` | `OFF` | Build the package's runtime libraries and installer instead of the game (the project around the engine sets it) |

See [architecture.md](architecture.md) for how the recompiler and the runtime work, and
[vs4_testliste_release.md](vs4_testliste_release.md) for what to check before a release.
