// SPDX-License-Identifier: GPL-3.0-or-later
#include "random_menu.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>

#include "menus.h"
#include "ppc/memory.h"
#include "random_selection.h"
#include "random_squads.h"
#include "scenario.h"
#include "teams.h"

namespace vs4_random_menu {

namespace {

using gekko::u16;
using gekko::u32;
using gekko::u8;
using namespace vs4_random_squads;

constexpr u32 kR13 = 0x80684B40;
constexpr u32 kScreen = kR13 - 0xCF4;
constexpr u32 kTableScreen = 40;
constexpr u32 kScreenTimer = kR13 - 0xCD8;  // the screen's, counted down a frame (patches.cpp): at 0 it moves on
// The table (fn_8015FE98) also goes on 900 frames after it came: the frame
// count (r13-0xCC4) against the league's +0x17C, set as it comes.
constexpr u32 kFrameCount = kR13 - 0xCC4, kTableShown = 0x17C;
constexpr u32 kLeagueRecord = kR13 - 0x428;  // +0x178 its places
constexpr u32 kPlaces = 0x178, kPlaceSize = 0x68, kPlaceCom = 8, kPlaceTeam = 0x10;
constexpr u32 kCountries = kR13 - 0x360, kCountrySize = 0x6F, kCountryName = 0x16, kCountryShape = 0x4F, kCountryDefence = 0x50;
constexpr u32 kPlayersAt = 0x80683F60;
constexpr u32 kRecord = 0x4C, kTeamSize = 33 * kRecord;
constexpr u32 kPressed = 0x8047D298;  // a player's buttons pressed, 0x14 apart; +8, +0xA the lever's
constexpr u16 kLeft = 0x1, kRight = 0x2, kDown = 0x4, kUp = 0x8;
constexpr u16 kPass = 0x200 | 0x100, kShot = 0x400;
constexpr int kTabs = 8, kGridRows = 12;

constexpr const char* kYellow = "/bcffe028/";
constexpr const char* kWhite = "/bcffffff/";
constexpr const char* kGrey = "/bc909090/";
constexpr const char* kGreenText = "/bc50e650/";
constexpr const char* kRedText = "/bcff5a46/";

// The confederations (country +0x35) by their continents (v1.5 round 17:
// UEFA, CAF, AFC, CONCACAF, CONMEBOL, OFC).
const char* const kConfNames[6] = {"EUROPE", "AFRICA", "ASIA", "NORTH AMERICA", "SOUTH AMERICA", "OCEANIA"};

// A POOL row's value: 0 ANY, 1-6 a confederation (+0x35 + 1), kNation + a team.
constexpr int kNation = 100;

enum Row { kModeRow, kFormationRow, kPool1, kPool2, kPool3, kPool4, kAbilityRow, kBuildRow, kReadyRow, kRows };

struct Column {
  int formation = 12;
  std::array<int, 4> pool{};
  int ability = 0, build = 0;
  int row = 0;
  bool ready = false;
  bool random = false;  // FILTER RANDOM: every row drawn at random as the squads are (a surprise)
  bool grid = false;
  int grid_column = 0, grid_row = 0;
};

enum class Phase { off, filter, done };

bool g_on = false;
Phase g_phase = Phase::off;
std::array<Column, 2> g_column;
std::array<int, 2> g_team{};     // each side's carrier
std::array<bool, 2> g_person{};  // a person plays the side
std::array<Drawn, 2> g_drawn;
std::array<std::vector<int>, 2> g_owned;  // each host player's columns, in turn

// Our texts: a slot of 0x40 bytes each, filled anew each layout.
constexpr u32 kTextSlot = 0x40;
u32 g_next_text = 0;
u32 text(u8* base, const std::string& s) {
  if (g_next_text + kTextSlot > vs4_menus::kRandomMemory) g_next_text = 0;
  const u32 at = vs4_menus::kRandomText + g_next_text;
  g_next_text += kTextSlot;
  std::memset(base + at, 0, kTextSlot);
  std::memcpy(base + at, s.data(), std::min<std::size_t>(s.size(), kTextSlot - 1));
  return at;
}

std::string country_name(const u8* base, int team) {
  const u32 countries = ppc::load_be<u32>(base + kCountries);
  if (!countries || team < 0 || team >= 128) return "?";
  const char* n = reinterpret_cast<const char*>(base + countries + static_cast<u32>(team) * kCountrySize + kCountryName);
  return std::string(n, strnlen(n, 22));
}

// A record's name ("\ddd" an escaped character), as the line-up shows it.
std::string player_name(const u8* record) {
  std::string name;
  for (u32 i = 0; i < 0x14 && record[i];) {
    const u8* c = record + i;
    if (c[0] == '\\' && i + 3 < 0x14 && c[1] && c[2] && c[3]) {
      name += static_cast<char>(((c[1] - '0') << 6) + ((c[2] - '0') << 3) + (c[3] - '0'));
      i += 4;
    } else {
      name += static_cast<char>(c[0]);
      ++i;
    }
  }
  return name;
}

// The POOL rows' values in the lever's order: ANY, the confederations, then
// every country as the grid has them.
std::vector<int> pool_values() {
  std::vector<int> v{0, 1, 2, 3, 4, 5, 6};
  for (int c = 0; c < kTabs; ++c)
    for (int r = 0; r < std::min(kGridRows, vs4_teams::tab_size(c)); ++r)
      if (const int t = vs4_teams::tab_team(c, r); t >= 0 && std::find(v.begin(), v.end(), kNation + t) == v.end()) v.push_back(kNation + t);
  return v;
}

std::string pool_text(const u8* base, int v) {
  if (v <= 0) return "ANY";
  if (v <= 6) return kConfNames[v - 1];
  return country_name(base, v - kNation);
}

int wrap(int v, int n) { return ((v % n) + n) % n; }

// The column a host player sets now (-1 none).
int current_column(int player) {
  for (int c : g_owned[static_cast<std::size_t>(player)])
    if (!g_column[static_cast<std::size_t>(c)].ready) return c;
  return -1;
}

void start(u8* base) {
  const u32 league = ppc::load_be<u32>(base + kLeagueRecord);
  const u32 places = league ? ppc::load_be<u32>(base + league + kPlaces) : 0;
  const u32 countries = ppc::load_be<u32>(base + kCountries);
  for (u32 s = 0; s < 2; ++s) {
    g_team[s] = places ? static_cast<int>(ppc::load_be<u32>(base + places + s * kPlaceSize + kPlaceTeam)) : 0;
    g_person[s] = places && ppc::load_be<u32>(base + places + s * kPlaceSize + kPlaceCom) == 0;
    Column c;
    if (countries && g_team[s] >= 0 && g_team[s] < 128) {
      const u32 record = countries + static_cast<u32>(g_team[s]) * kCountrySize;
      const int shape = base[record + kCountryShape], defence = base[record + kCountryDefence];
      if (shape < kShapes && defence < kDefences) c.formation = shape + kShapes * defence;
    }
    g_column[s] = c;
  }
  g_owned[0].clear();
  g_owned[1].clear();
  if (g_person[0] && g_person[1]) {
    g_owned[0] = {0};
    g_owned[1] = {1};
  } else {
    const std::vector<int> order = g_person[1] ? std::vector<int>{1, 0} : std::vector<int>{0, 1};
    g_owned[0] = order;
    g_owned[1] = order;
  }
  g_phase = Phase::filter;
  std::fprintf(stderr, "[vs4] random selection: %s (%s) against %s (%s)\n", country_name(base, g_team[0]).c_str(),
               g_person[0] ? "person" : "COM", country_name(base, g_team[1]).c_str(), g_person[1] ? "person" : "COM");
}

void draw_squads(u8* base) {
  const vs4_random_selection::Pool pool = vs4_random_selection::read_pool(base);
  const std::uint64_t seed = std::random_device{}() ^ static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
  Rng rng(seed);
  // FILTER RANDOM: its rows now, at random (shown with the squads).
  const std::vector<int> values = pool_values();
  for (Column& c : g_column) {
    if (!c.random) continue;
    c.formation = rng.below(kFormations);
    c.pool = {};
    const int kind = rng.below(3);  // the world, a confederation, one or two countries
    if (kind == 1) c.pool[0] = 1 + rng.below(6);
    if (kind == 2)
      for (int k = 0, n = 1 + rng.below(2); k < n && values.size() > 7; ++k)
        c.pool[static_cast<std::size_t>(k)] = values[7 + static_cast<std::size_t>(rng.below(static_cast<int>(values.size()) - 7))];
    c.ability = rng.below(static_cast<int>(Ability::Count));
    c.build = rng.below(static_cast<int>(Build::Count));
  }
  std::vector<std::uint32_t> taken;
  const int first = rng.below(2);
  for (int k : {first, 1 - first}) {
    const Column& c = g_column[static_cast<std::size_t>(k)];
    std::vector<int> nations, confs;
    for (int v : c.pool) {
      if (v >= kNation) nations.push_back(v - kNation);
      else if (v > 0) confs.push_back(v - 1);
    }
    std::vector<int> near;  // the chosen nations' confederations
    for (int t : nations)
      if (t >= 0 && t < static_cast<int>(pool.conf.size())) near.push_back(pool.conf[static_cast<std::size_t>(t)]);
    std::vector<Candidate> candidates = pool.players;
    const bool world = nations.empty() && confs.empty();
    for (Candidate& p : candidates) {
      const int conf = p.team < pool.conf.size() ? pool.conf[p.team] : -1;
      auto has = [](const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); };
      p.level = world || has(nations, p.team) || has(confs, conf) ? 0 : has(near, conf) ? 1 : 2;
    }
    Spec spec;
    spec.formation = formation_lines(c.formation);
    spec.ability = static_cast<Ability>(c.ability);
    spec.build = static_cast<Build>(c.build);
    g_drawn[static_cast<std::size_t>(k)] = draw(candidates, spec, rng, taken);
    std::fprintf(stderr, "[vs4] random selection: side %d drew %zu players%s\n", k, g_drawn[static_cast<std::size_t>(k)].squad.size(),
                 g_drawn[static_cast<std::size_t>(k)].widened ? " (pool widened)" : "");
  }
}

void give_squads(u8* base) {
  for (int s = 0; s < 2; ++s)
    vs4_random_selection::give(base, s, g_team[static_cast<std::size_t>(s)], g_drawn[static_cast<std::size_t>(s)].squad,
                               g_column[static_cast<std::size_t>(s)].formation);
  g_phase = Phase::done;
}

// One host player's buttons on the filter.
void filter_input(u8* base, int player, u16 buttons, u16 lever) {
  const int ci = current_column(player);
  if (ci < 0) {
    // Their columns all ready: a shot takes the last back.
    if (buttons & kShot) {
      const auto& owned = g_owned[static_cast<std::size_t>(player)];
      for (auto it = owned.rbegin(); it != owned.rend(); ++it)
        if (g_column[static_cast<std::size_t>(*it)].ready) {
          g_column[static_cast<std::size_t>(*it)].ready = false;
          break;
        }
    }
    return;
  }
  Column& c = g_column[static_cast<std::size_t>(ci)];
  if (c.grid) {
    const int size = std::max(1, std::min(kGridRows, vs4_teams::tab_size(c.grid_column)));
    if (lever & (kLeft | kRight)) {
      c.grid_column = wrap(c.grid_column + ((lever & kRight) ? 1 : -1), kTabs);
      c.grid_row = std::min(c.grid_row, std::max(0, std::min(kGridRows, vs4_teams::tab_size(c.grid_column)) - 1));
    } else if (lever & (kUp | kDown)) {
      c.grid_row = wrap(c.grid_row + ((lever & kDown) ? 1 : -1), size);
    }
    if (buttons & kPass) {
      const int t = vs4_teams::tab_team(c.grid_column, c.grid_row);
      if (t >= 0) c.pool[static_cast<std::size_t>(c.row - kPool1)] = kNation + t;
      c.grid = false;
    } else if (buttons & kShot) {
      c.grid = false;
    }
    return;
  }
  if (lever & (kUp | kDown)) {
    // FILTER RANDOM: only its own row and READY.
    if (c.random) c.row = c.row == kModeRow ? kReadyRow : kModeRow;
    else c.row = wrap(c.row + ((lever & kDown) ? 1 : -1), kRows);
  }
  if (lever & (kLeft | kRight)) {
    const int step = (lever & kRight) ? 1 : -1;
    switch (c.row) {
      case kModeRow: c.random = !c.random; break;
      case kFormationRow:
        c.formation = wrap(c.formation + step, kFormations);
        break;
      case kAbilityRow: c.ability = wrap(c.ability + step, static_cast<int>(Ability::Count)); break;
      case kBuildRow: c.build = wrap(c.build + step, static_cast<int>(Build::Count)); break;
      case kReadyRow: break;
      default: {
        const std::vector<int> values = pool_values();
        int& v = c.pool[static_cast<std::size_t>(c.row - kPool1)];
        const auto it = std::find(values.begin(), values.end(), v);
        const int i = it == values.end() ? 0 : static_cast<int>(it - values.begin());
        v = values[static_cast<std::size_t>(wrap(i + step, static_cast<int>(values.size())))];
      }
    }
  }
  if (buttons & kPass) {
    if (c.row == kReadyRow) {
      c.ready = true;
    } else if (c.row >= kPool1 && c.row <= kPool4) {
      c.grid = true;
      const int v = c.pool[static_cast<std::size_t>(c.row - kPool1)];
      c.grid_column = 0, c.grid_row = 0;
      if (v >= kNation)
        for (int col = 0; col < kTabs; ++col)
          for (int r = 0; r < kGridRows; ++r)
            if (vs4_teams::tab_team(col, r) == v - kNation) c.grid_column = col, c.grid_row = r;
    } else {
      c.row = c.random ? static_cast<int>(kReadyRow) : std::min(c.row + 1, static_cast<int>(kReadyRow));
    }
  } else if (buttons & kShot) {
    if (c.row >= kPool1 && c.row <= kPool4) c.pool[static_cast<std::size_t>(c.row - kPool1)] = 0;  // back to ANY
  }
}

}  // namespace

