// SPDX-License-Identifier: GPL-3.0-or-later
//
// "Edited data": the players' names from the player's names_edited.toml
// (runtime/app/edited_names.h) put over the game's in its table of players
// (personal_data.tbb, which the game loads into memory: 65 teams of 33
// records of 0x4C bytes, the name in the first 20). The game's own names are
// kept, to put back.
#pragma once

#include <string>

#include "gekko/types.h"

namespace vs4_names {

// From the launcher: at start-up and when the menu's switch changes.
void set_edited_data(gekko::u8* base, const std::string& user_dir, bool on);

// The game has loaded its table of players (at `table`).
void on_table_loaded(gekko::u8* base, gekko::u32 table);

}  // namespace vs4_names
