// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Triforce media board (DIMM board), which sits where the GameCube's
// disc drive would be. Games talk to it with obfuscated DI commands: reads
// from the game image (held in DIMM memory on real hardware), board status
// and configuration, and a command interface (Execute) that includes the
// socket API the games use for the camera and for linking cabinets (see
// triforce/network.h).
//
// Based on Dolphin's DVD/AMMediaboard.cpp (Copyright Dolphin Emulator
// Project, GPL-2.0-or-later).
#pragma once

#include <array>
#include <cstdio>
#include <span>
#include <string>
#include <vector>

#include "disc/disc.h"
#include "hw/di.h"
#include "triforce/network.h"

namespace hw {
class ExiBus;
}

namespace triforce {

using namespace gekko;

class MediaBoard final : public hw::DiBackend {
 public:
  MediaBoard(hw::Hardware& hw, const disc::Image& disc, const std::string& user_dir);
  ~MediaBoard() override;
  bool execute(std::array<u32, 3>& command, u32& immediate, u32 address, u32 length) override;
  // The board's buffers and status (the DIMM's contents are its file's), and
  // the keys its commands are read with (they change with each command).
  void state(hw::StateIO& io) override {
    io(key_a_);
    io(key_b_);
    io(key_c_);
    io(media_buffer_);
    io(exec1_response_);
    io(exec2_response_);
    io.vector(network_command_buffer_);
    io.vector(network_buffer_);
    io.vector(allnet_buffer_);
    io.vector(allnet_settings_);
    io(board_status_);
    io(load_progress_);
    io(netconfig_read_pending_);
  }

  // Sets the command obfuscation keys. The boot ROM leaves them in low
  // memory (the first 12 bytes of the disc header) after the apploader.
  void init_keys(u32 a, u32 b, u32 c) { key_a_ = a, key_b_ = b, key_c_ = c; }

  // The board's network (the camera and linked cabinets).
  Network& network() { return network_; }

 private:
  enum class Game { VirtuaStriker4_2006, Other };

  struct File {
    std::FILE* f = nullptr;
    bool warned = false;  // a write failed (told the player)
    void open(const std::string& path);
    void close();
    void read(u32 offset, u8* dst, u32 length);
    void write(u32 offset, const u8* src, u32 length);
  };

  // A file held in memory, written back by flush() (the board schedules that
  // shortly after a write: the process ends without destructors): the DIMM,
  // which games write 32 bytes at a time (Virtua Striker 4 clears all 8 MiB
  // on its first start, 262144 writes, each written through before).
  struct CachedFile {
    File file;
    std::vector<u8> data;
    u32 dirty_begin = ~0u, dirty_end = 0;
    void open(const std::string& path, u32 size);
    void close();
    void read(u32 offset, u8* dst, u32 length);
    void write(u32 offset, const u8* src, u32 length);
    void flush();
  };
  void write_dimm(u32 offset, const u8* src, u32 length);

  struct Range {
    u32 start, size;
    u8* buffer;
    std::size_t buffer_size;
  };

  bool read(u32 offset, u32 address, u32 length);
  void write(u32 offset, u32 address, u32 length);
  void execute_board_command();  // DI Execute (protocol version 1)
  void execute1();               // DMA write to DIMMCommandExecute1
  void execute2(u32 address, u32 length);  // DMA read from DIMMCommandExecute2
  void socket_command(u16 command, u32 parameter_index);
  void schedule_test_result(bool execute2);

  std::span<u8> span_for(u32 offset);
  u8* guest(u32 address, u32 length);
  void raise_interrupt(u32 flag);

  // The media buffer holds little-endian data (the game byte-swaps).
  u32 mb32(u32 index) const;
  void set_mb32(u32 index, u32 value);
  u16 mb16_at(u32 byte_offset) const;

  hw::Hardware& hw_;
  const disc::Image& disc_;
  Game game_;
  u32 key_a_ = 0, key_b_ = 0, key_c_ = 0;

  File netcfg_, netctrl_, extra_, backup_;
  CachedFile dimm_;

  std::array<u8, 0x300> media_buffer_{};
  std::array<u8, 0x20> exec1_response_{};
  std::array<u8, 0x20> exec2_response_{};
  std::vector<u8> network_command_buffer_;
  std::vector<u8> network_buffer_;
  std::vector<u8> allnet_buffer_;
  std::vector<u8> allnet_settings_;
  std::vector<Range> ranges_;

  u32 board_status_;
  u32 load_progress_ = 80;
  bool netconfig_read_pending_ = false;
  hw::Hardware::EventId test_event_ = 0;
  hw::Hardware::EventId dimm_flush_event_ = 0;
  Network network_;
};

}  // namespace triforce
