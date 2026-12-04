// SPDX-License-Identifier: GPL-3.0-or-later

#include "save_states.h"

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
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
  if (g_load) do_load(ctx);
  else if (g_save) do_save(ctx);
}

}  // namespace save_states
