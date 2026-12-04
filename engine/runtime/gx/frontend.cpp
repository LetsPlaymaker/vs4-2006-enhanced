// SPDX-License-Identifier: GPL-3.0-or-later
//
// Based on Dolphin's VideoCommon (BPStructs.cpp, BPFunctions.cpp,
// RenderState.cpp, PixelShaderManager.cpp; Copyright Dolphin Emulator
// Project, GPL-2.0-or-later).

#include "gx/frontend.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#elif defined(__x86_64__) || defined(__i386__)
#include <x86intrin.h>
#endif

#include "gx/ignored_registers.h"
#include "gx/texture.h"
#include "os/activity.h"

namespace gx {

namespace {

u32 be32(const u8* p) { return (u32{p[0]} << 24) | (u32{p[1]} << 16) | (u32{p[2]} << 8) | p[3]; }

// Physical addresses the GPU takes from the game (textures, TLUTs, preloads,
// EFB copies): MEM1 is up to 64 MiB (48 for GP 2, 24 for GP), as for the
// vertex arrays; reading checks the actual size.
constexpr u32 kPhysicalMask = 0x03FFFFFF;

// XXH64, for texture contents: an implementation of Yann Collet's algorithm
// (xxHash, BSD-2-Clause; see THIRD-PARTY-NOTICES.md).
u64 hash_bytes(const u8* p, std::size_t n, u64 seed = 0) {
  constexpr u64 P1 = 0x9E3779B185EBCA87ull, P2 = 0xC2B2AE3D27D4EB4Full, P3 = 0x165667B19E3779F9ull,
                P4 = 0x85EBCA77C2B2AE63ull, P5 = 0x27D4EB2F165667C5ull;
  auto read64 = [](const u8* q) {
    u64 v;
    std::memcpy(&v, q, 8);
    return v;
  };
  auto round = [](u64 acc, u64 in) { return std::rotl(acc + in * P2, 31) * P1; };
  auto merge = [&](u64 acc, u64 v) { return (acc ^ round(0, v)) * P1 + P4; };
  const u8* end = p + n;
  u64 h;
  if (n >= 32) {
    u64 v1 = seed + P1 + P2, v2 = seed + P2, v3 = seed, v4 = seed - P1;
    for (; p + 32 <= end; p += 32) {
      v1 = round(v1, read64(p));
      v2 = round(v2, read64(p + 8));
      v3 = round(v3, read64(p + 16));
      v4 = round(v4, read64(p + 24));
    }
    h = std::rotl(v1, 1) + std::rotl(v2, 7) + std::rotl(v3, 12) + std::rotl(v4, 18);
    h = merge(merge(merge(merge(h, v1), v2), v3), v4);
  } else {
    h = seed + P5;
  }
  h += n;
  for (; p + 8 <= end; p += 8) h = std::rotl(h ^ round(0, read64(p)), 27) * P1 + P4;
  if (p + 4 <= end) {
    u32 v;
    std::memcpy(&v, p, 4);
    h = std::rotl(h ^ (u64{v} * P1), 23) * P2 + P3;
    p += 4;
  }
  for (; p < end; ++p) h = std::rotl(h ^ (*p * P5), 11) * P1;
  h ^= h >> 33;
  h *= P2;
  h ^= h >> 29;
  h *= P3;
  h ^= h >> 32;
  return h;
}

// The clock for the per-draw timers: the CPU's time-stamp counter where there
// is one (invariant on the x86-64 CPUs VS4 v.2006 Enhanced runs on), converted to ns at a
// rate measured against steady_clock. Reading steady_clock (on Windows,
// QueryPerformanceCounter) four times a draw cost about 0.5 ms a frame in the
// busiest races.
#if defined(_M_X64) || defined(_M_IX86) || defined(__x86_64__) || defined(__i386__)
inline u64 ticks() { return __rdtsc(); }
#elif defined(__aarch64__)
// The generic timer's virtual count (Apple Silicon: 24 MHz).
inline u64 ticks() {
  u64 v;
  __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v));
  return v;
}
#else
inline u64 ticks() {
  return static_cast<u64>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
#endif

struct TickRate {
  u64 tick0 = 0;
  std::chrono::steady_clock::time_point time0;
  std::atomic<double> ns_per_tick{1.0};

  // Measures the rate since `tick0`.
  void measure() {
    const u64 t = ticks();
    const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - time0).count();
    if (t > tick0 && ns > 0) ns_per_tick.store(ns / static_cast<double>(t - tick0), std::memory_order_relaxed);
  }
};

TickRate& tick_rate() {
  static TickRate* rate = [] {
    auto* r = new TickRate;
    r->tick0 = ticks();
    r->time0 = std::chrono::steady_clock::now();
    // A first estimate over a millisecond; end_frame() refines it over the run.
    while (std::chrono::steady_clock::now() - r->time0 < std::chrono::milliseconds(1)) {}
    r->measure();
    return r;
  }();
  return *rate;
}

u64 ticks_to_ns(u64 t) {
  return static_cast<u64>(static_cast<double>(t) * tick_rate().ns_per_tick.load(std::memory_order_relaxed));
}

// Adds to a counter that only the thread running the game writes (guest
// threads take turns), so it needs no locked add.
void add(std::atomic<u64>& counter, u64 v) {
  counter.store(counter.load(std::memory_order_relaxed) + v, std::memory_order_relaxed);
}

// Adds the time from construction to destruction to a counter (ns).
class ScopeTimer {
 public:
  explicit ScopeTimer(std::atomic<u64>& total) : total_(total), start_(ticks()) {}
  ~ScopeTimer() { add(total_, ticks_to_ns(ticks() - start_)); }

 private:
  std::atomic<u64>& total_;
  u64 start_;
};

// A draw's time, and the part of it from the transform's start: measured
// for one draw in 8 and counted 8 times (three clock reads for each of the
// ~10,000 draws a frame were 4 % of the decoding thread's time).
class DrawTimer {
 public:
  static constexpr u32 kEvery = 8;
  explicit DrawTimer(Frontend::Stats& stats) : stats_(stats), on_(++count_ % kEvery == 0), start_(on_ ? ticks() : 0) {}
  ~DrawTimer() {
    if (!on_) return;
    const u64 end = ticks();
    add(stats_.draw_ns, kEvery * ticks_to_ns(end - start_));
    if (transform_) add(stats_.transform_ns, kEvery * ticks_to_ns(end - transform_));
  }
  void transform_starts() {
    if (on_) transform_ = ticks();
  }

 private:
  static inline u32 count_ = 0;  // only the decoding thread draws
  Frontend::Stats& stats_;
  bool on_;
  u64 start_, transform_ = 0;
};

u64 mix(u64 h, u64 v) { return (h ^ (v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2))) * 0xBF58476D1CE4E5B9ull; }

// Alpha test: can it fail, pass, or depends on the pixel? (Dolphin AlphaTest::TestResult)
enum class AlphaTestResult { Undetermined, Fail, Pass };
AlphaTestResult alpha_test_result(u32 v) {
  const u32 c0 = bits(v, 16, 3), c1 = bits(v, 19, 3);
  constexpr u32 NEVER = 0, ALWAYS = 7;
  switch (bits(v, 22, 2)) {
    case 0:  // and
      if (c0 == ALWAYS && c1 == ALWAYS) return AlphaTestResult::Pass;
      if (c0 == NEVER || c1 == NEVER) return AlphaTestResult::Fail;
      break;
    case 1:  // or
      if (c0 == ALWAYS || c1 == ALWAYS) return AlphaTestResult::Pass;
      if (c0 == NEVER && c1 == NEVER) return AlphaTestResult::Fail;
      break;
    case 2:  // xor
      if ((c0 == ALWAYS && c1 == NEVER) || (c0 == NEVER && c1 == ALWAYS)) return AlphaTestResult::Pass;
      if ((c0 == ALWAYS && c1 == ALWAYS) || (c0 == NEVER && c1 == NEVER)) return AlphaTestResult::Fail;
      break;
    default:  // xnor
      if ((c0 == ALWAYS && c1 == NEVER) || (c0 == NEVER && c1 == ALWAYS)) return AlphaTestResult::Fail;
      if ((c0 == ALWAYS && c1 == ALWAYS) || (c0 == NEVER && c1 == NEVER)) return AlphaTestResult::Pass;
      break;
  }
  return AlphaTestResult::Undetermined;
}

