// SPDX-License-Identifier: GPL-3.0-or-later
//
// Virtua Striker 4's own messages; see game_log.h.

#include "game_log.h"

#include <atomic>
#include <cstdio>
#include <string>

#include "os/printf.h"
#include "ppc_recomp_shared.h"

namespace {

std::atomic<bool> g_enabled{false};

// One "[game]" line per line of the message (blank lines are left out), on
// stdout, which the launcher's log and a redirected console both get.
void print(const std::string& text) {
  std::string out;
  std::size_t start = 0;
  while (start < text.size()) {
    std::size_t end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    if (end > start) out += "[game] " + os::sjis_to_utf8(text.substr(start, end - start)) + "\n";
    start = end + 1;
  }
  std::fputs(out.c_str(), stdout);
  std::fflush(stdout);
}

}  // namespace

namespace vs4_log {

void enable(bool on) { g_enabled = on; }

}  // namespace vs4_log

namespace guest {

// OSPanic(const char* file, int line, const char* fmt, ...): the SDK's, which
// prints through vprintf and then halts. Printed here first, then left to run.
PPC_FUNC(OSPanic) {
  print("OSPanic " + os::read_guest_string(base, ctx.gpr[3]) + ":" + std::to_string(static_cast<gekko::s32>(ctx.gpr[4])) +
        ": " + os::format_guest(ctx, base, ctx.gpr[5], 6));
  __imp__OSPanic(ctx, base);
}

// DBPrintf(const char* fmt, ...): the OS's messages for a debugger.
PPC_FUNC(DBPrintf) {
  if (!g_enabled) return __imp__DBPrintf(ctx, base);
  print(os::format_guest(ctx, base, ctx.gpr[3], 4));
}

}  // namespace guest
