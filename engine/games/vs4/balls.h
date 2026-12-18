// SPDX-License-Identifier: GPL-3.0-or-later
//
// Telstar (Inv.) (Settings::ball "telstar_inv", v1.4): the game's Telstar
// with its leather the other way round - white panels with black spots
// instead of black with white ones. The balls' pictures are in the common
// models' sheet, other/ot_cmn/ot_cmn.tpl (a count, then 16 bytes a picture: format,
// offset, width, height, levels); Telstar's are its pictures 34 (256x256:
// a white pentagon, three black hexagons with the print) and 36 (128x256:
// two black hexagons), both CMPR with their mipmaps. A copy of the sheet
// with these two turned (their brightness only: the print's gold stays
// gold) is laid past the image's end at start-up; the game's file table
// points at it while the ball is chosen, else at the disc's own. The game
// loads the sheet when it starts.
#pragma once

#include "gekko/types.h"

namespace disc {
class Image;
}

namespace vs4_balls {

// Before the game runs: the turned copy made.
void prepare(gekko::u8* base, const disc::Image& disc);
// The game's sheet (false) or the turned copy (true), at start-up and from
// the menu (the game's next start).
void set_inverted(gekko::u8* base, bool on);

}  // namespace vs4_balls
