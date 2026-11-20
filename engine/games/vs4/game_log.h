// SPDX-License-Identifier: GPL-3.0-or-later
//
// Virtua Striker 4's own messages. The game prints through the SDK: OSReport
// (about 270 calls; games/common/sdk_hle.cpp prints them with --verbose),
// OSPanic (about 50, a real one in this build: it prints, then halts) and
// DBPrintf (the OS's start-up). OSPanic is always printed, since the game
// stops after it; DBPrintf with --game-log.
#pragma once

namespace vs4_log {

void enable(bool on);

}  // namespace vs4_log
