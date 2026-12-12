// SPDX-License-Identifier: GPL-3.0-or-later
//
// Virtua Striker 2002's music (Settings::music 2002) in Ver.2006's place:
// at start-up, the pieces of its image beside the game's (vs2002.h) that
// have their like in this game are read (.adp, the GameCube's streamed
// ADPCM), made ADX as this game plays them (adpcm.h), looped as the pieces
// they replace, and laid over those (disc_files.h):
//   sel_lp     -> the team select's (and the main menu's)
//   hilight2   -> the highlights' (after each match, for every round)
//   win        -> a won match's (the Arcade Cup's rounds)
//   lose4      -> a lost match's
//   adv        -> the attract's
// The title's piece (with the announcer's call) and the cup's own pieces
// stay Ver.2006's.
#pragma once

#include "gekko/types.h"

namespace disc {
class Image;
}

namespace vs4_music {

// Before the game runs. False if Virtua Striker 2002 is not beside the game
// (nothing changed then).
bool use_2002(gekko::u8* base, const disc::Image& disc);

// Its half time's music (Settings::half_time_music) by the score: two pieces
// for a lead (half_w1, half_w2), two for a deficit (half_l1, half_l2), from
// the side of the person playing (of the left side if both or neither are
// people). At start-up the four are laid past the image's end; each frame
// (on_frame) the game's file table entry of half_time.adx points to one for
// the score so far (drawn anew when lead and deficit change; a level score
// draws among all four). False if Virtua Striker 2002 is not beside the game.
bool use_2002_half_time(gekko::u8* base, const disc::Image& disc);
void on_frame(gekko::u8* base);

}  // namespace vs4_music