// 11-bit fog float (sign, 8-bit exponent, 11-bit mantissa) to float.
float fog_float(u32 sign, u32 exp, u32 mant) { return std::bit_cast<float>((sign << 31) | (exp << 23) | (mant << 12)); }

}  // namespace


Frontend::Frontend(MemoryReader read, void* context)
    : read_(read), context_(context), stage_(stats_.transform_ns), tmem_(kTmemSize, 0) {
  if (const char* env = std::getenv("VS4E_GX_DUMP")) dump_frame_ = std::strtoull(env, nullptr, 10);
  if (const char* env = std::getenv("VS4E_EFB_SYNC")) efb_sync_ = *env && *env != '0';
  bp_[BP_GENMODE] = 0;
  bp_[BP_ZMODE] = 0x17;  // test and update enabled, LEQUAL
  bp_[BP_BLENDMODE] = 0x18;  // colour and alpha update
}

Frontend::~Frontend() { stage_.stop(); }

void Frontend::start_split() {
  // Not with the debugging aids that look at a draw's results at once.
  if (dump_frame_ != ~0ull || efb_sync_ || std::getenv("VS4E_NO_SPLIT")) return;
  stage_.start_thread();
}

void Frontend::xf_put(u16 address, const u32* values, u32 n) {
  for (u32 i = 0; i < n; ++i) xf_.write(static_cast<u16>(address + i), values[i]);
  stage_.xf_write(address, values, n);
  if (stage_.batch_full()) stage_.flush();
}

Frame& Frontend::frame() {
  if (!frame_) {
    frame_ = output_ ? output_->recycle() : nullptr;
    if (frame_) frame_->clear();
    else frame_ = std::make_unique<Frame>();
    // The EFB's width only changes between displayed frames.
    if (new_display_frame_) side_ = std::min(requested_side_.load(std::memory_order_relaxed), 2048u);
    new_display_frame_ = false;
    frame_->efb_width = efb_width();
    // New frame: state and texture indices are per frame, and textures are
    // re-checked against memory at least once per frame.
    state_dirty_ = true;
    textures_dirty_ = true;
    dumping_ = frames_ == dump_frame_;
    dumped_state_ = ~0u;
    if (dumping_) std::fprintf(stderr, "[gx] ---- frame %llu ----\n", static_cast<unsigned long long>(frames_));
  }
  return *frame_;
}

void Frontend::end_frame(bool present) {
  Frame& f = frame();
  f.number = frames_;
  f.dump = dumping_;
  if (present) {
    // (finished_ns: set by the vertex stage, as it hands the frame on)
    ++frames_;
    new_display_frame_ = true;
    peeks_[0].requested = peeks_[1].requested = false;
    if (frames_ % 600 == 0) tick_rate().measure();
    // Evict textures not used for a while.
    for (auto it = textures_.begin(); it != textures_.end();) {
      if (it->second.last_used + 120 < frames_) {
        f.releases.push_back(it->second.handle);
        it = textures_.erase(it);
      } else {
        ++it;
      }
    }
    // Release EFB copies whose memory the game has written over since: a
    // texture lookup there no longer finds them (bind_texture), so they are
    // dead. GP 2 makes its shadow light map at a new address each race (64 MB
    // at 8x). A copy that is merely not sampled for a while stays.
    if (frames_ % 60 == 0) {
      for (auto it = copies_.begin(); it != copies_.end();) {
        const CopiedTexture& c = it->second;
        bool dead = false;
        if (!c.xfb && c.last_used + 300 < frames_) {
          const u32 size = texture_level_size(c.format, c.width, c.height);
          const u8* mem = read_(context_, it->first, size);
          dead = !mem || hash_bytes(mem, size) != c.memory_hash;
        }
        if (dead) {
          f.releases.push_back(c.handle);
          it = copies_.erase(it);
        } else {
          ++it;
        }
      }
    }
  } else {
    f.xfb = 0;
  }
  if (output_) {
    // At most one more frame waiting in the vertex stage: the renderer's
    // queue, which paces the game, only sees frames once they are submitted.
    stage_.wait_for_frames_below(2);
    stage_.submit(std::move(frame_));
  }
  frame_.reset();
}

// ---- CPU access to the EFB -----------------------------------------------------------------------

u32 Frontend::efb_read(u32 address, u32 alpha_mode) {
  const u32 x = (address & 0xFFF) >> 2, y = (address >> 12) & 0x3FF;
  if (!output_ || x >= kEfbWidth || y >= kEfbHeight) return 0;
  const bool depth = address & 0x00400000;
  EfbPeeks& peeks = peeks_[depth ? 1 : 0];
  auto request = [&](bool urgent) {
    auto r = std::make_shared<EfbReadback>(depth, urgent);
    Frame& f = frame();
    f.readbacks.push_back(r);
    stage_.command(f, {Command::Type::Readback, static_cast<u32>(f.readbacks.size() - 1)});
    stats_.readbacks.fetch_add(1, std::memory_order_relaxed);
    return r;
  };
  if (efb_sync_) {
    // Render everything so far, then read the whole EFB back (cached until
    // the EFB changes).
    if (!peeks.current) {
      auto r = request(true);
      end_frame(false);
      const ScopeTimer readback_timer(stats_.readback_ns);
      os::g_guest_wait.set("waiting for a readback of the picture");
      r->wait();
      os::g_guest_wait.set(nullptr);
      peeks.current = std::move(r);
    }
  } else {
    // Read back once per frame, at the first peek, without waiting; peeks
    // see the newest readback that has completed (usually last frame's).
    if (!peeks.requested) {
      peeks.requested = true;
      peeks.pending.push_back(request(false));
    }
    while (!peeks.pending.empty() && peeks.pending.front()->ready()) {
      peeks.current = std::move(peeks.pending.front());
      peeks.pending.pop_front();
    }
    if (!peeks.current) return 0;
  }
  const auto& pixels = peeks.current->pixels;
  if (pixels.size() != std::size_t{kEfbWidth} * kEfbHeight) return 0;
  const u32 v = peeks.current->value(y * kEfbWidth + x);
  if (depth) return v & 0xFFFFFF;
  // RGBA8 (red lowest) to what the game reads: ARGB.
  u32 color = (v & 0xFF00FF00) | ((v >> 16) & 0xFF) | ((v & 0xFF) << 16);
  if (pixel_format() != PixelFormat::RGBA6_Z24) color |= 0xFF000000;
  if (alpha_mode == 0) color &= 0x00FFFFFF;
  else if (alpha_mode == 1) color |= 0xFF000000;
  return color;
}

void Frontend::efb_write(u32 address, u32 value) {
  static bool warned = false;
  if (!warned) std::fprintf(stderr, "[gx] EFB writes are not supported (%08X = %08X)\n", address, value);
  warned = true;
}

// ---- Register writes -------------------------------------------------------------------------

