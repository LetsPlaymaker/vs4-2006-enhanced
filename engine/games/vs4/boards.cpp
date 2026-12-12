// SPDX-License-Identifier: GPL-3.0-or-later
#include "boards.h"

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "disc/disc.h"
#include "disc_files.h"
#include "rev_a.h"

namespace vs4_boards {

namespace {

// The sheets the game chooses from, in its table's order.
constexpr const char* kSheets[] = {"adv", "adv_jpn", "adv_kaigai", "adv_kaigaijpn", "adv_asia", "adv_sega"};
// 2002's for each (texture/kanban/<name>_rgb565.gct): the sponsors' for the
// sponsors', the Japanese team's (Samurai, adidas) with Japan playing.
constexpr const char* k2002[] = {"adv", "advjpn_e", "adv", "advjpn", "adv", "advsega"};
constexpr std::size_t kHeader = 32;  // the .tpl's header before the pixels

std::string sheet_path(const char* name) { return std::string("stgtex/") + name + ".tpl"; }

}  // namespace

bool apply(gekko::u8* base, const disc::Image& disc, int boards) {
  const disc::Image* rev_a = vs4_rev_a::image(disc);
  if (boards <= 0 || boards > 4) return rev_a != nullptr;
  int done = 0;
  for (int i = 0; i < 6; ++i) {
    std::vector<gekko::u8> own;
    if (!disc.read_file(sheet_path(kSheets[i]), &own) || own.size() <= kHeader) continue;
    std::vector<gekko::u8> bytes;
    if (boards == 1) {
      if (!rev_a || !rev_a->read_file(sheet_path(kSheets[i]), &bytes)) continue;
    } else if (boards == 3) {
      if (!disc.read_file(sheet_path("adv_sega"), &bytes)) continue;
    } else {
      std::vector<gekko::u8> pixels;
      const std::string name = boards == 2 ? k2002[i] : "advsonic_e";
      if (!disc.read_file("texture/kanban/" + name + "_rgb565.gct", &pixels)) continue;
      bytes.assign(own.begin(), own.begin() + kHeader);
      bytes.insert(bytes.end(), pixels.begin(), pixels.end());
    }
    if (bytes.size() != own.size()) continue;  // the same picture, its mipmaps too
    if (vs4_disc_files::replace(base, disc, sheet_path(kSheets[i]), std::move(bytes))) ++done;
  }
  static constexpr const char* kNames[] = {"", "2005", "2002", "SEGA", "Sonic"};
  std::fprintf(stderr, "[vs4] ad boards %s: %d of 6 sheets\n", kNames[boards], done);
  return rev_a != nullptr;
}

}  // namespace vs4_boards
