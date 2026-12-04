// SPDX-License-Identifier: GPL-3.0-or-later
//
// Based on Dolphin's CommandProcessor.cpp and PixelEngine.cpp (Copyright
// Dolphin Emulator Project, GPL-2.0-or-later).

#include "gx/gpu.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <bit>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__)
#include <immintrin.h>
#endif

#include "os/thread_stats.h"

namespace gx {

namespace {

// CP registers.
enum : u32 {
  CP_STATUS = 0x00,
  CP_CTRL = 0x02,
  CP_CLEAR = 0x04,
  CP_PERF_SELECT = 0x06,
  CP_UNK_0A = 0x0A,
  CP_FIFO_BASE = 0x20,
  CP_FIFO_END = 0x24,
  CP_FIFO_HI_WATERMARK = 0x28,
  CP_FIFO_LO_WATERMARK = 0x2C,
  CP_FIFO_RW_DISTANCE = 0x30,
  CP_FIFO_WRITE_POINTER = 0x34,
  CP_FIFO_READ_POINTER = 0x38,
  CP_FIFO_BREAKPOINT = 0x3C,
  CP_CLKS_PER_VTX_OUT = 0x64,
};

// CP status bits.
constexpr u16 ST_OVERFLOW = 1u << 0;
constexpr u16 ST_UNDERFLOW = 1u << 1;
constexpr u16 ST_READ_IDLE = 1u << 2;
constexpr u16 ST_COMMAND_IDLE = 1u << 3;
constexpr u16 ST_BREAKPOINT = 1u << 4;

// CP control bits.
constexpr u16 CTRL_GP_READ_ENABLE = 1u << 0;
constexpr u16 CTRL_BP_ENABLE = 1u << 1;
constexpr u16 CTRL_OVERFLOW_INT = 1u << 2;
constexpr u16 CTRL_UNDERFLOW_INT = 1u << 3;
constexpr u16 CTRL_GP_LINK = 1u << 4;
constexpr u16 CTRL_BP_INT = 1u << 5;

// PE registers.
constexpr u32 PE_CTRL = 0x0A;
constexpr u32 PE_TOKEN = 0x0E;
constexpr u16 PE_TOKEN_ENABLE = 1u << 0;
constexpr u16 PE_FINISH_ENABLE = 1u << 1;
constexpr u16 PE_TOKEN_CLEAR = 1u << 2;
constexpr u16 PE_FINISH_CLEAR = 1u << 3;

constexpr u32 kFifoPointerMask = 0x03FFFFE0;

// Reads/writes the low or high half of a 32-bit register.
u16 half(u32 reg, u32 offset) { return static_cast<u16>((offset & 2) ? reg >> 16 : reg); }
void set_half(u32& reg, u32 offset, u16 v, u32 mask) {
  reg = (offset & 2) ? ((reg & 0x0000FFFF) | (u32{v} << 16)) : ((reg & 0xFFFF0000) | v);
  reg &= mask;
}

}  // namespace

class CpDevice : public hw::Device {
 public:
  CpDevice(hw::Hardware& hw, Gpu& gpu) : Device(hw), gpu_(gpu) {}
  u32 read(u32 offset, u32 size) override {
    if (size == 4) return (u32{gpu_.cp_reg_read(offset)} << 16) | gpu_.cp_reg_read(offset + 2);
    return gpu_.cp_reg_read(offset & ~1u);
  }
  void write(u32 offset, u32 value, u32 size) override {
    if (size == 4) {
      gpu_.cp_reg_write(offset, static_cast<u16>(value >> 16));
      gpu_.cp_reg_write(offset + 2, static_cast<u16>(value));
    } else {
      gpu_.cp_reg_write(offset & ~1u, static_cast<u16>(value));
    }
  }
  const char* name() const override { return "CP"; }

 private:
  Gpu& gpu_;
};

class PeDevice : public hw::Device {
 public:
  PeDevice(hw::Hardware& hw, Gpu& gpu) : Device(hw), gpu_(gpu) {}
  u32 read(u32 offset, u32 size) override {
    if (size == 4) return (u32{gpu_.pe_reg_read(offset)} << 16) | gpu_.pe_reg_read(offset + 2);
    return gpu_.pe_reg_read(offset & ~1u);
  }
  void write(u32 offset, u32 value, u32 size) override {
    if (size == 4) {
      gpu_.pe_reg_write(offset, static_cast<u16>(value >> 16));
      gpu_.pe_reg_write(offset + 2, static_cast<u16>(value));
    } else {
      gpu_.pe_reg_write(offset & ~1u, static_cast<u16>(value));
    }
  }
  const char* name() const override { return "PE"; }

