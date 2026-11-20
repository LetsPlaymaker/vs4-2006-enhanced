// SPDX-License-Identifier: GPL-3.0-or-later
//
// "Names on shirts": each player's name on his back in place of the country.
//
// The game has one shirt picture per kit (256x128 RGB565, in the team's
// tex_sw_<team>.tpl) with the country's name on the back, centred at x 75.5
// (rows 22-40, or 17-43 for two lines), and draws every player of a team
// with it; only the number is the player's own (fn_800AC80C sets the number's
// picture before drawing it). With names on, the shirt's picture is swapped
// the same way while a player is drawn: for a copy of it, made here, with
// the country taken out (filled from the cloth around it) and the player's
// name put in, in the country's lettering: its letters, height, colour,
// outline or hollow letters, with its smaller levels (mipmaps: the game
// draws far shirts from them). The copies are kept in the spare memory after
// the game's (Game::spare_memory), which the GPU reads like the game's.
//
// The lettering's letters are cut out of the countries' names on all the
// teams' shirts, from the disc, when names are first turned on (on a thread
// of their own; until then the game's shirts are drawn). Nothing of the
// game's is kept outside its memory.
#pragma once

#include "gekko/types.h"

namespace disc {
class Image;
}

namespace vs4_shirts {

// The spare memory the copies need, after the game's 24 MiB.
inline constexpr gekko::u32 kSpareMemory = 8u << 20;

// From the launcher: at start-up and when the menu's switch changes.
void set_on(gekko::u8* base, const disc::Image& disc, bool on);

// The player being drawn (fn_800AC80C's record), 0 when none.
void set_player(gekko::u32 player);

// A texture object is about to be loaded: the physical address of the
// picture to load in place of its own, or 0 to load its own.
gekko::u32 image_for(gekko::u8* base, gekko::u32 texobj);

}  // namespace vs4_shirts
