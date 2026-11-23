// SPDX-License-Identifier: GPL-3.0-or-later

#include "rev_a.h"

#include <cctype>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>

#include "disc/disc.h"
#include "os/utf8.h"

namespace vs4_rev_a {

namespace {
// Its main.dol's SHA-1.
constexpr const char* kDolSha1 = "bcb3003741d79a98ba5ad6a724044742ef0de06f";

bool is_rev_a(disc::Image& img, const std::string& path) {
  return img.open(path, nullptr) && img.game_id() == "GVSJ8P" && disc::dol_sha1(img) == kDolSha1;
}
}  // namespace

std::string find(const std::string& game_image) {
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path own = os::utf8_path(game_image);
  for (const auto& entry : fs::directory_iterator(own.parent_path(), ec)) {
    if (!entry.is_regular_file(ec) || fs::equivalent(entry.path(), own, ec)) continue;
    std::string ext = os::utf8(entry.path().extension());
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext != ".iso" && ext != ".gcm" && ext != ".bin") continue;
    disc::Image img;
    const std::string path = os::utf8(entry.path());
    if (is_rev_a(img, path)) return path;
  }
  return {};
}

const disc::Image* image(const disc::Image& disc) {
  static bool searched = false;
  static std::unique_ptr<disc::Image> found;
  if (searched) return found.get();
  searched = true;
  const std::string path = find(disc.path());
  if (path.empty()) return nullptr;
  auto img = std::make_unique<disc::Image>();
  if (!is_rev_a(*img, path)) return nullptr;
  std::fprintf(stderr, "[vs4] Virtua Striker 4 (Rev A) beside the game: %s\n", path.c_str());
  found = std::move(img);
  return found.get();
}

}  // namespace vs4_rev_a
