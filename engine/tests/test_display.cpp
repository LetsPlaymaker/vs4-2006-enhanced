// SPDX-License-Identifier: GPL-3.0-or-later
//
// The refresh rate a display is switched to while the game runs
// (os/display.h, Settings::match_refresh_rate).
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "os/display.h"

TEST_CASE("display: the rate matching the game's 60 Hz") {
  CHECK(os::multiple_of_60(60));
  CHECK(os::multiple_of_60(119));
  CHECK(os::multiple_of_60(240));
  CHECK(!os::multiple_of_60(144));
  CHECK(!os::multiple_of_60(75));
  CHECK(!os::multiple_of_60(0));

  // A multiple of 60 Hz stays as it is.
  CHECK(os::matching_refresh_rate(60, {60, 144}) == 60);
  CHECK(os::matching_refresh_rate(120, {60, 120}) == 120);
  CHECK(os::matching_refresh_rate(59, {59, 60}) == 59);
  CHECK(os::matching_refresh_rate(119, {}) == 119);
  CHECK(os::matching_refresh_rate(240, {60, 120, 240}) == 240);

  // 144 Hz: 120 Hz when the display offers it, else 60 Hz.
  CHECK(os::matching_refresh_rate(144, {60, 100, 120, 144}) == 120);
  CHECK(os::matching_refresh_rate(144, {59, 60, 119, 120, 144}) == 120);
  CHECK(os::matching_refresh_rate(144, {60, 100, 144}) == 60);
  CHECK(os::matching_refresh_rate(144, {59, 100, 144}) == 59);
  CHECK(os::matching_refresh_rate(165, {119, 165}) == 119);

  // Neither: left as it is.
  CHECK(os::matching_refresh_rate(144, {100, 144}) == 144);
  CHECK(os::matching_refresh_rate(75, {}) == 75);
}
