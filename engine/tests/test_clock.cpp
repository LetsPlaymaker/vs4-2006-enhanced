// SPDX-License-Identifier: GPL-3.0-or-later
//
// os::steady_ns (os/fast_clock.h): the time-stamp counter scaled to the
// steady clock. It never goes backwards, on one thread or between threads,
// and stays within a few microseconds of std::chrono::steady_clock.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <thread>
#include <vector>

#include "os/fast_clock.h"

using gekko::s64;
using gekko::u64;

namespace {

u64 system_ns() {
  return static_cast<u64>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

}  // namespace

TEST_CASE("the fast steady clock: monotonic, and close to the steady clock") {
  // Past the warm-up, and through several resynchronisations (every 50 ms).
  const u64 end = system_ns() + 1'500'000'000ull;
  u64 last = os::steady_ns(), backwards = 0, reads = 0;
  s64 worst = 0;
  while (system_ns() < end) {
    for (int i = 0; i < 1000; ++i, ++reads) {
      const u64 t = os::steady_ns();
      if (t < last) ++backwards;
      last = t;
    }
    const u64 before = system_ns();
    const u64 ours = os::steady_ns();
    const u64 after = system_ns();
    // Outside [before, after] by how much.
    const s64 off = ours < before ? static_cast<s64>(before - ours) : ours > after ? static_cast<s64>(ours - after) : 0;
    if (system_ns() > end - 1'000'000'000ull) worst = std::max(worst, off);  // the last second: settled
  }
  CHECK(backwards == 0u);
  CHECK(reads > 100000u);
  if (os::steady_ns_from_counter()) CHECK(worst < 20'000);  // 20 us
  MESSAGE("from the counter: " << os::steady_ns_from_counter() << ", worst offset " << worst << " ns");
}

TEST_CASE("the fast steady clock between threads") {
  std::atomic<u64> shared{os::steady_ns()};
  std::atomic<u64> backwards{0};
  std::vector<std::thread> threads;
  for (int n = 0; n < 4; ++n) {
    threads.emplace_back([&] {
      for (int i = 0; i < 2'000'000; ++i) {
        // A time read after another thread published its own is not earlier.
        const u64 seen = shared.load(std::memory_order_acquire);
        const u64 t = os::steady_ns();
        if (t + 1000 < seen) backwards.fetch_add(1);  // 1 us: the counters of two cores
        u64 cur = shared.load(std::memory_order_relaxed);
        while (cur < t && !shared.compare_exchange_weak(cur, t, std::memory_order_acq_rel)) {}
      }
    });
  }
  for (auto& t : threads) t.join();
  CHECK(backwards.load() == 0u);
}
