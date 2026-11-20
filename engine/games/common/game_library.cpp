// SPDX-License-Identifier: GPL-3.0-or-later
//
// A game built as a library (the installer's Package::game_library): the
// program next to it (Virtua Striker 4's launcher) loads it into its own
// process and runs it with vs4e_game_run, its one export, once it has shut
// its own window and SDL down. The game's end is the process's end, as for a
// game's own program (its threads are still running when main returns).
#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv);

#ifdef _WIN32
#define VS4E_GAME_EXPORT __declspec(dllexport)
#else
#define VS4E_GAME_EXPORT __attribute__((visibility("default")))
#endif

// argv[0]: the program (the game's folder is the program's); the rest: the
// game's options, as its own program takes them. Never returns.
extern "C" VS4E_GAME_EXPORT int vs4e_game_run(int argc, char** argv) {
  const int code = main(argc, argv);
  std::fflush(nullptr);
  std::exit(code);
}