void Frontend::bp_write(u8 reg, u32 value) {
  if (reg == BP_MASK) {
    bp_mask_ = value & 0xFFFFFF;
    return;
  }
  const u32 v = (bp_[reg] & ~bp_mask_) | (value & bp_mask_);
  bp_mask_ = 0xFFFFFF;
  bp_[reg] = v;
  if (!bp_register_used(reg)) report_ignored_register("BP", reg, v);
  state_dirty_ = true;

  // Texture registers, and which maps the TEV stages read (GENMODE's stage
  // counts, the stage orders, the indirect references).
  if ((reg >= 0x80 && reg < 0xC0) || reg == BP_GENMODE || reg == BP_IREF || (reg >= BP_TREF && reg < BP_TREF + 8))
    textures_dirty_ = true;
  switch (reg) {
    case BP_TRIGGER_EFB_COPY: efb_copy(v); break;
    case BP_LOAD_TLUT1: load_tlut(); break;
    case BP_PRELOAD_MODE:
      if (v) preload_tmem();
      break;
    case BP_TEX_INVALIDATE: textures_dirty_ = true; break;
    case BP_TEV_REGISTER_L:
    case BP_TEV_REGISTER_L + 2:
    case BP_TEV_REGISTER_L + 4:
    case BP_TEV_REGISTER_L + 6: {
      s32* r = bits(v, 23, 1) ? tev_konst_[(reg - BP_TEV_REGISTER_L) / 2] : tev_colors_[(reg - BP_TEV_REGISTER_L) / 2];
      r[0] = sbits(v, 0, 11);   // red
      r[3] = sbits(v, 12, 11);  // alpha
      break;
    }
    case BP_TEV_REGISTER_H:
    case BP_TEV_REGISTER_H + 2:
    case BP_TEV_REGISTER_H + 4:
    case BP_TEV_REGISTER_H + 6: {
      s32* r = bits(v, 23, 1) ? tev_konst_[(reg - BP_TEV_REGISTER_H) / 2] : tev_colors_[(reg - BP_TEV_REGISTER_H) / 2];
      r[2] = sbits(v, 0, 11);   // blue
      r[1] = sbits(v, 12, 11);  // green
      break;
    }
    default: break;
  }
}

void Frontend::xf_write(u16 address, std::span<const u8> words) {
  u32 values[64];  // handed on in runs of up to 64 words
  u32 n = 0;
  u16 run_address = address;
  for (std::size_t i = 0; i + 4 <= words.size(); i += 4) {
    const u32 addr = address + static_cast<u32>(i / 4);
    if (addr >= XF_END) break;  // not round into the matrices
    const u32 value = be32(words.data() + i);
    if (n == 64) {
      xf_put(run_address, values, n);
      run_address = static_cast<u16>(addr);
      n = 0;
    }
    values[n++] = value;
    if (addr >= XF_REGISTERS && !xf_register_used(addr)) report_ignored_register("XF", addr, value);
    // The draw state reads only the viewport among the XF registers (the fog
    // range) and the number of texture coordinates (the vertex size): the
    // matrix index each mesh sets needs no new state.
    if ((addr >= XF_VIEWPORT && addr < XF_VIEWPORT + 6) || addr == XF_NUM_TEXGENS) state_dirty_ = true;
  }
  if (n) xf_put(run_address, values, n);
}

void Frontend::indexed_load(u8 opcode, u32 value, const u32* cp) {
  // Loads XF memory from one of the CP arrays 12-15 (A-D).
  const u32 array = 12 + (opcode - 0x20) / 8;
  const u32 index = value >> 16;
  const u32 count = bits(value, 12, 4) + 1;
  const u32 address = value & 0xFFF;
  const u32 base = cp[0xA0 + array] & 0x03FFFFFF, stride = cp[0xB0 + array] & 0xFF;
  const u8* src = read_(context_, base + index * stride, count * 4);
  if (dumping_)
    std::fprintf(stderr, "[gx]  indexed load %02X: array %u index %u, %u words to XF %03X from %08X%s\n", opcode, array,
                 index, count, address, base + index * stride, src ? "" : " (unreadable)");
  if (!src) return;
  u32 values[16];  // count is at most 16
  for (u32 i = 0; i < count; ++i) values[i] = be32(src + 4 * i);
  xf_put(static_cast<u16>(address), values, count);
}

void Frontend::load_tlut() {
  // Copies a palette from memory into TMEM.
  const u32 src = (bp_[BP_LOAD_TLUT0] << 5) & kPhysicalMask;
  const u32 dst = bits(bp_[BP_LOAD_TLUT1], 0, 10) << 9;
  const u32 size = bits(bp_[BP_LOAD_TLUT1], 10, 11) * 32;
  if (dst + size > kTmemSize) return;
  if (const u8* p = read_(context_, src, size)) std::memcpy(tmem_.data() + dst, p, size);
  textures_dirty_ = true;
}

void Frontend::preload_tmem() {
  // GXPreLoadEntireTexture: copies a texture into TMEM ahead of use.
  const u32 src = (bp_[BP_PRELOAD_ADDR] << 5) & kPhysicalMask;
  const u32 even = bits(bp_[BP_PRELOAD_TMEM_EVEN], 0, 15) * 32;
  const u32 count = bits(bp_[BP_PRELOAD_MODE], 0, 15);
  const u32 type = bits(bp_[BP_PRELOAD_MODE], 15, 2);
  if (type == 3) {
    // RGBA8: alpha/red and green/blue halves of each tile go to different banks.
    const u32 odd = bits(bp_[BP_PRELOAD_TMEM_ODD], 0, 15) * 32;
    const u8* p = read_(context_, src, count * 64);
    if (!p) return;
    for (u32 i = 0; i < count && even + 32 * (i + 1) <= kTmemSize && odd + 32 * (i + 1) <= kTmemSize; ++i) {
      std::memcpy(tmem_.data() + even + 32 * i, p + 64 * i, 32);
      std::memcpy(tmem_.data() + odd + 32 * i, p + 64 * i + 32, 32);
    }
  } else {
    const u32 size = std::min(count * 32, even < kTmemSize ? kTmemSize - even : 0);
    if (const u8* p = read_(context_, src, size)) std::memcpy(tmem_.data() + even, p, size);
  }
  textures_dirty_ = true;
}

// ---- EFB copies and clears ---------------------------------------------------------------------

