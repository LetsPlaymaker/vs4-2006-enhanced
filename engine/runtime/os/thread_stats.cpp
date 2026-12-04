// SPDX-License-Identifier: GPL-3.0-or-later

#include "os/thread_stats.h"

#include <algorithm>
#include <map>
#include <mutex>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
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
