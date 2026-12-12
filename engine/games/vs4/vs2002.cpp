// SPDX-License-Identifier: GPL-3.0-or-later
#include "vs2002.h"

#include <cctype>
#include <cstdint>
#include <filesystem>
#include <system_error>

#include "disc/disc.h"
#include "os/utf8.h"

namespace vs4_vs2002 {

std::string find_music(const std::string& game_image, std::string* root) {
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path own = os::utf8_path(game_image);
  for (const auto& entry : fs::directory_iterator(own.parent_path(), ec)) {
    if (!entry.is_regular_file(ec) || fs::equivalent(entry.path(), own, ec)) continue;
    std::string ext = os::utf8(entry.path().extension());
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext != ".iso" && ext != ".gcm" && ext != ".ciso") continue;
    disc::Image img;
    const std::string path = os::utf8(entry.path());
    if (!img.open(path, nullptr) || img.game_id().compare(0, 3, "GVS") != 0) continue;
    for (const char* dir : {"vs3us/", "vs3/", "vs3eu/", "vs3jp/"}) {
      std::uint64_t offset = 0;
      std::uint32_t size = 0;
      if (img.find_file(std::string(dir) + "sound/BGM/OutGame/sel_lp.adp", &offset, &size)) {
        if (root) *root = dir;
        return path;
      }
    }
  }
  return {};
}

}  // namespace vs4_vs2002
