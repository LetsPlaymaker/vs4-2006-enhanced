// SPDX-License-Identifier: GPL-3.0-or-later
//
// Presets: a set of the settings that make the game feel as at the cabinet
// ("Original") or as VS4 v.2006 Enhanced suggests for a PC ("Recommended"), set with one
// choice in the menu. A game offers them (Game::presets) or not.
// The settings a preset sets, and its values, are in presets.cpp,
// in one table. The automatic video settings (frame pacing, refresh rate,
// window mode) belong to no preset.
#pragma once

#include "app/settings.h"

namespace app {

enum class Preset : u8 { Recommended, Original, Custom };

// Sets `preset`'s settings (Custom: changes nothing).
void apply_preset(Preset preset, Settings* settings);

// The preset whose settings `settings` has, or Custom (one was changed).
Preset preset_of(const Settings& settings);

}  // namespace app