 private:
  Gpu& gpu_;
};

Gpu::Gpu(hw::Hardware& hw)
    : hw_(hw), frontend_(&Gpu::read_memory, this), decoder_(*this, &Gpu::read_display_list, this) {
  frontend_.set_ram(hw.ram(0, 0), hw.mem1_size());
}
Gpu::~Gpu() {
  if (!thread_.joinable()) return;
  {
    std::lock_guard lock(ring_mutex_);
    stop_ = true;
  }
  work_cv_.notify_all();
  thread_.join();
  frontend_.wait_for_vertex_stage();  // what was decoded still reaches the output
}

// ---- Threaded decoding -------------------------------------------------------------------------

namespace {

// The ring between the game's thread and the decoding (whole bursts).
constexpr u64 kRingSize = 32u << 20;
// Batched wakes: how much may wait before the game wakes the decoding.
constexpr u64 kBatchBytes = 64u << 10;  // the game hands over ~1 MiB a frame

}  // namespace

namespace {
int g_batched_wakes = -1;
bool spin_before_sleep();
}  // namespace

void Gpu::set_batched_wakes(int mode) { g_batched_wakes = mode; }

void Gpu::set_threaded(bool on) {
  if (!on || threaded_) return;
  threaded_ = true;
  // Batched only when asked for (user/tuning.txt): since the decoding clears
  // its sleep flag as it is woken, each burst wakes it ~once a frame anyway
  // (PC: 5,702 against 5,700 in 90 s), and on the Steam Deck (behind the
  // frame) the game waited for the GPU in a loop that reads its clock, 1 s
  // a frame, with the frame's last bytes (under 64 KiB) never decoded.
  batched_ = g_batched_wakes == 1;
  // Before the game waits for an interrupt (the GPU's own among them): what
  // it handed over without a wake-up gets decoded.
  if (batched_) hw_.before_idle_wait = [this] { kick(); };
  ring_.resize(kRingSize);
  // Where the game looks at how far the GPU has got (the CP's status, read
  // pointer and distance, the PE's token), all it handed over is decoded
  // first; outside the device lock, which the decoding may need.
  hw_.before_gpu_read = [this](u32 addr) {
    const u32 offset = addr & 0x1FFF;
    if (offset == CP_STATUS || (offset & ~3u) == CP_FIFO_RW_DISTANCE || (offset & ~3u) == CP_FIFO_READ_POINTER ||
        offset == 0x1000 + PE_TOKEN)
      drain();
  };
  // The vertex work on a third thread: the game waits only for the
  // decoding (draw done, tokens), which no longer includes it.
  frontend_.start_split();
  thread_ = std::thread([this] {
    os::name_this_thread("gx decode");
    decode_loop();
  });
}

void Gpu::hand_over(const u8* bytes) {
  const u64 handed = handed_.load(std::memory_order_relaxed);
  // A full ring: the decoding is far behind (the renderer holds it up).
  // Said in the log, not waited out silently: it should never happen (a CP
  // register written then, under the device lock, could wait for ever).
  if (handed + 32 - decoded_.load(std::memory_order_acquire) > kRingSize) {
    static u64 times = 0;
    const auto start = std::chrono::steady_clock::now();
    hw_.begin_host_work();  // the one handing over that takes long (see on_gather_burst)
    std::unique_lock lock(ring_mutex_);
    done_cv_.wait(lock, [&] { return handed + 32 - decoded_.load(std::memory_order_acquire) <= kRingSize; });
    lock.unlock();
    hw_.end_host_work();
    if (times++ % 100 == 0)
      std::fprintf(stderr, "[gx] the decoding fell 32 MiB behind: the game waited %.1f ms (%llu times so far)\n",
                   std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(),
                   static_cast<unsigned long long>(times));
  }
  std::memcpy(&ring_[handed % kRingSize], bytes, 32);
  handed_.store(handed + 32, std::memory_order_seq_cst);
  // Batched: the wake-up is a system call (several microseconds under
  // Proton), and the game hands over 32 bytes at a time, ~140 wake-ups a
  // frame: only once 64 KiB wait (kick() does the rest).
  if (decoder_sleeps_.load(std::memory_order_seq_cst) &&
      (!batched_ || handed + 32 - decoded_.load(std::memory_order_acquire) >= kBatchBytes)) {
    std::lock_guard lock(ring_mutex_);
    // Cleared here, under the lock the decoding thread sets it under: else
    // every burst until that thread actually runs woke it again (a system
    // call each: most of the ~200 wake-ups a frame were such repeats).
    if (decoder_sleeps_.load(std::memory_order_relaxed)) {
      decoder_sleeps_.store(false, std::memory_order_seq_cst);
      wakes_.fetch_add(1, std::memory_order_relaxed);
      work_cv_.notify_one();
    }
  }
}

void Gpu::kick() {
  if (!threaded_) return;
  // handed_ before decoder_sleeps_, as in hand_over: the decoding thread sets
  // decoder_sleeps_ before it looks at handed_ a last time.
  if (handed_.load(std::memory_order_seq_cst) == decoded_.load(std::memory_order_acquire)) return;
  if (!decoder_sleeps_.load(std::memory_order_seq_cst)) return;
  std::lock_guard lock(ring_mutex_);
  if (!decoder_sleeps_.load(std::memory_order_relaxed)) return;
  decoder_sleeps_.store(false, std::memory_order_seq_cst);
  wakes_.fetch_add(1, std::memory_order_relaxed);
  kicks_.fetch_add(1, std::memory_order_relaxed);
  work_cv_.notify_one();
}

void Gpu::drain() {
  if (!threaded_) return;
  // Until the decoding thread stands idle (idle_at_), not only until it has
  // decoded all: it hands its work on to the vertex stage after that, which
  // must not run while the game peeks into the EFB (both use the stage's
  // batch).
  const u64 handed = handed_.load(std::memory_order_relaxed);
  if (idle_at_.load(std::memory_order_acquire) == handed) return;
  drains_.fetch_add(1, std::memory_order_relaxed);
  kick();
  std::unique_lock lock(ring_mutex_);
  done_cv_.wait(lock, [&] { return idle_at_.load(std::memory_order_acquire) == handed; });
}

namespace {

// The logical processors this process may run on (its affinity: fewer than
// the machine's when limited, as by a launcher or the benchmark).
unsigned usable_processors() {
#ifdef _WIN32
  DWORD_PTR process = 0, system = 0;
  if (GetProcessAffinityMask(GetCurrentProcess(), &process, &system) && process)
    return static_cast<unsigned>(std::popcount(static_cast<unsigned long long>(process)));
#endif
  return std::thread::hardware_concurrency();
}

// The processor's cores (not their threads), 0 if unknown.
unsigned physical_cores() {
#ifdef _WIN32
  DWORD bytes = 0;
  GetLogicalProcessorInformation(nullptr, &bytes);
  std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> info(bytes / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION));
  if (info.empty() || !GetLogicalProcessorInformation(info.data(), &bytes)) return 0;
  unsigned cores = 0;
  for (const auto& i : info)
    if (i.Relationship == RelationProcessorCore) ++cores;
  return cores;
#else
  return 0;
#endif
}

// With 6 or more logical processors on 6 or more cores there is one to spare
// for a short spin; with fewer, the spin would take time from the game's own
// thread (2 cores with 4 threads: a third more decoding time, measured; the
// Steam Deck's 4 cores with 8 threads share them too).
bool spin_before_sleep() {
  static const bool spin = [] {
    const unsigned cores = physical_cores();
    return usable_processors() >= 6 && (cores == 0 || cores >= 6);
  }();
  return spin;
}

inline void spin_pause() {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__)
  _mm_pause();
#elif defined(__aarch64__)
  __asm__ volatile("yield");
#endif
}

}  // namespace

