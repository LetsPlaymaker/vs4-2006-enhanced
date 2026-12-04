// SPDX-License-Identifier: GPL-3.0-or-later
//
// Save states for the player (Machine::take_state / put_state): one state in
// a file of the user folder. The launcher asks for a save or a load; the game
// calls frame_point() at the top of its main loop's frame, on its own thread,
// where the state is taken or put back (a save is put off for a frame or two
// while a guest thread is in an exception handler; a load waits until the
// game's threads wait where they waited when it was taken, which they do
// from the game's first frame on).
#pragma once

#include <string>

#include "ppc/context.h"

namespace vs4e {
class Machine;
}

namespace save_states {

// The launcher's side: the machine and the file (before the game starts).
void attach(vs4e::Machine* machine, std::string path);
bool exists();
// Deletes the state (the player chose not to resume it).
void remove();
// Thread-safe. The result comes as an event.
// `pause_after`: the machine pauses again once it is taken (saving while
// paused runs the game to the top of its next frame).
void request_save(bool pause_after = false);
void request_load();
// Loads the state in another file instead (the benchmark's, --load-state).
void request_load(const std::string& path);
// States loaded since start-up.
int loads();
bool busy();    // a request not yet carried out
bool saving();  // a save not yet carried out

enum class Event { none, saved, save_failed, loaded, load_failed };
// The last result (once), and a message for the player.
Event take_event(std::string* message);

// The game's side: the top of its main loop's frame.
void frame_point(ppc::Context& ctx);

}  // namespace save_states
