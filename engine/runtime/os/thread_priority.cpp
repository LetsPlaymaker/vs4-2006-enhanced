// SPDX-License-Identifier: GPL-3.0-or-later

#include "os/thread_priority.h"

#include <cstdio>
#include <mutex>
#include <vector>

#ifdef __APPLE__
#include <pthread.h>
#include <sys/qos.h>
#endif
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace os {

void set_interactive_thread() {
#ifdef __APPLE__
  pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
}

namespace {

int g_mode = -1;

struct Placement {
  bool on = false;
  unsigned long long game = 0, others = 0;  // affinity masks
  std::string text;
};

int bits(unsigned long long mask) { return __builtin_popcountll(mask); }

Placement decide() {
  Placement p;
#ifdef _WIN32
  DWORD_PTR process = 0, system = 0;
  if (!GetProcessAffinityMask(GetCurrentProcess(), &process, &system) || !process) {
    p.text = "not placed (the processors are not known)";
    return p;
  }
  DWORD bytes = 0;
  GetLogicalProcessorInformation(nullptr, &bytes);
  std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> info(bytes / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION));
  if (info.empty() || !GetLogicalProcessorInformation(info.data(), &bytes)) {
    p.text = "not placed (the cores are not known)";
    return p;
  }
  std::vector<unsigned long long> cores;  // their threads this process may use
  bool shared = false;
  for (const auto& i : info) {
    if (i.Relationship != RelationProcessorCore) continue;
    const unsigned long long mask = i.ProcessorMask & process;
    if (!mask) continue;
    cores.push_back(mask);
    if (bits(mask) > 1) shared = true;
  }
  char text[160];
  const bool few = cores.size() >= 3 && cores.size() <= 4 && shared;
  const bool on = g_mode == 1 ? cores.size() >= 2 : g_mode == 0 ? false : few;
  if (!on) {
    std::snprintf(text, sizeof text, "not placed (%zu cores%s%s)", cores.size(), shared ? " with 2 threads each" : "",
                  g_mode == 0 ? ", turned off" : "");
    p.text = text;
    return p;
  }
  // The last core: the first one also takes the system's interrupts.
  unsigned long long last = cores[0];
  for (const auto mask : cores)
    if (mask > last) last = mask;
  p.on = true;
  p.game = last;
  p.others = process & ~last;
  unsigned long index = 0;
  _BitScanForward64(&index, last);
  std::snprintf(text, sizeof text, "the game's threads alone on processors %lu-%lu, the rest on %d of %d", index,
                index + bits(last) - 1, bits(p.others), bits(process));
  p.text = text;
#else
  p.text = "not placed (only on Windows and Proton)";
#endif
  return p;
}

const Placement& placement() {
  static const Placement p = decide();
  return p;
}

}  // namespace

void set_core_placement(int mode) { g_mode = mode; }

void place_this_thread(bool game) {
#ifdef _WIN32
  const Placement& p = placement();
  if (!p.on) return;
  SetThreadAffinityMask(GetCurrentThread(), static_cast<DWORD_PTR>(game ? p.game : p.others));
#else
  (void)game;
#endif
}

std::string core_placement_text() { return placement().text; }

}  // namespace os
