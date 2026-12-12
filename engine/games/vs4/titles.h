// SPDX-License-Identifier: GPL-3.0-or-later
//
// The half time screen's title for the breaks of extra time: "Extra time" in
// place of "Half time", and the line-up screen's before the match: "Line Up"
// in place of "Suspension" (patches.cpp), in the game's own lettering.
#pragma once

#include "gekko/types.h"

namespace disc {
class Image;
}

namespace vs4_titles {

// At start-up: the titles made from the game's (bmp/halftime.txb, laid past
// the disc image's end; bmp/mem_change_top_sus.txb, laid over it). False if
// the half time's is not as expected.
bool prepare(gekko::u8* base, const disc::Image& disc);

// Each frame: the game's file table points the half time's pictures at the
// "Extra time" ones while extra time is under way (the screen reads its
// pictures as it opens), else at the game's own.
void on_frame(gekko::u8* base, bool extra_time);

}  // namespace vs4_titles
