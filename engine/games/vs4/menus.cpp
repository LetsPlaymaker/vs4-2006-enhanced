// SPDX-License-Identifier: GPL-3.0-or-later

#include "menus.h"

#include <algorithm>
#include <iterator>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "disc/disc.h"
#include "flags_big_data.h"
#include "league.h"
#include "panels.h"
#include "random_menu.h"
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
constexpr u32 kBlack = kSpare + 0x800;     // 7 8x8 RGB5A3, black of opacity 1-7 (to 0xB80)
constexpr u32 kStadium = kSpare + 0x1000;  // 256x256 RGB5A3 (0x20000 bytes)
constexpr u32 kVs2002 = kSpare + 0x21000;  // a CMPR picture (bmp_league.tpl's: 640x448, 0x23000 bytes)
constexpr u32 kVs2002Room = 0x23000;  // 640x448 CMPR
// Its titles (bmp_league.tpl's picture 2, IA4 456x80: "LEAGUE CHART
// PLAYOFF" over "STATS PER COUNTRY"; LEAGUE CHART x 0-284, y 0-36).
constexpr u32 kTitles = kSpare + 0x44000, kTitlesRoom = 0xA000;
constexpr u32 kIA4 = 2;
// The league table's dress: its colours' tiles (8x8 RGB5A3, 0x80 bytes each)
// and the flags' atlas (bmp/country.txb as teams.h made it: 256x256 RGB5A3,
// 20x16 a cell, vs4_panels::atlas_cell).
constexpr u32 kTints = kSpare + 0x300;     // kTintCount tiles, to 0x800
constexpr u32 kFlags = kSpare + 0x5F000;   // 0x20000 bytes, up to the league's texts
// SCENARIOS' flags at 60x40 (flags_big_data.h, RGB5A3), kBigFlagRoom each,
// in our memory's last 0x20000 bytes (after the league's texts, the
// replay's ring and the more numbers: to kLeagueText + 0x80000).
constexpr u32 kBigFlagsAt = kSpare + 0x100000, kBigFlagRoom = 0x1400;
static_assert(kBigFlagsAt >= vs4_menus::kLeagueText + 0x80000, "the big flags after the league's memory");
static_assert(kBigFlagsAt + kBigFlagRoom * std::size(vs4_menus::kBigFlags) <= kSpare + vs4_menus::kSpareMemory, "the big flags in our memory");
static_assert(kVs2002 + kVs2002Room <= kTitles && kTitles + kTitlesRoom <= kFlags && kFlags + 0x20000 <= kLeagueText,
              "the pictures in our spare memory");
static_assert(kLeagueText == kSpare + 0x80000 && kVs2002 + kVs2002Room <= kLeagueText, "the league's texts in our spare memory");

constexpr u32 kRGB5A3 = 5, kCMPR = 14;

