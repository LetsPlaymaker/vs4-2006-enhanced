// SPDX-License-Identifier: GPL-3.0-or-later

#include "game.h"

#include <algorithm>
#include <cctype>

#include "app/paths.h"
#include "disc/disc.h"
#include "os/utf8.h"

namespace vs4e {

Game::~Game() {
  cancel_build();
  if (build_thread_.joinable()) build_thread_.join();
}

bool Game::open(const fs::path& home, std::string* error) {
  std::string why;
  if (!installer::load_package(home, &package_, &why)) {
    if (error) *error = installer::not_a_package_message(why);
    return false;
  }
  if (package_.games.empty()) {
    if (error) *error = "The package holds no game.";
    return false;
  }
  refresh();
  return true;
}

void Game::refresh() {
  image_ = app::remembered_image(user_dir(), info().id);
  std::error_code ec;
  image_found_ = !image_.empty() && fs::is_regular_file(os::utf8_path(image_), ec);
  why_build_ = installer::why_build(package_, info());
  game_version_ = installer::built_version(package_, info());
}

void Game::ensure_names_file(const fs::path& data_dir) const {
  std::error_code ec;
  const fs::path file = data_dir / "names_edited.toml";
  if (fs::exists(file, ec) || !fs::exists(default_names(), ec)) return;
  fs::create_directories(data_dir, ec);
  fs::copy_file(default_names(), file, ec);
}

std::string Game::image_in_folders() const {
  const installer::Reporter quiet{[](const std::string&) {}, [](double) {}};
  for (const auto& [game, image] : installer::find_images(package_, {}, quiet))
    if (game == &info()) return image;
  return "";
}

bool Game::adopt_image(const std::string& image) {
  std::string error;
  if (!app::remember_image(user_dir(), info().id, image, &error)) return false;
  refresh();
  return image_found_;
}

bool Game::check_image(const std::string& path, std::string* message) const {
  if (installer::identify_image(package_, path) != &info()) {
    std::string why = installer::why_not_supported(package_, path);
    const std::string skipped = "; skipped";
    if (why.size() > skipped.size() && why.compare(why.size() - skipped.size(), skipped.size(), skipped) == 0)
      why.resize(why.size() - skipped.size());
    if (!why.empty()) why[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(why[0])));
    *message = why + ".";
    return false;
  }
  std::string error;
  if (!installer::check_release(info(), path, &error)) {
    *message = error;
    return false;
  }
  *message = "This is " + info().title + " (" + info().id + "), the release the game is built from.";
  return true;
}

std::string Game::vs2002_beside(const std::string& image) {
  if (image.empty()) return {};
  std::error_code ec;
  const fs::path own = os::utf8_path(image);
  for (const auto& entry : fs::directory_iterator(own.parent_path(), ec)) {
    if (!entry.is_regular_file(ec) || fs::equivalent(entry.path(), own, ec)) continue;
    std::string ext = os::utf8(entry.path().extension());
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext != ".iso" && ext != ".gcm" && ext != ".ciso") continue;
    disc::Image img;
    const std::string path = os::utf8(entry.path());
    if (!img.open(path, nullptr) || img.game_id().compare(0, 3, "GVS") != 0) continue;
    for (const char* dir : {"vs3us/sound/SE/", "vs3/sound/SE/", "vs3eu/sound/SE/", "vs3jp/sound/SE/"}) {
      gekko::u64 offset;
      gekko::u32 size;
      if (img.find_file(std::string(dir) + "vs3.sdir", &offset, &size)) return path;
    }
  }
  return {};
}

void Game::start_build(const std::string& image) {
  if (building_.load()) return;
  if (build_thread_.joinable()) build_thread_.join();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    lines_.clear();
    error_.clear();
  }
  cancel_ = false;
  finished_ = false;
  build_ok_ = false;
  progress_ = 0.0;
  building_ = true;
  build_thread_ = std::thread([this, image] {
    installer::Reporter report;
    report.line = [this](const std::string& line) {
      std::lock_guard<std::mutex> lock(mutex_);
      lines_.push_back(line);
    };
    report.progress = [this](double f) { progress_ = f; };
    std::string cxx, error;
    bool ok = installer::find_compiler(package_, "", report, &cxx, &error);
    if (ok) {
      installer::BuildOptions options;
      options.cancel = &cancel_;
      ok = installer::install_game(package_, info(), image, cxx, options, report, &error);
    }
    {
      std::lock_guard<std::mutex> lock(mutex_);
      error_ = ok ? std::string() : error;
    }
    build_ok_ = ok;
    finished_ = true;
    building_ = false;
  });
}

void Game::cancel_build() { cancel_ = true; }

std::vector<std::string> Game::build_lines() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return lines_;
}

std::string Game::build_error() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return error_;
}

}  // namespace vs4e
