// SPDX-License-Identifier: GPL-3.0-or-later
//
// Virtua Striker 4 Ver.2006 cabinet: how each player's lever and buttons are
// wired to the JVS I/O board. (The IC card readers on the serial ports are
// not emulated yet: the game is told no card is present.)
// Based on Dolphin's Triforce/IOPorts.cpp, VirtuaStriker4Common_IOAdapter
// (Copyright Dolphin Emulator Project, GPL-2.0-or-later).
#pragma once

#include "triforce/io_ports.h"

namespace triforce {

// Each lever channel's values on the I/O board: 0x01..0xFF around 0x80.
inline constexpr u8 kVs4LeverMin = 0x01, kVs4LeverCentre = 0x80, kVs4LeverMax = 0xFF;

// The game's own settings (0x2B bytes, saved in its backup block "SBLL" at
// 0x40C of the baseboard's backup memory), as the game makes their defaults
// for a fresh backup or a change of region (0x80036018): this cabinet has no
// card readers, so both are switched off (+0x12, +0x13), and both levers are
// calibrated to the range above (+0x1D..+0x2A), as the test menu's
// calibration would (0x8003BFC8, 0x8003BED4). The rest is the game's.
void apply_vs4_settings_defaults(u8* settings);

class Vs4IOAdapter final : public IOAdapter {
 public:
  explicit Vs4IOAdapter(ControlsSource controls) : controls_(std::move(controls)) {}
  void update(IOPorts& ports) override;

 private:
  ControlsSource controls_;
};

}  // namespace triforce
