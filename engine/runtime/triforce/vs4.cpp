// SPDX-License-Identifier: GPL-3.0-or-later
//
// Based on Dolphin's Triforce/IOPorts.cpp (Copyright Dolphin Emulator
// Project, GPL-2.0-or-later).

#include "triforce/vs4.h"

#include <algorithm>
#include <cmath>

namespace triforce {

namespace {

// -1..1 to the 8-bit scale, 0x80 in the middle.
u8 to_byte(float v) {
  constexpr float reach = kVs4LeverMax - kVs4LeverCentre;
  return static_cast<u8>(std::lround(kVs4LeverCentre + std::clamp(v, -1.0f, 1.0f) * reach));
}

}  // namespace

void apply_vs4_settings_defaults(u8* settings) {
  // Card R/W P1 and P2: 0 on, 1 off.
  settings[0x12] = settings[0x13] = 1;
  // The game reads left-right as the channel minus 0x80 and up-down as 0x80
  // minus it (0x8003C850), as signed bytes; the calibration keeps, per
  // player p: up-down's highest and lowest (+0x1D+p, +0x1F+p), left-right's
  // lowest and highest (+0x21+p, +0x23+p), the middles of left-right and
  // up-down (+0x25+p, +0x27+p; the game halves the sum) and "calibrated"
  // (+0x29+p).
  const int x_low = kVs4LeverMin - kVs4LeverCentre, x_high = kVs4LeverMax - kVs4LeverCentre;
  const int y_low = kVs4LeverCentre - kVs4LeverMax, y_high = kVs4LeverCentre - kVs4LeverMin;
  for (int p = 0; p < 2; ++p) {
    settings[0x1D + p] = static_cast<u8>(y_high);
    settings[0x1F + p] = static_cast<u8>(y_low);
    settings[0x21 + p] = static_cast<u8>(x_low);
    settings[0x23 + p] = static_cast<u8>(x_high);
    settings[0x25 + p] = static_cast<u8>((x_low + x_high) / 2);
    settings[0x27 + p] = static_cast<u8>((y_low + y_high) / 2);
    settings[0x29 + p] = 1;
  }
}

void Vs4IOAdapter::update(IOPorts& ports) {
  const Controls c = controls_ ? controls_() : Controls{};
  const auto analog = ports.analog_inputs();
  for (std::size_t i = 0; i < c.players.size(); ++i) {
    const PlayerControls& p = c.players[i];
    const auto sw = ports.switch_inputs(i);
    // Player 1's start is also the cabinet's general start control.
    if (p.start || (i == 0 && c.start)) sw[0] |= 0x80;
    if (p.tactics_up) sw[0] |= 0x20;
    if (p.tactics_middle) sw[0] |= 0x08;
    if (p.tactics_down) sw[0] |= 0x04;
    if (p.short_pass) sw[0] |= 0x02;
    if (p.long_pass) sw[0] |= 0x01;
    if (p.shoot) sw[1] |= 0x80;
    if (p.dash) sw[1] |= 0x40;
    // 0x10 of the first byte is the card reader's "card present" switch and
    // 0x20 of the second its eject sensor: both off, with no card.
    // The lever: up-down on the first channel (up is low), left-right on the
    // second (right is high), each 0x01..0xFF around 0x80. The game takes
    // 128 minus the up-down value as a signed byte (0x8003C850): 0x00, all
    // the way up, would come out as -128, all the way down, and calibrating
    // with it would put the lever's middle well off its rest.
    analog[2 * i] = expand_analog(to_byte(-p.lever_y));
    analog[2 * i + 1] = expand_analog(to_byte(p.lever_x));
  }
}

}  // namespace triforce
