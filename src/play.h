// SPDX-License-Identifier: GPL-3.0-or-later
//
// Playing: the game the launcher has built is a library (build/game/,
// VS4 v.2006 Enhanced's games/common/game_library.cpp), which runs in this program's
// process: at once with --play or "Start directly", or after the launcher's
// window has closed. So the player (and the task manager, overlays and the taskbar) sees
// one program. The
// game's end is the process's end; its restarts (into the test menu, after
// its own reboots) start this program again with its options and --reboot,
// which go straight back into the game.
#pragma once

#include <string>
#include <vector>

#include "game.h"

namespace vs4e {

// Runs the game with `args` (this program first, then the game's own
// options). Its messages go to log.txt in its data folder (user/, or
// --data-dir's; added to on a reboot). Comes back only if the game could not
// start, with an exit code, after telling the player why.
int run_game(const Game& game, const std::vector<std::string>& args, bool append_log);

// The launcher's own choices (user/launcher.toml).
struct LauncherOptions {
  bool start_directly = false;  // start the game at once, without the window, when it is built
  bool check_updates = true;    // ask GitHub for a newer version when the window opens (update.h)
};
LauncherOptions load_launcher_options(const fs::path& user_dir);
bool save_launcher_options(const fs::path& user_dir, const LauncherOptions& options, std::string* error);

}  // namespace vs4e
