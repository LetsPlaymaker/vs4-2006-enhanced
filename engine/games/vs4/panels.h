// SPDX-License-Identifier: GPL-3.0-or-later
//
// The select panels of the new teams (teams.h). A team's panel
// (bmp/cdata_<team>_1p.txb and _2p, 128x128 RGB5A3) has its name on top, its
// flag twice (waving, and flat in a frame) and once small: the small one is
// also the scoreboard's. For a new team they are made at start-up: the
// game's empty panels (bmp/cdata_1p.txb, _2p) with the name put in, in the
// panels' lettering (its letters cut out of the 64 panels on the disc; Q and
// W, which no country of the game begins with, drawn like them), and the
// official flag (flags_data.h), the waving one in the light of the 1P empty
// panel's (Japan's: the 2P one is Korea's, whose bars would show through).
// Each panel is laid over a file of the disc the game never
// reads (rob/rb_kao/: faces of an older version), which the team's panel entry
// then names.
#pragma once

#include <array>
#include <string>
#include <vector>

#include "gekko/types.h"

namespace disc {
class Image;
}

namespace vs4_panels {

struct Team {
  std::string code;   // "bol"
  std::string label;  // the name on the panel
  std::array<std::vector<gekko::u8>, 2> original;  // its own panels (1P, 2P), if it has: used as they are
  int original_flag = -1;  // its own list flag: a cell of `rev_a`'s atlas (make_list_flags), -1 none
};

// Makes the panels of `teams` (or takes their originals) and lays them over the disc. Returns for each
// team the two files (1P, 2P) to load them from, empty if it failed.
// Each is laid over the file in place and the game's file table (in `memory`)
// given its size: the game loads a file whole, a face file's 140-240 KiB would
// not fit where a panel goes (the league's match runs out of memory).
std::vector<std::array<std::string, 2>> make(gekko::u8* memory, const disc::Image& disc, const std::vector<Team>& teams);

// The team select list (bmp/teamsel.acb) shows each row's flag from a cell of
// its layout (a part of the flags' atlas bmp/country.txb), one per row and
// tab, only for the game's teams. Here each row of each player's list shows
// one cell, list_cell(), which teams.cpp sets to the flag of the team the row
// has (atlas_cell(): the game's 64, the new ones put in the atlas's free
// part, -1 an empty cell). Laid over the disc; false if not.
bool make_list_flags(const disc::Image& disc, const std::vector<Team>& teams, const disc::Image* rev_a);

inline constexpr gekko::u32 kLayoutCells = 0x61C0;  // the layout's cells (16 bytes: u0 v0 u1 v1)
inline int list_cell(int player, int row) { return 170 + player * 10 + row; }
inline constexpr int kEmptyX = 220, kEmptyY = 224;
struct Cell {
  float u0, v0, u1, v1;
};
Cell atlas_cell(int team);  // team: the game's 0-63, 64 + i the i-th new one, -1 none

// The kit icons beside the list (bmp/teamsel_uni_<tab>.txb, texture 48 + tab:
// 256x256, 16 icons of 64x64, home and away of 8 teams side by side). For
// teams the game has none for they are made here: on one of the game's
// icons (Nigeria's away kit: shirt, trim, shorts and the flag on the chest),
// in the colours of the team's kits (its texture/tex_sw_<code>.tpl: the
// pictures of shirt and shorts of each kit, as its kit parts name them) and
// with its flag. Every sheet is made taller (kSheetHeight) by the same, so
// that the layout's cells for the game's icons stay right with their height
// scaled; the new icons go below, 4 teams a sheet. Needs the game's memory
// (its file table).
struct IconTeam {
  std::string code;            // "bol"
  int tab = 0;                 // put in its tab's sheet if there is room
  int shirt[2] = {14, 13};     // the kit file's pictures, home and away
  int shorts[2] = {10, 9};
  struct {
    int sheet = -1, x = 0, y = 0;
  } original[2];  // its own icons on `rev_a`'s sheets (make_icons), sheet -1 none
};
struct IconPlace {
  int sheet = -1;  // texture 48 + sheet; -1: none
  int x = 0, y = 0;  // its home icon's top left (away: x + 64)
};
inline constexpr int kSheetHeight = 384;
std::vector<IconPlace> make_icons(gekko::u8* base, const disc::Image& disc, const std::vector<IconTeam>& teams,
                                  const disc::Image* rev_a);

// The statistics board (half time, end of match) shows the teams' codes as
// cells of its layout (bmp/stats.acb) on bmp/stats.txb's second picture: the
// game's 64 teams only, any later number shows the last (Latvia, "LVA").
// The codes of the new teams (upper case) are set in the picture's free part
// from the game's letters (Q and Y drawn alike), the i-th in stats_cell(i).
// Laid over the disc; false if not.
bool make_stats_codes(const disc::Image& disc, const std::vector<std::string>& codes);
inline constexpr int kStatsTop = 160;
Cell stats_cell(int i);

}  // namespace vs4_panels
