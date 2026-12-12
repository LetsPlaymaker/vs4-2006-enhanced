// SPDX-License-Identifier: GPL-3.0-or-later

#include "disc_files.h"

#include "disc/disc.h"
#include "ppc/memory.h"

namespace vs4_disc_files {

namespace {

using gekko::u32;
using gekko::u64;
using gekko::u8;

// The game's file table entry of the file at `offset` with `size` (0: none).
u32 find_entry(const u8* base, u32 offset, u32 size) {
  const u32 fst = ppc::load_be<u32>(base + 0x80000038);
  if (!fst) return 0;
  const u32 count = ppc::load_be<u32>(base + fst + 8);
  for (u32 i = 1; i < count && i < 0x10000; ++i) {
    const u32 e = fst + i * 12;
    if (base[e] == 0 && ppc::load_be<u32>(base + e + 4) == offset && ppc::load_be<u32>(base + e + 8) == size) return e;
  }
  return 0;
}

}  // namespace

bool replace(u8* base, const disc::Image& disc, const std::string& path, std::vector<u8> bytes) {
  u64 offset;
  u32 size;
  if (!disc.find_file(path, &offset, &size)) return false;
  const u32 entry = find_entry(base, static_cast<u32>(offset), size);
  if (!entry) return false;
  if (bytes.size() <= size) {
    ppc::store_be<u32>(base + entry + 8, static_cast<u32>(bytes.size()));
    disc.overlay(offset, std::move(bytes));
    return true;
  }
  // Past the image's end (and past what is laid there already), at a
  // multiple of 32 KiB.
  const u64 place = (disc.size() + 0x7FFF) & ~u64{0x7FFF};
  if (place + bytes.size() > 0xFFFFFFFFull) return false;
  ppc::store_be<u32>(base + entry + 4, static_cast<u32>(place));
  ppc::store_be<u32>(base + entry + 8, static_cast<u32>(bytes.size()));
  disc.overlay(place, std::move(bytes));
  return true;
}

u32 entry(const u8* base, const disc::Image& disc, const std::string& path) {
  u64 offset;
  u32 size;
  if (!disc.find_file(path, &offset, &size)) return 0;
  return find_entry(base, static_cast<u32>(offset), size);
}

u32 add(const disc::Image& disc, std::vector<u8> bytes) {
  const u64 place = (disc.size() + 0x7FFF) & ~u64{0x7FFF};
  if (place + bytes.size() > 0xFFFFFFFFull) return 0;
  disc.overlay(place, std::move(bytes));
  return static_cast<u32>(place);
}

void point(u8* base, u32 entry, u32 offset, u32 size) {
  if (!entry) return;
  ppc::store_be<u32>(base + entry + 4, offset);
  ppc::store_be<u32>(base + entry + 8, size);
}

}  // namespace vs4_disc_files
