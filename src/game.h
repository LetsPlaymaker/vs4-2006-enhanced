// SPDX-License-Identifier: GPL-3.0-or-later
//
// The game, as the launcher sees it: the package it sits in (VS4 v.2006 Enhanced's
// installer package, holding Virtua Striker 4 only), the player's disc image,
// whether the game is built (and if not, why) and building it from the image in
// the background. The game itself is a library (build/game/), which play.h
// runs in the launcher's process.
//
// The image's path is kept where the game itself looks for it every time it
// starts (user/images.toml, on this computer only), once the game is built
// from it; the launcher keeps nothing else about it.
#pragma once

#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "installer/installer.h"

namespace vs4e {

namespace fs = std::filesystem;

class Game {
 public:
  Game() = default;
  ~Game();
  Game(const Game&) = delete;
  Game& operator=(const Game&) = delete;

  // Reads the package in `home`. False with what to tell the player.
  bool open(const fs::path& home, std::string* error);

  const installer::Package& package() const { return package_; }
  const installer::GameInfo& info() const { return package_.games.front(); }
  const fs::path& home() const { return package_.home; }
  fs::path user_dir() const { return package_.home / "user"; }
  // The names that come with the package (names_wm2006.toml), copied into
  // `data_dir` as names_edited.toml when it has none yet: the player's own
  // copy from then on, which updates never replace.
  void ensure_names_file(const fs::path& data_dir) const;
  fs::path default_names() const { return package_.home / "names_wm2006.toml"; }
  const std::string& package_version() const { return package_.version; }

  // Looks again at the image and whether the game is built (after a build or
  // a game, and at start).
  void refresh();
  // The image the game is built from ("" if none), and whether it is still there.
  const std::string& image() const { return image_; }
  bool image_found() const { return image_found_; }
  // Why the game must be built (again), or "" if it is built.
  const std::string& why_build() const { return why_build_; }
  bool ready() const { return image_found_ && why_build_.empty() && !building(); }
  // What the built game says it is ("VS4 v.2006 Enhanced 1.0.4: ..., commit ..."), or "".
  const std::string& game_version() const { return game_version_; }

  // An image of the game in the package's ISO/ or private/ folder, or "".
  std::string image_in_folders() const;
  // Remembers `image` (already checked) as the game's disc image; false if
  // it cannot be written.
  bool adopt_image(const std::string& image);
  // Whether `path` is the supported image: false with the reason, for the
  // player (another game, another version or region, damaged, compressed).
  bool check_image(const std::string& path, std::string* message) const;

  // Virtua Striker 2002 in the folder of `image`, as the game looks for it
  // at each start (games/vs4/voices.cpp, find_vs2002), or "". (Rev A:
  // vs4_rev_a::find.)
  static std::string vs2002_beside(const std::string& image);

  // Builds the game from `image` in the background.
  void start_build(const std::string& image);
  void cancel_build();
  bool building() const { return building_.load(); }
  double build_progress() const { return progress_.load(); }
  // The build's report so far, its last error ("" if none) and whether the
  // last build succeeded.
  std::vector<std::string> build_lines() const;
  std::string build_error() const;
  bool build_ok() const { return build_ok_.load(); }
  bool build_finished() const { return finished_.load(); }

 private:
  installer::Package package_;
  std::string image_, why_build_, game_version_;
  bool image_found_ = false;

  std::thread build_thread_;
  std::atomic<bool> building_{false}, finished_{false}, build_ok_{false}, cancel_{false};
  std::atomic<double> progress_{0.0};
  mutable std::mutex mutex_;
  std::vector<std::string> lines_;
  std::string error_;
};

}  // namespace vs4e
