// SPDX-License-Identifier: GPL-3.0-or-later
//
// PGO training builds only: the process ends without exit handlers, so the
// profile is written once, PGO_SECONDS after start, to PGO_FILE, with every
// other thread of the process suspended meanwhile (a consistent snapshot).
#include <windows.h>
#include <tlhelp32.h>
#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>
extern "C" int __llvm_profile_write_file(void);
extern "C" void __llvm_profile_set_filename(const char*);
namespace {
struct Dumper {
  Dumper() {
    const char* file = std::getenv("PGO_FILE");
    const char* secs = std::getenv("PGO_SECONDS");
    if (!file || !secs) return;
    auto* name = new std::string(file);
    const int seconds = std::atoi(secs);
    std::thread([name, seconds] {
      std::this_thread::sleep_for(std::chrono::seconds(seconds));
      __llvm_profile_set_filename(name->c_str());
      std::vector<HANDLE> suspended;
      const DWORD self = GetCurrentThreadId(), pid = GetCurrentProcessId();
      HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
      THREADENTRY32 te{sizeof(te)};
      for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
        if (HANDLE h = OpenThread(THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID)) {
          if (SuspendThread(h) != static_cast<DWORD>(-1)) suspended.push_back(h);
          else CloseHandle(h);
        }
      }
      CloseHandle(snap);
      __llvm_profile_write_file();
      for (HANDLE h : suspended) ResumeThread(h), CloseHandle(h);
    }).detach();
  }
} g_dumper;
}  // namespace
