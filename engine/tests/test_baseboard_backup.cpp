// SPDX-License-Identifier: GPL-3.0-or-later
//
// The baseboard backup's system record (hw::require_boot_version): a new
// record over an empty backup, a raised version in an existing one, and
// records the game accepts as they are.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <array>
#include <cstring>

#include "hw/exi.h"

namespace {

using Backup = std::array<gekko::u8, 0x400>;

// The checks the game makes (Virtua Striker 4 Ver.2006, 0x802062D8 and
// 0x8013C9EC): magic, length / 4, byte sum, and the boot version.
gekko::u16 be16(const gekko::u8* p) { return static_cast<gekko::u16>((p[0] << 8) | p[1]); }

bool record_valid(const Backup& b, gekko::u32 copy) {
  const gekko::u8* r = b.data() + copy;
  gekko::u32 sum = 0;
  for (gekko::u32 i = 0; i < 0x1F4; ++i) sum += r[0xC + i];
  return std::memcmp(r, "ACBU0001", 8) == 0 && be16(r + 8) == 0x7D && be16(r + 0xA) == static_cast<gekko::u16>(sum);
}

gekko::u16 boot_version(const Backup& b, gekko::u32 copy) { return be16(b.data() + copy + 0xC + 6); }

}  // namespace

TEST_CASE("an empty backup gets a valid record in both copies") {
  Backup b{};
  CHECK(hw::require_boot_version(b, 0x0301));
  for (gekko::u32 copy : {0x000u, 0x200u}) {
    CHECK(record_valid(b, copy));
    CHECK(boot_version(b, copy) == 0x0301);
  }
  // The file offsets Dolphin patches.
  CHECK(be16(b.data() + 0x12) == 0x0301);
  CHECK(be16(b.data() + 0x212) == 0x0301);
}

TEST_CASE("an old version is raised and the rest of the record kept") {
  Backup b{};
  hw::require_boot_version(b, 0x0300);
  b[0xC + 0x40] = 0x5A;  // some setting
  b[0xC + 6] = 0x02, b[0xC + 7] = 0x10;
  // Re-sum so the record is valid with the old version.
  gekko::u32 sum = 0;
  for (gekko::u32 i = 0; i < 0x1F4; ++i) sum += b[0xC + i];
  b[0xA] = static_cast<gekko::u8>(sum >> 8), b[0xB] = static_cast<gekko::u8>(sum);
  REQUIRE(record_valid(b, 0));

  CHECK(hw::require_boot_version(b, 0x0301));
  CHECK(record_valid(b, 0));
  CHECK(boot_version(b, 0) == 0x0301);
  CHECK(b[0xC + 0x40] == 0x5A);
}

TEST_CASE("a record the game accepts is left alone") {
  Backup b{};
  hw::require_boot_version(b, 0x0317);
  const Backup before = b;
  CHECK_FALSE(hw::require_boot_version(b, 0x0301));
  CHECK(b == before);
}

TEST_CASE("a version with the top bit set is replaced") {
  Backup b{};
  hw::require_boot_version(b, 0x8400);  // the game rejects it
  CHECK(hw::require_boot_version(b, 0x0301));
  CHECK(boot_version(b, 0) == 0x0301);
  CHECK(record_valid(b, 0));
}
