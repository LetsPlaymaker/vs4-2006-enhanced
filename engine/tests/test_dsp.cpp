// SPDX-License-Identifier: GPL-3.0-or-later
//
// The DSP: the ARAM accelerator's sample decoding and the AX microcode's
// voice mixing, on hand-made voices (no game data).

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "dsp/accelerator.h"
#include "dsp/ax.h"
#include "hw/dsp.h"
#include "hw/hardware.h"
#include "hw/state.h"
#include "ppc/hooks.h"
#include "ppc/memory.h"

using namespace gekko;

namespace {

class TestAccelerator : public dsp::Accelerator {
 public:
  std::vector<u8> memory = std::vector<u8>(256, 0);
  int ends = 0;

 protected:
  void on_sample_read_end() override { ++ends; }
  u8 read_memory(u32 address) override { return memory[address % memory.size()]; }
};

// The same decoding, written out plainly.
s16 adpcm_reference(int nibble, int scale, s32 c1, s32 c2, s16 yn1, s16 yn2) {
  if (nibble >= 8) nibble -= 16;
  const s32 v = (nibble << scale) + ((0x400 + c1 * yn1 + c2 * yn2) >> 11);
  return static_cast<s16>(std::clamp(v, -0x8000, 0x7FFF));
}

// A machine with just memory and the DSP.
struct Rig {
  ppc::GuestMemory memory;
  std::unique_ptr<hw::Hardware> hw;
  hw::DspDevice* dsp = nullptr;

  Rig() {
    REQUIRE(memory.init(ppc::MEM1_SIZE_GAMECUBE));
    hw = std::make_unique<hw::Hardware>(memory.base(), memory.mem1_size());
    auto device = std::make_unique<hw::DspDevice>(*hw);
    dsp = device.get();
    hw->map(0x5000, 0x1000, std::move(device));
    dsp->write(0x0A, 0x0800, 2);  // out of halt (keeping DSPInit set: no init microcode)
    CHECK(mail() == 0x8071FEED);  // the boot ROM's greeting
  }
  void w16(u32 addr, u16 v) { ppc::store_be<u16>(hw->ram(addr, 2), v); }
  u16 r16(u32 addr) { return ppc::load_be<u16>(hw->ram(addr, 2)); }
  u32 mail() { return (u32{static_cast<u16>(dsp->read(0x04, 2))} << 16) | static_cast<u16>(dsp->read(0x06, 2)); }
};

// Word offsets into an AX parameter block.
enum : u32 {
  PB_NEXT_HI = 0,
  PB_SRC_TYPE = 4,
  PB_MIXER_CONTROL = 6,
  PB_RUNNING = 7,
  PB_MAIN_LEFT = 9,  // volume, delta
  PB_MAIN_RIGHT = 11,
  PB_UPDATES = 34,  // 5 counts, then the address
  PB_VOL_ENV = 50,
  PB_LOOPING = 55,
  PB_FORMAT = 56,
  PB_LOOP_ADDR = 57,
  PB_END_ADDR = 59,
  PB_CUR_ADDR = 61,
  PB_GAIN = 79,
};

constexpr u32 kPb = 0x00010000;
constexpr u32 kInit = 0x00011000;  // 27 zero words: the buses start silent
constexpr u32 kCmdList = 0x00012000;
constexpr u32 kOut = 0x00013000;
constexpr u32 kSurround = 0x00014000;
constexpr u32 kUpdates = 0x00015000;

// A 16-bit PCM voice at ARAM sample address `start` .. `end`, mixed to main
// left (volume 1.0) and right (0.5), no resampling.
void write_pcm_voice(Rig& rig, u32 start, u32 end, bool looping) {
  auto pb = [&](u32 word, u16 v) { rig.w16(kPb + word * 2, v); };
  auto pb32 = [&](u32 word, u32 v) {
    pb(word, static_cast<u16>(v >> 16));
    pb(word + 1, static_cast<u16>(v));
  };
  pb32(PB_NEXT_HI, 0);
  pb(PB_SRC_TYPE, 2);          // none
  pb(PB_MIXER_CONTROL, 0x3);   // main L and R
  pb(PB_RUNNING, 1);
  pb(PB_MAIN_LEFT, 0x8000);
  pb(PB_MAIN_RIGHT, 0x4000);
  pb(PB_VOL_ENV, 0x7FFF);
  pb(PB_LOOPING, looping ? 1 : 0);
  pb(PB_FORMAT, 0x0A);  // 16-bit PCM
  pb32(PB_LOOP_ADDR, start);
  pb32(PB_END_ADDR, end);
  pb32(PB_CUR_ADDR, start);
  pb(PB_GAIN, 0x800);
  pb32(PB_UPDATES + 5, kUpdates);
}

// Runs one frame: SETUP, the voice, OUTPUT.
void run_frame(Rig& rig, dsp::AxUcode& ax) {
  auto hi = [](u32 v) { return static_cast<u16>(v >> 16); };
  auto lo = [](u32 v) { return static_cast<u16>(v); };
  const u16 list[] = {0x0000, hi(kInit),     lo(kInit),     0x0002,  hi(kPb),  lo(kPb), 0x0003,
                      0x000E, hi(kSurround), lo(kSurround), hi(kOut), lo(kOut), 0x000F};
  for (u32 i = 0; i < std::size(list); ++i) rig.w16(kCmdList + i * 2, list[i]);
  ax.handle_mail(0xBABE0000 | static_cast<u32>(std::size(list)));
  ax.handle_mail(kCmdList);
}

s16 env(s16 sample) { return static_cast<s16>((s32{sample} * 0x7FFF) >> 15); }
s16 out_left(Rig& rig, u32 i) { return static_cast<s16>(rig.r16(kOut + i * 4 + 2)); }
s16 out_right(Rig& rig, u32 i) { return static_cast<s16>(rig.r16(kOut + i * 4)); }

}  // namespace

