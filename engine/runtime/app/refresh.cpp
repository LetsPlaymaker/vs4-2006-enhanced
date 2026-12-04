// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/refresh.h"

#include <cstdio>

#include "os/display.h"

namespace app {

RefreshChoice choose_refresh(const RefreshFacts& f, Pacing pacing, bool match_refresh_rate) {
  RefreshChoice c;
  const bool variable = f.measured == MeasuredRefresh::Variable;
  c.even_pacing = pacing == Pacing::On || (pacing == Pacing::Auto && variable);
  const std::string hz = f.hz ? std::to_string(f.hz) + " Hz" : "an unknown rate";
  char interval[32] = "";
  if (f.interval_ms > 0) std::snprintf(interval, sizeof(interval), " (%.2f ms)", f.interval_ms);

  std::string measured, decided, why;
  const bool multiple = os::multiple_of_60(f.hz);
  switch (f.measured) {
    case MeasuredRefresh::Unknown:
      measured = "not measurable here, display at " + hz;
      why = "the refresh cannot be measured on this system";
      break;
    case MeasuredRefresh::Variable:
      measured = "variable refresh rate" + std::string(interval) + ", display at " + hz;
      why = "frames are shown as they come";
      break;
    case MeasuredRefresh::Fixed:
      measured = "fixed " + hz + std::string(interval);
      if (multiple) {
        why = hz + " is a multiple of 60 Hz: the game's clock follows it";
      } else if (!match_refresh_rate) {
        why = "match_refresh_rate is off";
      } else {
        const std::uint32_t to = os::matching_refresh_rate(f.hz, f.rates);
        if (to == f.hz) {
          why = "the display offers neither 120 nor 60 Hz";
        } else {
          c.switch_to = to;
          why = hz + " is no multiple of 60 Hz";
        }
      }
      break;
  }
  if (f.vrr_capable) measured += ", display says it can refresh at a variable rate";

  decided = c.switch_to ? std::to_string(c.switch_to) + " Hz " + (f.exclusive ? "as the full screen mode's rate" : "for the desktop while the game runs")
                        : "rate as it is";
  decided += c.even_pacing ? ", even pacing on" : ", even pacing off";
  if (pacing != Pacing::Auto) decided += pacing == Pacing::On ? " (set on)" : " (set off)";
  c.log = "refresh: measured " + measured + "; decided " + decided + "; why: " + why;

  if (f.steam_deck && f.hz && !multiple) {
    c.hint = "The Steam Deck's display runs at " + hz + ": set it to 60 Hz for the smoothest picture "
             "(Quick Access menu, Performance, Refresh Rate).";
  } else if (f.measured == MeasuredRefresh::Fixed && f.vrr_capable) {
    c.hint = "Your display supports a variable refresh rate, but it is off. Turn it on in your graphics driver "
             "(NVIDIA: G-SYNC, AMD: FreeSync) for the smoothest picture.";
  }
  return c;
}

}  // namespace app