void choose(bool on) {
  g_on = on;
  g_phase = Phase::off;
}

bool on() { return g_on; }

bool frame(u8* base) {
  if (!g_on || g_phase == Phase::done) return g_on && g_phase == Phase::done;
  if (ppc::load_be<u32>(base + kScreen) != kTableScreen) return false;
  if (g_phase == Phase::off) start(base);
  // The table's timer waits while the screens are up (whatever the time
  // limits: choosing takes its time).
  if (const auto t = static_cast<gekko::s32>(ppc::load_be<u32>(base + kScreenTimer)); t > 0 && t < 0x7FFF0000)
    ppc::store_be<u32>(base + kScreenTimer, static_cast<u32>(t + 1));
  if (const u32 league = ppc::load_be<u32>(base + kLeagueRecord))
    ppc::store_be<u32>(base + league + kTableShown, ppc::load_be<u32>(base + kFrameCount));
  for (int p = 0; p < 2; ++p) {
    const u32 at = kPressed + 0x14u * static_cast<u32>(p);
    const u16 buttons = ppc::load_be<u16>(base + at);
    const u16 lever = ppc::load_be<u16>(base + at + 8) | ppc::load_be<u16>(base + at + 0xA);
    // The table takes none of them.
    ppc::store_be<u16>(base + at, 0);
    ppc::store_be<u16>(base + at + 8, 0);
    ppc::store_be<u16>(base + at + 0xA, 0);
    if (g_phase == Phase::filter) filter_input(base, p, buttons, lever);
  }
  // Both ready: the squads drawn and given at once, on to the match (no
  // screen of them: the superstar would be seen before his show).
  if (g_phase == Phase::filter && g_column[0].ready && g_column[1].ready) {
    draw_squads(base);
    give_squads(base);
  }
  return g_phase == Phase::done;
}