void Frontend::efb_copy(u32 trigger) {
  const u32 tl = bp_[BP_EFB_TL], wh = bp_[BP_EFB_WH];
  u32 x = bits(tl, 0, 10), y = bits(tl, 10, 10);
  u32 w = bits(wh, 0, 10) + 1, h = bits(wh, 10, 10) + 1;
  // Oversized copies are clamped to the EFB (see Dolphin's BPStructs.cpp).
  if (x >= kEfbWidth || y >= kEfbHeight) return;
  w = std::min(w, kEfbWidth - x);
  h = std::min(h, kEfbHeight - y);

  if (output_) {
    Frame& f = frame();
    const u32 dest = (bp_[BP_EFB_ADDR] << 5) & kPhysicalMask;
    // Widescreen: a copy of the whole width copies the wide EFB, and its
    // texture is as much wider.
    const bool wide = side_ && x == 0 && w == kEfbWidth;
    auto host_width = [&](u32 width) { return wide ? width * efb_width() / kEfbWidth : width; };
    CopyCmd c{};
    c.src_x = wide ? 0 : x + side_, c.src_y = y, c.src_width = host_width(w), c.src_height = h;
    c.depth = pixel_format() == PixelFormat::Z24;
    c.efb_has_alpha = pixel_format() == PixelFormat::RGBA6_Z24;
    c.clamp_top = copy_clamp_top(trigger);
    c.clamp_bottom = copy_clamp_bottom(trigger);
    static constexpr float kGamma[4] = {1.0f, 1.7f, 2.2f, 2.2f};
    c.gamma = kGamma[copy_gamma(trigger)];
    const u32 f0 = bp_[BP_COPY_FILTER0], f1 = bp_[BP_COPY_FILTER1];
    c.filter[0] = bits(f0, 0, 6) + bits(f0, 6, 6);
    c.filter[1] = bits(f0, 12, 6) + bits(f0, 18, 6) + bits(f1, 0, 6);
    c.filter[2] = bits(f1, 6, 6) + bits(f1, 12, 6);

    if (copy_to_xfb(trigger)) {
      const u32 yscale_reg = bits(bp_[BP_COPY_Y_SCALE], 0, 9);
      const float yscale = copy_scale_invert(trigger) ? 256.0f / static_cast<float>(std::max(yscale_reg, 1u))
                                                      : static_cast<float>(yscale_reg) / 256.0f;
      c.format = CopyFormat::XFB;
      const u32 width = w;
      c.height = std::clamp(static_cast<u32>(1.0f + static_cast<float>(bits(wh, 10, 10)) * yscale), 1u, 2 * kEfbHeight);
      c.width = host_width(width);
      auto it = copies_.find(dest);
      if (it == copies_.end() || it->second.width != width || it->second.height != c.height) {
        if (it != copies_.end()) f.releases.push_back(it->second.handle);
        it = copies_.insert_or_assign(dest, CopiedTexture{new_handle(), width, c.height, TexFormat::RGBA8, 0, 0, true})
                 .first;
      }
      it->second.last_used = frames_;
      c.dest = it->second.handle;
      f.copies.push_back(c);
      stage_.command(f, {Command::Type::Copy, static_cast<u32>(f.copies.size() - 1)});
      f.xfb = c.dest;
      f.xfb_width = c.width;
      f.xfb_height = c.height;
      // The game's XFB is 4:3; a wide one is as much wider.
      f.xfb_aspect = 4.0f / 3.0f * static_cast<float>(c.width) / static_cast<float>(width);
    } else {
      c.format = copy_format(trigger);
      c.intensity = copy_intensity(trigger) && copy_auto_conv(trigger);
      const u32 width = copy_half_scale(trigger) ? std::max(1u, w / 2) : w;
      c.height = copy_half_scale(trigger) ? std::max(1u, h / 2) : h;
      c.width = host_width(width);
      const TexFormat tf = copy_texture_format(c.format);
      const u32 size = texture_level_size(tf, width, c.height);
      const u8* mem = read_(context_, dest, size);
      const u64 memory_hash = mem ? hash_bytes(mem, size) : 0;
      auto it = copies_.find(dest);
      if (it == copies_.end() || it->second.width != width || it->second.height != c.height) {
        if (it != copies_.end()) f.releases.push_back(it->second.handle);
        it = copies_.insert_or_assign(dest, CopiedTexture{new_handle(), width, c.height, tf, memory_hash, 0, false}).first;
      }
      it->second.format = tf;
      it->second.memory_hash = memory_hash;
      it->second.last_used = frames_;
      c.dest = it->second.handle;
      f.copies.push_back(c);
      stage_.command(f, {Command::Type::Copy, static_cast<u32>(f.copies.size() - 1)});
      textures_dirty_ = true;  // a texture at the destination now reads the copy
    }
  }

  if (dumping_)
    std::fprintf(stderr, "[gx]  copy %s %u,%u %ux%u to %08X format %u (trigger %06X, EFB format %u)%s (AR %04X GB %04X Z %06X)\n",
                 copy_to_xfb(trigger) ? "XFB" : "texture", x, y, w, h, (bp_[BP_EFB_ADDR] << 5) & kPhysicalMask,
                 static_cast<u32>(copy_format(trigger)), trigger, static_cast<u32>(pixel_format()),
                 copy_clear(trigger) ? " + clear" : "", bp_[BP_CLEAR_AR] & 0xFFFF, bp_[BP_CLEAR_GB] & 0xFFFF,
                 bp_[BP_CLEAR_Z] & 0xFFFFFF);
  if (copy_clear(trigger)) clear(x, y, w, h);
  if (copy_to_xfb(trigger)) {
    static const bool log = std::getenv("VS4E_FRAME_LOG") != nullptr;
    if (log) {
      static auto last = std::chrono::steady_clock::now();
      static u64 last_draw = 0, last_vertices = 0;
      const auto now = std::chrono::steady_clock::now();
      const u64 draw = stats_.draw_ns.load(), vertices = stats_.vertices.load();
      std::fprintf(stderr, "[frame] %llu: %.2f ms, draws %.2f ms, %llu vertices\n",
                   static_cast<unsigned long long>(frames_),
                   std::chrono::duration<double, std::milli>(now - last).count(), (draw - last_draw) * 1e-6,
                   static_cast<unsigned long long>(vertices - last_vertices));
      last = now, last_draw = draw, last_vertices = vertices;
    }
    end_frame(true);
  }
}

void Frontend::clear(u32 x, u32 y, u32 width, u32 height) {
  if (!output_) return;
  const PixelFormat fmt = pixel_format();
  ClearCmd c{};
  const bool wide = x == 0 && width == kEfbWidth;
  c.x = wide ? 0 : x + side_, c.y = y, c.width = wide ? efb_width() : width, c.height = height;
  c.color = bits(bp_[BP_BLENDMODE], 3, 1);
  c.alpha = bits(bp_[BP_BLENDMODE], 4, 1) && fmt == PixelFormat::RGBA6_Z24;
  c.depth = bits(bp_[BP_ZMODE], 4, 1);
  const u32 ar = bp_[BP_CLEAR_AR], gb = bp_[BP_CLEAR_GB];
  c.rgba = bits(ar, 0, 8) | (bits(gb, 8, 8) << 8) | (bits(gb, 0, 8) << 16) | (bits(ar, 8, 8) << 24);
  u32 z = bp_[BP_CLEAR_Z] & 0xFFFFFF;
  if (fmt == PixelFormat::RGB565_Z16) z = (z >> 8) * 0x10101 >> 8;  // 16-bit depth (Dolphin Z24ToZ16ToZ24)
  c.z = static_cast<float>(z) / 16777216.0f;
  if (!c.color && !c.alpha && !c.depth) return;
  efb_changed();
  Frame& f = frame();
  f.clears.push_back(c);
  stage_.command(f, {Command::Type::Clear, static_cast<u32>(f.clears.size() - 1)});
}

// ---- Draw state --------------------------------------------------------------------------------

PipelineKey Frontend::pipeline_key() const { return pipeline_key_for(bp_.data()); }