void Gpu::decode_loop() {
  for (;;) {
    u64 decoded = decoded_.load(std::memory_order_relaxed);
    u64 handed = handed_.load(std::memory_order_acquire);
    if (handed == decoded) {
      // Nothing more to decode for now: the vertex stage gets what it has
      // been given so far (before the game is told the decoding caught up).
      frontend_.flush_work();
      std::unique_lock lock(ring_mutex_);
      idle_at_.store(decoded, std::memory_order_release);
      done_cv_.notify_all();
      if (spin_before_sleep()) {
        // The game hands over 32 bytes at a time, microseconds apart: waiting
        // a little for the next ones awake spares it the kernel call that
        // wakes this thread (and this thread the wake-up's latency) for each.
        lock.unlock();
        const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(60);
        for (u32 n = 1; handed_.load(std::memory_order_acquire) == decoded && !stop_.load(std::memory_order_relaxed); ++n) {
          spin_pause();
          if (n % 64 == 0 && std::chrono::steady_clock::now() > until) break;
        }
        if (handed_.load(std::memory_order_acquire) != decoded) continue;
        lock.lock();
      }
      const auto ready = [&] { return stop_.load() || handed_.load(std::memory_order_seq_cst) != decoded; };
      // Batched: at most 2 ms asleep with bytes handed over (a game that waits
      // for the GPU without sleeping, e.g. in a loop on its clock, no longer
      // waits until it gives up).
      const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(2);
      // The flag is set again before each wait: whoever wakes this thread
      // clears it (hand_over, kick), and a wake can come for bytes already
      // decoded. The game saw the flag set, was held up before it took the
      // lock, and meanwhile this thread ran, decoded those bytes and went to
      // sleep again: woken for nothing, it slept on with the flag clear, and
      // no later burst woke it (the game hung in drain(); seen on 1 core with
      // 2 threads, 1 run in 2).
      for (;;) {
        decoder_sleeps_.store(true, std::memory_order_seq_cst);
        if (ready()) break;
        if (batched_) {
          if (work_cv_.wait_until(lock, until) == std::cv_status::timeout) break;
        } else {
          work_cv_.wait(lock);
        }
      }
      decoder_sleeps_.store(false, std::memory_order_relaxed);
      if (stop_.load()) return;
      continue;
    }
    frontend_.wait_for_output();
    // Up to the ring's end at a time, at most 64 KiB (the game's side gets
    // its room back as it goes).
    const u64 at = decoded % kRingSize;
    const u64 n = std::min<u64>({handed - decoded, kRingSize - at, u64{64} << 10});
    pending_.insert(pending_.end(), ring_.begin() + static_cast<std::ptrdiff_t>(at),
                    ring_.begin() + static_cast<std::ptrdiff_t>(at + n));
    const std::size_t used = decoder_.run(pending_);
    pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(used));
    decoded_.store(decoded + n, std::memory_order_release);
    if (handed_.load(std::memory_order_acquire) - (decoded + n) < kRingSize / 2) {
      std::lock_guard lock(ring_mutex_);
      done_cv_.notify_all();
    }
  }
}

