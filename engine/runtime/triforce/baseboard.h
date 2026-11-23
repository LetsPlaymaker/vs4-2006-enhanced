// SPDX-License-Identifier: GPL-3.0-or-later
//
// The AM-Baseboard as seen on SI port 0: board queries plus pass-through to
// the JVS I/O board and the two serial ports (A, B) that games use for their
// cabinet peripherals.
// Based on Dolphin's SI/SI_DeviceAMBaseboard.cpp (Copyright Dolphin Emulator
// Project, GPL-2.0-or-later).
#pragma once

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string>

#include "hw/si.h"
#include "triforce/io_ports.h"
#include "triforce/jvsio.h"

namespace triforce {

// The region the cabinet is set to, as the baseboard reports it.
enum class Region : u8 { Japan = 1, Usa = 2, Export = 3 };
const char* region_name(Region region);  // "JAPAN", "USA", "EXPORT"

// The region a disc's boot.id is for, by its region flags (offset 0x38) as
// Dolphin reads them; none for a region the baseboard has no setting for
// (Asia) or a file that is not a boot.id.
std::optional<Region> boot_id_region(std::span<const u8> boot_id);

// The cabinet's region for a game: from its disc's boot.id (`boot_id`, empty
// if the disc has none) for the games whose boot.id has been checked
// (Virtua Striker 4 Ver.2006); USA for the others, as they have always run
// (their images were not at hand to check).
Region cabinet_region(const std::string& game_id, std::span<const u8> boot_id);

class BaseboardSi final : public hw::SiDevice {
 public:
  // `game_id` picks the cabinet (I/O board and serial devices). `outputs` is told when the cabinet's outputs change.
  // `region` is what the baseboard reports (see cabinet_region()).
  BaseboardSi(const std::string& game_id, ControlsSource controls,
              OutputsSink outputs = {}, Region region = Region::Usa);
  ~BaseboardSi() override;

  int run_buffer(u8* buffer, int request_length) override;
  hw::SiData get_data(u32&, u32&) override { return hw::SiData::NoData; }
  void state(hw::StateIO& io) override;

 private:
  int run_baseboard_command(u8* buffer, int request_length);

  // Responses are returned one transfer late (the game's parser expects it).
  std::array<std::array<u8, hw::SiBus::kBufferSize>, 2> responses_{};
  std::size_t current_response_ = 0;

  IOPorts io_ports_;
  Outputs outputs_, reported_outputs_;
  OutputsSink outputs_sink_;
  std::unique_ptr<JvsIoBoard> jvs_;
  std::unique_ptr<SerialDevice> serial_a_, serial_b_;
  Region region_;
};

}  // namespace triforce
