// SPDX-License-Identifier: GPL-3.0-or-later

#include "os/thread_stats.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <powerbase.h>
#include <powrprof.h>
#endif

#include "os/thread_priority.h"
#include "os/utf8.h"

namespace os {

namespace {

std::mutex g_mutex;
std::map<unsigned long, std::string> g_names;  // system thread id -> name

#ifdef _WIN32
gekko::u64 filetime_ns(const FILETIME& t) {
  return ((static_cast<gekko::u64>(t.dwHighDateTime) << 32) | t.dwLowDateTime) * 100;
}
#endif

}  // namespace

void name_this_thread(const std::string& name) {
  place_this_thread(name == "game");
#ifdef _WIN32
  {
    std::lock_guard lock(g_mutex);
    g_names[GetCurrentThreadId()] = name;
  }
  // Windows 10 1607 and later; looked up, so that older systems still start.
  using SetDescription = HRESULT(WINAPI*)(HANDLE, PCWSTR);
  static const auto set_description = reinterpret_cast<SetDescription>(
      reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription")));
  if (set_description) {
    const std::wstring wide(name.begin(), name.end());  // the names are ASCII
    set_description(GetCurrentThread(), wide.c_str());
  }
#else
  (void)name;
#endif
}

std::string thread_name(unsigned long id) {
  std::lock_guard lock(g_mutex);
  const auto it = g_names.find(id);
  return it != g_names.end() ? it->second : std::string();
}

std::vector<ThreadTime> thread_times() {
  std::vector<ThreadTime> out;
#ifdef _WIN32
  const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snapshot == INVALID_HANDLE_VALUE) return out;
  const DWORD pid = GetCurrentProcessId();
  std::map<std::string, gekko::u64> sums;
  THREADENTRY32 entry{};
  entry.dwSize = sizeof(entry);
  std::lock_guard lock(g_mutex);
  for (BOOL ok = Thread32First(snapshot, &entry); ok; ok = Thread32Next(snapshot, &entry)) {
    if (entry.th32OwnerProcessID != pid) continue;
    const HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID);
    if (!thread) continue;
    FILETIME created, exited, kernel, user;
    if (GetThreadTimes(thread, &created, &exited, &kernel, &user)) {
      const auto it = g_names.find(entry.th32ThreadID);
      sums[it != g_names.end() ? it->second : "other"] += filetime_ns(kernel) + filetime_ns(user);
    }
    CloseHandle(thread);
  }
  CloseHandle(snapshot);
  for (const auto& [name, ns] : sums) out.push_back({name, ns});
#endif
  return out;
}

std::vector<ThreadTime> named_thread_times() {
  std::vector<ThreadTime> out;
#ifdef _WIN32
  std::map<std::string, gekko::u64> sums;
  std::lock_guard lock(g_mutex);
  for (const auto& [id, name] : g_names) {
    const HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, id);
    if (!thread) continue;  // (ended; its id may have been given to another thread since, rarely)
    FILETIME created, exited, kernel, user;
    if (GetThreadTimes(thread, &created, &exited, &kernel, &user))
      sums[name] += filetime_ns(kernel) + filetime_ns(user);
    CloseHandle(thread);
  }
  for (const auto& [name, ns] : sums) out.push_back({name, ns});
#endif
  return out;
}

gekko::u64 process_cpu_ns() {
#ifdef _WIN32
  FILETIME created, exited, kernel, user;
  if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
    return filetime_ns(kernel) + filetime_ns(user);
#endif
  return 0;
}

namespace {
std::atomic<double> g_round_ns{0};  // the start's probe: nanoseconds a round
}  // namespace

__attribute__((noinline)) double arithmetic_ms(int rounds) {
#ifdef _WIN32
  const HANDLE self = GetCurrentThread();
  const int priority = GetThreadPriority(self);
  SetThreadPriority(self, THREAD_PRIORITY_HIGHEST);
#endif
  const auto start = std::chrono::steady_clock::now();
  unsigned x = 2463534242u;
  float f = 1.0f;
  for (int i = 0; i < rounds; ++i) {
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    f = f * 0.999999f + static_cast<float>(x & 0xFF) * 1e-6f;
  }
  // (the result is used: the loop cannot be left out)
  static std::atomic<unsigned> sink{0};
  sink.fetch_add(x + static_cast<unsigned>(f), std::memory_order_relaxed);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
#ifdef _WIN32
  SetThreadPriority(self, priority);
#endif
  if (rounds >= 1000000 && g_round_ns.load() == 0) g_round_ns.store(ms * 1e6 / rounds);
  return ms;
}

