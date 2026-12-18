// SPDX-License-Identifier: GPL-3.0-or-later

#include "save_states.h"

#include <atomic>
#include <chrono>
#include <utility>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

#include "machine.h"
#include "os/atomic_file.h"
#include "os/utf8.h"

namespace save_states {

namespace {

vs4e::Machine* g_machine = nullptr;
std::string g_path;
std::string g_load_path;  // --load-state: the file to load from, else g_path
std::atomic<int> g_loads{0};
std::atomic<bool> g_save{false}, g_load{false};
bool g_pause_after = false;
int g_tries = 0;                 // frames a request has waited
std::vector<gekko::u8> g_state;  // a state being loaded
// The kept state (request_keep): its own requests, on the game's thread.
std::vector<gekko::u8> g_kept;
bool g_keep = false, g_restore = false;
int g_keep_tries = 0;

// The hold (request_hold) and its previews: asked (the launcher's thread),
// the frames still to run to it, its state (kept while it lasts).
std::atomic<bool> g_hold_asked{false}, g_held{false}, g_previewing{false}, g_hold_failed{false};
int g_hold_left = 0, g_hold_tries = 0;
std::vector<gekko::u8> g_hold_state;

// The snapshots (request_snapshot): the newest last.
struct Snapshot {
  std::vector<gekko::u8> state;
  unsigned long long tag = 0;
};
std::vector<Snapshot> g_snapshots;
std::vector<gekko::u8> g_spare;  // the next one's memory
// Memory for new ones, its pages written once beside the game
// (prepare_snapshots): a first snapshot in fresh memory took 30 to 80 ms,
// long enough for the sound card's queue to run dry (a jump in the sound).
std::mutex g_pool_mutex;
std::vector<std::vector<gekko::u8>> g_pool;
std::atomic<bool> g_pool_making{false};
std::atomic<std::size_t> g_state_size{0};  // the last state's
bool g_snap = false, g_snap_taken = false;
int g_snap_tries = 0;

std::mutex g_mutex;  // guards the event
Event g_event = Event::none;
std::string g_message;

constexpr int kSaveTries = 120;   // frames a save may wait for the threads
constexpr int kLoadTries = 1800;  // and a load (30 s)

void report(Event event, const std::string& message) {
  std::fprintf(stderr, "[state] %s\n", message.c_str());
  std::lock_guard lock(g_mutex);
  g_event = event;
  g_message = message;
}

bool read_file(const std::string& path, std::vector<gekko::u8>* out) {
  std::ifstream in(os::utf8_path(path), std::ios::binary);
  if (!in) return false;
  in.seekg(0, std::ios::end);
  const auto size = static_cast<std::size_t>(in.tellg());
  in.seekg(0);
  out->resize(size);
  return static_cast<bool>(in.read(reinterpret_cast<char*>(out->data()), static_cast<std::streamsize>(size)));
}

void do_save(ppc::Context& ctx) {
  std::vector<gekko::u8> state;
  std::string error;
  const auto done = [] {
    if (g_pause_after) g_machine->hardware().set_paused(true);  // before saving() is false
    g_save = false;
  };
  if (!g_machine->take_state(ctx, &state, &error)) {
    if (++g_tries < kSaveTries) return;  // the next frame
    done();
    return report(Event::save_failed, "save state not taken: " + error);
  }
  done();
  if (!os::write_file_atomically(g_path, state.data(), state.size(), &error))
    return report(Event::save_failed, "save state not written: " + error);
  report(Event::saved, "state saved (" + std::to_string(state.size() >> 20) + " MiB)");
}

void do_load(ppc::Context& ctx) {
  if (g_state.empty() && !read_file(g_load_path.empty() ? g_path : g_load_path, &g_state)) {
    g_load = false;
    return report(Event::load_failed, "no save state to load");
  }
  bool retry = false;
  std::string error;
  if (g_machine->put_state(ctx, g_state, &retry, &error)) {
    g_load = false;
    g_state.clear();
    g_state.shrink_to_fit();
    ++g_loads;
    return report(Event::loaded, "state loaded");
  }
  if (retry && ++g_tries < kLoadTries) return;
  g_load = false;
  g_state.clear();
  report(Event::load_failed, "save state not loaded: " + error);
}

void do_keep(ppc::Context& ctx) {
  std::string error;
  std::vector<gekko::u8> state;
  if (!g_machine->take_state(ctx, &state, &error)) {
    if (++g_keep_tries < kSaveTries) return;
    g_keep = false;
    std::fprintf(stderr, "[state] state not kept: %s\n", error.c_str());
    return;
  }
  g_keep = false;
  g_kept = std::move(state);
  std::fprintf(stderr, "[state] state kept (%zu MiB)\n", g_kept.size() >> 20);
}

void do_restore(ppc::Context& ctx) {
  bool retry = false;
  std::string error;
  // The kept state stays (put_state only reads it): kept() says it is there.
  if (g_machine->put_state(ctx, g_kept, &retry, &error)) {
    g_restore = false;
    std::fprintf(stderr, "[state] kept state put back\n");
    return;
  }
  if (retry && ++g_keep_tries < kLoadTries) return;
  g_restore = false;
  std::fprintf(stderr, "[state] kept state not put back: %s\n", error.c_str());
}

// The hold (request_hold): the state taken at a frame's top, kHoldFrames
// run on, then the game waits at the next top (hold_here) - the picture
// shows the last of those frames. A preview puts the state back and runs
// the same frames again, with the setting changed: the same picture, the
// setting shown, the game where it was.
constexpr int kHoldFrames = 2;
void hold_here(ppc::Context& ctx);
void do_hold(ppc::Context& ctx) {
  if (g_hold_left > 0) {
    if (--g_hold_left > 0) return;
    return hold_here(ctx);
  }
  std::string error;
  if (!g_machine->take_state(ctx, &g_hold_state, &error)) {
    if (++g_hold_tries < kSaveTries) return;  // the next frame
    std::fprintf(stderr, "[state] no hold: %s\n", error.c_str());
    g_hold_asked = false;  // the launcher pauses as it always did
    g_hold_failed = true;
    return;
  }
  g_hold_tries = 0;
  g_state_size = g_hold_state.size();
  g_hold_left = kHoldFrames;
}

void hold_here(ppc::Context& ctx) {
  auto& hw = g_machine->hardware();
  hw.set_paused(true);
  g_held = true;
  g_previewing = false;  // (after the pause: the launcher keeps it)
  int running_ms = 0;
  for (;;) {
    if ((g_load || g_save || g_previewing) && running_ms > 0) {
      hw.hold(false);
      running_ms = 0;
    }
    if (g_load) {
      g_held = false;
      g_hold_asked = false;
      return do_load(ctx);
    }
    if (g_save) {
      do_save(ctx);
      continue;
    }
    if (g_previewing) {
      bool retry = false;
      std::string error;
      if (g_machine->put_state(ctx, g_hold_state, &retry, &error)) {
        g_held = false;
        g_hold_left = kHoldFrames;  // then here again
        return;
      }
      std::fprintf(stderr, "[state] preview not put back: %s\n", error.c_str());
      g_previewing = false;
      hw.set_paused(true);
    }
    // Resumed: the launcher's pause off for a while (not only a moment: it
    // may have set it from a look at previewing() just before it changed).
    // Meanwhile the clock stays held (the game is not running yet).
    if (!hw.paused_by_player() && !g_hold_asked.load()) {
      if (running_ms == 0) hw.hold(true);
      running_ms += 2;
      if (running_ms >= 30) break;
    } else if (running_ms > 0) {
      hw.hold(false);
      running_ms = 0;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  hw.hold(false);
  g_held = false;
}

void do_snapshot(ppc::Context& ctx) {
  std::string error;
  const auto start = std::chrono::steady_clock::now();
  // Into the oldest one's memory when there are enough (no new allocation:
  // its pages are there already, a new 59 MiB would stall the frame longer).
  if (static_cast<int>(g_snapshots.size()) == kSnapshots && g_spare.empty()) {
    g_spare.swap(g_snapshots.front().state);
    g_snapshots.erase(g_snapshots.begin());
  }
  // A new one: memory made ready beside the game (prepare_snapshots), else
  // its whole size at once (not grown and copied as it fills).
  if (g_spare.capacity() == 0) {
    std::unique_lock lock(g_pool_mutex, std::try_to_lock);
    if (lock.owns_lock() && !g_pool.empty()) {
      g_spare = std::move(g_pool.back());
      g_pool.pop_back();
    }
  }
  if (g_spare.capacity() == 0 && !g_snapshots.empty()) g_spare.reserve(g_snapshots.back().state.size());
  if (!g_machine->take_state(ctx, &g_spare, &error)) {
    if (++g_snap_tries < kSaveTries) return;
    g_snap = false;
    std::fprintf(stderr, "[state] snapshot not taken: %s\n", error.c_str());
    return;
  }
  g_snap = false;
  g_snap_taken = true;
  g_state_size = g_spare.size();
  g_snapshots.push_back({std::move(g_spare), 0});
  g_spare = {};
  const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  std::fprintf(stderr, "[state] snapshot taken (%.1f ms)\n", ms);
}

}  // namespace

void attach(vs4e::Machine* machine, std::string path) {
  g_machine = machine;
  g_path = std::move(path);
}

bool exists() {
  std::error_code ec;
  return !g_path.empty() && std::filesystem::is_regular_file(os::utf8_path(g_path), ec);
}

void remove() {
  if (g_path.empty()) return;
  std::error_code ec;
  if (std::filesystem::remove(os::utf8_path(g_path), ec)) std::fprintf(stderr, "[state] save state deleted\n");
  else if (ec) std::fprintf(stderr, "[state] save state not deleted: %s\n", ec.message().c_str());
}

void request_save(bool pause_after) {
  g_tries = 0;
  g_pause_after = pause_after;
  g_save = true;
}

void request_load() {
  g_tries = 0;
  g_load_path.clear();
  g_load = true;
}

void request_load(const std::string& path) {
  g_tries = 0;
  g_load_path = path;
  g_load = true;
}

int loads() { return g_loads; }

void request_keep() {
  g_keep_tries = 0;
  g_keep = true;
}

void request_restore() {
  if (g_kept.empty()) return;
  g_keep_tries = 0;
  g_restore = true;
}

bool kept() { return !g_kept.empty(); }
bool keeping() { return g_keep; }
bool restoring() { return g_restore; }

void drop_kept() {
  g_kept.clear();
  g_kept.shrink_to_fit();
}

void request_snapshot() {
  g_snap_tries = 0;
  g_snap = true;
}
bool snapshotting() { return g_snap; }
bool snapshot_taken() { return std::exchange(g_snap_taken, false); }
void tag_snapshot(unsigned long long tag) {
  if (!g_snapshots.empty()) g_snapshots.back().tag = tag;
}
bool copy_snapshot(unsigned long long tag, std::vector<gekko::u8>* out, unsigned long long* its_tag) {
  const Snapshot* best = nullptr;
  for (const Snapshot& s : g_snapshots)
    if (s.tag >= tag) {
      best = &s;
      break;
    }
  if (!best && !g_snapshots.empty()) best = &g_snapshots.back();
  if (!best) return false;
  *out = best->state;
  *its_tag = best->tag;
  return true;
}
void drop_snapshots() {
  g_snapshots.clear();
  g_spare = {};
}
void prepare_snapshots() {
  if (g_pool_making.exchange(true)) return;
  int wanted = kSnapshots + 1 - static_cast<int>(g_snapshots.size());
  {
    std::lock_guard lock(g_pool_mutex);
    wanted -= static_cast<int>(g_pool.size());
  }
  if (wanted <= 0) {
    g_pool_making = false;
    return;
  }
  const std::size_t known = g_state_size.load();
  const std::size_t bytes = (known ? known : std::size_t{64} << 20) + (std::size_t{1} << 20);
  std::thread([wanted, bytes] {
    for (int i = 0; i < wanted; ++i) {
      std::vector<gekko::u8> memory(bytes);  // written: its pages are there
      memory.clear();                        // (the capacity stays)
      std::lock_guard lock(g_pool_mutex);
      g_pool.push_back(std::move(memory));
    }
    g_pool_making = false;
  }).detach();
}

void request_hold() {
  if (!g_machine || g_hold_failed) return;
  g_hold_asked = true;
}
void release_hold() { g_hold_asked = false; }
bool held() { return g_held; }
bool hold_failed() { return g_hold_failed.exchange(false); }
void request_preview() {
  if (!g_machine || !g_held) return;
  g_previewing = true;
}
bool previewing() { return g_previewing; }

bool busy() { return g_save || g_load; }
bool saving() { return g_save; }

Event take_event(std::string* message) {
  std::lock_guard lock(g_mutex);
  const Event e = g_event;
  g_event = Event::none;
  if (message) *message = g_message;
  return e;
}

void frame_point(ppc::Context& ctx) {
  if (!g_machine) return;
  // A hold's frames run (none of the others meanwhile but a load, which
  // ends it: its state is the one to go on from); a hold asked off before
  // it was reached is forgotten.
  if (g_load) {
    g_hold_left = 0;
    g_hold_asked = false;
    g_previewing = false;
    return do_load(ctx);
  }
  if (g_hold_left > 0 && (g_hold_asked || g_previewing)) return do_hold(ctx);
  g_hold_left = 0;
  if (g_hold_asked && !g_save) return do_hold(ctx);
  if (g_save) do_save(ctx);
  else if (g_restore) do_restore(ctx);
  else if (g_keep) do_keep(ctx);
  else if (g_snap) do_snapshot(ctx);
}

}  // namespace save_states
