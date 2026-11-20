// SPDX-License-Identifier: GPL-3.0-or-later

#include "names.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <vector>

#include "app/edited_names.h"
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
std::vector<std::array<char, kNameSize>> g_original;  // the game's names, once loaded
std::vector<std::array<char, kNameSize>> g_applied;   // what this left in the table

gekko::u8* name_at(gekko::u8* base, int team, int index) {
  return base + g_table + static_cast<gekko::u32>(team) * kTeamSize + static_cast<gekko::u32>(index) * kRecordSize;
}

void remember(gekko::u8* base) {
  g_applied.resize(kRecords);
  for (std::size_t i = 0; i < kRecords; ++i)
    std::memcpy(g_applied[i].data(), base + g_table + static_cast<gekko::u32>(i) * kRecordSize, kNameSize);
}

// Puts the game's names back, then (when on) the file's over them.
void apply(gekko::u8* base) {
  if (!g_table) return;
  for (std::size_t i = 0; i < kRecords; ++i)
    std::memcpy(base + g_table + static_cast<gekko::u32>(i) * kRecordSize, g_original[i].data(), kNameSize);
  remember(base);
  if (!g_on) return;

  const std::string path = g_user_dir + "/names_edited.toml";
  std::ifstream f(os::utf8_path(path), std::ios::binary);
  if (!f) {
    std::fprintf(stderr, "[vs4] edited data: %s not found, the game's names stay\n", path.c_str());
    return;
  }
  const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  const app::EditedNames edited = app::parse_edited_names(text);
  for (const std::string& w : edited.warnings) std::fprintf(stderr, "[vs4] names_edited.toml: %s\n", w.c_str());
  for (const app::EditedName& n : edited.names) {
    gekko::u8* p = name_at(base, n.team, n.index);
    std::memset(p, 0, kNameSize);
    std::memcpy(p, n.name.data(), n.name.size());
  }
  remember(base);
  std::fprintf(stderr, "[vs4] edited data: %zu names from %s\n", edited.names.size(), path.c_str());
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
  apply(base);
}

}  // namespace vs4_names
