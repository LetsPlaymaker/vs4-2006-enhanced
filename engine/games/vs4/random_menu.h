// SPDX-License-Identifier: GPL-3.0-or-later
//
// RANDOM SELECTION's screens (v1.5): the main menu's RANDOM SELECTION is an
// exhibition (league.h: its two rows of the team choice, each a player or the
// COM, the team its carrier: kit, name, flag). Where the exhibition passes its
// table at once, this holds it and shows its own screens there instead:
//
// FILTER: a column for each side - its FORMATION (the game's 63), POOL 1-4
// (ANY, a confederation or a country; a pass opens the country grid, flags as
// the team select's tabs), ATTRIBUTE, BUILD, READY. A person sets their own
// side; the COM's side is set by player 1 after their own (two COMs: both by
// player 1). Lever up/down a row, left/right its value; a pass goes on (on
// READY: ready), a shot goes back (out of the grid; a READY taken back).
// Both sides may be in the same kit (no player is in both squads), each
// with its own formation (patches.cpp, fn_800609C8).
//
// Once both are ready the two squads are drawn (random_squads.h, no player
// in both) and given at once: on to the match, unseen (v1.5 round 17: a
// screen of them showed the superstar before his show). No second draw.
//
// The screens are drawn as the league's table is: cells of text by the
// table's drawing (fn_80189D78, patches.cpp), behind them panels, tints and
// flags (menus.cpp); their texts in our memory (vs4_menus::kRandomText).
#pragma once

#include <vector>

#include "gekko/types.h"

namespace vs4_random_menu {

// The main menu's RANDOM SELECTION was chosen (on), or another entry (off).
void choose(bool on);
bool on();
// Each frame while the league's mode runs RANDOM SELECTION, before the
// game's (and before anything else takes the table's buttons): on the table
// (screen 40) the screens take every button. True once they are done (the
// squads given: the table may go on to the match).
bool frame(gekko::u8* base);
// Back on the main menu or the title after its screens began: the drawn
// squads are given up, the mode is off.
void leave(gekko::u8* base);

// What the screens show now (false: none). cells: text (fn_80189D78's: top
// left, size, text, lit box, frame); boxes: a tint behind (Tint); flags: a
// team's flag (its number, 0-63 or 72 on).
enum Tint { kPanel, kHeadings, kP1, kP2, kShade, kGold, kGreen };
struct Cell {
  int x, y, w, h;
  gekko::u32 text;
  bool lit, frame;
};
struct Box {
  float x0, y0, x1, y1;
  Tint tint;
};
struct Flag {
  float x0, y0, x1, y1;
  int team;
};
bool layout(gekko::u8* base, std::vector<Cell>* cells, std::vector<Box>* boxes, std::vector<Flag>* flags);
// The screen's heading ("RANDOM SELECTION", "SQUADS").
const char* heading();

}  // namespace vs4_random_menu
