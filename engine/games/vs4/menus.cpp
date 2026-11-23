// SPDX-License-Identifier: GPL-3.0-or-later

#include "menus.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "disc/disc.h"
#include "ppc/memory.h"
#include "shirts.h"
#include "teams.h"
#include "voices.h"
#include "ppc_recomp_shared.h"

namespace vs4_menus {

namespace {

using gekko::u16;
using gekko::u32;
using gekko::u8;

constexpr u32 kR13 = 0x80684B40;
constexpr u32 kMode = kR13 - 0xD00;    // MMD_*: 7 the start menu (our main menu), 10 the league
constexpr u32 kScreen = kR13 - 0xCF4;  // SMD_*
constexpr u32 kMainMenu = 7, kLeague = 10;
constexpr u32 kLeagueTop = 38, kTeamChoice = 39, kTable = 40;
constexpr u32 kLeagueRecord = kR13 - 0x428;  // +8 the number of teams
constexpr u32 kText = 0x8048DD78;            // the text's state: +8 the line's y, +0x10 its colour (RGBA)

// Our spare memory, after the shirts' and the teams'.
constexpr u32 kSpare = ppc::MEM1_CACHED | (0x01800000 + vs4_shirts::kSpareMemory + vs4_teams::kSpareMemory);
constexpr u32 kRecord = kSpare;            // a sprite being queued (0x58 bytes)
constexpr u32 kPanel = kSpare + 0x100;     // 8x8 RGB5A3, black at 5/7
constexpr u32 kHeading = kSpare + 0x200;   // the heading's text (up to 0x40 bytes)
constexpr u32 kStadium = kSpare + 0x1000;  // 256x256 RGB5A3 (0x20000 bytes)
constexpr u32 kVs2002 = kSpare + 0x21000;  // a CMPR picture (bmp_league.tpl's: 640x448, 0x23000 bytes)
constexpr u32 kVs2002Room = 0x40000;
static_assert(kLeagueText == kSpare + 0x80000 && kVs2002 + kVs2002Room <= kLeagueText, "the league's texts in our spare memory");

constexpr u32 kRGB5A3 = 5, kCMPR = 14;

struct Picture {
  u32 at = 0;
  u32 format = 0;
  u16 width = 0, height = 0;
  bool ok = false;
};
Picture g_stadium, g_vs2002, g_panel;

// The top row of text (y) of the last frame, and of this one so far.
float g_top_before = 1e9f, g_top_now = 1e9f;
bool g_drawing_heading = false;  // our heading is being drawn (not the screen's top row)

float load_float(const u8* base, u32 at) {
  const u32 bits = ppc::load_be<u32>(base + at);
  float f;
  std::memcpy(&f, &bits, 4);
  return f;
}

void store_float(u8* base, u32 at, float f) {
  u32 bits;
  std::memcpy(&bits, &f, 4);
  ppc::store_be<u32>(base + at, bits);
}

// Which screen is made nicer: 0 none, else its kind.
enum class Screen { none, main_menu, league_top, team_choice, table };
Screen screen_now(const u8* base) {
  const u32 mode = ppc::load_be<u32>(base + kMode);
  if (mode == kMainMenu) return Screen::main_menu;
  if (mode != kLeague) return Screen::none;
  switch (ppc::load_be<u32>(base + kScreen)) {
    case kLeagueTop: return Screen::league_top;
    case kTeamChoice: return Screen::team_choice;
    case kTable: return Screen::table;
    default: return Screen::none;
  }
}

// Queues a picture (or part of it, u/v 0 to 1) over x0,y0-x1,y1 of the
// 640x480 screen, at depth z (the greater, the further behind).
void queue(::ppc::Context& ctx, u8* base, const Picture& p, float x0, float y0, float x1, float y1, float z) {
  if (!p.ok) return;
  std::memset(base + kRecord, 0, 0x58);
  ppc::store_be<u32>(base + kRecord + 0x00, 0x00010200);  // an id, as the text's (0x0001xxxx)
  store_float(base, kRecord + 0x04, x0);
  store_float(base, kRecord + 0x08, y0);
  store_float(base, kRecord + 0x0C, z);
  store_float(base, kRecord + 0x10, (x1 - x0) / p.width);
  store_float(base, kRecord + 0x14, (y1 - y0) / p.height);
  store_float(base, kRecord + 0x18, 0.0f);
  store_float(base, kRecord + 0x1C, 0.0f);
  store_float(base, kRecord + 0x20, 1.0f);
  store_float(base, kRecord + 0x24, 1.0f);
  store_float(base, kRecord + 0x2C, 1.0f);
  ppc::store_be<u32>(base + kRecord + 0x30, 0x00800005);
  ppc::store_be<u32>(base + kRecord + 0x38, 0xFFFFFFFF);
  ppc::store_be<u32>(base + kRecord + 0x40, p.format);
  ppc::store_be<u16>(base + kRecord + 0x44, p.width);
  ppc::store_be<u16>(base + kRecord + 0x46, p.height);
  ppc::store_be<u32>(base + kRecord + 0x48, p.at);
  const ::ppc::Context saved = ctx;
  ctx.gpr[3] = kRecord;
  guest::fn_801058C4(ctx, base);
  ctx = saved;
}

void panel(::ppc::Context& ctx, u8* base, float x0, float y0, float x1, float y1) {
  queue(ctx, base, g_panel, x0, y0, x1, y1, 0.5f);
}

// The screen's heading in the picture's orange band at the top (Virtua
// Striker 2002's league background: y 25 to 67), drawn as the table draws a
// cell's text (fn_80189D78: r3 r4 the cell's top left, r5 the text, r6 r7 no
// box and no frame, r8 r9 its size; the text is centred in it), at once.
void heading_text(::ppc::Context& ctx, u8* base, const char* text) {
  const std::size_t n = std::min<std::size_t>(std::strlen(text), 0x3F);
  std::memset(base + kHeading, 0, 0x40);
  std::memcpy(base + kHeading, text, n);
  const ::ppc::Context saved = ctx;
  ctx.gpr[3] = 320 - 200;
  ctx.gpr[4] = 46 - 17 - 2;
  ctx.gpr[5] = kHeading;
  ctx.gpr[6] = 0;
  ctx.gpr[7] = 0;
  ctx.gpr[8] = 400;
  ctx.gpr[9] = 34;
  g_drawing_heading = true;
  guest::fn_80189D78(ctx, base);
  g_drawing_heading = false;
  ctx = saved;
}

}  // namespace

void prepare(u8* base, const disc::Image& disc) {
  if (ppc::g_mem1_size < (kSpare & ~ppc::MEM1_CACHED) + kSpareMemory) {
    std::fprintf(stderr, "[vs4] menus: no spare memory, plain menus\n");
    return;
  }
  // The panel: black, 5/7 opaque (RGB5A3 0AAA RRRR GGGG BBBB).
  for (u32 i = 0; i < 64; ++i) ppc::store_be<u16>(base + kPanel + 2 * i, 0x5000);
  g_panel = {kPanel, kRGB5A3, 8, 8, true};
  // The stadium: a TXBN file, its picture's size and format at +0x24/+0x28/
  // +0x2C, its texels from +0x40.
  std::vector<u8> file;
  if (disc.read_file("bmp/versus_stage.txb", &file) && file.size() >= 0x40 + 0x20000 && std::memcmp(file.data(), "TXBN", 4) == 0 &&
      ppc::load_be<u32>(file.data() + 0x24) == 256 && ppc::load_be<u32>(file.data() + 0x28) == 256 &&
      ppc::load_be<u32>(file.data() + 0x2C) == kRGB5A3) {
    std::memcpy(base + kStadium, file.data() + 0x40, 0x20000);
    g_stadium = {kStadium, kRGB5A3, 256, 256, true};
  }
  // Virtua Striker 2002's league background: bmp_league.tpl (a count, then
  // 16 bytes a picture: format, offset, width and height), picture 1.
  std::string root;
  if (const std::string path = vs4_voices::vs2002_image(disc, &root); !path.empty()) {
    disc::Image vs2002;
    std::vector<u8> tpl;
    if (vs2002.open(path, nullptr) && vs2002.read_file(root + "bmp/bmp_league.tpl", &tpl) && tpl.size() >= 0x24 &&
        ppc::load_be<u32>(tpl.data()) > 1) {
      const u8* e = tpl.data() + 4 + 16;
      const u32 format = ppc::load_be<u32>(e), offset = ppc::load_be<u32>(e + 4);
      const u16 w = ppc::load_be<u16>(e + 8), h = ppc::load_be<u16>(e + 10);
      const u32 bytes = w * ((h + 7u) & ~7u) / 2;  // CMPR: 4 bits a texel, in 8x8 blocks
      if (format == kCMPR && w % 8 == 0 && w <= 1024 && h <= 1024 && bytes <= kVs2002Room && offset + bytes <= tpl.size()) {
        std::memcpy(base + kVs2002, tpl.data() + offset, bytes);
        g_vs2002 = {kVs2002, kCMPR, w, h, true};
      }
    }
  }
  std::fprintf(stderr, "[vs4] menus: backgrounds: stadium %s, Virtua Striker 2002's league %s\n", g_stadium.ok ? "yes" : "no",
               g_vs2002.ok ? "yes" : "no");
}

void before_update(::ppc::Context& ctx, u8* base) {
  g_top_before = g_top_now;
  g_top_now = 1e9f;
  const Screen s = screen_now(base);
  if (s == Screen::none) return;
  const Picture& league = g_vs2002.ok ? g_vs2002 : g_stadium;
  // Behind everything: the picture over the whole screen.
  queue(ctx, base, s == Screen::main_menu ? g_stadium : league, 0, 0, 640, 480, 0.9f);
  switch (s) {
    case Screen::main_menu:
      panel(ctx, base, 36, 38, 146, 78);    // MAIN MENU
      panel(ctx, base, 240, 76, 370, 166);  // its entries
      panel(ctx, base, 60, 406, 580, 449);  // what the entry does
      break;
    case Screen::league_top:
      panel(ctx, base, 150, 238, 490, 291);
      break;
    case Screen::team_choice:
      panel(ctx, base, 30, 78, 610, 466);
      break;
    case Screen::table: {
      // The table (fn_80161620): (n + 1) rows of 28, n * 48 + 232 wide (with
      // the column of goals, recomp.toml), around x 320, y 210.
      const u32 league_record = ppc::load_be<u32>(base + kLeagueRecord);
      const int n = league_record ? std::clamp(static_cast<int>(static_cast<gekko::s16>(ppc::load_be<u32>(base + league_record + 8))), 2, 8) : 2;
      const float w = static_cast<float>(n * 48 + 232), h = static_cast<float>((n + 1) * 28);
      panel(ctx, base, 320 - w / 2 - 12, 210 - h / 2 - 12, 320 + w / 2 + 12, 210 + h / 2 + 12);
      panel(ctx, base, 150, 423, 490, 466);  // the hint below
      break;
    }
    case Screen::none:
      break;
  }
  const ::ppc::Context saved = ctx;
  guest::fn_80105214(ctx, base);
  ctx = saved;
  if (s == Screen::league_top) heading_text(ctx, base, "LEAGUE");
  else if (s == Screen::team_choice) heading_text(ctx, base, "TEAM SELECT");
  else if (s == Screen::table) heading_text(ctx, base, "TABLE");
}

bool heading(const u8* base) {
  if (g_drawing_heading) return false;
  if (screen_now(base) == Screen::none || screen_now(base) == Screen::league_top) return false;
  const float y = load_float(base, kText + 8);
  g_top_now = std::min(g_top_now, y);
  return y < g_top_before + 2.0f;
}

}  // namespace vs4_menus
