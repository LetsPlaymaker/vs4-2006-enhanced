// SPDX-License-Identifier: GPL-3.0-or-later
//
// The stadium's pictures of a team (stgtex/stgshr_<code>.tpl, CMPR with their
// mipmaps): 0 and 1 its fans' banners (128x128), 2 its waving flag (128x64),
// 3 its flag on the stadium's scoreboard (64x64). Four of the new teams' files
// on the disc, made for teams the game never let play (Bolivia, Thailand,
// Tahiti, Liberia), hold only banner 1 and a scoreboard flag of 64x32: the
// game then shows what was loaded there before (e.g. Korea's flag). Their
// files are completed at start-up: banner 0 the same as banner 1, the waving
// flag made from the team's flag (flags_data.h) in the folds of Japan's
// waving flag, the scoreboard flag kept (the stadium shows it whole at any
// size).
#pragma once

#include "gekko/types.h"

namespace disc {
class Image;
}

namespace vs4_stadium {

// Before the game runs (vs4_disc_files::replace).
void complete(gekko::u8* base, const disc::Image& disc);

}  // namespace vs4_stadium
