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

}  // namespace vs4_disc_files
