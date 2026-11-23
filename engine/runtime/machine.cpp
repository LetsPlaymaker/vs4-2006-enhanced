// SPDX-License-Identifier: GPL-3.0-or-later

#include "machine.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include "os/atomic_file.h"
#include "hw/ai.h"
#include "hw/di.h"
#include "hw/dsp.h"
#include "hw/exi.h"
#include "hw/si.h"
#include "hw/vi.h"
#include "triforce/baseboard.h"
#include "triforce/mediaboard.h"

namespace vs4e {

namespace {

constexpr u32 kMem1Retail = 0x01800000;  // 24 MiB
constexpr u32 kMem1Max = 0x04000000;     // 64 MiB
constexpr u32 kBi2Offset = 0x440;        // bi2.bin on disc; +4 is the simulated memory size

}  // namespace

Machine::Machine() = default;

Machine::~Machine() {
  if (hw_) hw_->stop();
}

bool Machine::boot(const std::string& image_path, os::BootResult* boot, std::string* error) {
  if (!disc_.open(image_path, error)) return false;
  if (!game_id_.empty() && disc_.game_id() != game_id_) disc_.set_game_id(game_id_);
  disc_.preload();

  // `sc` is only used (by the SDK and apploaders) to synchronise the caches:
  // the system call handler toggles HID0 and returns. Caches are not modelled.
  ppc::g_hooks.syscall = [](ppc::Context&, u8*, u32) {};

  // The disc says how much memory the game expects (GP 2: 48 MiB, GP: 24 MiB);
  // Dolphin clamps it to 24..64 MiB the same way.
  u32 mem1 = disc_.read_u32(kBi2Offset + 4);
  mem1 = mem1 ? std::clamp(mem1, kMem1Retail, kMem1Max) : kMem1Retail;
  // Spare memory follows the game's: mapped (and readable by the GPU), but
  // the boot globals below say only the game's size.
  if (!memory_.init(mem1 + spare_memory_, error)) return false;

  hw_ = std::make_unique<hw::Hardware>(memory_.base(), mem1 + spare_memory_);
  hw::Hardware& h = *hw_;
  h.set_timebase(os::boot_time_base());
  // Devices not modelled yet keep their registers and log their first accesses.
  gpu_ = std::make_unique<gx::Gpu>(h);
  h.map(0x0000, 0x1000, gpu_->make_cp_device());
  h.map(0x1000, 0x1000, gpu_->make_pe_device());
  h.on_gather_burst = [gpu = gpu_.get()] { gpu->on_gather_burst(); };
  h.on_efb_read = [gpu = gpu_.get()](u32 addr) { return gpu->efb_read(addr); };
  h.on_efb_write = [gpu = gpu_.get()](u32 addr, u32 value) { gpu->efb_write(addr, value); };
  h.map(0x2000, 0x1000, std::make_unique<hw::ViDevice>(h));
  h.map(0x4000, 0x1000, std::make_unique<hw::RegisterFile>(h, "MI", 0x80, 8));
  h.map(0x5000, 0x1000, std::make_unique<hw::DspDevice>(h));
  // Triforce: the media board answers the disc interface.
  auto di = std::make_unique<hw::DiDevice>(h, disc_, true);
  auto mediaboard = std::make_unique<triforce::MediaBoard>(h, disc_, user_dir_);
  triforce::MediaBoard* mb = mediaboard.get();
  network_ = &mb->network();
  di->set_backend(std::move(mediaboard));
  h.map(0x6000, 0x0400, std::move(di));
  std::vector<u8> boot_id;
  disc_.read_file("boot.id", &boot_id);
  const triforce::Region region = triforce::cabinet_region(disc_.game_id(), boot_id);
  if (region != triforce::Region::Usa) std::fprintf(stderr, "[baseboard] region %s (boot.id)\n", triforce::region_name(region));
  auto si = std::make_unique<hw::SiBus>(h);
  si->attach(0, std::make_unique<triforce::BaseboardSi>(
                   disc_.game_id(), [this] { return controls(); },
                   [this](const triforce::Outputs& outputs) {
                     std::lock_guard lock(controls_mutex_);
                     outputs_ = outputs;
                   },
                   region));
  h.map(0x6400, 0x0400, std::move(si));
  h.map(0x6800, 0x0400, std::make_unique<hw::ExiBus>(h, user_dir_, disc_.game_id()));
  h.map(0x6C00, 0x0400, std::make_unique<hw::AiDevice>(h));

  os::BootResult result;
  if (!os::boot_disc(disc_, memory_.base(), mem1, ctx_, &result, error)) return false;
  if (const u8* low = h.ram(0x80000000, 12)) {
    auto be32 = [](const u8* p) { return (u32{p[0]} << 24) | (u32{p[1]} << 16) | (u32{p[2]} << 8) | p[3]; };
    mb->init_keys(be32(low), be32(low + 4), be32(low + 8));
  }
  entry_ = result.entry_point;
  if (boot) *boot = result;
  return true;
}

triforce::Controls Machine::controls() const {
  triforce::Controls c;
  {
    std::lock_guard lock(controls_mutex_);
    c = controls_;
  }
  if (!script_.empty() && gpu_) script_.apply(frame_offset_ + gpu_->frames(), c);
  return c;
}

void Machine::install(const ppc::RecompiledModule& module) { ppc::install_module(module, memory_.base()); }

namespace {

constexpr char kStateMagic[8] = {'O', 'G', 'P', 'S', 'T', 'A', 'T', 'E'};
constexpr u32 kStateVersion = 1;

struct StateHeader {
  std::string game_id;
  u32 mem1_size = 0;
  u32 dsp_ucode = 0;
  std::string layout;
};

void header_state(hw::StateIO& io, StateHeader& h) {
  char magic[8];
  std::memcpy(magic, kStateMagic, 8);
  io(magic);
  if (io.loading() && std::memcmp(magic, kStateMagic, 8) != 0) return io.fail("not a save state");
  u32 version = kStateVersion;
  io(version);
  if (io.loading() && version != kStateVersion) return io.fail("a save state of another OpenGP version");
  for (std::string* text : {&h.game_id, &h.layout}) {
    std::vector<char> chars(text->begin(), text->end());
    io.vector(chars);
    if (io.loading()) text->assign(chars.begin(), chars.end());
  }
  io(h.mem1_size);
  io(h.dsp_ucode);
}

}  // namespace

bool Machine::take_state(ppc::Context& ctx, std::vector<u8>* out, std::string* error) {
  StateHeader header;
  header.layout = threads_->layout();
  if (header.layout.empty()) {
    *error = "a guest thread is in an exception handler";
    return false;
  }
  if (state_ready && !state_ready()) {
    *error = "the game is busy (reading its disc)";
    return false;
  }
  header.game_id = disc_.game_id();
  header.mem1_size = memory_.mem1_size();
  auto* dsp = hw_->device<hw::DspDevice>();
  header.dsp_ucode = dsp ? dsp->ucode_crc() : 0;
  const bool was_paused = hw_->paused();
  hw_->set_paused(true);  // the time base and timed events stand still
  out->clear();
  hw::StateIO io(*out, false);
  header_state(io, header);
  hw_->state(io);
  gpu_->state(io);
  threads_->state(io, ctx);
  io.section("memory");
  io.raw(memory_.base() + ppc::MEM1_CACHED, memory_.mem1_size());
  io.raw(memory_.base() + ppc::LOCKED_CACHE_BASE, ppc::LOCKED_CACHE_SIZE);
  io.section("game");
  if (game_state) game_state(io);
  io.section("end");
  if (!was_paused) hw_->set_paused(false);
  return true;
}

bool Machine::put_state(ppc::Context& ctx, std::vector<u8>& state, bool* retry, std::string* error) {
  *retry = false;
  StateHeader saved;
  {
    hw::StateIO io(state, true);
    header_state(io, saved);
    if (io.failed()) {
      *error = io.error();
      return false;
    }
  }
  if (saved.game_id != disc_.game_id() || saved.mem1_size != memory_.mem1_size()) {
    *error = "a save state of another game or memory size";
    return false;
  }
  auto* dsp = hw_->device<hw::DspDevice>();
  if (threads_->layout() != saved.layout || (dsp ? dsp->ucode_crc() : 0) != saved.dsp_ucode || (state_ready && !state_ready())) {
    *retry = true;
    *error = "not at the point the state was taken at yet";
    return false;
  }
  const bool was_paused = hw_->paused();
  hw_->set_paused(true);
  hw::StateIO io(state, true);
  header_state(io, saved);
  hw_->state(io);
  gpu_->state(io);
  threads_->state(io, ctx);
  io.section("memory");
  io.raw(memory_.base() + ppc::MEM1_CACHED, memory_.mem1_size());
  io.raw(memory_.base() + ppc::LOCKED_CACHE_BASE, ppc::LOCKED_CACHE_SIZE);
  io.section("game");
  if (game_state) game_state(io);
  io.section("end");
  if (!was_paused) hw_->set_paused(false);
  if (io.failed()) {
    // Part of it is in force already: the game cannot go on reliably.
    *error = "the save state could not be read back whole: " + io.error();
    return false;
  }
  return true;
}

void Machine::run() {
  threads_ = std::make_unique<os::ThreadManager>(*hw_, memory_.base());
  hw_->start();
  threads_->run(ctx_, entry_);
}

}  // namespace vs4e
