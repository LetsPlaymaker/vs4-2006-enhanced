// SPDX-License-Identifier: GPL-3.0-or-later
//
// A sampling profiler for development. Every millisecond it records where
// each thread of the process is (its stack), then prints, for each thread
// that was busy, the functions it spent its time in: self time (inlined code
// counts towards the function it was inlined into), then inclusive time.
// Waits show up as system calls (Nt*, Zw*). Names come from the
// executable's debug symbols. Windows only.
//
// VS4E_PROFILE=START,SECONDS profiles SECONDS seconds, beginning START
// seconds after start-up. Without it, a file `request_file` (user/profile.txt)
// holding START,SECONDS does the same (empty: 90,30).
#pragma once

#include <string>

namespace os {

// Starts the profiler if VS4E_PROFILE or `request_file` asks for it (the raw
// samples to `raw_path` too, if given: see start_profiler).
void start_profiler_from_env(std::string raw_path = {}, const std::string& request_file = {});
// Profiles SECONDS seconds from now (the benchmark's --profile).
// With `raw_path`, also writes every sampled address there (thread, module,
// offset in the module, count) for tools that know the module's symbols.
void start_profiler(double seconds, std::string raw_path = {});
// A profile is being taken or printed.
bool profiler_running();

}  // namespace os
