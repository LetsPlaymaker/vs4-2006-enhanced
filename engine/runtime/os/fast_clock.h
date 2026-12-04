// SPDX-License-Identifier: GPL-3.0-or-later
//
// The host's steady clock (std::chrono::steady_clock), read cheaply: the
// machine's time base comes from it, and the game reads that time base tens
// of thousands of times a second (OSGetTime in its loops), the hardware layer
// more often still. Under Proton a read of the steady clock is a call into
// the system, ~0.2 us on a Steam Deck (27 ns on Windows); the processor's
// time-stamp counter takes a few nanoseconds.
//
// Where the counter ticks at a constant rate on every core ("invariant TSC",
// all x86-64 processors of the last decade), the time is the counter scaled
// to nanoseconds, and the scale is kept to the steady clock: compared with it
// every 50 ms, an error is taken out over the next 200 ms by a slightly
// different rate (never a jump, never backwards). So it stays within a few
// microseconds of the steady clock, and times from both can be compared.
// Elsewhere (and in the first 20 ms) it is the steady clock itself.
#pragma once

#include "gekko/types.h"

namespace os {

// Nanoseconds of std::chrono::steady_clock (its epoch). Thread-safe.
gekko::u64 steady_ns();

// Whether steady_ns() reads the time-stamp counter (for the log).
bool steady_ns_from_counter();

}  // namespace os
