// SPDX-License-Identifier: GPL-3.0-or-later
//
// The launcher's own pages besides Play: the names file and the information
// about the program.

#include <SDL3/SDL.h>
#include <imgui.h>

#include <fstream>
#include <iterator>

#include "app/menu_theme.h"
#include "app/menu_widgets.h"
#include "launcher.h"
#include "os/utf8.h"

namespace vs4e {

namespace w = app::widgets;
namespace theme = app::theme;

namespace {

void open_in_system(const fs::path& path) { SDL_OpenURL(("file:///" + os::utf8(path)).c_str()); }

// Lines under a heading, at most `limit` of them, then how many more.
void list(const char* heading, const std::vector<std::string>& lines, bool problem, std::size_t limit = 12) {
  if (lines.empty()) return;
  w::gap(6);
  w::text(heading, theme::kLead, problem ? theme::kRed : theme::kChalk, theme::Weight::Bold);
  for (std::size_t i = 0; i < lines.size() && i < limit; ++i) w::text_wrapped(lines[i].c_str(), theme::kSmall, theme::kDim);
  if (lines.size() > limit)
    w::text(("... and " + std::to_string(lines.size() - limit) + " more").c_str(), theme::kSmall, theme::kDim);
}

}  // namespace

void Launcher::page_names() {
  const fs::path file = game_.user_dir() / "names_edited.toml";
  const fs::path example = game_.default_names();
  std::error_code ec;
  const bool exists = fs::exists(file, ec);

  w::text_wrapped(
      "Your own names for the game's players: names_edited.toml in the user folder. The game uses them with "
      "\"Players' names: Edited data\" (Game page, on in the Recommended preset), from the next team selection. "
      "The file says how to write it; the check below finds names the game can't show, players given twice "
      "and players left out.",
      theme::kBody, theme::kDim);
  w::gap(8);
  w::row_text({"Names file", exists ? "In the user folder." : "Not made yet."}, exists ? "names_edited.toml" : "none");
  if (w::row_button({"User folder", "Your settings, controls, saves and names file."}, "Open folder"))
    open_in_system(game_.user_dir());
  if (!exists && fs::exists(example, ec) &&
      w::row_button({"Start a names file", "A copy of the names that come with it (the squads around 2006)."}, "Make it")) {
    fs::copy_file(example, file, ec);
    if (ec) names_problem_ = "Could not make " + os::utf8(file) + ": " + ec.message();
  }
  if (exists && w::row_button({"Check the file", "Reads it as the game does and lists what it would leave out."},
                              "Check", w::Kind::Primary)) {
    std::ifstream in(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    names_check_ = app::check_edited_names(text);
    names_checked_ = true;
    names_problem_.clear();
  }
  if (!names_problem_.empty()) problem(names_problem_);
  if (!names_checked_) return;

  w::gap(10);
  const auto& c = names_check_;
  // Names left out are mistakes in the file; players without a name are not
  // (the game keeps its own for them).
  const bool clean = c.parsed.warnings.empty() && c.duplicates.empty();
  std::string summary;
  if (c.parsed.names.empty() && clean) summary = "No names in the file yet: the game keeps all its own names.";
  else if (!clean) summary = std::to_string(c.parsed.names.size()) + " names read. Some are left out, see below: fix them in the file.";
  else if (!c.missing.empty()) summary = std::to_string(c.parsed.names.size()) + " names read, all usable. Some players have no name in the file: the game keeps its own for them.";
  else summary = std::to_string(c.parsed.names.size()) + " names read: everything is fine.";
  w::info_box(summary.c_str(), !clean);
  list("Left out", c.parsed.warnings, true);
  list("Given twice", c.duplicates, true);
  list("Missing (the game keeps its own names for these)", c.missing, false);
  list("Empty in the game itself (nothing to name)", c.empty, false);
}

void Launcher::page_info() {
  const std::string launcher = std::string(VS4E_VERSION) + (*VS4E_COMMIT ? std::string(", commit ") + VS4E_COMMIT : "");
  w::row_text({VS4E_NAME, "This launcher."}, launcher.c_str());
  if (package_ok_) {
    const std::string game = game_.game_version().empty() ? std::string("not built yet") : game_.game_version();
    w::row_text({"The game", "What the built game says it is."}, game.c_str());
  }
  if (package_ok_) {
    if (w::row_toggle({"Check for updates", "When this window opens, ask GitHub whether there is a newer version "
                                            "(only its number is fetched; nothing is downloaded or sent)."},
                      &options_.check_updates)) {
      if (options_.check_updates) update_.start();
      else update_.stop();
      save_options();
    }
    std::string status;
    switch (update_.state()) {
      case UpdateCheck::State::Off: status = "not checked"; break;
      case UpdateCheck::State::Checking: status = "checking..."; break;
      case UpdateCheck::State::UpToDate: status = "this is the newest (" + update_.latest() + ")"; break;
      case UpdateCheck::State::Newer: status = update_.latest() + " is available"; break;
      case UpdateCheck::State::Failed: status = "could not check: " + update_.problem(); break;
    }
    w::row_text({"Newest version", "On GitHub (" VS4E_REPOSITORY ")."}, status.c_str());
    if (update_.state() == UpdateCheck::State::Newer) {
      if (w::row_button({"Download", "The new version's page, with the package."}, "Open page", w::Kind::Primary))
        SDL_OpenURL(update_.page().c_str());
    } else if (update_.state() != UpdateCheck::State::Checking) {
      if (w::row_button({"Check now", "Ask GitHub again."}, "Check")) update_.start();
    }
  }
  w::gap(8);
  w::info_box(VS4E_DISCLAIMER);
  w::gap(8);
  w::section("About");
  w::text_wrapped(
      VS4E_NAME " plays Virtua Striker 4 Ver.2006 on a PC. It is free software under the GNU General Public "
      "License, version 3 (LICENSE). The game's code is recompiled for the PC from your disc image; "
      "licenses/ lists the work of others it contains.",
      theme::kBody, theme::kChalk);
  w::gap(4);
  w::text_wrapped(
      "It contains nothing from the game: you need your own disc image, from which the game is built on this "
      "computer. The game's name is used only to say which game it plays.",
      theme::kBody, theme::kDim);
  w::gap(4);
  w::text_wrapped(
      "The path of your disc image is kept in the user folder (images.toml), on this computer only: the game "
      "reads the image every time it starts.",
      theme::kBody, theme::kDim);
  w::gap(8);
  if (package_ok_) {
    if (w::row_button({"Licences", "This program's and those of the code it contains."}, "Open folder"))
      open_in_system(game_.home() / "licenses");
    if (w::row_button({"Notices", "Who made what, and where it came from."}, "Open"))
      open_in_system(game_.home() / "NOTICE.md");
  }
}

}  // namespace vs4e