std::unique_ptr<hw::Device> Gpu::make_cp_device() { return std::make_unique<CpDevice>(hw_, *this); }
std::unique_ptr<hw::Device> Gpu::make_pe_device() { return std::make_unique<PeDevice>(hw_, *this); }

const u8* Gpu::read_memory(void* context, u32 address, u32 size) {
  return static_cast<Gpu*>(context)->hw_.ram(address, size);
}

std::span<const u8> Gpu::read_display_list(void* context, u32 address, u32 size) {
  auto* gpu = static_cast<Gpu*>(context);
  const u8* p = gpu->hw_.ram(address, size);
  if (!p) {
    std::fprintf(stderr, "[gx] display list out of range: %08X size %u\n", address, size);
    return {};
  }
  return {p, size};
}

// ---- Command processor -----------------------------------------------------------------------

u32 Gpu::distance() const { return rw_distance_; }

void Gpu::state(hw::StateIO& io) {
  drain();
  io.section("gpu");
  io.vector(pending_);
  io(cp_ctrl_);
  io(perf_select_);
  io(unk_0a_);
  io(base_);
  io(end_);
  io(hi_watermark_);
  io(lo_watermark_);
  io(rw_distance_);
  io(wptr_);
  io(rptr_);
  io(breakpoint_);
  io(cp_interrupt_);
  io(pe_regs_);
  io(pe_ctrl_);
  io(token_);
  io(token_signaled_);
  io(finish_signaled_);
  decoder_.state(io);
  frontend_.state(io);
  if (!io.loading() || io.failed()) return;
  update_cp_interrupt();
  update_pe_interrupts();
}

