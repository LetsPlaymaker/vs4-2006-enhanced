// SPDX-License-Identifier: GPL-3.0-or-later
//
// Virtua Striker 2002 (GameCube), the player's own image (.iso, .gcm or
// .ciso) beside this game's: its music (music.h) can be played in place of
// Ver.2006's. Looked for by its game ID (GVS...) and its music's folder.
#pragma once

#include <string>

namespace vs4_vs2002 {

// The path of such an image in the folder of `game_image` (looked for each
// time), "" if there is none; `root` its files' folder ("vs3us/", ...).
std::string find_music(const std::string& game_image, std::string* root = nullptr);

}  // namespace vs4_vs2002
