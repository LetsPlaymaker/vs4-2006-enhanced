// SPDX-License-Identifier: GPL-3.0-or-later
//
// The launcher's work on the command line, in place of VS4 v.2006 Enhanced's own tools
// (vs4e-cli, vs4e-check-names), so that the package has one program:
//
//   vs4-2006-enhanced --build [IMAGE] [--force] [--jobs N]
//   vs4-2006-enhanced --check-names FILE [--quiet]
//   vs4-2006-enhanced --check-update
//
// Their output goes to the console they were started from (the launcher is a
// windowed program, which has none of its own otherwise).
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace vs4e {

// Prints to the console the program was started from, or a new one (with a
// pause at the end, see end_console).
void use_console();
// Waits for Enter when the console is the program's own, before it closes.
void end_console();

// --build: builds the game, as the Play page does. `args` are the ones after it.
int build_command(const std::filesystem::path& home, const std::vector<std::string>& args);
// --check-names: checks a names file as the Names page does.
int check_names_command(const std::vector<std::string>& args);
// --check-update: asks GitHub for the newest version, as the window does.
int check_update_command();

}  // namespace vs4e
