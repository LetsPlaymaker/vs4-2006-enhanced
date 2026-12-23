// SPDX-License-Identifier: GPL-3.0-or-later

#include "names.h"

#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "app/edited_names.h"
#include "menus.h"
#include "ppc/memory.h"
#include "os/utf8.h"

namespace vs4_names {

namespace {

constexpr gekko::u32 kRecordSize = 0x4C;
constexpr gekko::u32 kTeamSize = 33 * kRecordSize;
constexpr gekko::u32 kNameSize = 20;  // with its terminating zero
constexpr std::size_t kRecords = 65 * 33;

std::mutex g_mutex;
bool g_on = false;
std::string g_user_dir;
gekko::u32 g_table = 0;                 // 0 until the game has loaded it
std::atomic<bool> g_reapply{false};     // a save state was loaded: the names to be put in force again
std::vector<std::array<char, kNameSize>> g_original;  // the game's names, once loaded
std::vector<std::array<char, kNameSize>> g_applied;   // what this left in the table
// The players' heads as the game has them (fn_800AFF4C builds a head from
// +0x1B-0x1F and the skin, +0x20's top 3 bits; +0x20's others and +0x21 are
// height and build, which stay), for the file's "face": taken as the table
// is loaded (the disc's, the same in each run; not in save states: with
// none taken the heads in memory stay as they are).
constexpr gekko::u32 kLooks = 0x1B, kLooksSize = 5, kSkin = 0x20;
constexpr gekko::u8 kSkinBits = 0xE0;
using Looks = std::array<gekko::u8, kLooksSize + 1>;
std::vector<Looks> g_original_looks;

Looks looks_of(const gekko::u8* record) {
  Looks l{};
  std::memcpy(l.data(), record + kLooks, kLooksSize);
  l[kLooksSize] = record[kSkin] & kSkinBits;
  return l;
}
void set_looks(gekko::u8* record, const Looks& l) {
  std::memcpy(record + kLooks, l.data(), kLooksSize);
  record[kSkin] = static_cast<gekko::u8>((record[kSkin] & ~kSkinBits) | l[kLooksSize]);
}
// The file's names for the backs ("shirt"), by the name put in the table
// (asked for from the drawing's thread: their own lock).
std::mutex g_shirts_mutex;
std::unordered_map<std::string, std::string> g_shirts;

// The game's stadiums (stage/stadium.txt, fn_800DD0C4): 20 rows of 16 bytes
// by load slot, each four pointers into the file's text: its number, name,
// capacity and size. The file's names and capacities are put in as pointers
// to our texts (kStadiumText, 0x40 a slot: the name, at +0x30 the capacity).
constexpr gekko::u32 kStadiumTable = 0x805C23A8, kStadiumRows = 20, kStadiumRow = 0x10;
constexpr gekko::u32 kStadiumName = 4, kStadiumCapacity = 8, kStadiumTextSize = 0x40, kCapacityText = 0x30;
bool g_stadiums = false;  // the game has loaded them
std::array<std::array<gekko::u32, 2>, kStadiumRows> g_stadium_original{};  // the name's and capacity's pointers
std::array<bool, kStadiumRows> g_stadium_edited{};                         // the file names it

gekko::u8* name_at(gekko::u8* base, int team, int index) {
  return base + g_table + static_cast<gekko::u32>(team) * kTeamSize + static_cast<gekko::u32>(index) * kRecordSize;
}

void remember(gekko::u8* base) {
  g_applied.resize(kRecords);
  for (std::size_t i = 0; i < kRecords; ++i)
    std::memcpy(g_applied[i].data(), base + g_table + static_cast<gekko::u32>(i) * kRecordSize, kNameSize);
}

void apply_stadiums(gekko::u8* base, const std::vector<app::EditedStadium>& edited) {
  if (!g_stadiums) return;
  g_stadium_edited.fill(false);
  for (gekko::u32 slot = 0; slot < kStadiumRows; ++slot) {
    const gekko::u32 row = kStadiumTable + slot * kStadiumRow;
    ppc::store_be<gekko::u32>(base + row + kStadiumName, g_stadium_original[slot][0]);
    ppc::store_be<gekko::u32>(base + row + kStadiumCapacity, g_stadium_original[slot][1]);
  }
  for (const app::EditedStadium& e : edited) {
    if (e.slot < 0 || e.slot >= static_cast<int>(kStadiumRows)) continue;
    const gekko::u32 slot = static_cast<gekko::u32>(e.slot);
    const gekko::u32 row = kStadiumTable + slot * kStadiumRow, text = vs4_menus::kStadiumText + slot * kStadiumTextSize;
    std::memset(base + text, 0, kStadiumTextSize);
    if (!e.name.empty()) {
      std::memcpy(base + text, e.name.data(), std::min<std::size_t>(e.name.size(), kCapacityText - 1));
      ppc::store_be<gekko::u32>(base + row + kStadiumName, text);
      g_stadium_edited[slot] = true;
    }
    if (e.capacity >= 0) {
      const std::string digits = std::to_string(e.capacity);
      std::memcpy(base + text + kCapacityText, digits.data(), digits.size());
      ppc::store_be<gekko::u32>(base + row + kStadiumCapacity, text + kCapacityText);
    }
  }
}

// Puts the game's names back, then (when on) the file's over them.
void apply(gekko::u8* base) {
  if (g_table) {
    std::lock_guard shirts(g_shirts_mutex);
    g_shirts.clear();
    for (std::size_t i = 0; i < kRecords; ++i)
      std::memcpy(base + g_table + static_cast<gekko::u32>(i) * kRecordSize, g_original[i].data(), kNameSize);
    if (g_original_looks.size() == kRecords)
      for (std::size_t i = 0; i < kRecords; ++i)
        set_looks(base + g_table + static_cast<gekko::u32>(i) * kRecordSize, g_original_looks[i]);
    remember(base);
  }
  apply_stadiums(base, {});
  if (!g_on || (!g_table && !g_stadiums)) return;

  const std::string path = g_user_dir + "/names_edited.toml";
  std::ifstream f(os::utf8_path(path), std::ios::binary);
  if (!f) {
    std::fprintf(stderr, "[vs4] edited data: %s not found, the game's names stay\n", path.c_str());
    return;
  }
  const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  const app::EditedNames edited = app::parse_edited_names(text);
  for (const std::string& w : edited.warnings) std::fprintf(stderr, "[vs4] names_edited.toml: %s\n", w.c_str());
  apply_stadiums(base, edited.stadiums);
  if (!g_table) return;
  std::lock_guard shirts(g_shirts_mutex);
  for (const app::EditedName& n : edited.names) {
    gekko::u8* p = name_at(base, n.team, n.index);
    std::memset(p, 0, kNameSize);
    std::memcpy(p, n.name.data(), n.name.size());
    if (!n.shirt.empty()) g_shirts[n.name] = n.shirt;
  }
  std::size_t faces = 0;
  if (g_original_looks.size() == kRecords)
    for (const app::EditedName& n : edited.names)
      if (n.face >= 0 && n.face != n.index) {
        set_looks(name_at(base, n.team, n.index), g_original_looks[static_cast<std::size_t>(n.team * 33 + n.face)]);
        ++faces;
      }
  if (faces) std::fprintf(stderr, "[vs4] edited data: %zu players with another's head\n", faces);
  remember(base);
  std::fprintf(stderr, "[vs4] edited data: %zu names, %zu stadiums from %s\n", edited.names.size(), edited.stadiums.size(), path.c_str());
}

}  // namespace

void set_edited_data(gekko::u8* base, const std::string& user_dir, bool on) {
  std::lock_guard lock(g_mutex);
  g_on = on;
  g_user_dir = user_dir;
  apply(base);
}

void on_table_loaded(gekko::u8* base, gekko::u32 table) {
  std::lock_guard lock(g_mutex);
  // Asked for again without loading it again: it still holds what this left.
  if (table == g_table) {
    bool same = true;
    for (std::size_t i = 0; i < kRecords && same; ++i)
      same = std::memcmp(base + table + static_cast<gekko::u32>(i) * kRecordSize, g_applied[i].data(), kNameSize) == 0;
    if (same) return;
  }
  g_table = table;
  g_original.resize(kRecords);
  for (std::size_t i = 0; i < kRecords; ++i)
    std::memcpy(g_original[i].data(), base + table + static_cast<gekko::u32>(i) * kRecordSize, kNameSize);
  g_original_looks.resize(kRecords);
  for (std::size_t i = 0; i < kRecords; ++i) g_original_looks[i] = looks_of(base + table + static_cast<gekko::u32>(i) * kRecordSize);
  apply(base);
}

void on_stadiums_loaded(gekko::u8* base) {
  std::lock_guard lock(g_mutex);
  for (gekko::u32 slot = 0; slot < kStadiumRows; ++slot) {
    const gekko::u32 row = kStadiumTable + slot * kStadiumRow;
    g_stadium_original[slot] = {ppc::load_be<gekko::u32>(base + row + kStadiumName),
                                ppc::load_be<gekko::u32>(base + row + kStadiumCapacity)};
  }
  g_stadiums = true;
  apply(base);
}

std::string stadium_caption(const gekko::u8* base, int slot) {
  if (slot < 0 || slot >= static_cast<int>(kStadiumRows)) return {};
  const gekko::u32 row = kStadiumTable + static_cast<gekko::u32>(slot) * kStadiumRow;
  auto text = [&](gekko::u32 at) {
    const gekko::u32 p = ppc::load_be<gekko::u32>(base + row + at);
    return p ? std::string(reinterpret_cast<const char*>(base + p), strnlen(reinterpret_cast<const char*>(base + p), 40))
             : std::string();
  };
  std::string name = text(kStadiumName);
  // The player card's own stadium (slots 10-15): the game names it after the
  // card ("Level1 Original Stadium" is the developers' line).
  bool edited;
  {
    std::lock_guard lock(g_mutex);
    edited = g_stadium_edited[static_cast<std::size_t>(slot)];
  }
  if (slot >= 10 && slot <= 15 && !edited) name = "ORIGINAL STADIUM";
  while (!name.empty() && (name.back() == ' ' || name.back() == '\t')) name.pop_back();
  if (name.empty()) return {};
  const std::string digits = text(kStadiumCapacity);
  int capacity = 0;
  for (char c : digits) {
    if (c < '0' || c > '9') break;
    capacity = capacity * 10 + (c - '0');
  }
  if (capacity <= 0) return name;
  // 21000 as 21.000
  std::string places = std::to_string(capacity);
  for (int i = static_cast<int>(places.size()) - 3; i > 0; i -= 3) places.insert(static_cast<std::size_t>(i), ".");
  return name + "   " + places;
}

std::string shirt_for(const char* name) {
  std::lock_guard lock(g_shirts_mutex);
  if (g_shirts.empty()) return {};
  const auto it = g_shirts.find(std::string(name, strnlen(name, kNameSize - 1)));
  return it == g_shirts.end() ? std::string() : it->second;
}

void state(hw::StateIO& io) {
  std::lock_guard lock(g_mutex);
  io(g_table);
  io.vector(g_original);
  io.vector(g_applied);
  if (io.loading()) g_reapply = g_table != 0 && g_original.size() == kRecords;
}

void on_frame(gekko::u8* base) {
  if (!g_reapply) return;
  std::lock_guard lock(g_mutex);
  g_reapply = false;
  apply(base);
}

}  // namespace vs4_names
