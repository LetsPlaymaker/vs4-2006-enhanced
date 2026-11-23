// SPDX-License-Identifier: GPL-3.0-or-later
//
// Virtua Striker 4 (Export, Rev A), the game's 2005 release, as the player's
// own decrypted GameCube-format image beside this game's image (optional; it
// has the same game ID, GVSJ8P, so it is told apart by its main.dol). It had
// teams of its own this release lacks, and some of the new teams (teams.h)
// take their originals from it: the announcer's calls (voices.h) and the
// select panels (panels.h); and it has the title's and team select's music
// of 2005 (Settings::music_2005, main.cpp). Without it they are made as before.
#pragma once

#include <string>

namespace disc {
class Image;
}

namespace vs4_rev_a {

// The Rev A image beside `disc` (looked for once, by the first call), or
// nullptr if there is none.
const disc::Image* image(const disc::Image& disc);

// The new teams it had, and where their originals are on its disc: the list's
// flag (a cell of bmp/country.txb, 8 a row of 20x16) and the kit icons (home, away:
// bmp/teamsel_uni_<sheet>.txb, the sheets in the order of the tabs, as its
// team select layout's icon tracks show them).
struct Icon {
  int sheet, x, y;
};
struct Team {
  const char* code;
  int flag;
  Icon icons[2];
};
inline constexpr Team kTeams[] = {
    {"hon", 25, {{0, 128, 0}, {0, 192, 0}}},   {"per", 19, {{1, 0, 192}, {1, 64, 192}}},
    {"egy", 33, {{2, 128, 0}, {2, 192, 0}}},   {"mar", 28, {{2, 0, 64}, {2, 64, 64}}},
    {"wal", 58, {{7, 128, 128}, {7, 192, 128}}}, {"aut", 51, {{4, 0, 0}, {4, 64, 0}}},
    {"hun", 60, {{5, 0, 64}, {5, 64, 64}}},    {"kuw", 8, {{6, 128, 128}, {6, 192, 128}}},
    {"qat", 7, {{6, 0, 192}, {6, 64, 192}}},   {"uae", 5, {{2, 128, 192}, {2, 192, 192}}},
    {"tga", 11, {{7, 128, 64}, {7, 192, 64}}}};

// The path of a Rev A image in the folder of `game_image` (looked for each
// time), or "" (for a launcher: what the game will find when it starts).
std::string find(const std::string& game_image);

}  // namespace vs4_rev_a
