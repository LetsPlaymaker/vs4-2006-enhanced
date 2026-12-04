// SPDX-License-Identifier: GPL-3.0-or-later
//
// The graphics processor's front end: the command processor (CP, 0xCC000000)
// that reads the GX FIFO, and the pixel engine (PE, 0xCC001000) registers
// with the draw-done ("finish") and token interrupts that games wait on.
//
// FIFO data is decoded as soon as the CPU writes it (the FIFO is normally
// linked to the CPU's write-gather pipe). Register loads and draws go to the
// rendering front end (gx/frontend.h), which builds frames for the renderer.
// All of this state belongs to the thread running guest code: timed events
// never touch it, so FIFO bursts are decoded without the hardware's lock.
//
// Or, with set_threaded (a game whose frames are too much work for one
// thread: Virtua Striker 4), on a thread of its own, as the real GPU works
// beside the CPU: the game's thread only hands the FIFO's bytes over (a
// ring), and waits for the decoding to catch up where the game looks at the
// GPU's state: the CP's status, the PE's registers (draw done, tokens) and
// the EFB. The GPU's interrupts come when the decoding reaches them.
// Based on Dolphin's CommandProcessor.cpp and PixelEngine.cpp (Copyright
// Dolphin Emulator Project, GPL-2.0-or-later).
#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "gx/decoder.h"
#include "gx/frontend.h"
#include "hw/hardware.h"

namespace gx {

class Gpu : public Sink {
 public:
  explicit Gpu(hw::Hardware& hw);
  ~Gpu() override;

  // Register blocks to map at 0x0000 (CP) and 0x1000 (PE).
  std::unique_ptr<hw::Device> make_cp_device();
  std::unique_ptr<hw::Device> make_pe_device();

  // Called after each 32-byte burst of the write-gather pipe lands in RAM.
  void on_gather_burst();

  // Decodes on a thread of its own (see above). Before the game starts.
  void set_threaded(bool on);
  // Threaded decoding: whether the game wakes the sleeping decoding thread
  // for each 32-byte burst (0), only once 64 KiB wait or the game itself
  // waits, asleep at most 2 ms (1), or the default (-1: each burst).
  // Before set_threaded.
  static void set_batched_wakes(int mode);
  // "each burst" or "batched (64 KiB...)", for the log (after set_threaded).
  const char* wake_text() const { return batched_ ? "batched (64 KiB or when the game waits)" : "each burst"; }

  u64 frames() const { return copies_.load(std::memory_order_relaxed); }  // EFB copies
  u64 draws() const { return draws_.load(std::memory_order_relaxed); }
  // Threaded decoding: how often the game woke the decoding thread, and how
  // often it waited for it (reading the GPU's registers or the EFB).
  u64 decoder_wakes() const { return wakes_.load(std::memory_order_relaxed); }
  u64 decoder_drains() const { return drains_.load(std::memory_order_relaxed); }
  // Of the wakes, those of kick() (batched: as the game was about to wait).
  u64 decoder_kicks() const { return kicks_.load(std::memory_order_relaxed); }

  // CPU access to the EFB (0xC8000000-0xC8FFFFFF).
  u32 efb_read(u32 address) {
    drain();
    return frontend_.efb_read(address, pe_regs_[0x08 / 2] & 3);
  }
  void efb_write(u32 address, u32 value) {
    drain();
    frontend_.efb_write(address, value);
  }

  // Where rendered frames go (nullptr: register state only, nothing drawn).
  void set_output(FrameOutput* output) { frontend_.set_output(output); }
  Frontend& frontend() { return frontend_; }

  // The GPU's state in a save state (hw/state.h): the CP's and PE's
  // registers, then the decoder's and the front end's. With decoding on its
  // own thread, what was handed over is decoded first. On the game's thread.
  void state(hw::StateIO& io);

  // Sink
  void bp_write(u8 reg, u32 value) override;
  void xf_write(u16 address, std::span<const u8> words) override { frontend_.xf_write(address, words); }
  void indexed_load(u8 opcode, u32 value) override { frontend_.indexed_load(opcode, value, decoder_.cp_regs()); }
  void draw(u8 primitive, u8 vat, u16 count, std::span<const u8> vertices) override;

 private:
  friend class CpDevice;
  friend class PeDevice;

  // CP
  u16 cp_reg_read(u32 offset);
  void cp_reg_write(u32 offset, u16 value);
  void run();  // consumes the FIFO from the read pointer
  void update_cp_interrupt();
  u32 distance() const;

  // Threaded decoding: the game's side hands 32 bytes over, or waits until
  // all it handed over is decoded; the decoding thread's loop.
  void hand_over(const u8* bytes);
  void drain();
  // Wakes the decoding thread if it sleeps with work handed over (batched
  // wakes: before the game waits for anything).
  void kick();
  void decode_loop();

  // PE
  u16 pe_reg_read(u32 offset);
  void pe_reg_write(u32 offset, u16 value);
  void update_pe_interrupts();
  void signal(bool finish, bool token_interrupt, u16 token);

  static std::span<const u8> read_display_list(void* context, u32 address, u32 size);
  static const u8* read_memory(void* context, u32 address, u32 size);

  hw::Hardware& hw_;
  Frontend frontend_;
  Decoder decoder_;
  bool running_ = false;       // guards against re-entry while decoding
  std::vector<u8> pending_;    // FIFO bytes not yet forming a complete command

  // CP registers
  u16 cp_ctrl_ = 0x0010;  // linked, reads disabled
  u16 perf_select_ = 0, unk_0a_ = 0;
  u32 base_ = 0, end_ = 0, hi_watermark_ = 0x03FFFFE0, lo_watermark_ = 0;
  u32 rw_distance_ = 0, wptr_ = 0, rptr_ = 0, breakpoint_ = 0;
  bool cp_interrupt_ = false;

  // PE registers (with threaded decoding, signalled by the decoding thread
  // under the device lock, as the game's accesses are)
  std::array<u16, 0x30 / 2> pe_regs_{};
  u16 pe_ctrl_ = 0;  // token/finish interrupt enables
  u16 token_ = 0;
  bool token_signaled_ = false, finish_signaled_ = false;

  std::atomic<u64> copies_{0}, draws_{0};

  // Threaded decoding: the ring of FIFO bytes (whole 32-byte bursts), the
  // bytes handed over and decoded so far, and the thread.
  bool threaded_ = false;
  std::vector<u8> ring_;
  std::atomic<u64> handed_{0}, decoded_{0};
  // Where the decoding last stood idle: all decoded and handed on to the
  // vertex stage (frontend_.flush_work()). Until then the decoding thread may
  // still touch the front end, which the game's EFB peeks use after drain().
  std::atomic<u64> idle_at_{0};
  std::atomic<bool> decoder_sleeps_{false}, stop_{false};
  std::atomic<u64> wakes_{0}, drains_{0}, kicks_{0};
  bool batched_ = false;
  std::mutex ring_mutex_;
  std::condition_variable work_cv_, done_cv_;
  std::thread thread_;
};

}  // namespace gx
