// SPDX-License-Identifier: GPL-3.0-or-later
//
// This PC's estimate (app::estimate_pc), from its graphics card and whether
// it is a Steam Deck: looked up once.
#pragma once

#include <string>

#include "app/presets.h"

namespace app {

const PcEstimate& this_pc();

// apply_preset with this PC's estimate (Recommended, Steam Deck: Auto's limit).
inline void apply_preset_here(Preset preset, Settings* settings) { apply_preset(preset, settings, this_pc()); }

// The settings of a first start here: this PC's preset (machine_preset).
inline void apply_first_start_preset(Settings* settings) {
  apply_preset_here(machine_preset(this_pc()), settings);
  settings->adapted_to = this_pc().mark;
}

// Checked at each start (the launcher's, and the game's without it): when
// `settings` were adapted to another computer (Settings::adapted_to: the
// folder was copied, as from a PC to a Steam Deck), or to none yet (before
// 1.2), they are adapted to this one. Another kind of machine (a PC's
// settings on a Steam Deck, or back; settings from before 1.2 on a Steam
// Deck) gets this machine's preset (machine_preset), all of it. Another
// graphics card in a PC keeps the player's settings, but Auto's limit
// becomes this card's (a limit the game lowered by itself stays when it is
// lower and the settings are from before 1.2), and a fixed resolution above
// it becomes Auto. Returns what was changed, for the player, naming only
// this machine, or "" (nothing to do, or this PC is not known).
std::string adapt_to_this_pc(Settings* settings);

}  // namespace app