PipelineKey pipeline_key_for(const u32* bp) {
  const u32 blend = bp[BP_BLENDMODE];
  const bool target_alpha = static_cast<PixelFormat>(bits(bp[BP_ZCOMPARE], 0, 3)) == PixelFormat::RGBA6_Z24;
  const bool may_pass = alpha_test_result(bp[BP_ALPHA_COMPARE]) != AlphaTestResult::Fail;
  bool color_update = bits(blend, 3, 1) && may_pass;
  bool alpha_update = bits(blend, 4, 1) && target_alpha && may_pass;
  const bool dst_alpha = bits(bp[BP_CONSTANT_ALPHA], 8, 1) && alpha_update;

  u32 enable = 0, src = 1, dst = 0, src_a = 1, dst_a = 0, sub = 0, sub_a = 0;
  if (bits(blend, 0, 1)) {
    enable = 1;
    if (bits(blend, 11, 1)) {  // subtract: dst - src
      sub = sub_a = 1;
      src = dst = src_a = dst_a = 1;
      if (dst_alpha) sub_a = 0, src_a = 1, dst_a = 0;
    } else {
      src = bits(blend, 8, 3);
      dst = bits(blend, 5, 3);
      if (!target_alpha) {  // no destination alpha: it reads as 1
        auto remove_dst_alpha = [](u32 f) { return f == 6 ? 1u : f == 7 ? 0u : f; };
        src = remove_dst_alpha(src);
        dst = remove_dst_alpha(dst);
      }
      // Colour factors on the alpha channel become the matching alpha factors.
      src_a = src == 2 ? 6 : src == 3 ? 7 : src;
      dst_a = dst == 2 ? 4 : dst == 3 ? 5 : dst;
      if (dst_alpha) src_a = 1, dst_a = 0;
    }
  } else if (bits(blend, 1, 1) && bits(blend, 12, 4) == 5) {  // logic op no-op
    color_update = false;
    alpha_update = alpha_update && dst_alpha;
  }
  // Destination alpha with blending: the colour is blended with the TEV's
  // alpha, and the constant written as alpha in a second pass (see
  // PipelineKey). This pass writes no alpha.
  const bool two_pass = enable && dst_alpha;
  if (two_pass) alpha_update = false;
  if (!color_update) src = 0, dst = 1;
  if (!alpha_update) src_a = 0, dst_a = 1;

  const u32 z = bp[BP_ZMODE];
  // Depth before the pixel shader: as the game asks (zcomploc) for an alpha
  // test that depends on the pixel, and whenever the test always passes,
  // since nothing can then discard the pixel (the result is the same, and the
  // GPU can skip hidden pixels: most of a race's opaque geometry).
  const AlphaTestResult alpha_test = alpha_test_result(bp[BP_ALPHA_COMPARE]);
  const bool early = bits(z, 0, 1) && ((bits(bp[BP_ZCOMPARE], 6, 1) && alpha_test == AlphaTestResult::Undetermined) ||
                                       alpha_test == AlphaTestResult::Pass);
  PipelineKey k;
  k.bits = enable | (src << 1) | (dst << 4) | (src_a << 7) | (dst_a << 10) | (sub << 13) | (sub_a << 14) |
           (u32{color_update} << 15) | (u32{alpha_update} << 16) | (bits(z, 0, 1) << 17) | (bits(z, 1, 3) << 18) |
           (bits(z, 4, 1) << 21) | (u32{early} << 22) | (two_pass ? PipelineKey::kDstAlphaTwoPass : 0u);
  return k;
}

void Frontend::scissor(s32* rect) const {
  const u32 tl = bp_[BP_SCISSOR_TL], br = bp_[BP_SCISSOR_BR], off = bp_[BP_SCISSOR_OFFSET];
  const s32 x_off = static_cast<s32>(bits(off, 0, 9) << 1), y_off = static_cast<s32>(bits(off, 10, 9) << 1);
  const s32 left = std::clamp(static_cast<s32>(bits(tl, 12, 11)) - x_off, 0, static_cast<s32>(kEfbWidth));
  const s32 right = std::clamp(static_cast<s32>(bits(br, 12, 11)) - x_off + 1, 0, static_cast<s32>(kEfbWidth));
  const s32 top = std::clamp(static_cast<s32>(bits(tl, 0, 11)) - y_off, 0, static_cast<s32>(kEfbHeight));
  const s32 bottom = std::clamp(static_cast<s32>(bits(br, 0, 11)) - y_off + 1, 0, static_cast<s32>(kEfbHeight));
  rect[0] = left, rect[1] = top;
  rect[2] = std::max(0, right - left), rect[3] = std::max(0, bottom - top);
  // Into the wide EFB: a scissor over the whole width spans it.
  if (left == 0 && right == static_cast<s32>(kEfbWidth)) rect[2] = static_cast<s32>(efb_width());
  else rect[0] += static_cast<s32>(side_);
}

void Frontend::build_uniforms(PixelUniforms& u) const {
  std::memset(&u, 0, sizeof(u));
  std::memcpy(u.colors, tev_colors_, sizeof(u.colors));

  // Konst table (Dolphin's layout): 0-7 fixed fractions, 12-15 K0-K3 (rgb),
  // 16-31 single components of K0-K3 replicated (.rrrr, .gggg, .bbbb, .aaaa).
  static constexpr s32 kFractions[8] = {255, 223, 191, 159, 128, 96, 64, 32};
  for (u32 i = 0; i < 8; ++i)
    for (u32 c = 0; c < 4; ++c) u.konst[i][c] = kFractions[i];
  for (u32 k = 0; k < 4; ++k) {
    for (u32 c = 0; c < 3; ++c) u.konst[12 + k][c] = tev_konst_[k][c];
    for (u32 c = 0; c < 4; ++c)
      for (u32 j = 0; j < 4; ++j) u.konst[16 + c * 4 + k][j] = tev_konst_[k][c];
  }

  const u32 alpha = bp_[BP_ALPHA_COMPARE];
  u.alpha_ref[0] = static_cast<s32>(bits(alpha, 0, 8));
  u.alpha_ref[1] = static_cast<s32>(bits(alpha, 8, 8));

  for (u32 i = 0; i < 8; ++i) {
    u.texsize[i][0] = std::max(texsizes_[i][0], 1);
    u.texsize[i][1] = std::max(texsizes_[i][1], 1);
    u.tcscale[i][0] = static_cast<s32>(bits(bp_[BP_SU_SSIZE + 2 * i], 0, 16) + 1);
    u.tcscale[i][1] = static_cast<s32>(bits(bp_[BP_SU_TSIZE + 2 * i], 0, 16) + 1);
  }
  for (u32 i = 0; i < 2; ++i) {
    const u32 ss = bp_[BP_RAS1_SS0 + i];
    for (u32 c = 0; c < 4; ++c) u.indscale[i][c] = static_cast<s32>(bits(ss, 4 * c, 4));
  }
  for (u32 m = 0; m < 3; ++m) {
    const u32 a = bp_[BP_IND_MTXA + 3 * m], b = bp_[BP_IND_MTXB + 3 * m], c = bp_[BP_IND_MTXC + 3 * m];
    const s32 scale = static_cast<s32>(bits(a, 22, 2) | (bits(b, 22, 2) << 2) | (bits(c, 22, 1) << 4));
    const s32 row0[4] = {sbits(a, 0, 11), sbits(b, 0, 11), sbits(c, 0, 11), 17 - scale};
    const s32 row1[4] = {sbits(a, 11, 11), sbits(b, 11, 11), sbits(c, 11, 11), 17 - scale};
    std::memcpy(u.indmtx[2 * m], row0, sizeof(row0));
    std::memcpy(u.indmtx[2 * m + 1], row1, sizeof(row1));
  }

  // Fog.
  const u32 fc = bp_[BP_FOG_COLOR];
  u.fog_color[0] = static_cast<s32>(bits(fc, 16, 8));
  u.fog_color[1] = static_cast<s32>(bits(fc, 8, 8));
  u.fog_color[2] = static_cast<s32>(bits(fc, 0, 8));
  const u32 p0 = bp_[BP_FOG_PARAM0], p3 = bp_[BP_FOG_PARAM3];
  const bool nan_case = bits(p0, 11, 8) == 255 && bits(p3, 11, 8) == 255;
  constexpr float inf = std::numeric_limits<float>::infinity();
  u.fog_f[0] = nan_case ? 0.0f : fog_float(bits(p0, 19, 1), bits(p0, 11, 8), bits(p0, 0, 11));
  u.fog_f[1] = nan_case ? ((!bits(p0, 19, 1) && !bits(p3, 19, 1)) ? -inf : inf)
                        : fog_float(bits(p3, 19, 1), bits(p3, 11, 8), bits(p3, 0, 11));
  u.fog_i[1] = static_cast<s32>(bp_[BP_FOG_B_MAGNITUDE] & 0xFFFFFF);
  u.fog_i[3] = static_cast<s32>(bp_[BP_FOG_B_EXPONENT] & 0xFFFFFF);
  const u32 range = bp_[BP_FOG_RANGE];
  if (bits(range, 10, 1)) {
    const float wd = xf_.viewport_wd();
    const float center = static_cast<float>(static_cast<s32>(bits(range, 0, 10)) - 342);
    u.fog_f[2] = (center / (2.0f * wd)) * 2.0f - 1.0f;
    u.fog_f[3] = 2.0f * wd;
    for (u32 i = 0, v = 0; i < 5; ++i) {
      const u32 k = bp_[BP_FOG_RANGE + 1 + i];
      u.fog_range[v / 4][v % 4] = static_cast<float>(bits(k, 12, 12)) / 256.0f * 4.0f;
      ++v;
      u.fog_range[v / 4][v % 4] = static_cast<float>(bits(k, 0, 12)) / 256.0f * 4.0f;
      ++v;
    }
  } else {
    u.fog_f[2] = 0.0f;
    u.fog_f[3] = 1.0f;
  }

  // TEV stages and orders; the indirect stage table is indexed by indirect
  // stage and only filled for stages some TEV stage actually uses.
  const u32 genmode = bp_[BP_GENMODE];
  const u32 stages = genmode_num_tev_stages(genmode), ind_stages = genmode_num_ind_stages(genmode);
  for (u32 i = 0; i < 16; ++i) {
    u.stages[i][0] = bp_[BP_TEV_COLOR_ENV + 2 * i];
    u.stages[i][1] = bp_[BP_TEV_ALPHA_ENV + 2 * i];
    u.stages[i][2] = bp_[BP_IND_CMD + i] & 0x1FFFFF;
  }
  const u32 iref = bp_[BP_IREF];
  for (u32 i = 0; i < stages; ++i) {
    const u32 ind = bp_[BP_IND_CMD + i];
    const u32 bt = bits(ind, 0, 2);
    const bool active = bits(ind, 7, 2) != 0 || bits(ind, 9, 2) != 0;
    if (active && bt < ind_stages) u.stages[bt][3] = bits(iref, 6 * bt + 3, 3) | (bits(iref, 6 * bt, 3) << 8) | (1u << 16);
  }
  for (u32 i = 0; i < 8; ++i) {
    u.orders[i][0] = bp_[BP_TREF + i];
    u.orders[i][1] = bp_[BP_TEV_KSEL + i];
  }

  u.misc[0] = genmode;
  // A test that always passes is left out of the shader (see pipeline_key).
  u.misc[1] = alpha_test_result(alpha) == AlphaTestResult::Pass ? 0 : alpha;
  u.misc[2] = p3;
  u.misc[3] = range;

  const u32 blend = bp_[BP_BLENDMODE];
  const bool rgba6 = pixel_format() == PixelFormat::RGBA6_Z24;
  u.misc2[0] = (bits(blend, 4, 1) && bits(bp_[BP_CONSTANT_ALPHA], 8, 1) && rgba6) ? (bp_[BP_CONSTANT_ALPHA] & 0x1FF) : 0;
  u.misc2[1] = 0;  // rgba6 quantisation: off (true colour, as Dolphin's default)
  u.misc2[2] = 0;  // dithering: off with true colour
  const bool logic_op = !bits(blend, 0, 1) && bits(blend, 1, 1) && bits(blend, 12, 4) != 5;
  u.misc2[3] = logic_op ? (0x10 | bits(blend, 12, 4)) : 0;
}

