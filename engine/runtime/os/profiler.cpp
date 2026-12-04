// SPDX-License-Identifier: GPL-3.0-or-later

#include "os/profiler.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "os/thread_stats.h"

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
// windows.h first
#include <dbghelp.h>
#include <psapi.h>
#include <timeapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <map>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace os {

namespace {

constexpr int kMaxFrames = 24;
std::atomic<int> g_running{0};

struct ThreadSamples {
  HANDLE handle = nullptr;
  DWORD64 stack_low = 0, stack_high = 0;  // the thread's stack (from its TEB); 0 if unknown
  std::unordered_map<DWORD64, unsigned> by_address;
  std::vector<std::array<DWORD64, kMaxFrames>> stacks;  // return addresses (0-terminated)
  unsigned total = 0;
};

// The process's modules and their unwind tables, read before sampling. While
// a thread is suspended nothing may take a lock it could hold: no allocation
// (the heap's lock) and no RtlLookupFunctionEntry (the loader's, under Wine).
struct Module {
  DWORD64 base = 0, end = 0;
  const RUNTIME_FUNCTION* functions = nullptr;
  DWORD count = 0;
};
std::vector<Module> g_modules;  // sorted by base

void read_modules() {
  g_modules.clear();
  HMODULE handles[1024];
  DWORD bytes = 0;
  if (!K32EnumProcessModules(GetCurrentProcess(), handles, sizeof(handles), &bytes)) return;
  for (DWORD i = 0; i < std::min<DWORD>(bytes / sizeof(HMODULE), 1024); ++i) {
    MODULEINFO info{};
    if (!K32GetModuleInformation(GetCurrentProcess(), handles[i], &info, sizeof(info))) continue;
    const auto base = reinterpret_cast<const BYTE*>(info.lpBaseOfDll);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) continue;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) continue;
    Module m;
    m.base = reinterpret_cast<DWORD64>(base);
    m.end = m.base + info.SizeOfImage;
    if (nt->OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_EXCEPTION) {
      const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
      if (dir.VirtualAddress && dir.Size && dir.VirtualAddress + dir.Size <= info.SizeOfImage) {
        m.functions = reinterpret_cast<const RUNTIME_FUNCTION*>(base + dir.VirtualAddress);
        m.count = dir.Size / sizeof(RUNTIME_FUNCTION);
      }
    }
    g_modules.push_back(m);
  }
  std::sort(g_modules.begin(), g_modules.end(), [](const Module& a, const Module& b) { return a.base < b.base; });
}

const Module* module_of(DWORD64 address) {
  auto it = std::upper_bound(g_modules.begin(), g_modules.end(), address,
                             [](DWORD64 a, const Module& m) { return a < m.base; });
  if (it == g_modules.begin()) return nullptr;
  --it;
  return address < it->end ? &*it : nullptr;
}

const RUNTIME_FUNCTION* function_of(const Module& m, DWORD64 address) {
  const DWORD rva = static_cast<DWORD>(address - m.base);
  DWORD lo = 0, hi = m.count;
  while (lo < hi) {
    const DWORD mid = (lo + hi) / 2;
    if (rva < m.functions[mid].BeginAddress) hi = mid;
    else if (rva >= m.functions[mid].EndAddress) lo = mid + 1;
    else return &m.functions[mid];
  }
  return nullptr;
}

// The stack of a thread, from its TEB (NT_TIB: StackBase, StackLimit).
void stack_bounds(HANDLE thread, ThreadSamples& t) {
  struct BasicInformation {
    LONG exit_status;
    PVOID teb;
    PVOID process, thread;  // CLIENT_ID
    ULONG_PTR affinity;
    LONG priority, base_priority;
  };
  using Query = LONG(WINAPI*)(HANDLE, int, PVOID, ULONG, PULONG);
  static const auto query = reinterpret_cast<Query>(
      reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread")));
  BasicInformation info{};
  if (!query || query(thread, 0, &info, sizeof(info), nullptr) < 0 || !info.teb) return;
  const auto* tib = static_cast<const NT_TIB*>(info.teb);
  t.stack_high = reinterpret_cast<DWORD64>(tib->StackBase);
  t.stack_low = reinterpret_cast<DWORD64>(tib->StackLimit);
}

// Walks a suspended thread's stack from its context, reading only inside its
// stack and stopping at the first address outside a known module.
void unwind(CONTEXT context, const ThreadSamples& t, std::array<DWORD64, kMaxFrames>& frames) {
  frames.fill(0);
  frames[0] = context.Rip;
  // The pages above the stack pointer are committed; a frame's unwinding
  // reads at most a little above it (saved registers, the return address).
  auto inside = [&](DWORD64 sp) { return t.stack_high && sp >= t.stack_low && sp + 512 <= t.stack_high; };
  for (int i = 1; i < kMaxFrames; ++i) {
    const Module* m = module_of(context.Rip);
    if (!m || !inside(context.Rsp)) return;
    const DWORD64 sp = context.Rsp;
    const RUNTIME_FUNCTION* function = m->functions ? function_of(*m, context.Rip) : nullptr;
    if (!function) {  // leaf function: the return address is on top of the stack
      context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);
      context.Rsp += 8;
    } else {
      void* handler_data = nullptr;
      DWORD64 establisher = 0;
      RtlVirtualUnwind(UNW_FLAG_NHANDLER, m->base, context.Rip, const_cast<RUNTIME_FUNCTION*>(function), &context,
                       &handler_data, &establisher, nullptr);
    }
    if (!context.Rip || context.Rsp <= sp) return;  // no caller, or not going up the stack
    frames[i] = context.Rip;
  }
}