struct Picture {
  u32 at = 0;
  u32 format = 0;
  u16 width = 0, height = 0;
  bool ok = false;
};
Picture g_stadium, g_vs2002, g_panel, g_flags, g_titles, g_black[7];
Picture g_big_flags[std::size(vs4_menus::kBigFlags)];
// The tints (RGB5A3 0AAA RRRR GGGG BBBB): a row of every other one, player
// 1's (red, as the game's P1), player 2's (blue), the others' persons
// (green), the first's and the champion's (gold), the headings' (orange).
enum Tint { kRowShade, kTintP1, kTintP2, kTintPerson, kTintFirst, kTintChampion, kTintHeadings, kTintCount };
constexpr u16 kTintColours[kTintCount] = {0x2FFF, 0x3E22, 0x325E, 0x32B4, 0x3EB2, 0x5FC2, 0x4F82};
Picture g_tints[kTintCount];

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
void queue(::ppc::Context& ctx, u8* base, const Picture& p, float x0, float y0, float x1, float y1, float z,
           float u0 = 0, float v0 = 0, float u1 = 1, float v1 = 1) {
  if (!p.ok) return;
  std::memset(base + kRecord, 0, 0x58);
  ppc::store_be<u32>(base + kRecord + 0x00, 0x00010200);  // an id, as the text's (0x0001xxxx)
  store_float(base, kRecord + 0x04, x0);
  store_float(base, kRecord + 0x08, y0);
  store_float(base, kRecord + 0x0C, z);
  // (The scale is the whole picture's: the part u0..u1 then fills x0..x1.)
  store_float(base, kRecord + 0x10, (x1 - x0) / p.width);
  store_float(base, kRecord + 0x14, (y1 - y0) / p.height);
  store_float(base, kRecord + 0x18, u0);
  store_float(base, kRecord + 0x1C, v0);
  store_float(base, kRecord + 0x20, u1);
  store_float(base, kRecord + 0x24, v1);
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
void heading_text(::ppc::Context& ctx, u8* base, const char* text, int x = 320 - 200, int w = 400) {
  const std::size_t n = std::min<std::size_t>(std::strlen(text), 0x3F);
  std::memset(base + kHeading, 0, 0x40);
  std::memcpy(base + kHeading, text, n);
  const ::ppc::Context saved = ctx;
  ctx.gpr[3] = static_cast<u32>(x);
  ctx.gpr[4] = 46 - 17 - 2;
  ctx.gpr[5] = kHeading;
  ctx.gpr[6] = 0;
  ctx.gpr[7] = 0;
  ctx.gpr[8] = static_cast<u32>(w);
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
  for (u32 a = 1; a <= 7; ++a) {  // (RGB5A3 0AAA RRRR GGGG BBBB; 7 opaque: 1RRRRRGGGGGBBBBB)
    const u32 at = kBlack + (a - 1) * 0x80;
    for (u32 i = 0; i < 64; ++i) ppc::store_be<u16>(base + at + 2 * i, static_cast<u16>(a == 7 ? 0x8000 : a << 12));
    g_black[a - 1] = {at, kRGB5A3, 8, 8, true};
  }
  for (int t = 0; t < kTintCount; ++t) {
    const u32 at = kTints + static_cast<u32>(t) * 0x80;
    for (u32 i = 0; i < 64; ++i) ppc::store_be<u16>(base + at + 2 * i, kTintColours[t]);
    g_tints[t] = {at, kRGB5A3, 8, 8, true};
  }
  // The flags' atlas (teams.h has laid it over the disc with the new teams').
  std::vector<u8> flags;
  if (disc.read_file("bmp/country.txb", &flags) && flags.size() >= 0x40 + 0x20000 && std::memcmp(flags.data(), "TXBN", 4) == 0 &&
      ppc::load_be<u32>(flags.data() + 0x24) == 256 && ppc::load_be<u32>(flags.data() + 0x28) == 256 &&
      ppc::load_be<u32>(flags.data() + 0x2C) == kRGB5A3) {
    std::memcpy(base + kFlags, flags.data() + 0x40, 0x20000);
    g_flags = {kFlags, kRGB5A3, 256, 256, true};
  }
  // The big flags: RGB5A3 (opaque: 1 RRRRR GGGGG BBBBB) in 4x4 tiles.
  for (std::size_t f = 0; f < std::size(vs4_menus::kBigFlags); ++f) {
    const u32 at = kBigFlagsAt + static_cast<u32>(f) * kBigFlagRoom;
    const auto* rgb = reinterpret_cast<const u8*>(vs4_menus::kBigFlags[f].rgb);
    u32 o = at;
    for (int ty = 0; ty < vs4_menus::kBigFlagHeight; ty += 4)
      for (int tx = 0; tx < vs4_menus::kBigFlagWidth; tx += 4)
        for (int y = ty; y < ty + 4; ++y)
          for (int x = tx; x < tx + 4; ++x, o += 2) {
            const u8* c = rgb + (y * vs4_menus::kBigFlagWidth + x) * 3;
            ppc::store_be<u16>(base + o, static_cast<u16>(0x8000 | (c[0] >> 3) << 10 | (c[1] >> 3) << 5 | (c[2] >> 3)));
          }
    g_big_flags[f] = {at, kRGB5A3, static_cast<u16>(vs4_menus::kBigFlagWidth), static_cast<u16>(vs4_menus::kBigFlagHeight), true};
  }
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
      if (ppc::load_be<u32>(tpl.data()) > 2) {
        const u8* t = tpl.data() + 4 + 2 * 16;
        const u32 t_format = ppc::load_be<u32>(t), t_offset = ppc::load_be<u32>(t + 4);
        const u16 tw = ppc::load_be<u16>(t + 8), th = ppc::load_be<u16>(t + 10);
        const u32 t_bytes = static_cast<u32>(tw) * th;  // IA4: a byte a texel, in 8x4 blocks
        if (t_format == kIA4 && tw == 456 && th == 80 && t_bytes <= kTitlesRoom && t_offset + t_bytes <= tpl.size()) {
          std::memcpy(base + kTitles, tpl.data() + t_offset, t_bytes);
          g_titles = {kTitles, kIA4, tw, th, true};
        }
      }
    }
  }
  std::fprintf(stderr, "[vs4] menus: backgrounds: stadium %s, Virtua Striker 2002's league %s, flags %s\n",
               g_stadium.ok ? "yes" : "no", g_vs2002.ok ? "yes" : "no", g_flags.ok ? "yes" : "no");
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
      panel(ctx, base, 240, 76, 470, 316);  // its entries (nine, 25 apart; SEGA CUP < LEVEL n >)
      panel(ctx, base, 60, 406, 580, 449);  // what the entry does
      break;
    case Screen::league_top:
      panel(ctx, base, 150, 238, 490, 291);
      break;
    case Screen::team_choice: {
      // The panel from above the game's grid (with eight rows it begins at
      // y 20: league.h), else from y 78.
      const vs4_league::ChoiceGrid grid = vs4_league::choice_grid(vs4_league::choice_rows(base));
      panel(ctx, base, 30, std::min(78, grid.header_y - grid.row / 2 - 8), 610, 466);
      // Each chosen team's flag in the rows' empty column (the game's ghost
      // record's: x 265-375; its rows below the headings' row: league.h).
      int teams[8];
      const int shown = vs4_league::choice_teams(base, teams);
      const float row_h = static_cast<float>(grid.row);
      const float first_row = static_cast<float>(grid.header_y) + row_h / 2;
      for (int r = 0; r < shown; ++r) {
        const int t = teams[r];
        const int cell = t >= 0 && t < 64 ? t : t >= 72 ? 64 + (t - 72) : -1;
        if (cell < 0) continue;
        const vs4_panels::Cell c = vs4_panels::atlas_cell(cell);
        const float y0 = first_row + row_h * static_cast<float>(r);
        const float fh = row_h - 6, fw = fh * 30.0f / 18.0f;
        queue(ctx, base, g_flags, 320 - fw / 2, y0 + 3, 320 + fw / 2, y0 + 3 + fh, 0.4f, c.u0, c.v0, c.u1, c.v1);
      }
      break;
    }
    case Screen::table: {
      // RANDOM SELECTION's screens (random_menu.h).
      std::vector<vs4_random_menu::Box> boxes;
      std::vector<vs4_random_menu::Flag> flags;
      if (vs4_random_menu::layout(base, nullptr, &boxes, &flags)) {
        for (const vs4_random_menu::Box& b : boxes) {
          if (b.tint == vs4_random_menu::kPanel) {
            panel(ctx, base, b.x0, b.y0, b.x1, b.y1);
            continue;
          }
          const Tint t = b.tint == vs4_random_menu::kHeadings ? kTintHeadings
                         : b.tint == vs4_random_menu::kP1     ? kTintP1
                         : b.tint == vs4_random_menu::kP2     ? kTintP2
                         : b.tint == vs4_random_menu::kGold   ? kTintChampion
                         : b.tint == vs4_random_menu::kGreen  ? kTintPerson
                                                              : kRowShade;
          queue(ctx, base, g_tints[t], b.x0, b.y0, b.x1, b.y1, 0.45f);
        }
        for (const vs4_random_menu::Flag& f : flags) {
          // A big one where there is (SCENARIOS' teams), else the atlas's.
          bool big = false;
          for (std::size_t b = 0; b < std::size(vs4_menus::kBigFlags) && !big; ++b)
            if (vs4_menus::kBigFlags[b].team == f.team && g_big_flags[b].ok) {
              queue(ctx, base, g_big_flags[b], f.x0, f.y0, f.x1, f.y1, 0.4f);
              big = true;
            }
          if (big) continue;
          const int cell = f.team >= 0 && f.team < 64 ? f.team : f.team >= 72 ? 64 + (f.team - 72) : -1;
          if (cell < 0) continue;
          const vs4_panels::Cell c = vs4_panels::atlas_cell(cell);
          queue(ctx, base, g_flags, f.x0, f.y0, f.x1, f.y1, 0.4f, c.u0, c.v0, c.u1, c.v1);
        }
        break;
      }
      const u32 league_record = ppc::load_be<u32>(base + kLeagueRecord);
      // The tournament's bracket (league.h cup_bracket): a panel around it,
      // its headings' tint, each team's flag left of its name, a person's
      // row tinted as in the league's table, the champion's gold.
      std::vector<vs4_league::CupCell> cup_cells;
      std::vector<vs4_league::CupFlag> cup_flags;
      if (league_record && vs4_league::cup_bracket(base, league_record, {}, cup_cells, &cup_flags) && !cup_cells.empty()) {
        float l = 1e9f, t = 1e9f, r = -1e9f, b = -1e9f;
        for (const vs4_league::CupCell& c : cup_cells) {
          l = std::min(l, static_cast<float>(c.x));
          t = std::min(t, static_cast<float>(c.y));
          r = std::max(r, static_cast<float>(c.x + c.w));
          b = std::max(b, static_cast<float>(c.y + c.h));
        }
        panel(ctx, base, l - 12, t - 12, r + 12, b + 12);
        panel(ctx, base, 150, 423, 490, 466);  // the hint below
        for (const vs4_league::CupCell& c : cup_cells)
          if (static_cast<float>(c.y) == t)
            queue(ctx, base, g_tints[kTintHeadings], static_cast<float>(c.x), t, static_cast<float>(c.x + c.w), t + static_cast<float>(c.h), 0.45f);
        for (const vs4_league::CupFlag& f : cup_flags) {
          const float x0 = static_cast<float>(f.x), y0 = static_cast<float>(f.y);
          const Tint tint = f.champion ? kTintChampion : f.person == 1 ? kTintP1 : f.person == 2 ? kTintP2 : f.person > 2 ? kTintPerson : kRowShade;
          if (tint != kRowShade) queue(ctx, base, g_tints[tint], x0, y0, x0 + static_cast<float>(f.row_w), y0 + static_cast<float>(f.h), 0.45f);
          const int cell = f.team >= 0 && f.team < 64 ? f.team : f.team >= 72 ? 64 + (f.team - 72) : -1;
          if (cell < 0) continue;
          const vs4_panels::Cell c = vs4_panels::atlas_cell(cell);
          const float fh = static_cast<float>(f.h) * 0.6f, fw = std::min(static_cast<float>(f.w) - 4, fh * 1.4f);
          const float fx = x0 + (static_cast<float>(f.w) - fw) / 2, fy = y0 + (static_cast<float>(f.h) - fh) / 2;
          queue(ctx, base, g_flags, fx, fy, fx + fw, fy + fh, 0.4f, c.u0, c.v0, c.u1, c.v1);
        }
        break;
      }
      // The table (fn_80161620): (n + 1) rows of 28, n * 48 + 232 wide (with
      // the column of goals, recomp.toml), around x 320, y 210.
      const int n = league_record ? std::clamp(static_cast<int>(static_cast<gekko::s16>(ppc::load_be<u32>(base + league_record + 8))), 2, 8) : 2;
      const float w = static_cast<float>(n * 48 + 232), h = static_cast<float>((n + 1) * 28);
      const float left = 320 - w / 2, top = 210 - h / 2;
      vs4_league::TableRow rows[8];
      const int page = vs4_league::table_page(base);
      if (page > 0 && vs4_league::stats_page(base)) {
        // The statistics (league.h): a row a team, its flag beside it.
        const int shown = vs4_league::table_rows(base, rows);
        const float sw = 64 + 6 * 40 + 120, sh = static_cast<float>((shown + 1) * 28);
        const float sl = 320 - sw / 2, st = 210 - sh / 2;
        panel(ctx, base, sl - 12 - 34, st - 12, sl + sw + 12, st + sh + 12);
        queue(ctx, base, g_tints[kTintHeadings], sl, st, sl + sw, st + 28, 0.45f);
        for (int r = 0; r < shown; ++r) {
          const float y0 = st + 28.0f * static_cast<float>(r + 1);
          if (r % 2 == 1) queue(ctx, base, g_tints[kRowShade], sl, y0, sl + sw, y0 + 28, 0.45f);
          const int t = rows[r].team;
          const int cell = t >= 0 && t < 64 ? t : t >= 72 ? 64 + (t - 72) : -1;
          if (cell >= 0) {
            const vs4_panels::Cell c = vs4_panels::atlas_cell(cell);
            queue(ctx, base, g_flags, sl - 34, y0 + 3, sl - 4, y0 + 25, 0.4f, c.u0, c.v0, c.u1, c.v1);
          }
        }
        // Virtua Striker 2002's STATS PER COUNTRY (its titles' second line: x 0-382, y 40-76).
        if (g_titles.ok) queue(ctx, base, g_titles, 320 - 191, 28, 320 + 191, 64, 0.4f, 0, 40.0f / 80, 382.0f / 456, 76.0f / 80);
        panel(ctx, base, 150, 423, 490, 466);
        break;
      }
      if (page > 0) {
        // A page of fixtures (league.h): up to 7 rounds of up to 4 matches.
        const u32 table_record = league_record ? ppc::load_be<u32>(base + league_record + 0x174) : 0;
        const int matches = table_record ? std::clamp(static_cast<int>(ppc::load_be<u32>(base + table_record + 0x1C)), 1, 4) : 1;
        const int rounds = table_record ? static_cast<int>(ppc::load_be<u32>(base + table_record + 0x18)) : 0;
        const int on_page = std::clamp(rounds - (page - 1) * 7, 1, 7);
        const float fw = static_cast<float>(64 + matches * 132), fh = static_cast<float>((on_page + 1) * 28);
        panel(ctx, base, 320 - fw / 2 - 12, 210 - fh / 2 - 12, 320 + fw / 2 + 12, 210 + fh / 2 + 12);
        queue(ctx, base, g_tints[kTintHeadings], 320 - fw / 2, 210 - fh / 2, 320 + fw / 2, 210 - fh / 2 + 28, 0.45f);
        for (int r = 1; r <= on_page; r += 2)
          queue(ctx, base, g_tints[kRowShade], 320 - fw / 2, 210 - fh / 2 + 28.0f * static_cast<float>(r + 1),
                320 + fw / 2, 210 - fh / 2 + 28.0f * static_cast<float>(r + 2), 0.45f);
        panel(ctx, base, 150, 423, 490, 466);
        break;
      }
      const int shown = vs4_league::table_rows(base, rows);
      // The heading: Virtua Striker 2002's LEAGUE CHART (284x36 of its titles).
      if (shown && g_titles.ok) queue(ctx, base, g_titles, 320 - 142, 28, 320 + 142, 64, 0.4f, 0, 0, 284.0f / 456, 36.0f / 80);
      const float flags_w = shown ? 34.0f : 0.0f;  // a column of flags left of the table
      panel(ctx, base, left - 12 - flags_w, top - 12, 320 + w / 2 + 12, 210 + h / 2 + 12);
      panel(ctx, base, 150, 423, 490, 466);  // the hint below
      if (shown) {
        // The headings' row, then each row's tint (behind the game's lines
        // and text) and its team's flag.
        queue(ctx, base, g_tints[kTintHeadings], left, top, left + w, top + 28, 0.45f);
        for (int r = 0; r < shown; ++r) {
          const float y0 = top + 28.0f * static_cast<float>(r + 1), y1 = y0 + 28;
          const Tint tint = rows[r].champion ? kTintChampion
                            : rows[r].first  ? kTintFirst
                            : rows[r].person == 1 ? kTintP1
                            : rows[r].person == 2 ? kTintP2
                            : rows[r].person > 2  ? kTintPerson
                                                  : kRowShade;
          if (tint != kRowShade || r % 2 == 1) queue(ctx, base, g_tints[tint], left, y0, left + w, y1, 0.45f);
          const int t = rows[r].team;
          const int cell = t >= 0 && t < 64 ? t : t >= 72 ? 64 + (t - 72) : -1;
          if (cell >= 0) {
            const vs4_panels::Cell c = vs4_panels::atlas_cell(cell);
            queue(ctx, base, g_flags, left - 4 - 30, y0 + 3, left - 4, y1 - 3, 0.4f, c.u0, c.v0, c.u1, c.v1);
          }
        }
      }
      break;
    }
    case Screen::none:
      break;
  }
  const ::ppc::Context saved = ctx;
  guest::fn_80105214(ctx, base);
  ctx = saved;
  const bool cup = vs4_league::tournament();
  if (s == Screen::league_top) heading_text(ctx, base, cup ? "TOURNAMENT" : "LEAGUE");
  else if (s == Screen::team_choice) heading_text(ctx, base, "TEAM SELECT");
  else if (s == Screen::table && vs4_random_menu::layout(base, nullptr, nullptr, nullptr)) heading_text(ctx, base, vs4_random_menu::heading());
  else if (s == Screen::table) {
    const int pages = cup ? 1 : vs4_league::table_pages(base), page = vs4_league::table_page(base);
    const bool stats = !cup && vs4_league::stats_page(base);
    const int fixture_pages = pages - 2;
    std::string h = cup ? "TOURNAMENT" : page == 0 ? "TABLE" : stats ? "STATISTICS"
                  : fixture_pages > 1 ? "FIXTURES " + std::to_string(page) + "/" + std::to_string(fixture_pages) : "FIXTURES";
    const bool turns = !cup && pages > 1 && !vs4_league::exhibition();
    vs4_league::TableRow rows[8];
    if (!cup && (page == 0 || stats) && g_titles.ok && vs4_league::table_rows(base, rows)) {
      const int half = stats ? 191 : 142;
      // LEAGUE CHART is drawn (above); the lever's arrows beside it.
      if (turns) {
        heading_text(ctx, base, "<", 320 - half - 40, 30);
        heading_text(ctx, base, ">", 320 + half + 10, 30);
      }
    } else {
      if (turns) h = "< " + h + " >";
      heading_text(ctx, base, h.c_str());
    }
  }
}