TEST_CASE("ADPCM: one frame decodes like the reference, then the end of the sample loops") {
  TestAccelerator acc;
  s16 coefs[16] = {};
  coefs[2 * 2] = 1800;  // predictor 2
  coefs[2 * 2 + 1] = -700;
  // Frame at byte 0: header (predictor 2, scale 3), then 14 nibbles.
  const u8 frame[8] = {0x23, 0x17, 0xF8, 0x3C, 0x90, 0x5A, 0xE2, 0x46};
  std::copy(std::begin(frame), std::end(frame), acc.memory.begin());
  acc.memory[8] = 0x23;  // the next frame's header
  acc.set_sample_format(0);  // ADPCM
  acc.set_start_address(2);  // nibble addresses: after the header
  acc.set_end_address(15);
  acc.set_current_address(2);
  acc.set_pred_scale(0x23);
  acc.set_yn1(0);
  acc.set_yn2(0);

  s16 yn1 = 0, yn2 = 0;
  for (int i = 0; i < 14; ++i) {
    const u8 byte = frame[1 + i / 2];
    const int nibble = (i & 1) ? (byte & 0xF) : (byte >> 4);
    const s16 expected = adpcm_reference(nibble, 3, 1800, -700, yn1, yn2);
    CHECK(static_cast<s16>(acc.read_sample(coefs)) == expected);
    yn2 = yn1;
    yn1 = expected;
  }
  CHECK(acc.ends == 1);
  CHECK(acc.current_address() == 2);
  // Until the loop state is reloaded (YN2 written), reads return silence.
  CHECK(acc.read_sample(coefs) == 0);
  acc.set_yn2(0);
  CHECK(acc.read_sample(coefs) != 0);
}