u16 Gpu::cp_reg_read(u32 offset) {
  switch (offset & ~3u) {
    case CP_FIFO_BASE: return half(base_, offset);
    case CP_FIFO_END: return half(end_, offset);
    case CP_FIFO_HI_WATERMARK: return half(hi_watermark_, offset);
    case CP_FIFO_LO_WATERMARK: return half(lo_watermark_, offset);
    case CP_FIFO_RW_DISTANCE: return half(rw_distance_, offset);
    case CP_FIFO_WRITE_POINTER: return half(wptr_, offset);
    case CP_FIFO_READ_POINTER: return half(rptr_, offset);
    case CP_FIFO_BREAKPOINT: return half(breakpoint_, offset);
    default: break;
  }
  switch (offset) {
    case CP_STATUS: {
      u16 status = 0;
      if (rw_distance_ > hi_watermark_) status |= ST_OVERFLOW;
      if (rw_distance_ < lo_watermark_) status |= ST_UNDERFLOW;
      if (rw_distance_ == 0 || rptr_ == wptr_) status |= ST_READ_IDLE;
      if (rw_distance_ == 0 || !(cp_ctrl_ & CTRL_GP_READ_ENABLE)) status |= ST_COMMAND_IDLE;
      if ((cp_ctrl_ & CTRL_BP_ENABLE) && rptr_ == breakpoint_) status |= ST_BREAKPOINT;
      return status;
    }
    case CP_CTRL: return cp_ctrl_;
    case CP_PERF_SELECT: return perf_select_;
    case CP_UNK_0A: return unk_0a_;
    case CP_CLKS_PER_VTX_OUT: return 4;
    default: return 0;  // metrics
  }
}

void Gpu::cp_reg_write(u32 offset, u16 v) {
  switch (offset & ~3u) {
    case CP_FIFO_BASE: set_half(base_, offset, v, kFifoPointerMask); return;
    case CP_FIFO_END: set_half(end_, offset, v, kFifoPointerMask); return;
    case CP_FIFO_HI_WATERMARK: set_half(hi_watermark_, offset, v, kFifoPointerMask); return;
    case CP_FIFO_LO_WATERMARK: set_half(lo_watermark_, offset, v, kFifoPointerMask); return;
    case CP_FIFO_RW_DISTANCE:
      set_half(rw_distance_, offset, v, kFifoPointerMask);
      if (offset & 2) run();
      return;
    case CP_FIFO_WRITE_POINTER: set_half(wptr_, offset, v, kFifoPointerMask); return;
    case CP_FIFO_READ_POINTER: set_half(rptr_, offset, v, kFifoPointerMask); return;
    case CP_FIFO_BREAKPOINT: set_half(breakpoint_, offset, v, kFifoPointerMask); return;
    default: break;
  }
  switch (offset) {
    case CP_CTRL:
      cp_ctrl_ = v & 0x3F;
      update_cp_interrupt();
      run();
      break;
    case CP_CLEAR: run(); break;  // clears overflow/underflow latches (not modelled)
    case CP_PERF_SELECT: perf_select_ = v & 7; break;
    case CP_UNK_0A: unk_0a_ = v & 0xFF; break;
    default: break;
  }
}

void Gpu::on_gather_burst() {
  // The game cannot take interrupts until this returns (see
  // Hardware::begin_host_work): counted as host work when it decodes here.
  // With a decoding thread a burst is handed over in well under a
  // microsecond, less than the two clock reads that would count it (each
  // ~0.2 us under Proton, at ~16,000 bursts a frame: 3 ms a frame on a Steam
  // Deck); its one long wait, a full ring, counts itself (hand_over).
  if (!threaded_) {
    hw_.begin_host_work();
    frontend_.wait_for_output();  // else the decoding thread waits
  }
  // Without the hardware's lock: the command processor, the pixel engine
  // and the front end belong to the thread running guest code (only it
  // writes the FIFO and their registers), and interrupts are raised through
  // Hardware::set_interrupt, which locks. So the machine's timers (retraces,
  // the audio DMA, the DSP) go on while a long draw is decoded.
  if (cp_ctrl_ & CTRL_GP_LINK) {
    // Linked: the CPU is writing into the FIFO the GPU reads.
    wptr_ = wptr_ == end_ ? base_ : wptr_ + 32;
    rw_distance_ += 32;
  }
  run();
  if (!threaded_) hw_.end_host_work();
}

