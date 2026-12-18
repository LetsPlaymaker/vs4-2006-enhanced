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
#include <vector>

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

// A second state, in memory only, for the game's own use (VS4's instant
// replay: the match as it was before the replay is put back after it).
// Taken and put back at frame_point() like the player's, without a file or
// an event (a line in the log). Asked on the game's thread. The player's
// requests go first.
void request_keep();
void request_restore();
// The kept state is there (taken, not yet put back or dropped).
bool kept();
// A keep or a restore not yet carried out; false at once when one failed.
bool keeping();
bool restoring();
// Forgets the kept state (its memory goes).
void drop_kept();

// The launcher's pause as a hold, in memory only: the state is taken at a
// frame's top, the game runs two frames more and waits at the next top,
// paused (held()). A preview then (a setting that shows in the picture,
// changed in the menu) puts the state back and runs the same two frames
// again: the same picture with the setting, and the game where it was.
// The hold ends when the launcher has released it and unpaused the
// machine. Thread-safe. previewing(): asked, not yet held again. If no
// state could be taken, hold_failed() (once): the launcher pauses as before.
void request_hold();
void release_hold();
bool held();
bool hold_failed();
void request_preview();
bool previewing();

// Snapshots, in memory only (VS4 v.2006 Enhanced's marker, games/vs4/patches.cpp): the game
// asks for one every few seconds; the newest kSnapshots are kept, each with
// the tag the game gives it once it is taken (tag_snapshot). Taken at
// frame_point() after the other requests. Asked on the game's thread.
constexpr int kSnapshots = 3;
void request_snapshot();
bool snapshotting();  // asked, not yet taken (or given up)
// A snapshot taken at this frame_point() (true once): its tag is the game's.
bool snapshot_taken();
void tag_snapshot(unsigned long long tag);
// The oldest snapshot whose tag is at least `tag`, else the newest: a copy
// and its tag; false if there is none.
bool copy_snapshot(unsigned long long tag, std::vector<gekko::u8>* out, unsigned long long* its_tag);
void drop_snapshots();
// Makes memory for the snapshots ready beside the game (its pages written
// once): the first ones then take no longer than the others. Before the
// first is asked (as a match begins).
void prepare_snapshots();

// The game's side: the top of its main loop's frame.
void frame_point(ppc::Context& ctx);

}  // namespace save_states