u32 Frontend::draw_state() {
  Frame& f = frame();
  if (!state_dirty_ && !textures_dirty_ && state_index_ < f.states.size()) return state_index_;
  const ScopeTimer timer(stats_.state_ns);

  if (textures_dirty_) {
    // Texture maps the TEV (and indirect stages) read.
    const u32 genmode = bp_[BP_GENMODE];
    bool used[8] = {};
    for (u32 s = 0; s < genmode_num_tev_stages(genmode); ++s) {
      const u32 order = bp_[BP_TREF + s / 2] >> ((s & 1) ? 12 : 0);
      if (bits(order, 6, 1)) used[bits(order, 0, 3)] = true;
    }
    for (u32 i = 0; i < genmode_num_ind_stages(genmode); ++i) used[bits(bp_[BP_IREF], 6 * i, 3)] = true;
    for (u32 m = 0; m < 8; ++m) {
      if (used[m]) {
        state_.textures[m] = bind_texture(m, texsizes_[m]);
      } else {
        state_.textures[m] = {};
        texsizes_[m][0] = texsizes_[m][1] = 1;
      }
    }
    textures_dirty_ = false;
  }

  state_.pipeline = pipeline_key();
  if (xf_.num_texgens() > 2) state_.pipeline.bits |= PipelineKey::kWideVertices;
  scissor(state_.scissor);
  build_uniforms(uniforms_);
  if (f.uniforms.empty() || !same_words(f.uniforms.back(), uniforms_)) f.uniforms.push_back(uniforms_);
  state_.uniforms = static_cast<u32>(f.uniforms.size() - 1);
  if (f.states.empty() || !(f.states.back() == state_)) f.states.push_back(state_);
  state_index_ = static_cast<u32>(f.states.size() - 1);
  state_dirty_ = false;
  return state_index_;
}

// ---- Textures ------------------------------------------------------------------------------------