void Gpu::run() {
  if (running_) return;
  running_ = true;
  while ((cp_ctrl_ & CTRL_GP_READ_ENABLE) && rw_distance_ >= 32) {
    if ((cp_ctrl_ & CTRL_BP_ENABLE) && rptr_ == breakpoint_) break;
    const u8* src = hw_.ram(rptr_, 32);
    if (!src) {
      std::fprintf(stderr, "[gx] FIFO read pointer out of range: %08X\n", rptr_);
      rw_distance_ = 0;
      break;
    }
    rptr_ = rptr_ == end_ ? base_ : rptr_ + 32;
    rw_distance_ -= 32;
    if (threaded_) {
      hand_over(src);  // read now: the game may write this part of the FIFO again
      continue;
    }
    pending_.insert(pending_.end(), src, src + 32);
    const std::size_t used = decoder_.run(pending_);
    pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(used));
  }
  update_cp_interrupt();
  running_ = false;
}

void Gpu::update_cp_interrupt() {
  const bool breakpoint = (cp_ctrl_ & CTRL_BP_ENABLE) && (cp_ctrl_ & CTRL_BP_INT) && rptr_ == breakpoint_;
  const bool overflow = (cp_ctrl_ & CTRL_OVERFLOW_INT) && rw_distance_ > hi_watermark_;
  const bool underflow = (cp_ctrl_ & CTRL_UNDERFLOW_INT) && rw_distance_ < lo_watermark_;
  const bool asserted = (breakpoint || overflow || underflow) && (cp_ctrl_ & CTRL_GP_READ_ENABLE);
  if (asserted != cp_interrupt_) {
    cp_interrupt_ = asserted;
    hw_.set_interrupt(hw::INT_CP, asserted);
  }
}

// ---- Pixel engine ----------------------------------------------------------------------------

u16 Gpu::pe_reg_read(u32 offset) {
  switch (offset) {
    case PE_CTRL: return pe_ctrl_;
    case PE_TOKEN: return token_;
    default: return offset < pe_regs_.size() * 2 ? pe_regs_[offset / 2] : 0;
  }
}

void Gpu::pe_reg_write(u32 offset, u16 v) {
  switch (offset) {
    case PE_CTRL:
      if (v & PE_TOKEN_CLEAR) token_signaled_ = false;
      if (v & PE_FINISH_CLEAR) finish_signaled_ = false;
      pe_ctrl_ = v & (PE_TOKEN_ENABLE | PE_FINISH_ENABLE);
      update_pe_interrupts();
      break;
    case PE_TOKEN: break;  // read-only
    default:
      if (offset < pe_regs_.size() * 2) pe_regs_[offset / 2] = v;
      break;
  }
}

void Gpu::update_pe_interrupts() {
  hw_.set_interrupt(hw::INT_PE_TOKEN, token_signaled_ && (pe_ctrl_ & PE_TOKEN_ENABLE));
  hw_.set_interrupt(hw::INT_PE_FINISH, finish_signaled_ && (pe_ctrl_ & PE_FINISH_ENABLE));
}

void Gpu::signal(bool finish, bool token_interrupt, u16 token) {
  // With threaded decoding, on the decoding thread: the device lock keeps
  // the game's PE register accesses (made with it) apart.
  std::lock_guard lock(hw_.mutex());
  if (!finish) token_ = token;
  if (token_interrupt) token_signaled_ = true;
  if (finish) finish_signaled_ = true;
  update_pe_interrupts();
}

void Gpu::bp_write(u8 reg, u32 value) {
  switch (reg) {
    case BP_SET_DRAW_DONE:
      if ((value & 0xFF) == 0x02) signal(true, false, 0);
      break;
    case BP_PE_TOKEN_INT: signal(false, true, static_cast<u16>(value)); break;
    case BP_PE_TOKEN: signal(false, false, static_cast<u16>(value)); break;
    case BP_TRIGGER_EFB_COPY:
      if (value & (1u << 14)) copies_.fetch_add(1, std::memory_order_relaxed);  // copy to the XFB
      break;
    default: break;
  }
  frontend_.bp_write(reg, value);
}

void Gpu::draw(u8 primitive, u8 vat, u16 count, std::span<const u8> vertices) {
  // Only the thread running the game writes it: no locked add.
  draws_.store(draws_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
  frontend_.draw(primitive, vat, count, vertices, decoder_.cp_regs(), decoder_.cp_serial());
}

}  // namespace gx