std::string symbol_name(HANDLE process, DWORD64 address, DWORD64* start) {
  alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 512];
  auto* info = reinterpret_cast<SYMBOL_INFO*>(buffer);
  info->SizeOfStruct = sizeof(SYMBOL_INFO);
  info->MaxNameLen = 511;
  DWORD64 displacement = 0;
  if (SymFromAddr(process, address, &displacement, info)) {
    *start = address - displacement;
    return std::string(info->Name, info->NameLen);
  }
  // Not in a module with symbols: group by 4 KiB page.
  *start = address & ~DWORD64{0xFFF};
  char name[32];
  std::snprintf(name, sizeof(name), "?%llX", static_cast<unsigned long long>(*start));
  return name;
}

// The raw samples (start_profiler's raw_path): thread name, module file
// name, offset in the module, count.
void write_raw(const std::string& path, const std::map<DWORD, ThreadSamples>& threads) {
  std::FILE* out = std::fopen(path.c_str(), "w");
  if (!out) return;
  for (const auto& [id, t] : threads) {
    const std::string name = thread_name(id);
    for (const auto& [address, count] : t.by_address) {
      HMODULE module = nullptr;
      char file[MAX_PATH] = "?";
      DWORD64 offset = address;
      if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             reinterpret_cast<LPCSTR>(address), &module)) {
        GetModuleFileNameA(module, file, MAX_PATH);
        offset = address - reinterpret_cast<DWORD64>(module);
      }
      const char* base = std::strrchr(file, '\\');
      std::fprintf(out, "%lu\t%s\t%s\t%llX\t%u\n", id, name.empty() ? "-" : name.c_str(), base ? base + 1 : file,
                   static_cast<unsigned long long>(offset), count);
    }
  }
  std::fclose(out);
}

