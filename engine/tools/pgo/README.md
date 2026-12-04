# Profile-guided optimization

The game is compiled on the player's PC (the installer). With
`games/vs4/pgo.profdata` in the package (`sdk/games/vs4/`), the installer adds
`-fprofile-instr-use`: the recompiled code is laid out by how the game
actually runs (v1.2: +12 % frame rate at the CPU's limit). The recompiler
turns the same disc image into the same sources, so a profile measured here
fits every player's build.

Make it again before a release when the recompiler, its configuration or the
hand-written game sources changed (`make_profile.sh`; `VS4E_NO_PGO=1` builds
without it). Its format belongs to the package's LLVM version: a new
toolchain needs a new profile.
