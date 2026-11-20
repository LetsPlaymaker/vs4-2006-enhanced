// SPDX-License-Identifier: GPL-3.0-or-later
//
// GX registers the front end stores but never reads: what a game sets there
// has no effect here. With --verbose each one is reported the first time a
// game writes it, with the value (for finding what a picture is missing).
#pragma once

#include <array>
#include <cstdio>

#include "gekko/types.h"
#include "os/verbose.h"

namespace gx {

using namespace gekko;

// BP registers read by the front end or the renderer.
constexpr bool bp_register_used(u32 reg) {
  if (reg >= 0x80 && reg < 0xC0) {  // texture units: mode 0/1, image 0/1, image 3, TLUT (not image 2)
    const u32 r = reg & ~0x20u;
    return r < 0x90 || (r >= 0x94 && r < 0x9C);
  }
  if (reg >= 0x06 && reg <= 0x0E) return true;  // indirect matrices
  if (reg >= 0x10 && reg <= 0x1F) return true;  // indirect stages
  if (reg >= 0x28 && reg <= 0x3F) return true;  // TEV orders, texture coordinate scales
  if (reg >= 0xC0 && reg <= 0xF3) return true;  // TEV stages and registers, fog, alpha test
  if (reg >= 0xF6 && reg <= 0xFE) return true;  // konst/swap selects, mask
  switch (reg) {
    case 0x00: case 0x20: case 0x21: case 0x22: case 0x25: case 0x26: case 0x27:
    case 0x40: case 0x41: case 0x42: case 0x43: case 0x45: case 0x47: case 0x48:
    case 0x49: case 0x4A: case 0x4B: case 0x4E: case 0x4F: case 0x50: case 0x51:
    case 0x52: case 0x53: case 0x54: case 0x59:
    case 0x60: case 0x61: case 0x62: case 0x63: case 0x64: case 0x65: case 0x66: return true;
    default: return false;
  }
}

// XF registers (0x1000 up) the transform unit and the front end read.
constexpr bool xf_register_used(u32 addr) {
  return (addr >= 0x1009 && addr <= 0x1012) || (addr >= 0x1018 && addr <= 0x1026) ||
         (addr >= 0x103F && addr <= 0x1047) || (addr >= 0x1050 && addr <= 0x1057);
}

// CP registers the vertex loader reads: descriptors, attribute formats, arrays.
constexpr bool cp_register_used(u32 reg) {
  return reg == 0x50 || reg == 0x60 || (reg >= 0x70 && reg <= 0x77) || (reg >= 0x80 && reg <= 0x87) ||
         (reg >= 0x90 && reg <= 0x97) || (reg >= 0xA0 && reg <= 0xBF);
}

// Reports `reg` of `unit` ("BP", "XF", "CP") once, if --verbose.
inline void report_ignored_register(const char* unit, u32 reg, u32 value) {
  static std::array<bool, 3 * 0x100> seen{};  // per unit, by the register's low byte (XF: 0x1000-0x10FF)
  const u32 u = unit[0] == 'B' ? 0 : unit[0] == 'X' ? 1 : 2;
  bool& s = seen[u * 0x100 + (reg & 0xFF)];
  if (s) return;
  s = true;
  if (os::verbose())
    std::fprintf(stderr, "[gx] %s register %0*X written (%08X), not emulated\n", unit, u == 1 ? 4 : 2, reg, value);
}

}  // namespace gx
