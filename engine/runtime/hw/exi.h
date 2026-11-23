// SPDX-License-Identifier: GPL-3.0-or-later
//
// Expansion interface (0xCC006800): three serial channels, each with up to
// three chip-selected devices. On the Triforce:
//   channel 0, CS 1: memory card slot A (empty)
//   channel 0, CS 2: IPL chip (boot ROM, RTC, SRAM, UART)
//   channel 0, CS 4: AM-Baseboard (serial port 1): backup memory
//   channel 1, CS 1: memory card slot B (empty)
// Based on Dolphin's EXI_Channel.cpp, EXI_DeviceIPL.cpp and
// EXI_DeviceBaseboard.cpp (Copyright Dolphin Emulator Project, GPL-2.0-or-later).
#pragma once

#include <array>
#include <cstdio>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "hw/hardware.h"

namespace hw {

class ExiDevice {
 public:
  virtual ~ExiDevice() = default;
  virtual bool present() const { return true; }
  virtual void set_cs(bool) {}
  virtual void transfer_byte(u8& byte) = 0;
  virtual bool interrupt() { return false; }
  // Immediate transfers move up to 4 bytes, most significant first.
  virtual void imm_write(u32 data, u32 size);
  virtual u32 imm_read(u32 size);
  virtual void dma_write(u8* src, u32 size);  // memory -> device
  virtual void dma_read(u8* dst, u32 size);   // device -> memory
  // Its state in a save state (hw/state.h).
  virtual void state(StateIO& io) { (void)io; }
};

// The IPL chip: RTC, SRAM (64 bytes of settings) and the debug UART.
class IplDevice : public ExiDevice {
 public:
  // The boot ROM holds the system fonts: from `user_dir`/IPL.bin (a dump) if
  // present, else free replacements.
  explicit IplDevice(const std::string& user_dir);
  void set_cs(bool selected) override;
  void transfer_byte(u8& byte) override;
  void state(StateIO& io) override {
    io(sram_);
    io(command_);
    io(command_bytes_);
    io(cursor_);
  }

 private:
  std::vector<u8> rom_;
  std::array<u8, 0x44> sram_{};  // RTC (4 bytes) + 64 bytes of settings
  u32 command_ = 0;
  u32 command_bytes_ = 0;
  u32 cursor_ = 0;
  std::string uart_line_;
};

// The Triforce AM-Baseboard's EXI side: a backup memory store (kept in a file).
// The system record at the start of the baseboard's backup, which SegaBoot
// keeps (two copies, at 0x000 and 0x200): "ACBU0001", the data's length / 4
// and the byte sum of its 0x1F4 bytes (both big endian), then the data, whose
// bytes 6-7 are the boot version. Virtua Striker 4 Ver.2006 will not start
// with one below 3.01 ("BOOT/FIRM VERSION DOES NOT FULFILL THE GAME SPEC.").
// Raises the version in both copies to at least `boot_version`, writing a new
// record over a copy that is missing or damaged, and fixes the sums; returns
// whether it changed anything. `backup` is the first 0x400 bytes.
// (Dolphin's EXI_DeviceBaseboard does the same for Virtua Striker 4 and
// Gekitou Pro Yakyuu, on a backup that already holds the record.)
bool require_boot_version(std::span<u8, 0x400> backup, u16 boot_version);

class BaseboardDevice : public ExiDevice {
 public:
  explicit BaseboardDevice(std::string backup_path);
  // See require_boot_version.
  void require_boot_version(u16 boot_version);
  ~BaseboardDevice() override;
  void set_cs(bool selected) override;
  void transfer_byte(u8& byte) override;
  bool interrupt() override;
  void dma_write(u8* src, u32 size) override;
  void dma_read(u8* dst, u32 size) override;
  void state(StateIO& io) override {
    io(command_);
    io(position_);
    io(backup_offset_);
    io(interrupt_set_);
    io(irq_timer_);
    io(irq_status_);
  }
  // Raised by the media board when a command completes (`flag`: which one).
  void generate_interrupt(u32 flag) {
    interrupt_set_ = true;
    irq_timer_ = 0;
    irq_status_ = flag;
  }

 private:
  void backup_failed();

  std::string backup_path_;
  bool backup_warned_ = false;
  std::FILE* backup_ = nullptr;
  std::array<u8, 4> command_{};
  u32 position_ = 0;
  u32 backup_offset_ = 0;
  bool interrupt_set_ = false;
  u32 irq_timer_ = 0;
  u32 irq_status_ = 0;
};

class ExiBus : public Device {
 public:
  ExiBus(Hardware& hw, const std::string& user_dir, const std::string& game_id);
  u32 read(u32 offset, u32 size) override;
  void write(u32 offset, u32 value, u32 size) override;
  const char* name() const override { return "EXI"; }
  void state(StateIO& io) override;
  // Raises the baseboard's interrupt (media board command completion).
  void baseboard_interrupt(u32 flag);

 private:
  struct Channel {
    u32 status = 0;
    u32 dma_address = 0;
    u32 dma_length = 0;
    u32 control = 0;
    u32 imm_data = 0;
    std::array<std::unique_ptr<ExiDevice>, 3> devices;  // CS 1, 2, 4
    ExiDevice* selected() const;
  };
  bool causing_interrupt(int index);
  void update_interrupts();

  std::array<Channel, 3> channels_;
  int log_remaining_ = 0;  // VS4E_LOG_EXI=<n>: log the first n transfers
};

}  // namespace hw
