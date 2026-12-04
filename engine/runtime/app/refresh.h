// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the launcher does about the display's refresh, from what it measured
// (never from what a driver is assumed to do). In this order:
//   1. a variable refresh rate (FreeSync, G-Sync) measured: even pacing;
//   2. a rate that is a multiple of the game's 60 Hz: the game's clock
//      follows it (display_clock_rate), nothing else;
//   3. else 120 Hz (else 60 Hz) while the game runs: the full screen mode's
//      own rate in the "fullscreen" window mode, else the desktop's;
//   4. when none of that can be done (the rate cannot be measured here, the
//      display offers no such rate, it is turned off): as it is, with vsync.
// Each part can be turned off: Settings::even_pacing, match_refresh_rate,
// window_mode.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "app/settings.h"

namespace app {

enum class MeasuredRefresh : u8 {
  Unknown,   // cannot be measured here (only Windows can, for now)
  Fixed,     // the display's refreshes came at its own rate
  Variable,  // they came as often as the game's frames
};

struct RefreshFacts {
  MeasuredRefresh measured = MeasuredRefresh::Unknown;
  double interval_ms = 0;            // the median time between refreshes measured
  std::uint32_t hz = 0;              // the display's rate (whole Hz), 0 if unknown
  std::vector<std::uint32_t> rates;  // the rates it offers at its resolution
  bool vrr_capable = false;          // it says (EDID) it can refresh at a variable rate
  bool exclusive = false;            // in full screen, window mode "fullscreen"
  bool steam_deck = false;           // on a Steam Deck (its rate is set in its own menu)
};

struct RefreshChoice {
  bool even_pacing = false;       // pace frames evenly (Settings::even_pacing "auto" or on)
  std::uint32_t switch_to = 0;    // the rate to run at while the game does, 0: as it is
  std::string hint;               // for the player, or ""
  std::string log;                // one line: measured, decided, why
};

RefreshChoice choose_refresh(const RefreshFacts& facts, Pacing pacing, bool match_refresh_rate);

}  // namespace app