void cover(::ppc::Context& ctx, u8* base, int opacity) {
  if (opacity < 1 || opacity > 7) return;
  queue(ctx, base, g_black[opacity - 1], -40.0f, -40.0f, 680.0f, 520.0f, 0.0f);
}

bool heading(const u8* base) {
  if (g_drawing_heading) return false;
  if (screen_now(base) == Screen::none || screen_now(base) == Screen::league_top) return false;
  const float y = load_float(base, kText + 8);
  g_top_now = std::min(g_top_now, y);
  return y < g_top_before + 2.0f;
}

// The game's flags there are its layout's frames by team number (fn_8017D4C8:
// the slot's display, fn_8011BA1C, frame = team), 0-63: a new team's number
// (72 on) is past the last frame, which shows Latvia's. Its flag from the
// atlas over it, in the same place (measured: the cell's flag 18x12 at x 56
// and 421, y 98 + 38 a row; the slots in the bracket's order, cup record
// +5 the order, +0x2D the teams).
void bracket_flags(::ppc::Context& ctx, u8* base) {
  const u32 cup = ppc::load_be<u32>(base + kR13 - 0x7FB0);
  if (!cup || !g_flags.ok) return;
  for (u32 slot = 0; slot < 16; ++slot) {
    const int at = static_cast<gekko::s8>(base[cup + 5 + slot]);
    if (at < 0 || at >= 16) continue;
    const int team = static_cast<gekko::s8>(base[cup + 0x2D + static_cast<u32>(at)]);
    if (team < 72) continue;
    const vs4_panels::Cell c = vs4_panels::atlas_cell(64 + (team - 72));
    const float x = slot < 8 ? 55.0f : 420.0f, y = 96.0f + 38.0f * static_cast<float>(slot % 8);
    queue(ctx, base, g_flags, x, y, x + 20, y + 16, 0.05f, c.u0, c.v0, c.u1, c.v1);
  }
}

}  // namespace vs4_menus
