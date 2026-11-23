// SPDX-License-Identifier: GPL-3.0-or-later
//
// The announcer's calls of the new teams' names (v1.1). Two of them lie on
// the game's disc unused (Egypt's and Austria's: group 06's entries 0x1A and
// 0x2C, which no team's numbers name); Virtua Striker 2002 (GameCube, USA) has
// the same announcer style and calls ten more (Bolivia, Honduras, Peru,
// Morocco, Thailand, Tahiti, Tonga, Liberia, Qatar, United Arab Emirates).
// When the player's own image of it lies beside this game's image, those are
// taken from it at start-up and added to the game's announcer packs.
// Hungary's, Wales' and Kuwait's are made of this game's own words (pieces of
// other countries' names: see kRecipes), with or without it. Best of all, the
// game's own announcer: Virtua Striker 4 of 2005 (Rev A, rev_a.h) had nine of
// them as teams (Wales, Hungary, Kuwait, Qatar, United Arab Emirates, Tonga,
// Peru, Honduras, Morocco); with its image beside, their calls come from it.
//
// The game's sounds (sound/SE/PACK0 English, PACK1 Italian; the test menu's
// VOICE setting picks one): a table (.tbl) and the samples (.bin, loaded whole
// into the audio memory: 7.2 MB, a pack may take up to 0x730000 bytes). A
// sound's number is A9 gg ii 00: entry ii of group gg (the calls: groups 06
// and 07, two ways of saying each name; per team in 8028EF70 / 8028F074).
// The table, from the offsets in its header (0x58 + 4 * section):
//   section 3, the groups: a count - 1, then per group its number and the
//     offset of its list (from the section's start): a count - 1, offsets of
//     its entries, the entries (c0 xx ll vv hh ff: tone (hh & 0x7F) * 128 + ll,
//     volume vv).
//   section 4, the tones: a header of 0x30 (+0x10: the count - 1), then 0x40
//     a tone (+2: its sample's number, 0x100 + its index in section 8).
//   section 8, the samples: the count - 1, then 0x44 a sample (+0: its offset
//     in the .bin, +8: its length in nibbles, +0xC: the ADPCM coefficients,
//     +0x2E its first frame's header, +0x3C the sample rate, +0x40 its bytes).
// Both games' samples are GameCube DSP-ADPCM at 22050 Hz: Virtua Striker
// 2002's are copied as they are, the made ones are encoded anew. The packs grow
// and are laid past the image's end, where the game's file table (in its
// memory) is pointed.
#pragma once

#include <string>

#include "gekko/types.h"

namespace disc {
class Image;
}

namespace vs4_voices {

// At start-up, after the boot, before the game runs.
void prepare(gekko::u8* base, const disc::Image& disc);

// Virtua Striker 2002's image beside this game's: its path (empty if none),
// and in `root` the folder its files are in (e.g. "vs3us/").
std::string vs2002_image(const disc::Image& disc, std::string* root);

// The announcer's two calls for new team `index` (of kNewTeams), or 0.
gekko::u32 call(int index, int which);

}  // namespace vs4_voices
