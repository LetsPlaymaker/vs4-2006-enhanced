// SPDX-License-Identifier: GPL-3.0-or-later
#include "titles.h"

#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <initializer_list>
#include <set>
#include <utility>
#include <vector>

#include "disc/disc.h"
#include "disc_files.h"
#include "ppc/memory.h"

namespace vs4_titles {
namespace {

using gekko::u32;
using gekko::u8;

// bmp/halftime.txb: its second picture (256x256, IA4: a byte a pixel, alpha
// in the high nibble, intensity in the low, in tiles of 8x4) holds the
// title in two strips the screen shows one after the other: rows 0-67 (x 0
// to 255 on the screen) and rows 70-137, stretched after it (only lines of
// the frame there: letters would smear). "Half time" stands at x 19 to 259
// (its last columns in the second strip), its capital 29 rows high (31-59),
// the small letters 20 (40-59) and 24 wide, in strokes 6 wide and 4 high,
// 6 apart; each letter is lit on its top and left edge, shaded on its bottom
// and right one. Lines of the title's frame run above the small letters
// (rows 30-31, 34-35) from x 53. "Extra time" fits the first strip with the
// letters 4 apart (x 17 to 254): E (24 wide), x, t and r drawn in the
// lettering, the a and t, i, m, e copied from the game's.
constexpr u32 kPicture = 1, kSize = 256;
constexpr u8 kBack = 0x90, kWhite = 0xFF, kSmall = 0xFE, kLit = 0xFB, kShade = 0xF6, kLine = 0xB6;

struct Picture {
  u8* pixels;
  u8& at(int x, int y) const {
    // The strips side by side: x 0 to 511, y 0 to 67.
    if (x >= 256) {
      x -= 256;
      y += 70;
    }
    const int tile = (y / 4) * (kSize / 8) + x / 8;
    return pixels[tile * 32 + (y % 4) * 8 + x % 8];
  }
};

bool glyph(u8 v) { return v == kWhite || v == kSmall || v == kLit || v == kShade; }

struct Rect {
  int x, y, w, h;
};

// A letter's strokes filled, its edges lit and shaded.
void letter(const Picture& out, int x0, u8 fill, std::initializer_list<Rect> strokes) {
  std::set<std::pair<int, int>> in;
  int left = 512, right = 0, top = 68, bottom = 0;
  for (const Rect& r : strokes)
    for (int x = x0 + r.x; x < x0 + r.x + r.w; ++x)
      for (int y = r.y; y < r.y + r.h; ++y) {
        in.insert({x, y});
        left = std::min(left, x), right = std::max(right, x), top = std::min(top, y), bottom = std::max(bottom, y);
      }
  auto has = [&](int x, int y) { return in.count({x, y}) != 0; };
  for (int x = left - 1; x <= right + 1; ++x)
    for (int y = top - 1; y <= bottom + 1; ++y) {
      if (has(x, y)) out.at(x, y) = fill;
      else if (has(x - 1, y) || has(x, y - 1) || has(x - 1, y - 1)) out.at(x, y) = kShade;
      else if (has(x + 1, y) || has(x, y + 1) || has(x + 1, y + 1) || has(x - 1, y + 1) || has(x + 1, y - 1))
        out.at(x, y) = kLit;
    }
}

// A small letter's strokes by its five bands of 4 rows (from row 40).
Rect band(int b, int x, int w) { return {x, 40 + 4 * b, w, 4}; }

struct State {
  u32 entry = 0;
  u32 game_offset = 0, game_size = 0;
  u32 ours_offset = 0, ours_size = 0;
} g_state;

}  // namespace

// The line-up's screen before the match (patches.cpp: the game's SUSPENSION
// screen, its card game's, opened for the line-up): its title "Line Up" in
// place of "Suspension". bmp/mem_change_top_sus.txb is one picture (256x256,
// RGB5A3: two bytes a pixel, in tiles of 4x4) with the title in two strips
// shown one after the other: rows 28-65 (x 0 to 255) and the same 72 rows
// lower. The capital S stands at x 18 to 48 (its fill 19-47, rows 31-59;
// strokes 6 wide and 4 high), the small letters 26 wide (rows 39-60), 4
// apart, each lit (BFFF) on its top and left edge, shaded (FDEF) on its
// bottom and right one. The frame's lines run above the small letters (rows
// 30-31, 34-35, from x 53) and below all (64-65); a bar (2 wide, rows 36-63)
// closes the box after the word, a line from its middle (48-49) on to the
// right. "Line Up" fits the first strip: L and U drawn in the lettering, i,
// n, e and p copied from "Suspension", a space of 12; the second strip only
// lines. Under the letters taken away the background is CHANGE PLAYERS'
// (mem_change_top_cha.txb, the same picture with other letters), else the
// row's nearest.
namespace {

constexpr u32 kTitleSize = 256, kTitleBytes = kTitleSize * kTitleSize * 2;
constexpr int kStrip2 = 72;  // the second strip's rows below the first's
constexpr gekko::u16 kFill = 0xFFFF, kLitEdge = 0xBFFF, kShadeEdge = 0xFDEF;

struct Rgb5a3 {
  u8* bytes;
  u8* at(int x, int y) const {
    const int tile = (y / 4) * (kTitleSize / 4) + x / 4;
    return bytes + (tile * 16 + (y % 4) * 4 + x % 4) * 2;
  }
  gekko::u16 get(int x, int y) const { return ppc::load_be<gekko::u16>(at(x, y)); }
  void set(int x, int y, gekko::u16 v) const { ppc::store_be<gekko::u16>(at(x, y), v); }
};

// Background: neither the letters (white, lit, shaded) nor the frame (grey).
bool background(gekko::u16 v) {
  if (!(v & 0x8000)) return true;
  const int r = (v >> 10 & 31) * 8, g = (v >> 5 & 31) * 8, b = (v & 31) * 8;
  if (r > 200 && g > 200 && b > 200) return false;
  if (r > 180 && g < 150) return false;
  if (b > 180 && g > 180 && r < 150) return false;
  if (std::abs(r - g) < 20 && std::abs(g - b) < 20 && r > 140) return false;
  return true;
}

bool make_line_up(const Rgb5a3& sus, const Rgb5a3& cha, const Rgb5a3& out) {
  // As known: the S's corner and fill, a small letter's edge, the lines.
  if (sus.get(18, 30) != kLitEdge || sus.get(30, 45) != kFill || sus.get(30, 60) != kShadeEdge ||
      sus.get(53, 40) != kLitEdge || background(sus.get(100, 30)) || background(sus.get(49, 115)) ||
      !background(sus.get(100, 37)))
    return false;
  auto ground = [&](int x, int y) -> gekko::u16 {
    if (background(sus.get(x, y))) return sus.get(x, y);
    if (background(cha.get(x, y))) return cha.get(x, y);
    for (int d = 1; d < static_cast<int>(kTitleSize); ++d)
      for (int xx : {x - d, x + d})
        if (xx >= 0 && xx < static_cast<int>(kTitleSize) && background(sus.get(xx, y))) return sus.get(xx, y);
    return sus.get(x, y);
  };
  for (int y = 28; y < 64; ++y)
    for (int x = 14; x < 256; ++x) out.set(x, y, ground(x, y));
  for (int y = 28 + kStrip2; y < 64 + kStrip2; ++y)
    for (int x = 0; x < 256; ++x) out.set(x, y, ground(x, y));
  // The frame: lines as the game's in the same row (x 100: a line in both).
  auto line = [&](int y, int x0, int x1, int from_y) {
    for (int x = x0; x <= x1; ++x) out.set(x, y, sus.get(100, from_y));
  };
  for (int y : {30, 31, 34, 35}) {
    line(y, 53, 128, y);
    line(y, 168, 255, y);
  }
  for (int y : {30, 31, 34, 35, 48, 49}) line(y + kStrip2, 0, 255, y + kStrip2);
  for (int y = 36; y < 64; ++y) {
    out.set(198, y, sus.get(49, y + kStrip2));
    out.set(199, y, sus.get(50, y + kStrip2));
  }
  for (int y : {48, 49}) line(y, 200, 255, y + kStrip2);
  // i, n, e, p from "Suspension" (rows 38-61, with their edges).
  auto copy = [&](int first, int last, int to) {
    for (int y = 38; y < 62; ++y)
      for (int x = first; x <= last; ++x) out.set(x - first + to, y, sus.get(x, y));
  };
  copy(233, 240, 53);
  copy(173, 198, 65);
  copy(143, 168, 95);
  copy(113, 138, 168);
  // L and U: filled strokes, the edges lit and shaded.
  auto capital = [&](int x0, std::initializer_list<Rect> strokes) {
    std::set<std::pair<int, int>> in;
    for (const Rect& r : strokes)
      for (int x = x0 + r.x; x < x0 + r.x + r.w; ++x)
        for (int y = r.y; y < r.y + r.h; ++y) in.insert({x, y});
    auto has = [&](int x, int y) { return in.count({x, y}) != 0; };
    for (int x = x0 - 1; x <= x0 + 29; ++x)
      for (int y = 30; y <= 60; ++y) {
        if (has(x, y)) out.set(x, y, kFill);
        else if (has(x - 1, y) || has(x, y - 1) || has(x - 1, y - 1)) out.set(x, y, kShadeEdge);
        else if (has(x + 1, y) || has(x, y + 1) || has(x + 1, y + 1) || has(x - 1, y + 1) || has(x + 1, y - 1))
          out.set(x, y, kLitEdge);
      }
  };
  capital(19, {{0, 31, 6, 29}, {0, 56, 29, 4}});
  capital(134, {{0, 31, 6, 29}, {23, 31, 6, 29}, {0, 56, 29, 4}});
  return true;
}

bool prepare_line_up(u8* base, const disc::Image& disc) {
  std::vector<u8> sus, cha;
  if (!disc.read_file("bmp/mem_change_top_sus.txb", &sus) || !disc.read_file("bmp/mem_change_top_cha.txb", &cha))
    return false;
  auto picture = [](const std::vector<u8>& bytes) {
    return bytes.size() >= 0x40 + kTitleBytes && ppc::load_be<u32>(bytes.data() + 0x20) == kTitleBytes &&
           ppc::load_be<u32>(bytes.data() + 0x24) == kTitleSize && ppc::load_be<u32>(bytes.data() + 0x28) == kTitleSize &&
           ppc::load_be<u32>(bytes.data() + 0x2C) == 5;
  };
  if (!picture(sus) || !picture(cha)) return false;
  std::vector<u8> made = sus;
  if (!make_line_up(Rgb5a3{sus.data() + 0x40}, Rgb5a3{cha.data() + 0x40}, Rgb5a3{made.data() + 0x40})) {
    std::fprintf(stderr, "[vs4] line-up's title: the suspension's is not as known, not made\n");
    return false;
  }
  return vs4_disc_files::replace(base, disc, "bmp/mem_change_top_sus.txb", std::move(made));
}

}  // namespace

bool prepare(u8* base, const disc::Image& disc) {
  if (!prepare_line_up(base, disc)) std::fprintf(stderr, "[vs4] line-up's title: not made\n");
  const char* path = "bmp/halftime.txb";
  std::vector<u8> bytes;
  const u32 entry = vs4_disc_files::entry(base, disc, path);
  if (!entry || !disc.read_file(path, &bytes) || bytes.size() < 0x40) return false;
  // The pictures one after the other: each a header of 0x20 bytes (its
  // size, width, height, format) and its bytes.
  u32 at = 0x20;
  for (u32 i = 0; i < kPicture && at + 0x20 <= bytes.size(); ++i) at += 0x20 + ppc::load_be<u32>(bytes.data() + at);
  if (at + 0x20 + kSize * kSize > bytes.size() || ppc::load_be<u32>(bytes.data() + at + 4) != kSize ||
      ppc::load_be<u32>(bytes.data() + at + 8) != kSize || ppc::load_be<u32>(bytes.data() + at + 12) != 2)
    return false;
  const std::vector<u8> game(bytes.begin() + at + 0x20, bytes.begin() + at + 0x20 + kSize * kSize);
  std::vector<u8> made = game;
  const Picture src{const_cast<u8*>(game.data())}, out{made.data()};
  if (src.at(20, 40) != kWhite || src.at(55, 41) != kSmall || src.at(5, 5) != kBack || src.at(264, 40) != kLine) {
    std::fprintf(stderr, "[vs4] extra time's title: the half time's is not as known, not made\n");
    return false;
  }
  // The words away (the frame's lines stay, those above them from the E on).
  for (int x = 10; x < 262; ++x)
    for (int y = 29; y < 62; ++y)
      if (glyph(src.at(x, y))) out.at(x, y) = kBack;
  for (int x = 46; x < 53; ++x)
    for (int y : {30, 31, 34, 35}) out.at(x, y) = kLine;
  // a, t, i, m and e from the game's (by their filled columns, with their
  // edges).
  auto copy = [&](int first, int last, int to) {
    for (int x = first - 1; x <= last + 1; ++x)
      for (int y = 29; y < 62; ++y) out.at(x - first + to, y) = src.at(x, y);
  };
  copy(54, 77, 129);
  copy(158, 181, 161);
  copy(188, 193, 189);
  copy(202, 229, 199);
  copy(236, 259, 231);
  // E, x, t, r.
  letter(out, 17, kWhite, {{0, 31, 24, 4}, {0, 31, 6, 29}, {0, 43, 20, 4}, {0, 56, 24, 4}});
  letter(out, 45, kSmall, {band(0, 0, 6), band(0, 18, 6), band(1, 6, 12), band(2, 9, 6), band(3, 6, 12), band(4, 0, 6), band(4, 18, 6)});
  letter(out, 73, kSmall, {band(0, 0, 24), band(1, 9, 6), band(2, 9, 6), band(3, 9, 6), band(4, 9, 6)});
  letter(out, 101, kSmall, {band(0, 0, 24), band(1, 0, 6), band(1, 18, 6), band(2, 0, 24), band(3, 0, 6), band(3, 12, 6),
                            band(4, 0, 6), band(4, 18, 6)});
  std::copy(made.begin(), made.end(), bytes.begin() + at + 0x20);
  g_state.entry = entry;
  g_state.game_offset = ppc::load_be<u32>(base + entry + 4);
  g_state.game_size = ppc::load_be<u32>(base + entry + 8);
  g_state.ours_size = static_cast<u32>(bytes.size());
  g_state.ours_offset = vs4_disc_files::add(disc, std::move(bytes));
  if (!g_state.ours_offset) g_state.entry = 0;
  return g_state.entry != 0;
}

void on_frame(u8* base, bool extra_time) {
  if (!g_state.entry) return;
  // By the table itself (a save state may have either).
  const u32 offset = extra_time ? g_state.ours_offset : g_state.game_offset;
  if (ppc::load_be<u32>(base + g_state.entry + 4) == offset) return;
  vs4_disc_files::point(base, g_state.entry, offset, extra_time ? g_state.ours_size : g_state.game_size);
}

}  // namespace vs4_titles