TextureBinding Frontend::bind_texture(u32 map, s32* size) {
  const ScopeTimer timer(stats_.texture_ns);
  const u32 mode0 = bp_[tex_reg(BP_TX_SETMODE0, map)], mode1 = bp_[tex_reg(BP_TX_SETMODE1, map)];
  const u32 image0 = bp_[tex_reg(BP_TX_SETIMAGE0, map)], image1 = bp_[tex_reg(BP_TX_SETIMAGE1, map)];
  const u32 image3 = bp_[tex_reg(BP_TX_SETIMAGE3, map)], tlut = bp_[tex_reg(BP_TX_SETTLUT, map)];
  const u32 width = bits(image0, 0, 10) + 1, height = bits(image0, 10, 10) + 1;
  size[0] = static_cast<s32>(width);
  size[1] = static_cast<s32>(height);
  if (!is_valid_format(bits(image0, 20, 4))) return {};
  const TexFormat format = static_cast<TexFormat>(bits(image0, 20, 4));
  const u32 address = (bits(image3, 0, 24) << 5) & kPhysicalMask;

  u32 levels = 1;
  u32 sampled_mode0 = mode0;
  if (bits(mode0, 5, 2) != 0) {  // mipmapping on
    const u32 max_lod = (bits(mode1, 8, 8) + 0xF) / 0x10;
    levels = std::min<u32>(static_cast<u32>(std::bit_width(std::max(width, height))), max_lod + 1);
  }

  TextureBinding binding{0, sampled_mode0, mode1};
  const u32 bytes = texture_size(format, width, height, levels);
  const bool from_tmem = bits(image1, 21, 1);
  const u8* data = nullptr;
  if (from_tmem) {
    const u32 tmem = bits(image1, 0, 15) * 32;
    if (format == TexFormat::RGBA8) {
      static bool warned = false;
      if (!warned) std::fprintf(stderr, "[gx] preloaded RGBA8 textures are not supported\n");
      warned = true;
      return binding;
    }
    if (tmem + bytes <= kTmemSize) data = tmem_.data() + tmem;
  } else {
    data = read_(context_, address, bytes);
  }
  if (!data) return binding;
  if (dumping_)
    std::fprintf(stderr, "[gx]    texmap %u data: %08X %u bytes, %zu not zero\n", map, from_tmem ? 0u : address, bytes,
                 static_cast<std::size_t>(std::count_if(data, data + bytes, [](u8 b) { return b != 0; })));

  const u64 data_hash = from_tmem ? hash_bytes(data, bytes) : memory_hash(data, address, bytes);

  // An EFB copy at this address, not overwritten since?
  if (!from_tmem) {
    if (auto it = copies_.find(address); it != copies_.end() && it->second.width == width && it->second.height == height) {
      const u32 copy_bytes = texture_level_size(it->second.format, width, height);
      const u8* mem = read_(context_, address, copy_bytes);
      if (mem && memory_hash(mem, address, copy_bytes) == it->second.memory_hash) {
        it->second.last_used = frames_;
        binding.texture = it->second.handle;
        return binding;
      }
    }
  }

  u64 key = mix(mix(mix(data_hash, address), (u64{width} << 32) | height), (u64{levels} << 8) | static_cast<u32>(format));
  const u32 tlut_offset = bits(tlut, 0, 10) << 9;
  const TlutFormat tlut_format = static_cast<TlutFormat>(bits(tlut, 10, 2));
  if (is_paletted(format)) {
    const u32 entries = palette_entries(format);
    const u32 tlut_bytes = std::min(entries * 2, kTmemSize - tlut_offset);
    key = mix(mix(key, hash_bytes(tmem_.data() + tlut_offset, tlut_bytes)), static_cast<u32>(tlut_format));
  }

  Frame& f = frame();
  if (auto it = textures_.find(key); it != textures_.end()) {
    it->second.last_used = frames_;
    binding.texture = it->second.handle;
    binding.native_lod = it->second.native_lod;
    return binding;
  }

  // Decode every level to RGBA8 into the frame's upload data.
  TextureUpload up{new_handle(), width, height, levels, f.texels.size()};
  u32 texels = 0;
  for (u32 l = 0, w = width, h = height; l < levels; ++l, w = std::max(1u, w / 2), h = std::max(1u, h / 2)) texels += w * h;
  f.texels.resize(f.texels.size() + std::size_t{texels} * 4);
  u32* out = reinterpret_cast<u32*>(f.texels.data() + up.offset);
  const u8* src = data;
  for (u32 l = 0, w = width, h = height; l < levels; ++l) {
    const u32 pw = (w + 7) & ~7u, ph = (h + 7) & ~7u;
    if (scratch_.size() < std::size_t{pw} * ph) scratch_.resize(std::size_t{pw} * ph);
    decode_texture(out, src, format, w, h, tmem_.data() + tlut_offset, tlut_format, scratch_);
    out += w * h;
    src += texture_level_size(format, w, h);
    w = std::max(1u, w / 2);
    h = std::max(1u, h / 2);
  }
  f.uploads.push_back(up);
  binding.native_lod =
      levels > 1 && fades_with_distance(reinterpret_cast<const u32*>(f.texels.data() + up.offset), width, height, levels);
  textures_.emplace(key, CachedTexture{up.handle, frames_, binding.native_lod});
  if (dumping_)
    std::fprintf(stderr, "[gx]  texture %u: %08X format %u %ux%u, %u levels%s\n", up.handle, address,
                 static_cast<u32>(format), width, height, levels, from_tmem ? " (TMEM)" : "");
  binding.texture = up.handle;
  return binding;
}

u64 Frontend::memory_hash(const u8* data, u32 address, u32 size) {
  if (memory_hashes_.size() > 16384) memory_hashes_.clear();
  MemoryHash& m = memory_hashes_[(u64{size} << 32) | address];
  if (m.frame != frames_ + 1) {
    m.hash = hash_bytes(data, size);
    m.frame = frames_ + 1;
  }
  return m.hash;
}

// ---- Draws ---------------------------------------------------------------------------------------