double speed_now() {
  const double base = g_round_ns.load();
  if (base <= 0) return 0;
  constexpr int kRounds = 200000;
  const double ms = arithmetic_ms(kRounds);
  return ms > 0 ? base * kRounds * 1e-6 / ms : 0;
}

Load load_since_last() {
  Load load;
#ifdef _WIN32
  static std::mutex mutex;
  static gekko::u64 last_idle = 0, last_total = 0, last_process = 0;
  FILETIME idle, kernel, user;
  if (!GetSystemTimes(&idle, &kernel, &user)) return load;
  std::lock_guard lock(mutex);
  const gekko::u64 i = filetime_ns(idle), total = filetime_ns(kernel) + filetime_ns(user);  // kernel includes idle
  const gekko::u64 process = process_cpu_ns();
  if (total > last_total) load.system = 1.0 - static_cast<double>(i - last_idle) / static_cast<double>(total - last_total);
  // The process's time against the time all processors had: the system's total, as above.
  if (total > last_total && process >= last_process)
    load.process = static_cast<double>(process - last_process) / static_cast<double>(total - last_total);
  last_idle = i, last_total = total, last_process = process;
#endif
  return load;
}

#ifdef _WIN32
namespace {
struct ProcessorPower {  // PROCESSOR_POWER_INFORMATION (documented, not in the headers)
  ULONG number, max_mhz, current_mhz, mhz_limit, max_idle_state, current_idle_state;
};
std::vector<ProcessorPower> processor_power() {
  std::vector<ProcessorPower> out(logical_processors());
  if (CallNtPowerInformation(ProcessorInformation, nullptr, 0, out.data(),
                             static_cast<ULONG>(out.size() * sizeof(ProcessorPower))) != 0)
    out.clear();
  return out;
}
}  // namespace
#endif

std::string power_text() {
#ifdef _WIN32
  std::string text;
  GUID* scheme = nullptr;
  if (PowerGetActiveScheme(nullptr, &scheme) == ERROR_SUCCESS && scheme) {
    wchar_t name[256] = {};
    DWORD size = sizeof(name) - sizeof(wchar_t);
    if (PowerReadFriendlyName(nullptr, scheme, nullptr, nullptr, reinterpret_cast<UCHAR*>(name), &size) == ERROR_SUCCESS)
      text = "power plan " + os::utf8(std::wstring(name));
    LocalFree(scheme);
  }
  const auto power = processor_power();
  if (!power.empty()) {
    if (!text.empty()) text += ", ";
    text += "up to " + std::to_string(power[0].max_mhz) + " MHz";
  }
  return text;
#else
  return {};
#endif
}

unsigned clock_limit_mhz() {
#ifdef _WIN32
  unsigned limit = 0;
  for (const auto& p : processor_power())
    if (p.mhz_limit && p.mhz_limit < p.max_mhz && (!limit || p.mhz_limit < limit)) limit = p.mhz_limit;
  return limit;
#else
  return 0;
#endif
}

void ask_not_to_throttle() {
#ifdef _WIN32
  // Windows 10 1709 and later; looked up, so that older systems still start.
  struct State {  // PROCESS_POWER_THROTTLING_STATE
    ULONG version, control_mask, state_mask;
  };
  using SetInformation = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD);
  static const auto set_information = reinterpret_cast<SetInformation>(
      reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation")));
  if (!set_information) return;
  State state{1, 0x1 /* execution speed */, 0 /* off */};
  set_information(GetCurrentProcess(), 4 /* ProcessPowerThrottling */, &state, sizeof(state));
#endif
}

std::string processor_name() {
#ifdef _WIN32
  HKEY key;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ, &key) !=
      ERROR_SUCCESS)
    return {};
  wchar_t buffer[256] = {};
  DWORD size = sizeof(buffer) - sizeof(wchar_t);
  const bool ok = RegQueryValueExW(key, L"ProcessorNameString", nullptr, nullptr, reinterpret_cast<BYTE*>(buffer),
                                   &size) == ERROR_SUCCESS;
  RegCloseKey(key);
  if (!ok) return {};
  std::string name = os::utf8(std::wstring(buffer));
  while (!name.empty() && (name.back() == ' ' || name.back() == '\0')) name.pop_back();
  return name;
#else
  return {};
#endif
}

unsigned logical_processors() { return std::max(1u, std::thread::hardware_concurrency()); }

}  // namespace os