void leave(u8* base) {
  // Only once its screens have begun (the main menu's frames as it is
  // chosen leave it on).
  if (g_phase == Phase::off) return;
  vs4_random_selection::clear(base);
  g_phase = Phase::off;
  g_on = false;
  std::fprintf(stderr, "[vs4] random selection: over, the kits' teams as before\n");
}

const char* heading() { return vs4_scenario::on() ? vs4_scenario::heading() : "RANDOM SELECTION"; }

bool layout(u8* base, std::vector<Cell>* cells, std::vector<Box>* boxes, std::vector<Flag>* flags) {
  // SCENARIO's screens are drawn the same way (scenario.h).
  if (vs4_scenario::on()) return vs4_scenario::layout(base, cells, boxes, flags);
  if (!g_on || g_phase != Phase::filter) return false;
  if (ppc::load_be<u32>(base + kScreen) != kTableScreen) return false;
  if (cells) cells->clear();
  if (boxes) boxes->clear();
  if (flags) flags->clear();
  g_next_text = 0;
  auto cell = [&](int x, int y, int w, int h, const std::string& s, bool lit = false, bool frame = false) {
    if (cells) cells->push_back({x, y, w, h, text(base, s), lit, frame});
  };
  auto box = [&](float x0, float y0, float x1, float y1, Tint t) {
    if (boxes) boxes->push_back({x0, y0, x1, y1, t});
  };
  auto flag = [&](float x0, float y0, float x1, float y1, int team) {
    if (flags && team >= 0) flags->push_back({x0, y0, x1, y1, team});
  };
  constexpr int kX[2] = {24, 328}, kW = 288;
  auto who = [&](int s) {
    if (!g_person[static_cast<std::size_t>(s)]) return std::string("COM");
    if (g_person[0] && g_person[1]) return std::string(s == 0 ? "P1" : "P2");
    return std::string("P1");
  };
  auto side_tint = [&](int s) { return !g_person[static_cast<std::size_t>(s)] ? kShade : (g_person[0] && g_person[1] && s == 1) ? kP2 : kP1; };

  if (g_phase == Phase::filter) {
    for (int s = 0; s < 2; ++s) {
      const Column& c = g_column[static_cast<std::size_t>(s)];
      const int x = kX[s];
      box(static_cast<float>(x - 10), 70, static_cast<float>(x + kW + 10), 404, kPanel);
      // The side: its carrier's flag, name, who sets it.
      box(static_cast<float>(x), 76, static_cast<float>(x + kW), 104, side_tint(s));
      flag(static_cast<float>(x + 4), 80, static_cast<float>(x + 38), 100, g_team[static_cast<std::size_t>(s)]);
      cell(x + 40, 76, kW - 40, 28, std::string(kYellow) + country_name(base, g_team[static_cast<std::size_t>(s)]) + kWhite + "  " + who(s));
      bool active = false;
      for (int p = 0; p < 2; ++p) active = active || current_column(p) == s;
      if (c.grid) {
        // The country grid: the team select's tabs as columns, flags.
        const int pick_row = c.row - kPool1 + 1;
        cell(x, 108, kW, 24, std::string(kYellow) + "POOL " + std::to_string(pick_row) + ": choose a country");
        for (int col = 0; col < kTabs; ++col)
          for (int r = 0; r < std::min(kGridRows, vs4_teams::tab_size(col)); ++r) {
            const int t = vs4_teams::tab_team(col, r);
            const float fx = static_cast<float>(x + col * 36), fy = static_cast<float>(136 + r * 20);
            if (col == c.grid_column && r == c.grid_row) box(fx, fy, fx + 36, fy + 20, kGold);
            flag(fx + 4, fy + 3, fx + 32, fy + 17, t);
          }
        const int t = vs4_teams::tab_team(c.grid_column, c.grid_row);
        cell(x, 376, kW, 24, std::string(kYellow) + (t >= 0 ? country_name(base, t) : std::string("-")));
        continue;
      }
      static const char* const kLabels[kRows] = {"FILTER", "FORMATION", "POOL 1", "POOL 2", "POOL 3", "POOL 4", "ATTRIBUTE", "BUILD", ""};
      for (int r = 0; r < kRows; ++r) {
        const int y = 110 + r * 31;
        const bool cursor = active && c.row == r && !c.ready;
        const std::string colour = c.ready ? kGrey : kWhite;
        if (r == kReadyRow) {
          if (c.ready) box(static_cast<float>(x), static_cast<float>(y), static_cast<float>(x + kW), static_cast<float>(y + 28), kGreen);
          cell(x + 44, y, kW - 88, 28, (c.ready ? std::string(kWhite) : colour) + (c.ready ? "READY!" : "READY"), cursor, true);
          continue;
        }
        if (r % 2 == 1) box(static_cast<float>(x), static_cast<float>(y), static_cast<float>(x + kW), static_cast<float>(y + 28), kShade);
        cell(x, y, 96, 28, std::string(kYellow) + kLabels[r]);
        std::string v;
        int team = -1;
        switch (r) {
          case kModeRow: v = c.random ? "RANDOM" : "SET"; break;
          case kFormationRow:
            v = formation_name(c.formation);
            break;
          case kAbilityRow: v = ability_name(static_cast<Ability>(c.ability)); break;
          case kBuildRow: v = build_name(static_cast<Build>(c.build)); break;
          default: {
            const int pv = c.pool[static_cast<std::size_t>(r - kPool1)];
            v = pool_text(base, pv);
            if (pv >= kNation) team = pv - kNation;
          }
        }
        if (c.random && r != kModeRow) v = std::string(kGrey) + "?", team = -1;  // a surprise
        const std::string arrows = cursor ? std::string(kYellow) : colour;
        // A country's flag left of its value (the cursor's box would hide it).
        const int vx = team >= 0 ? x + 128 : x + 96;
        cell(vx, y, x + kW - vx, 28, arrows + "< " + colour + v + arrows + " >", cursor, false);
        if (team >= 0) flag(static_cast<float>(x + 98), static_cast<float>(y + 5), static_cast<float>(x + 126), static_cast<float>(y + 23), team);
      }
    }
    box(40, 420, 600, 462, kPanel);
    cell(40, 420, 560, 20, "Lever up/down: row   left/right: change");
    cell(40, 441, 560, 20, "Pass: choose / country grid / ready   Shot: back");
    return true;
  }

  return false;
}

}  // namespace vs4_random_menu
