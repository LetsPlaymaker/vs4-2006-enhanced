// SPDX-License-Identifier: GPL-3.0-or-later
//
// The cabinet's region (runtime/triforce/baseboard.h): read from a disc's
// boot.id for the games whose boot.id has been checked, USA for the others,
// and what the baseboard reports.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <array>
#include <cstring>
#include <string>
#include <vector>

#include "test_temp.h"
#include "triforce/baseboard.h"

using triforce::Region;

namespace {

// A boot.id with these region flags (the rest as Virtua Striker 4 Ver.2006's).
std::vector<gekko::u8> boot_id(gekko::u8 flags) {
  std::vector<gekko::u8> b(0x100, 0);
  std::memcpy(b.data(), "BTID", 4);
  std::memcpy(b.data() + 0x30, "SBLL", 4);
  b[0x38] = flags;
  return b;
}

// The baseboard's answer to its region command (0x1F): the 0x14 bytes after
// the command and its length. Answers come one transfer late.
std::vector<gekko::u8> reported_region(Region region) {
  triforce::BaseboardSi board("GVSJ8P", [] { return triforce::Controls{}; }, {}, region);
  std::array<gekko::u8, hw::SiBus::kBufferSize> buffer{};
  int length = 0;
  for (int transfer = 0; transfer < 2; ++transfer) {
    buffer.fill(0);
    buffer[0] = 0x70;  // the baseboard's SI command
    buffer[1] = 6;
    buffer[2] = 0x1F;  // region settings, and its 5 bytes
    length = board.run_buffer(buffer.data(), static_cast<int>(buffer.size()));
  }
  REQUIRE(length > 0);
  REQUIRE(buffer[2] == 0x1F);
  REQUIRE(buffer[3] == 0x14);
  return {buffer.begin() + 4, buffer.begin() + 4 + 0x14};
}

}  // namespace

TEST_CASE("boot.id's region flags, as Dolphin reads them") {
  CHECK(triforce::boot_id_region(boot_id(0x02)) == Region::Japan);
  CHECK(triforce::boot_id_region(boot_id(0x0E)) == Region::Usa);
  CHECK(triforce::boot_id_region(boot_id(0x0C)) == Region::Export);
  CHECK_FALSE(triforce::boot_id_region(boot_id(0x08)));  // Asia: no baseboard setting
  std::vector<gekko::u8> not_boot_id = boot_id(0x0C);
  not_boot_id[0] = 'X';
  CHECK_FALSE(triforce::boot_id_region(not_boot_id));
  CHECK_FALSE(triforce::boot_id_region({}));
}

TEST_CASE("Virtua Striker 4 Ver.2006 takes its region from boot.id; other games stay USA") {
  CHECK(triforce::cabinet_region("GVSJ8P", boot_id(0x0C)) == Region::Export);
  CHECK(triforce::cabinet_region("GVSJ8P", boot_id(0x02)) == Region::Japan);
  CHECK(triforce::cabinet_region("GVSJ8P", boot_id(0x08)) == Region::Usa);  // none the baseboard knows
  CHECK(triforce::cabinet_region("GVSJ8P", {}) == Region::Usa);             // no boot.id
  for (const char* id : {"GXXX01", "GYYY02"}) {
    for (const gekko::u8 flags : {0x02, 0x0C, 0x0E}) CHECK(triforce::cabinet_region(id, boot_id(flags)) == Region::Usa);
    CHECK(triforce::cabinet_region(id, {}) == Region::Usa);
  }
}

TEST_CASE("the baseboard reports the region and its complement") {
  const std::vector<gekko::u8> usa = reported_region(Region::Usa);
  // As before the region could be set: Dolphin's fixed USA settings.
  const std::vector<gekko::u8> before = {0x00, 0x00, 0x30, 0x00, 0x02, 0xFD, 0x00, 0x00, 0xFF, 0xFF,
                                         0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  CHECK(usa == before);
  std::vector<gekko::u8> expected = before;
  expected[4] = 0x03;
  expected[5] = 0xFC;
  CHECK(reported_region(Region::Export) == expected);
  expected[4] = 0x01;
  expected[5] = 0xFE;
  CHECK(reported_region(Region::Japan) == expected);
}
