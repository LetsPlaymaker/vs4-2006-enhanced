// SPDX-License-Identifier: GPL-3.0-or-later
//
// Scheduling hints for the threads that run the game.
#pragma once

#include <string>

namespace os {

// Asks the OS to treat the calling thread as part of the game's frame loop:
// on macOS, the user-interactive quality of service, so that Apple Silicon
// runs it on a performance core and wakes it without timer coalescing (at
// the default quality of service the game thread could land on an
// efficiency core and miss frames). Elsewhere it does nothing.
void set_interactive_thread();

// A core of its own for the game's code, where processor cores are few and
// shared by two threads each (the Steam Deck: 4 cores, 8 threads): there the
// graphics decoding and the renderer running on the game thread's twin made
// it markedly slower. The game's threads go onto the last core, every other
// named thread onto the rest. mode: -1 decides by the processor (the
// default), 0 never, 1 always (where there is more than one core). Set it
// before the first thread is placed.
void set_core_placement(int mode);
// Called by name_this_thread: places the calling thread (game: one of the
// game's own threads).
void place_this_thread(bool game);
// For the log: "game on core 3 alone (2 threads), the rest on 6", or why not.
std::string core_placement_text();

}  // namespace os
