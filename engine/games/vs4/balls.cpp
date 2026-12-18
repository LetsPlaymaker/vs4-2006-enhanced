// SPDX-License-Identifier: GPL-3.0-or-later
#include "balls.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "disc/disc.h"
#include "disc_files.h"
#include "ppc/memory.h"

namespace vs4_balls {

namespace {

using gekko::u16;
using gekko::u32;
using gekko::u8;

constexpr const char* kSheet = "other/ot_cmn/ot_cmn.tpl";
constexpr u32 kCMPR = 0xE;
constexpr int kTelstar[] = {34, 36};  // the sheet's pictures of the ball

u32 g_entry = 0;               // the game's file table entry of the sheet
u32 g_own_offset = 0, g_own_size = 0;
u32 g_turned_offset = 0;       // the turned copy past the image's end (0: none)
bool g_wanted = false;

// An RGB565 colour with its brightness turned (255 - Y), its colour kept:
// each channel moved by the same amount.
u16 turned(u16 c) {
  const int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
  const double r8 = (r << 3) | (r >> 2), g8 = (g << 2) | (g >> 4), b8 = (b << 3) | (b >> 2);
  const double d = 255.0 - 2.0 * (0.299 * r8 + 0.587 * g8 + 0.114 * b8);
  const auto back = [&](double v, int top) { return static_cast<int>(std::lround(std::clamp(v + d, 0.0, 255.0) * top / 255.0)); };
  return static_cast<u16>((back(r8, 31) << 11) | (back(g8, 63) << 5) | back(b8, 31));
}

// A CMPR block of 4x4 (two colours, then 2 bits a pixel): both colours
// turned. The turn is the same for every point between them, so the
// colours the block mixes from them are turned as well; only their order
// tells four colours (c0 > c1) from three and clear (c0 <= c1), so they are
// swapped, with the pixels' choices, where the turn reversed it.
void turn_block(u8* p) {
  const u16 c0 = ppc::load_be<u16>(p), c1 = ppc::load_be<u16>(p + 2);
  u32 idx = ppc::load_be<u32>(p + 4);
  u16 n0 = turned(c0), n1 = turned(c1);
  if (c0 > c1) {  // four colours: 0, 1 the ends, 2 and 3 between
    if (n0 == n1) {
      idx = 0;  // all four the same colour now
    } else if (n0 < n1) {
      std::swap(n0, n1);
      idx ^= 0x55555555u;  // 0 <-> 1, 2 <-> 3
    }
  } else if (n0 > n1) {  // three and clear: 0, 1 the ends, 2 halfway, 3 clear
    std::swap(n0, n1);
    u32 swapped = 0;
    for (int i = 0; i < 16; ++i) {
      u32 k = (idx >> (2 * i)) & 3u;
      if (k < 2) k ^= 1u;
      swapped |= k << (2 * i);
    }
    idx = swapped;
  }
  ppc::store_be<u16>(p, n0);
  ppc::store_be<u16>(p + 2, n1);
  ppc::store_be<u32>(p + 4, idx);
}

void point(u8* base) {
  if (!g_entry) return;
  if (g_wanted && g_turned_offset) vs4_disc_files::point(base, g_entry, g_turned_offset, g_own_size);
  else vs4_disc_files::point(base, g_entry, g_own_offset, g_own_size);
}

}  // namespace

void prepare(u8* base, const disc::Image& disc) {
  std::vector<u8> sheet;
  g_entry = vs4_disc_files::entry(base, disc, kSheet);
  if (!g_entry || !disc.read_file(kSheet, &sheet) || sheet.size() < 4) {
    std::fprintf(stderr, "[vs4] Telstar (Inv.): %s not found\n", kSheet);
    return;
  }
  g_own_offset = ppc::load_be<u32>(base + g_entry + 4);
  g_own_size = ppc::load_be<u32>(base + g_entry + 8);
  const u32 count = ppc::load_be<u32>(sheet.data());
  if (count > 0x100 || 4 + 16 * static_cast<std::size_t>(count) > sheet.size()) return;
  // A picture's bytes reach to the next picture's (its mipmaps with it).
  auto offset_of = [&](u32 i) { return ppc::load_be<u32>(sheet.data() + 4 + 16 * i + 4); };
  int done = 0;
  for (const int i : kTelstar) {
    if (static_cast<u32>(i) + 1 >= count || ppc::load_be<u32>(sheet.data() + 4 + 16 * i) != kCMPR) continue;
    const u32 from = offset_of(static_cast<u32>(i)), to = offset_of(static_cast<u32>(i) + 1);
    if (from >= to || to > sheet.size() || (to - from) % 8 != 0) continue;
    for (u32 at = from; at < to; at += 8) turn_block(sheet.data() + at);
    ++done;
  }
  if (done != 2) {
    std::fprintf(stderr, "[vs4] Telstar (Inv.): the ball's pictures not found\n");
    return;
  }
  g_turned_offset = vs4_disc_files::add(disc, std::move(sheet));
  point(base);
}

void set_inverted(u8* base, bool on) {
  g_wanted = on;
  point(base);
}

}  // namespace vs4_balls
