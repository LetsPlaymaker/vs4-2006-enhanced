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

// Plain integer and floating-point arithmetic, as the translated game code
// does: `rounds` times through, the milliseconds it took. Run at a raised
// priority, so that other threads seldom take the processor meanwhile: the
// time says how fast the processor runs now (its clock).
double arithmetic_ms(int rounds);
// The processor's speed now against the first arithmetic_ms() of at least a
// million rounds (the start's probe): 1 the same, 0.5 half as fast (a lower
// clock: heat, power saving). A short run (~0.3 ms); 0 before that probe.
double speed_now();

// How busy the computer's processors were since the previous call (the first
// call: since the system started): all programs, and this process, as shares
// of all logical processors (0..1). -1 where the system does not tell.
struct Load {
  double system = -1, process = -1;
};
Load load_since_last();

// Windows' power plan and the processor's top clock, for the log ("power
// plan Balanced, up to 4700 MHz"); "" where unknown.
std::string power_text();
// The lowest clock limit Windows reports for the processors now (heat or
// power limits), in MHz, when it is below their top clock; 0 otherwise.
unsigned clock_limit_mhz();
// Asks Windows not to slow this process down to save power (it can do so
// for programs it thinks unimportant: EcoQoS).
void ask_not_to_throttle();

// The processor's name (e.g. "AMD Ryzen 7 5800X 8-Core Processor") and its
// logical processors; "" if unknown.
std::string processor_name();
unsigned logical_processors();

}  // namespace os
