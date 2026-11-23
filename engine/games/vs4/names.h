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
#include "hw/state.h"

namespace vs4_names {

// From the launcher: at start-up and when the menu's switch changes.
void set_edited_data(gekko::u8* base, const std::string& user_dir, bool on);

// The game has loaded its table of players (at `table`).
void on_table_loaded(gekko::u8* base, gekko::u32 table);

// The name for the back of the shirt the file gives ("shirt") for a player
// whose name in the table is `name` (as the file put it there), or "" (none,
// or Edited data off): e.g. "ZE ROBERTO" for "Ze Roberto", whose last word
// alone would be put there (shirts.h).
std::string shirt_for(const char* name);

// Where the game's table of players is and its names as the game had them,
// in a save state (save_states.h). Once one is loaded, the next frame (from
// the main loop, on_frame) puts the names in force again as now set: the
// file's, and the names for shirts in it.
void state(hw::StateIO& io);
void on_frame(gekko::u8* base);

}  // namespace vs4_names