void run(double start_s, double duration_s, std::string raw_path) {
  std::this_thread::sleep_for(std::chrono::duration<double>(start_s));
  std::fprintf(stderr, "[profile] sampling for %.0f s\n", duration_s);
  const DWORD self = GetCurrentThreadId();
  const DWORD pid = GetCurrentProcessId();
  std::map<DWORD, ThreadSamples> threads;
  read_modules();
  timeBeginPeriod(1);

  const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(duration_s);
  auto next_scan = std::chrono::steady_clock::now();
  while (std::chrono::steady_clock::now() < end) {
    if (std::chrono::steady_clock::now() >= next_scan) {
      // Pick up new threads.
      const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
      THREADENTRY32 entry{};
      entry.dwSize = sizeof(entry);
      for (BOOL ok = Thread32First(snapshot, &entry); ok; ok = Thread32Next(snapshot, &entry)) {
        if (entry.th32OwnerProcessID != pid || entry.th32ThreadID == self || threads.count(entry.th32ThreadID)) continue;
        const HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE,
                                    entry.th32ThreadID);
        if (!h) continue;
        ThreadSamples& t = threads[entry.th32ThreadID];
        t.handle = h;
        stack_bounds(h, t);
        t.stacks.reserve(static_cast<std::size_t>(duration_s * 1000) + 64);
      }
      CloseHandle(snapshot);
      next_scan += std::chrono::seconds(1);
    }
    for (auto& [id, t] : threads) {
      // Room for the sample first: nothing is allocated while the thread is held.
      if (t.stacks.size() == t.stacks.capacity()) t.stacks.reserve(t.stacks.size() * 2 + 4096);
      if (SuspendThread(t.handle) == static_cast<DWORD>(-1)) continue;
      CONTEXT context{};
      context.ContextFlags = CONTEXT_FULL;
      const bool ok = GetThreadContext(t.handle, &context);
      if (ok) unwind(context, t, t.stacks.emplace_back());
      ResumeThread(t.handle);
      if (ok) {
        ++t.by_address[context.Rip];
        ++t.total;
      }
    }
    Sleep(1);
  }
  timeEndPeriod(1);
  if (!raw_path.empty()) write_raw(raw_path, threads);

  const HANDLE process = GetCurrentProcess();
  SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
  SymInitialize(process, nullptr, TRUE);
  for (auto& [id, t] : threads) {
    // Group by function; leave out threads that mostly wait.
    std::unordered_map<std::string, unsigned> by_function;
    unsigned waiting = 0;
    for (const auto& [address, count] : t.by_address) {
      DWORD64 start = 0;
      const std::string name = symbol_name(process, address, &start);
      if (name.rfind("Nt", 0) == 0 || name.rfind("Zw", 0) == 0) waiting += count;  // system calls: waits
      by_function[name] += count;
    }
    const unsigned busy = t.total - waiting;
    if (t.total == 0 || busy * 50 < t.total) continue;
    std::vector<std::pair<std::string, unsigned>> sorted(by_function.begin(), by_function.end());
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::fprintf(stderr, "[profile] thread %lu: %u samples, %.0f%% busy\n", id, t.total, 100.0 * busy / t.total);
    for (std::size_t i = 0; i < std::min<std::size_t>(sorted.size(), 40); ++i) {
      std::fprintf(stderr, "[profile]   %5.1f%%  %s\n", 100.0 * sorted[i].second / t.total, sorted[i].first.c_str());
    }
    // Inclusive time: every function on the stack gets the sample (once).
    std::unordered_map<DWORD64, std::string> names;
    std::unordered_map<std::string, unsigned> inclusive;
    for (const auto& stack : t.stacks) {
      std::vector<const std::string*> seen;
      for (const DWORD64 address : stack) {
        if (!address) break;
        auto it = names.find(address);
        if (it == names.end()) {
          DWORD64 start = 0;
          it = names.emplace(address, symbol_name(process, address, &start)).first;
        }
        const std::string& name = it->second;
        if (std::find_if(seen.begin(), seen.end(), [&](const std::string* n) { return *n == name; }) != seen.end()) {
          continue;
        }
        seen.push_back(&name);
        ++inclusive[name];
      }
    }
    sorted.assign(inclusive.begin(), inclusive.end());
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::fprintf(stderr, "[profile] thread %lu, inclusive:\n", id);
    for (std::size_t i = 0; i < std::min<std::size_t>(sorted.size(), 60); ++i) {
      std::fprintf(stderr, "[profile]   %5.1f%%  %s\n", 100.0 * sorted[i].second / t.total, sorted[i].first.c_str());
    }
  }
  SymCleanup(process);
  for (auto& [id, t] : threads) CloseHandle(t.handle);
  std::fflush(stderr);
  --g_running;
}

}  // namespace

void start_profiler_from_env(std::string raw_path, const std::string& request_file) {
  std::string spec;
  if (const char* env = std::getenv("VS4E_PROFILE")) {
    spec = env;
  } else if (!request_file.empty()) {
    // The same as a file (no launch option needed, e.g. on a Steam Deck).
    if (std::FILE* in = std::fopen(request_file.c_str(), "r")) {
      char line[64] = {};
      if (std::fgets(line, sizeof(line), in)) spec = line;
      std::fclose(in);
      if (spec.empty()) spec = "90,30";
    }
  }
  if (spec.empty()) return;
  double start_s = 0, duration_s = 10;
  if (std::sscanf(spec.c_str(), "%lf,%lf", &start_s, &duration_s) < 1) {
    std::fprintf(stderr, "[profile] not understood: \"%s\" (START,SECONDS, e.g. 90,30)\n", spec.c_str());
    return;
  }
  std::fprintf(stderr, "[profile] will sample for %.0f s from %.0f s on\n", duration_s, start_s);
  ++g_running;
  std::thread(run, start_s, duration_s, std::move(raw_path)).detach();
}

void start_profiler(double seconds, std::string raw_path) {
  ++g_running;
  std::thread(run, 0.0, seconds, std::move(raw_path)).detach();
}

bool profiler_running() { return g_running > 0; }

}  // namespace os

#else

namespace os {
void start_profiler_from_env(std::string, const std::string&) {
  if (std::getenv("VS4E_PROFILE")) std::fprintf(stderr, "[profile] not supported on this platform\n");
}
void start_profiler(double, std::string) { std::fprintf(stderr, "[profile] not supported on this platform\n"); }
bool profiler_running() { return false; }
}  // namespace os

#endif
