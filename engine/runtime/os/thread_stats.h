// SPDX-License-Identifier: GPL-3.0-or-later
//
// Names for the process's own threads, and how much processor time each has
// used: for the benchmark (app/benchmark.h), which says where the time of a
// frame goes (the game's code, the graphics decoding, the renderer...).
#pragma once

#include <string>
#include <vector>

#include "gekko/types.h"

namespace os {

// Names the calling thread (also for debuggers, where the system allows it).
// Threads that share a name are counted together.
void name_this_thread(const std::string& name);

struct ThreadTime {
  std::string name;  // "other" for a thread without a name
  gekko::u64 cpu_ns = 0;  // user and kernel time since the thread started
};
// The name given to a thread (by its system id), "" if none.
std::string thread_name(unsigned long id);

// Every thread of the process now, threads with the same name summed.
// Empty where the system does not tell (only Windows does, for now).
std::vector<ThreadTime> thread_times();
// The same for the named threads only, without a list of the system's
// threads (cheap enough for once a second while playing).
std::vector<ThreadTime> named_thread_times();

// The processor time of the whole process (user and kernel), 0 if unknown.
gekko::u64 process_cpu_ns();

// The processor's name (e.g. "AMD Ryzen 7 5800X 8-Core Processor") and its
// logical processors; "" if unknown.
std::string processor_name();
unsigned logical_processors();

}  // namespace os
