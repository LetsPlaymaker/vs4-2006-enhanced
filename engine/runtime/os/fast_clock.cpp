// SPDX-License-Identifier: GPL-3.0-or-later

#include "os/fast_clock.h"

#include <algorithm>
#include <atomic>
#include <chrono>

#if defined(__x86_64__) || defined(_M_X64)
#define VS4E_FAST_CLOCK 1
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#else
#include <cpuid.h>
#include <x86intrin.h>
#endif
#endif

namespace os {

using gekko::s64;
using gekko::u32;
using gekko::u64;

namespace {

u64 system_steady_ns() {
  return static_cast<u64>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

#if VS4E_FAST_CLOCK

bool invariant_counter() {
#if defined(_MSC_VER) && !defined(__clang__)
  int r[4];
  __cpuid(r, 0x80000000);
  if (static_cast<unsigned>(r[0]) < 0x80000007u) return false;
  __cpuid(r, 0x80000007);
  return (r[3] >> 8) & 1;
#else
  unsigned a, b, c, d;
  if (!__get_cpuid(0x80000000u, &a, &b, &c, &d) || a < 0x80000007u) return false;
  __get_cpuid(0x80000007u, &a, &b, &c, &d);
  return (d >> 8) & 1;
#endif
}

// (a * b) >> 32 without overflow: b is nanoseconds a tick, 32.32 fixed point.
u64 scale(u64 a, u64 b) {
#if defined(__SIZEOF_INT128__)
  return static_cast<u64>((static_cast<unsigned __int128>(a) * b) >> 32);
#else
  u64 hi;
  const u64 lo = _umul128(a, b, &hi);
  return (hi << 32) | (lo >> 32);
#endif
}

constexpr u64 kWarmUpNs = 20'000'000;   // the steady clock alone until then
constexpr u64 kSyncNs = 50'000'000;     // compared with the steady clock this often
constexpr double kHorizonNs = 200e6;    // an error is taken out over this long
constexpr double kMaxSlew = 0.0005;     // by at most 0.05 % faster or slower
constexpr s64 kJumpNs = 1'000'000;      // behind by more (the system slept): caught up at once

// counter -> time: base_ns + (counter - base_counter) * rate >> 32. Written
// under the seqlock by the one thread that holds g_writing.
std::atomic<u32> g_seq{0};
std::atomic<u64> g_base_counter{0}, g_base_ns{0}, g_rate{0}, g_next_sync{~u64{0}};
std::atomic<bool> g_on{false};
std::atomic_flag g_writing = ATOMIC_FLAG_INIT;
// The first reading, for the long-term rate.
std::atomic<u64> g_start_counter{0}, g_start_ns{0};
std::atomic<int> g_state{0};  // 0 not started, 1 warming up, 2 on, -1 never (no invariant counter)

void publish(u64 counter, u64 ns, u64 rate, u64 next_sync) {
  g_seq.fetch_add(1, std::memory_order_relaxed);  // odd: being written
  std::atomic_thread_fence(std::memory_order_release);
  g_base_counter.store(counter, std::memory_order_relaxed);
  g_base_ns.store(ns, std::memory_order_relaxed);
  g_rate.store(rate, std::memory_order_relaxed);
  g_next_sync.store(next_sync, std::memory_order_relaxed);
  g_seq.fetch_add(1, std::memory_order_release);
}

// The steady clock and the counter at (about) the same moment.
void sample(u64* counter, u64* ns) {
  const u64 c0 = __rdtsc();
  *ns = system_steady_ns();
  const u64 c1 = __rdtsc();
  *counter = c0 + (c1 - c0) / 2;
}

double long_term_rate(u64 counter, u64 ns) {
  const u64 ticks = counter - g_start_counter.load(std::memory_order_relaxed);
  const u64 elapsed = ns - g_start_ns.load(std::memory_order_relaxed);
  return ticks ? static_cast<double>(elapsed) / static_cast<double>(ticks) * 4294967296.0 : 0.0;
}

u64 ticks_for(double rate, u64 ns) { return static_cast<u64>(static_cast<double>(ns) * 4294967296.0 / rate); }

// Before the counter is used: the steady clock, and the start of the measure.
u64 warm_up() {
  int state = g_state.load(std::memory_order_acquire);
  if (state == 0) {
    int expected = 0;
    if (g_state.compare_exchange_strong(expected, -2, std::memory_order_acq_rel)) {
      if (!invariant_counter()) {
        g_state.store(-1, std::memory_order_release);
      } else {
        u64 c, ns;
        sample(&c, &ns);
        g_start_counter.store(c, std::memory_order_relaxed);
        g_start_ns.store(ns, std::memory_order_relaxed);
        g_state.store(1, std::memory_order_release);
      }
    }
    return system_steady_ns();
  }
  if (state != 1) return system_steady_ns();  // never, or another thread is starting it
  u64 c, ns;
  sample(&c, &ns);
  if (ns - g_start_ns.load(std::memory_order_relaxed) < kWarmUpNs) return ns;
  if (g_writing.test_and_set(std::memory_order_acquire)) return ns;
  if (g_state.load(std::memory_order_relaxed) == 1) {
    const double rate = long_term_rate(c, ns);
    if (rate > 0.0) {
      publish(c, ns, static_cast<u64>(rate), c + ticks_for(rate, kSyncNs));
      g_on.store(true, std::memory_order_release);
      g_state.store(2, std::memory_order_release);
    }
  }
  g_writing.clear(std::memory_order_release);
  return ns;
}

// Compares with the steady clock and sets the rate for the next interval.
void resync() {
  if (g_writing.test_and_set(std::memory_order_acquire)) return;  // another thread is at it
  u64 c, ns;
  sample(&c, &ns);
  const u64 base_counter = g_base_counter.load(std::memory_order_relaxed);
  const u64 base_ns = g_base_ns.load(std::memory_order_relaxed);
  const u64 rate = g_rate.load(std::memory_order_relaxed);
  if (c > base_counter && c >= g_next_sync.load(std::memory_order_relaxed)) {
    const u64 ours = base_ns + scale(c - base_counter, rate);
    const s64 error = static_cast<s64>(ns - ours);  // > 0: this clock is behind
    const double long_term = long_term_rate(c, ns);
    if (long_term > 0.0) {
      u64 at = ours;
      double slew = static_cast<double>(error) / kHorizonNs;
      if (error > kJumpNs) {
        at = ns;  // forward only
        slew = 0.0;
      }
      slew = std::clamp(slew, -kMaxSlew, kMaxSlew);
      const double next_rate = long_term * (1.0 + slew);
      publish(c, at, static_cast<u64>(next_rate), c + ticks_for(next_rate, kSyncNs));
    }
  }
  g_writing.clear(std::memory_order_release);
}

#endif  // VS4E_FAST_CLOCK

}  // namespace

u64 steady_ns() {
#if VS4E_FAST_CLOCK
  if (g_on.load(std::memory_order_acquire)) [[likely]] {
    for (;;) {
      const u32 seq = g_seq.load(std::memory_order_acquire);
      if (seq & 1) [[unlikely]] continue;
      const u64 base_counter = g_base_counter.load(std::memory_order_relaxed);
      const u64 base_ns = g_base_ns.load(std::memory_order_relaxed);
      const u64 rate = g_rate.load(std::memory_order_relaxed);
      const u64 next_sync = g_next_sync.load(std::memory_order_relaxed);
      std::atomic_thread_fence(std::memory_order_acquire);
      if (g_seq.load(std::memory_order_relaxed) != seq) [[unlikely]] continue;
      const u64 c = __rdtsc();
      if (c >= next_sync) [[unlikely]] {
        resync();
        if (g_seq.load(std::memory_order_acquire) != seq) continue;  // read the new rate
      }
      return base_ns + (c > base_counter ? scale(c - base_counter, rate) : 0);
    }
  }
  return warm_up();
#else
  return system_steady_ns();
#endif
}

bool steady_ns_from_counter() {
#if VS4E_FAST_CLOCK
  return g_on.load(std::memory_order_acquire);
#else
  return false;
#endif
}

}  // namespace os
