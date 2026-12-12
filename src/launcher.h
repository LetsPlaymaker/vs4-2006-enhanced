// SPDX-License-Identifier: GPL-3.0-or-later
//
// The launcher's window: a list of pages on the left (Play, Game, Video,
// Sound, Controls, Names, Info) and the page on the right. Play sets the
// game up from the player's disc image the first time, then offers the
// presets and the Play button. Game, Video, Sound and Controls are the game's
// own menu pages (app::Menu), on the same files: settings_vs4.toml and
// controls_vs4.toml in the user folder. The mouse, the keyboard and a
// gamepad all work (LB and RB, PgUp and PgDn change the page).
#pragma once

#include <SDL3/SDL_stdinc.h>

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "app/edited_names.h"
#include "app/menu.h"
#include "app/settings.h"
#include "game.h"
#include "input/host.h"
#include "play.h"
#include "update.h"

struct SDL_Window;

namespace vs4e {

class Launcher {
 public:
  // `home`: the package's folder.
  Launcher(SDL_Window* window, app::Menu* menu, fs::path home);

  // Gives an event to the launcher (before ImGui sees it). True if it took it.
  bool handle_event(const SDL_Event& event);
  // Lays out one frame (between the menu's begin_frame and end_frame).
  void frame();
  // Called once a frame, outside ImGui: saves changed settings, follows the
  // game while it runs.
  void tick();
  bool quit_requested() const { return quit_; }
  // Play was pressed: main() closes the window and runs the game (play.h).
  bool play_requested() const { return play_; }
  // What the menu's pages show and change (for the menu's end_frame).
  app::MenuModel& model() { return model_; }

 private:
  enum class Page { Play, Game, Gameplay, Video, Sound, Controls, Names, Info };
  static constexpr int kPageCount = 8;

  void load_files();
  void save_files();
  void choose_image();
  // An image of the game in the ISO folder, offered when nothing is chosen yet.
  void look_in_folders();
  static void SDLCALL on_dialog(void* self, const char* const* files, int filter);
  void build(const std::string& image);
  void play();

  void draw_nav();
  void page_play();
  void page_names();
  void page_info();
  void draw_setup();
  void found_image();  // the chosen image is the game's: say so, and build
  // Checks the chosen image, and looks for the optional discs beside it.
  void check_chosen();
  // The optional discs beside the chosen image, as the game looks for them at
  // each start (games/vs4/voices.cpp, rev_a.cpp).
  void look_for_extras();
  void draw_discs();  // which discs are there, and what a build now gives
  void draw_build();
  void draw_ready();
  void problem(const std::string& message);
  void draw_update();  // a newer version, if the check found one
  void save_options();

  SDL_Window* window_;
  app::Menu* menu_;
  Game game_;
  bool package_ok_ = false;
  std::string package_error_;

  app::Settings settings_, saved_settings_;
  std::string settings_path_, settings_problem_;
  std::string adapted_;  // what was adapted to this PC at start (app::adapt_to_this_pc), for the player
  input::HostInput input_;
  bool input_ok_ = false;
  app::MenuModel model_;

  Page page_ = Page::Play;
  bool focus_page_ = true;  // the page's first widget gets the focus on its next frame

  // The image chosen in the file dialog (the dialog answers on another thread).
  std::mutex chosen_mutex_;
  std::string chosen_, chosen_pending_;
  bool chosen_new_ = false;
  bool chosen_ok_ = false;
  bool chosen_from_folder_ = false;  // found in the package's ISO folder, not chosen
  std::uint64_t next_scan_ms_ = 0;    // when to look in the ISO folder again
  bool sound_checked_ = false;        // the Sound page knows whether "Music of 2005" can be offered
  std::string dialog_folder_;         // where the file dialog opens (kept while it is open)
  std::string chosen_message_;
  std::string extra_vs2002_, extra_rev_a_;  // the optional images found ("" if none)
  std::uint64_t next_extras_ms_ = 0;        // when to look for them again

  bool build_handled_ = true;  // the last build's end has been seen
  LauncherOptions options_;  // user/launcher.toml (play.h)
  UpdateCheck update_;

  bool names_checked_ = false;
  app::EditedNamesCheck names_check_;
  std::string names_problem_;

  bool quit_ = false;
  bool play_ = false;
};

}  // namespace vs4e
