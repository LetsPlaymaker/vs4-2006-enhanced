// SPDX-License-Identifier: GPL-3.0-or-later
//
// The advertising boards round the pitch (Settings::ad_boards). The game
// draws them from one sheet, stgtex/<name>.tpl (a 256x256 RGB565 picture
// with its mipmaps), the name chosen at each match's load (fn_800DA2E4, its
// table at 80296934): adv, adv_jpn, adv_kaigai (as a rule), adv_kaigaijpn
// (with Japan playing), adv_asia, adv_sega. Another set is laid over all six
// at start-up:
//   2005  the same six of the 2005 release (Rev A image beside the game's);
//   2002  Virtua Striker 2002's sheets, which this disc has as well
//         (texture/kanban/*.gct: the same pixels without the header);
//   SEGA  adv_sega's for every match;
//   Sonic texture/kanban/advsonic_e (Sonic Team, Sonic and Phantasy Star
//         Online) for every match.
#pragma once

#include "gekko/types.h"

namespace disc {
class Image;
}

namespace vs4_boards {

// Settings::ad_boards: 0 the game's own, 1 2005, 2 2002, 3 SEGA, 4 Sonic.
// Before the game runs. Whether a Rev A image is there (for the menu's 2005).
bool apply(gekko::u8* base, const disc::Image& disc, int boards);

}  // namespace vs4_boards
