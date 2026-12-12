// SPDX-License-Identifier: GPL-3.0-or-later
//
// Files of the disc made anew at start-up (voices.h, panels.h): one no bigger
// than the disc's is laid over it in place; a bigger one is laid past the
// image's end, and the game's file table (in its memory, 0x80000038: laid out
// as the disc's) is pointed there.
#pragma once

#include <string>
#include <vector>

#include "gekko/types.h"

namespace disc {
class Image;
}

namespace vs4_disc_files {

// Before the game runs. False (and nothing changed) if the file is not on the
// disc or not in the game's file table.
bool replace(gekko::u8* base, const disc::Image& disc, const std::string& path, std::vector<gekko::u8> bytes);

// The game's file table entry (guest address) of a file of the disc, 0 if
// none: its offset at +4, its size at +8, which point(), while the game runs,
// can set to bytes laid past the image's end by add() (its offset there, 0
// if it does not fit).
gekko::u32 entry(const gekko::u8* base, const disc::Image& disc, const std::string& path);
gekko::u32 add(const disc::Image& disc, std::vector<gekko::u8> bytes);
void point(gekko::u8* base, gekko::u32 entry, gekko::u32 offset, gekko::u32 size);

}  // namespace vs4_disc_files
