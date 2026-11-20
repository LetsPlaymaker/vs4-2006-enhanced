// SPDX-License-Identifier: GPL-3.0-or-later
//
// Virtua Striker 4 Ver.2006's lever and buttons (runtime/triforce/vs4.h), as
// the game reads them back from the I/O board's analog channels; and the
// settings' defaults VS4 v.2006 Enhanced adds to the game's.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <array>
#include <memory>

#include "triforce/vs4.h"

using triforce::Controls;
using triforce::IOPorts;

namespace {

// The game's signed lever values (0x8003C850): left-right is the second
// channel's high byte minus 128; up-down is 128 minus the first's, kept in a
// signed byte.
struct Lever {
  int x, y;
};

Lever read_back(float lever_x, float lever_y, std::size_t player = 0) {
  Controls c;
  c.players[player].lever_x = lever_x;
  c.players[player].lever_y = lever_y;
  IOPorts ports;
  ports.add_adapter(std::make_unique<triforce::Vs4IOAdapter>([c] { return c; }));
  ports.update();
  const auto analog = ports.analog_inputs();
  const int up_down = analog[2 * player] >> 8, left_right = analog[2 * player + 1] >> 8;
  return {static_cast<signed char>(left_right - 128), static_cast<signed char>(128 - up_down)};
}

}  // namespace

TEST_CASE("the lever rests in the middle, where the game's calibration puts it") {
  for (std::size_t player = 0; player < 2; ++player) {
    const Lever rest = read_back(0.0f, 0.0f, player);
    CHECK(rest.x == 0);
    CHECK(rest.y == 0);
  }
}

TEST_CASE("all the way up is up, not all the way down") {
  // The game calibrates on the extremes and takes their middle as rest: they
  // must be the same distance either side, and none may wrap around.
  CHECK(read_back(0.0f, 1.0f).y == 127);
  CHECK(read_back(0.0f, -1.0f).y == -127);
  CHECK(read_back(1.0f, 0.0f).x == 127);
  CHECK(read_back(-1.0f, 0.0f).x == -127);
  int previous = -128;
  for (int step = -20; step <= 20; ++step) {
    const int y = read_back(0.0f, static_cast<float>(step) / 20.0f).y;
    CHECK(y > previous);  // up is more up all the way
    previous = y;
  }
}

TEST_CASE("the settings' defaults: card readers off, levers calibrated to their range") {
  // The settings as the game's own defaults leave them (0x80036018), with
  // calibration values from before (they are not reset there).
  std::array<unsigned char, 0x2B> settings{};
  settings.fill(0x5A);
  settings[0x12] = settings[0x13] = 0;  // card readers on
  settings[0x29] = settings[0x2A] = 0;  // not calibrated
  std::array<unsigned char, 0x2B> before = settings;
  triforce::apply_vs4_settings_defaults(settings.data());

  CHECK(settings[0x12] == 1);
  CHECK(settings[0x13] == 1);
  for (int p = 0; p < 2; ++p) {
    // What the test menu's calibration would keep after the lever went all
    // the way round: the extremes read_back() gives, their middles, and the
    // flag, which the game sets for a range wider than 0x20 (0x8003BED4).
    CHECK(static_cast<signed char>(settings[0x1D + p]) == read_back(0.0f, 1.0f).y);
    CHECK(static_cast<signed char>(settings[0x1F + p]) == read_back(0.0f, -1.0f).y);
    CHECK(static_cast<signed char>(settings[0x21 + p]) == read_back(-1.0f, 0.0f).x);
    CHECK(static_cast<signed char>(settings[0x23 + p]) == read_back(1.0f, 0.0f).x);
    CHECK(settings[0x25 + p] == 0);
    CHECK(settings[0x27 + p] == 0);
    CHECK(settings[0x29 + p] == 1);
  }
  // The same bytes the test menu saved for a calibrated cabinet.
  const unsigned char calibrated[] = {0x7F, 0x7F, 0x81, 0x81, 0x81, 0x81, 0x7F, 0x7F, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01};
  for (std::size_t i = 0; i < sizeof(calibrated); ++i) CHECK(settings[0x1D + i] == calibrated[i]);
  // Nothing else changes.
  for (std::size_t i = 0; i < settings.size(); ++i) {
    if (i == 0x12 || i == 0x13 || (i >= 0x1D && i <= 0x2A)) continue;
    CHECK(settings[i] == before[i]);
  }
}
