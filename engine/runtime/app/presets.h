// SPDX-License-Identifier: GPL-3.0-or-later
//
// Presets: a set of the settings that make the game feel as at the cabinet
// ("Original") or as VS4 v.2006 Enhanced suggests for a PC ("Recommended") or a
// Steam Deck ("Steam Deck"), set with one choice in the menu. A game offers them (Game::presets) or not.
// The settings a preset sets, and its values, are in presets.cpp,
// in one table. The automatic video settings (frame pacing, refresh rate,
// window mode) belong to no preset.
#pragma once

#include <string>

#include "app/settings.h"

namespace app {

// SteamDeck is last so that the others keep their numbers; the menus show
// it in Recommended's place on a Steam Deck (machine_preset).
enum class Preset : u8 { Recommended, Original, Custom, SteamDeck };

// The Gameplay page's own choice, what happens on the pitch (the player
// switch, Pass ahead, the extra buttons, time limits, offside, the camera,
// the markers, the button hints): Recommended's values ("Enhanced"),
// Original's, or Custom. Steam Deck's are Recommended's.
Preset gameplay_of(const Settings& settings);
void apply_gameplay(Preset preset, Settings* settings);  // Custom: nothing

// Its name in the menus: "Recommended", "Original", "Custom", "Steam Deck".
const char* preset_name(Preset preset);

// Sets `preset`'s settings (Custom: changes nothing).
void apply_preset(Preset preset, Settings* settings);

// The preset whose settings `settings` has, or Custom (one was changed).
Preset preset_of(const Settings& settings);

// What this PC's graphics card is estimated to manage, from what it is (no
// measuring): `score` relative to an RTX 3060 = 100 (known cards by name,
// others by their memory), and the highest internal resolution Auto should
// choose (0: no limit). The graphics card's work grows with the square of
// the scale; 8x from a score of 330 (see estimate_pc). While playing, Auto
// lowers it further if frames are missed (auto_resolution_limit).
struct PcEstimate {
  int score = 0;
  u32 auto_limit = 0;   // 1 to 7, or 0: up to 8x
  bool steam_deck = false;  // told by the system, or its graphics card's name
  std::string id;       // the machine: the card, "Steam Deck" (for the messages)
  // What the settings were adapted to (Settings::adapted_to): "Steam Deck",
  // or the card and this estimate's revision ("NVIDIA GeForce RTX 3060,
  // estimate 2"), so that settings adapted by an earlier estimate (the card's
  // bare name, before 1.5) get Auto's limit again.
  std::string mark;
  std::string summary;  // for the launcher: "NVIDIA GeForce RTX 3060, 12 GB: Auto up to 6x"
};
PcEstimate estimate_pc(const std::string& card, u64 dedicated_memory, bool integrated, bool steam_deck = false);

// The preset a first start, and a move to another computer, choose there:
// Steam Deck on a Steam Deck, else Recommended.
inline Preset machine_preset(const PcEstimate& pc) { return pc.steam_deck ? Preset::SteamDeck : Preset::Recommended; }

// apply_preset, and with the Recommended and Steam Deck presets Auto's limit
// for `pc`.
void apply_preset(Preset preset, Settings* settings, const PcEstimate& pc);

// Settings adapted to another computer `pc` (app::adapt_to_this_pc).
std::string adapt_to_pc(Settings* settings, const PcEstimate& pc);

}  // namespace app