TEST_CASE("AX: a looping PCM voice is mixed to the output, right channel first") {
  Rig rig;
  const u32 start = 0x1000;  // in 16-bit samples
  for (u32 i = 0; i < 16; ++i) ppc::store_be<u16>(rig.dsp->aram() + (start + i) * 2, static_cast<u16>(i * 1000 - 7000));
  write_pcm_voice(rig, start, start + 15, true);

  dsp::AxUcode ax(*rig.dsp, 0x3AD3B7AC);
  run_frame(rig, ax);

  for (u32 i = 0; i < dsp::AxUcode::kFrameSamples; ++i) {
    const s16 s = env(static_cast<s16>((i % 16) * 1000 - 7000));
    INFO("sample ", i);
    REQUIRE(out_left(rig, i) == s);
    REQUIRE(out_right(rig, i) == static_cast<s16>((s32{s} * 0x4000) >> 15));
  }
  // 160 samples is 10 times round the loop: back at the start, still playing.
  CHECK(rig.r16(kPb + PB_RUNNING * 2) == 1);
  CHECK(rig.r16(kPb + (PB_CUR_ADDR + 1) * 2) == start);
  // The microcode reports the frame done.
  CHECK(rig.mail() == hw::DspUcode::DSP_YIELD);
}

TEST_CASE("AX: on a thread of its own, the same mix; the yield once it is done") {
  Rig rig;
  rig.dsp->set_threaded_ucode(true);
  const u32 start = 0x1000;
  for (u32 i = 0; i < 16; ++i) ppc::store_be<u16>(rig.dsp->aram() + (start + i) * 2, static_cast<u16>(i * 1000 - 7000));
  write_pcm_voice(rig, start, start + 15, true);

  dsp::AxUcode ax(*rig.dsp, 0x3AD3B7AC);
  for (int frame = 0; frame < 3; ++frame) {  // each mail waits for the list before
    run_frame(rig, ax);
    u32 mail = 0;
    for (int tries = 0; tries < 2000 && mail != hw::DspUcode::DSP_YIELD; ++tries) {
      {
        std::lock_guard lock(rig.hw->mutex());
        mail = rig.mail();
      }
      if (mail != hw::DspUcode::DSP_YIELD) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    REQUIRE(mail == hw::DspUcode::DSP_YIELD);
    for (u32 i = 0; i < dsp::AxUcode::kFrameSamples; ++i) {
      const s16 s = env(static_cast<s16>((i % 16) * 1000 - 7000));
      INFO("frame ", frame, " sample ", i);
      REQUIRE(out_left(rig, i) == s);
    }
    std::lock_guard lock(rig.hw->mutex());
    ax.handle_mail(0xCDD10000);  // MAIL_RESUME: on to the next list
    CHECK(rig.mail() == hw::DspUcode::DSP_RESUME);
  }
}

TEST_CASE("AX: a state taken while a list is mixed has its yield, and the interrupt") {
  // (v1.4 round 29: the DSP's mails were written before the list was
  // finished, so a state taken then had none; put back, the game waited for
  // the yield for good, its last sound buffer playing on as a tone.)
  Rig rig;
  rig.dsp->set_threaded_ucode(true);
  rig.dsp->swap_ucode(0x3AD3B7AC);
  CHECK(rig.mail() == hw::DspUcode::DSP_INIT);
  const u32 start = 0x1000;
  write_pcm_voice(rig, start, start + 15, true);
  auto hi = [](u32 v) { return static_cast<u16>(v >> 16); };
  auto lo = [](u32 v) { return static_cast<u16>(v); };
  const u16 list[] = {0x0000, hi(kInit),     lo(kInit),     0x0002,  hi(kPb),  lo(kPb), 0x0003,
                      0x000E, hi(kSurround), lo(kSurround), hi(kOut), lo(kOut), 0x000F};
  for (u32 i = 0; i < std::size(list); ++i) rig.w16(kCmdList + i * 2, list[i]);
  auto send = [&](u32 mail) {
    rig.dsp->write(0x00, hi(mail), 2);
    rig.dsp->write(0x02, lo(mail), 2);
  };
  std::vector<u8> state;
  {
    // Held, as by the game's thread taking a state: the mixing thread
    // cannot send its yield itself meanwhile.
    std::lock_guard lock(rig.hw->mutex());
    send(0xBABE0000 | static_cast<u32>(std::size(list)));
    send(kCmdList);
    hw::StateIO out(state, false);
    rig.hw->state(out);
    REQUIRE(!out.failed());
    CHECK(rig.mail() == hw::DspUcode::DSP_YIELD);  // (the live one has it too)
  }
  std::lock_guard lock(rig.hw->mutex());
  hw::StateIO in(state, true);
  rig.hw->state(in);
  REQUIRE(!in.failed());
  CHECK((rig.dsp->read(0x0A, 2) & hw::DspDevice::INT_DSP) != 0);
  CHECK(rig.mail() == hw::DspUcode::DSP_YIELD);
}

TEST_CASE("AX: a one-shot voice stops at its end") {
  Rig rig;
  const u32 start = 0x2000;
  for (u32 i = 0; i < 40; ++i) ppc::store_be<u16>(rig.dsp->aram() + (start + i) * 2, 3000);
  write_pcm_voice(rig, start, start + 39, false);

  dsp::AxUcode ax(*rig.dsp, 0x3AD3B7AC);
  run_frame(rig, ax);
  CHECK(out_left(rig, 39) == env(3000));
  CHECK(out_left(rig, 40) == 0);
  CHECK(out_left(rig, 159) == 0);
  CHECK(rig.r16(kPb + PB_RUNNING * 2) == 0);
}

TEST_CASE("AX: parameter updates apply at their millisecond") {
  Rig rig;
  const u32 start = 0x3000;
  for (u32 i = 0; i < 16; ++i) ppc::store_be<u16>(rig.dsp->aram() + (start + i) * 2, 2000);
  write_pcm_voice(rig, start, start + 15, true);
  // In the third millisecond (samples 64-95), main left's volume becomes 0.
  rig.w16(kPb + (PB_UPDATES + 2) * 2, 1);
  rig.w16(kUpdates, PB_MAIN_LEFT);
  rig.w16(kUpdates + 2, 0);

  dsp::AxUcode ax(*rig.dsp, 0x3AD3B7AC);
  run_frame(rig, ax);
  CHECK(out_left(rig, 63) == env(2000));
  CHECK(out_left(rig, 64) == 0);
  CHECK(out_left(rig, 159) == 0);
  CHECK(out_right(rig, 159) == env(2000) / 2);
}

// ---- The audio DMA and the game's AID handler ----

namespace {

// Plays the game's part for the audio DMA, on the test's thread: two 5 ms
// buffers, A and B, each holding its own sample value; on each AID the
// "handler" acknowledges it, sets the other buffer as the next and finishes.
struct AudioGame {
  static constexpr u32 kA = 0x00020000, kB = 0x00021000;
  static constexpr u16 kAValue = 0x1111, kBValue = 0x2222;
  static constexpr u16 kControl = 0x0800 | (hw::DspDevice::INT_AID << 1);  // DSPInit kept, AID unmasked
  Rig& rig;
  std::vector<s16> played;  // each buffer's first sample, as it started
  bool next_is_b = true;

  explicit AudioGame(Rig& r) : rig(r) {
    for (u32 i = 0; i < 640; i += 2) {
      rig.w16(kA + i, kAValue);
      rig.w16(kB + i, kBValue);
    }
    rig.dsp->set_audio_sink([this](const s16* samples, u32, u32) { played.push_back(samples[0]); });
    rig.hw->start();
    write(0x0A, kControl);
    set_next(kA);
    write(0x36, 0x8000 | 20);  // 20 blocks of 32 bytes: 160 frames, 5 ms
  }
  ~AudioGame() { rig.hw->stop(); }
  static void write(u32 offset, u16 v) { ppc::g_hooks.mmio_write(0xCC005000 + offset, v, 2); }
  static u16 read(u32 offset) { return static_cast<u16>(ppc::g_hooks.mmio_read(0xCC005000 + offset, 2)); }
  static void set_next(u32 address) {
    write(0x30, static_cast<u16>(address >> 16));
    write(0x32, static_cast<u16>(address));
  }
  bool wait_for_aid() {
    const auto give_up = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    while (!(read(0x0A) & hw::DspDevice::INT_AID)) {
      if (std::chrono::steady_clock::now() > give_up) return false;
      std::this_thread::yield();
    }
    return true;
  }
  // One AID: acknowledged, the next buffer set (unless `ready` is false: the
  // game's sound was not ready, and the buffer plays again) and the handler
  // finished.
  void handle(bool ready = true) {
    REQUIRE(wait_for_aid());
    write(0x0A, kControl | hw::DspDevice::INT_AID);
    if (ready) {
      set_next(next_is_b ? kB : kA);
      next_is_b = !next_is_b;
    }
    rig.hw->interrupt_handled();
  }
  std::vector<s16> sequence() {
    std::lock_guard lock(rig.hw->mutex());
    return played;
  }
};

int repeats(const std::vector<s16>& v) {
  int n = 0;
  for (std::size_t i = 1; i < v.size(); ++i) n += v[i] == v[i - 1];
  return n;
}

}  // namespace

TEST_CASE("audio DMA: a buffer the game prepared is not skipped when the timer was held up") {
  Rig rig;
  AudioGame game(rig);
  for (int i = 0; i < 4; ++i) game.handle();
  // The GPU decodes under the hardware lock for longer than two buffers: the
  // buffer ends that came due meanwhile fire together when it lets go.
  {
    std::lock_guard lock(rig.hw->mutex());
    std::this_thread::sleep_for(std::chrono::milliseconds(12));
  }
  for (int i = 0; i < 6; ++i) game.handle();
  const std::vector<s16> played = game.sequence();
  REQUIRE(played.size() >= 10);
  CHECK(played[0] == AudioGame::kAValue);
  CHECK(repeats(played) == 0);
}

TEST_CASE("audio DMA: the game's time to react does not count the guest's host work") {
  Rig rig;
  AudioGame game(rig);
  for (int i = 0; i < 4; ++i) game.handle();
  // An AID is raised, and before the game takes it, it goes into GX
  // decoding under the hardware lock for longer than two buffers...
  REQUIRE(game.wait_for_aid());
  rig.hw->begin_host_work();
  {
    std::lock_guard lock(rig.hw->mutex());
    std::this_thread::sleep_for(std::chrono::milliseconds(12));
  }
  rig.hw->end_host_work();
  for (int i = 0; i < 3; ++i) game.handle();
  // ...or waits for the renderer, without the lock: the timer runs meanwhile.
  REQUIRE(game.wait_for_aid());
  rig.hw->begin_host_work();
  std::this_thread::sleep_for(std::chrono::milliseconds(12));
  rig.hw->end_host_work();
  for (int i = 0; i < 3; ++i) game.handle();
  const std::vector<s16> played = game.sequence();
  REQUIRE(played.size() >= 10);
  CHECK(repeats(played) == 0);
}

TEST_CASE("audio DMA: a buffer plays again when the game has no new one") {
  Rig rig;
  AudioGame game(rig);
  for (int i = 0; i < 3; ++i) game.handle();
  game.handle(false);
  for (int i = 0; i < 3; ++i) game.handle();
  CHECK(repeats(game.sequence()) == 1);
}

TEST_CASE("audio DMA: without a handler the buffers keep their pace") {
  Rig rig;
  AudioGame game(rig);
  // AID unmasked, but nothing handles it: the DMA must not wait for that.
  std::this_thread::sleep_for(std::chrono::milliseconds(60));
  const std::size_t n = game.sequence().size();
  CHECK(n >= 10);  // 12 or 13 at 5 ms each
  CHECK(n <= 14);
}