void Frontend::draw(u8 primitive, u8 vat, u16 count, std::span<const u8> vertices, const u32* cp, u64 cp_serial) {
  if (!output_ || count == 0) return;
  DrawTimer timer(stats_);
  Frame& f = frame();

  const u32 state = draw_state();
  const s32* sc = f.states[state].scissor;
  if (sc[2] == 0 || sc[3] == 0) return;

  loader_.setup(cp, vat, ram_, ram_size_, cp_serial);
  const u32 stride = loader_.size();
  if (std::size_t{stride} * count > vertices.size()) return;

  const u32 off = bp_[BP_SCISSOR_OFFSET];
  const DrawViewport vp{xf_.viewport_wd(),
                        xf_.viewport_ht(),
                        xf_.viewport_zrange(),
                        xf_.viewport_farz(),
                        xf_.viewport_x() - static_cast<float>(bits(off, 0, 9) << 1) + static_cast<float>(side_),
                        xf_.viewport_y() - static_cast<float>(bits(off, 10, 9) << 1),
                        static_cast<float>(efb_width())};

  // Loaded here (guest memory is read only on this thread), transformed and
  // assembled by the vertex stage.
  const u32 mia = xf_.reg(XF_MATRIX_INDEX_A), mib = xf_.reg(XF_MATRIX_INDEX_B);
  add(stats_.vertices, count);
  loader_.begin(mia, mib, input_);
  VertexStage::DrawHeader h{};
  h.frame = &f;
  h.state = state;
  h.count = count;
  h.primitive = primitive;
  h.carry_textures = true;
  h.wide = f.states[state].pipeline.bits & PipelineKey::kWideVertices;
  for (const TextureBinding& tb : f.states[state].textures)
    if (tb.texture && (tb.mode0 & 3) == 0) h.carry_textures = false;  // clamped in s
  h.cull = genmode_cull_mode(bp_[BP_GENMODE]);
  h.line_point = bp_[BP_LINE_POINT_WIDTH];
  h.side = side_;
  h.vp = vp;
  h.layout = loader_.layout();
  h.posmtx = input_.posmtx;
  std::memcpy(h.texmtx, input_.texmtx, 8);
  u8* const packed = stage_.begin_draw(h, VertexStage::max_packed_size(h.layout) * count);
  u8* out = packed;
  std::string matrices;  // VS4E_GX_DUMP: the first vertices' matrix rows
  for (u32 i = 0; i < count; ++i) {
    out = loader_.load_packed(vertices.data() + std::size_t{i} * stride, input_, out);
    if (dumping_ && i < 6)
      matrices += " " + std::to_string(input_.posmtx) + "/" + std::to_string(input_.texmtx[0]) +
                  (input_.skip ? "(skip)" : "");
  }
  stage_.end_draw(static_cast<u32>(out - packed));
  efb_changed();  // (VS4E_EFB_SYNC: before knowing whether it drew anything)
  if (stage_.batch_full()) stage_.flush();
  if (!dumping_) return;

  // VS4E_GX_DUMP: the draw's results, once the stage has made them.
  stage_.set_keep_last(true);
  stage_.wait_idle();
  stage_.set_keep_last(false);
  const VertexStage::LastDraw& last = stage_.last_draw();
  const u32 base = last.base, added = last.added;
  const std::vector<Vertex>& vs = last.vertices;  // from base on
  {
    if (state != dumped_state_) {
      dumped_state_ = state;
      const DrawState& s = f.states[state];
      const PixelUniforms& u = f.uniforms[s.uniforms];
      const u32 genmode = bp_[BP_GENMODE];
      std::fprintf(stderr,
                   "[gx]  state %u: pipeline %06X scissor %d,%d %dx%d genmode %06X (%u stages, %u texgens, %u ind, "
                   "cull %u) xf texgens %u colors %u alpha test %06X zmode %02X blend %04X pe %02X\n",
                   state, s.pipeline.bits, s.scissor[0], s.scissor[1], s.scissor[2], s.scissor[3], genmode,
                   genmode_num_tev_stages(genmode), genmode_num_texgens(genmode), genmode_num_ind_stages(genmode),
                   genmode_cull_mode(genmode), xf_.num_texgens(), xf_.reg(XF_NUM_COLORS), bp_[BP_ALPHA_COMPARE],
                   bp_[BP_ZMODE], bp_[BP_BLENDMODE], bp_[BP_ZCOMPARE]);
      for (u32 i = 0; i < genmode_num_tev_stages(genmode); ++i)
        std::fprintf(stderr, "[gx]    stage %u: color %06X alpha %06X order %06X ksel %06X ind %06X\n", i,
                     u.stages[i][0], u.stages[i][1], (bp_[BP_TREF + i / 2] >> ((i & 1) ? 12 : 0)) & 0xFFF,
                     bp_[BP_TEV_KSEL + i / 2], u.stages[i][2]);
      std::fprintf(stderr, "[gx]    regs %d,%d,%d,%d / %d,%d,%d,%d / %d,%d,%d,%d / %d,%d,%d,%d\n", u.colors[0][0],
                   u.colors[0][1], u.colors[0][2], u.colors[0][3], u.colors[1][0], u.colors[1][1], u.colors[1][2],
                   u.colors[1][3], u.colors[2][0], u.colors[2][1], u.colors[2][2], u.colors[2][3], u.colors[3][0],
                   u.colors[3][1], u.colors[3][2], u.colors[3][3]);
      for (u32 m = 0; m < 8; ++m)
        if (s.textures[m].texture || texsizes_[m][0] > 1) {
          const u32 image0 = bp_[tex_reg(BP_TX_SETIMAGE0, m)], image1 = bp_[tex_reg(BP_TX_SETIMAGE1, m)];
          const u32 image3 = bp_[tex_reg(BP_TX_SETIMAGE3, m)], tlut = bp_[tex_reg(BP_TX_SETTLUT, m)];
          std::fprintf(stderr, "[gx]    texmap %u: handle %u %dx%d mode %06X/%04X format %u %s %08X tlut %03X\n", m,
                       s.textures[m].texture, texsizes_[m][0], texsizes_[m][1], s.textures[m].mode0,
                       s.textures[m].mode1, bits(image0, 20, 4), bits(image1, 21, 1) ? "TMEM" : "at",
                       bits(image1, 21, 1) ? bits(image1, 0, 15) * 32 : (bits(image3, 0, 24) << 5) & kPhysicalMask,
                       tlut & 0xFFF);
        }
      std::fprintf(stderr, "[gx]    constant alpha %06X (dst alpha uniform %03X), EFB format %u\n", bp_[BP_CONSTANT_ALPHA],
                   u.misc2[0], static_cast<u32>(pixel_format()));
      std::fprintf(stderr, "[gx]    texcoord 0 scale %dx%d (SU_SSIZE %06X SU_TSIZE %06X), texmap 0 size %dx%d\n",
                   u.tcscale[0][0], u.tcscale[0][1], bp_[BP_SU_SSIZE], bp_[BP_SU_TSIZE], u.texsize[0][0],
                   u.texsize[0][1]);
      std::fprintf(stderr,
                   "[gx]    viewport wd %.1f ht %.1f x %.1f y %.1f zrange %.1f farz %.1f; projection %s %g %g %g %g "
                   "%g %g\n",
                   xf_.viewport_wd(), xf_.viewport_ht(), xf_.viewport_x(), xf_.viewport_y(), xf_.viewport_zrange(),
                   xf_.viewport_farz(), xf_.perspective() ? "persp" : "ortho", xf_.f(XF_PROJECTION + 0),
                   xf_.f(XF_PROJECTION + 1), xf_.f(XF_PROJECTION + 2), xf_.f(XF_PROJECTION + 3),
                   xf_.f(XF_PROJECTION + 4), xf_.f(XF_PROJECTION + 5));
    }
    if (vs.empty()) return;
    const Vertex& v = vs[0];
    const float w = v.pos[3] != 0.0f ? v.pos[3] : 1.0f;
    // The draw's extent in game pixels (after any widescreen stretch).
    float lo = std::numeric_limits<float>::max(), hi = std::numeric_limits<float>::lowest();
    for (const Vertex& x : vs) {
      const float vw = x.pos[3] != 0.0f ? x.pos[3] : 1.0f;
      lo = std::min(lo, x.pos[0] / vw);
      hi = std::max(hi, x.pos[0] / vw);
    }
    const float half = static_cast<float>(efb_width()) * 0.5f, side = static_cast<float>(side_);
    std::string zs;
    for (std::size_t i = 0; i < vs.size() && i < last.clip.size(); ++i) {
      char z[48];
      std::snprintf(z, sizeof(z), " %.9g/%.9g", vs[i].pos[2], last.clip[i][2]);
      zs += z;
    }
    std::fprintf(stderr, "[gx]    depth/clip z:%s\n", zs.c_str());
    std::string ts;
    for (std::size_t i = 0; i < vs.size() && i < 4u; ++i) {
      char t[64];
      std::snprintf(t, sizeof(t), " (%g,%g,%g)", vs[i].tex[0][0], vs[i].tex[0][1], vs[i].tex[0][2]);
      ts += t;
    }
    std::string ps;
    for (std::size_t i = 0; i < vs.size() && i < 4u; ++i) {
      char p[96];
      const float* q = vs[i].pos;
      std::snprintf(p, sizeof(p), " (%.6g,%.6g,%.6g,%.6g)", q[0], q[1], q[2], q[3]);
      ps += p;
    }
    std::string is;
    for (const u32 index : last.indices) is += " " + std::to_string(index);
    std::fprintf(stderr, "[gx]    pos:%s indices:%s (base %u)\n", ps.c_str(), is.c_str(), base);
    std::fprintf(stderr,
                 "[gx]    VCD %08X/%08X VAT %08X/%08X/%08X; matrix rows (pos/tex0):%s; XF colors %u "
                 "color0 %08X alpha0 %08X color1 %08X alpha1 %08X texgens %u texgen0 %08X mtxidx %08X/%08X\n",
                 cp[0x50], cp[0x60], cp[0x70 + vat], cp[0x80 + vat], cp[0x90 + vat], matrices.c_str(),
                 xf_.reg(XF_NUM_COLORS), xf_.reg(XF_COLOR0_CTRL), xf_.reg(XF_ALPHA0_CTRL), xf_.reg(XF_COLOR0_CTRL + 1),
                 xf_.reg(XF_ALPHA0_CTRL + 1), xf_.reg(XF_NUM_TEXGENS), xf_.reg(XF_TEXGEN), mia, mib);
    std::fprintf(stderr, "[gx]    tex0:%s texgen0 %08X texmtx index %u\n", ts.c_str(), xf_.reg(XF_TEXGEN),
                 bits(xf_.reg(XF_MATRIX_INDEX_A), 6, 6));
    std::fprintf(stderr,
                 "[gx]  draw prim %u vat %u stride %u count %u -> %u indices; %s x %.1f..%.1f; v0 ndc %.3f,%.3f z %.5f "
                 "w %.3f color %08X/%08X tex0 %.3f,%.3f,%.3f\n",
                 primitive, vat, stride, count, added, xf_.perspective() ? "persp" : "ortho", (lo + 1.0f) * half - side,
                 (hi + 1.0f) * half - side, v.pos[0] / w, v.pos[1] / w, v.pos[2] / w, v.pos[3], v.color[0], v.color[1],
                 v.tex[0][0], v.tex[0][1], v.tex[0][2]);
  }
}

}  // namespace gx
