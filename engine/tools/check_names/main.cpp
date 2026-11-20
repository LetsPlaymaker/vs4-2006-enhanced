// SPDX-License-Identifier: GPL-3.0-or-later
//
// vs4e-check-names: checks a Virtua Striker 4 names_edited.toml by the
// rules the game's "Edited data" uses (runtime/app/edited_names.h), without
// starting the game: names that do not fit or have characters the game cannot
// show, keys given twice, values that are not names, and the players each
// team in the file leaves out (the places the game leaves empty, Japan's
// 16-28, on lines of their own).
//
//   vs4e-check-names PATH [--quiet]
//
// Exit status: 0 when every name in the file can be used, 1 when something
// would be left out (or the file is not valid TOML), 2 when it cannot be read.
// --quiet leaves out the list of missing players.

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include "app/edited_names.h"
#include "os/utf8.h"

int main(int argc, char** argv) {
  const char* path = nullptr;
  bool quiet = false;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--quiet") == 0) quiet = true;
    else if (!path) path = argv[i];
  }
  if (!path) {
    std::fprintf(stderr, "usage: %s PATH [--quiet]\n  checks a Virtua Striker 4 names_edited.toml\n", argv[0]);
    return 2;
  }
  std::ifstream f(os::utf8_path(path), std::ios::binary);
  if (!f) {
    std::fprintf(stderr, "%s: cannot be read\n", path);
    return 2;
  }
  const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  const app::EditedNamesCheck check = app::check_edited_names(text);

  for (const std::string& d : check.duplicates) std::printf("twice:   %s\n", d.c_str());
  for (const std::string& w : check.parsed.warnings) std::printf("problem: %s\n", w.c_str());
  if (!quiet) {
    for (const std::string& m : check.missing) std::printf("missing: %s\n", m.c_str());
    for (const std::string& e : check.empty) std::printf("empty:   %s\n", e.c_str());
  }
  std::size_t shirts = 0;
  for (const app::EditedName& n : check.parsed.names) shirts += n.shirt.empty() ? 0 : 1;
  std::printf("%s: %zu names usable (%zu with a shirt name), %zu problems, %zu keys twice\n", path,
              check.parsed.names.size(), shirts, check.parsed.warnings.size(), check.duplicates.size());
  return check.parsed.warnings.empty() && check.duplicates.empty() ? 0 : 1;
}
