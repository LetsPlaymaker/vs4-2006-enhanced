// SPDX-License-Identifier: GPL-3.0-or-later
#include "random_selection.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "ppc/memory.h"
#include "teams.h"

namespace vs4_random_selection {

namespace {

using gekko::u32;
using gekko::u8;
using namespace vs4_random_squads;

constexpr u32 kR13 = 0x80684B40;
constexpr u32 kPlayersAt = 0x80683F60;          // the game's pointer to its players' table
constexpr u32 kCountriesAt = kR13 - 0x360;      // and to its countries
constexpr u32 kMatchSquadsAt = kR13 - 0x5B8C;   // +8: the match's two squads
constexpr u32 kSideFormationsAt = kR13 - 0x568;  // a side's formations
constexpr u32 kRecord = 0x4C, kTeamSize = 33 * kRecord, kCountrySize = 0x6F, kConf = 0x35;
constexpr int kPlaces = 29;  // 0-28 players, then fillers and the coach
constexpr int kMaxTeams = 128, kReferee = 64;  // teams.cpp's

std::mutex g_mutex;
std::array<std::vector<u8>, 2> g_side;  // a side's 0x9CC bytes, empty: none

bool dummy(const u8* r) { return std::strncmp(reinterpret_cast<const char*>(r), "Dummy", 5) == 0; }
bool filler(const u8* r) { return std::strncmp(reinterpret_cast<const char*>(r), "POU", 3) == 0; }
u32 word(const u8* r) { return static_cast<u32>(r[0x14]) << 24 | r[0x15] << 16 | r[0x16] << 8 | r[0x17]; }
void set_word(u8* r, u32 w) {
  r[0x14] = static_cast<u8>(w >> 24), r[0x15] = static_cast<u8>(w >> 16), r[0x16] = static_cast<u8>(w >> 8), r[0x17] = static_cast<u8>(w);
}
int number_of(const u8* r) { return static_cast<int>((word(r) >> 20) & 31) + 1; }

}  // namespace

int overall_at(const u8* r, int position) {
  std::array<std::uint8_t, 16> ability{};
  std::array<std::uint8_t, 3> keeper{};
  for (int k = 0; k < 16; ++k) ability[static_cast<std::size_t>(k)] = static_cast<std::uint8_t>((r[0x23 + k / 2] >> (k % 2 ? 0 : 4)) & 15);
  for (int k = 0; k < 3; ++k) keeper[static_cast<std::size_t>(k)] = static_cast<std::uint8_t>((r[0x2B + k / 2] >> (k % 2 ? 0 : 4)) & 15);
  return position_overall(ability, keeper, static_cast<std::uint8_t>(std::clamp(position, 0, 3)));
}

int overall(const u8* r) { return overall_at(r, r[0x17] & 3); }

Pool read_pool(const u8* base) {
  Pool pool;
  pool.conf.assign(kMaxTeams, -1);
  const u32 players = ppc::load_be<u32>(base + kPlayersAt), countries = ppc::load_be<u32>(base + kCountriesAt);
  if (!players || !countries) return pool;
  for (int t = 0; t < kMaxTeams; ++t) {
    if (t == kReferee || (t > kReferee && !vs4_teams::is_new(t))) continue;
    pool.conf[static_cast<std::size_t>(t)] = base[countries + static_cast<u32>(t) * kCountrySize + kConf];
    for (int p = 0; p < kPlaces; ++p) {
      const u8* r = base + players + static_cast<u32>(t) * kTeamSize + static_cast<u32>(p) * kRecord;
      if (!r[0] || dummy(r) || filler(r)) continue;
      Candidate c;
      c.team = static_cast<std::uint16_t>(t);
      c.place = static_cast<std::uint8_t>(p);
      c.position = r[0x17] & 3;
      c.overall = static_cast<std::uint8_t>(overall(r));
      c.height = static_cast<std::uint8_t>(((r[0x20] << 8 | r[0x21]) >> 5) & 31);
      c.build = static_cast<std::uint8_t>((r[0x20] >> 2) & 7);
      for (int k = 0; k < 16; ++k) c.ability[static_cast<std::size_t>(k)] = static_cast<std::uint8_t>((r[0x23 + k / 2] >> (k % 2 ? 0 : 4)) & 15);
      pool.players.push_back(c);
    }
  }
  return pool;
}

std::array<int, kSquad> places(const std::vector<Candidate>& squad, Lines formation) {
  std::array<int, kSquad> at;
  at.fill(-1);
  std::vector<int> left(squad.size());
  for (std::size_t i = 0; i < squad.size(); ++i) left[i] = static_cast<int>(i);
  // Best first, the same order every time.
  std::stable_sort(left.begin(), left.end(), [&](int a, int b) { return squad[static_cast<std::size_t>(a)].overall > squad[static_cast<std::size_t>(b)].overall; });
  int next = 0;
  auto take = [&](auto&& wanted) {
    for (auto it = left.begin(); it != left.end(); ++it)
      if (wanted(squad[static_cast<std::size_t>(*it)])) {
        at[static_cast<std::size_t>(next++)] = *it;
        left.erase(it);
        return true;
      }
    return false;
  };
  auto keeper = [](const Candidate& c) { return c.position == kGK; };
  auto field = [](const Candidate& c) { return c.position != kGK; };
  auto line = [](std::uint8_t pos) { return [pos](const Candidate& c) { return c.position == pos; }; };
  if (!take(keeper)) take(field);
  const int counts[3] = {formation.df, formation.mf, formation.fw};
  for (int l = 0; l < 3; ++l)
    for (int k = 0; k < counts[l]; ++k)
      if (!take(line(static_cast<std::uint8_t>(l + 1)))) take(field);
  while (next < 11 && take(field)) {}
  if (!take(keeper)) take(field);       // 11
  for (int k = 0; k < 4; ++k) take(field);  // 12-15
  if (!take(keeper)) take(field);       // 16
  while (!left.empty() && next < kSquad) take([](const Candidate&) { return true; });
  return at;
}

namespace {

// A formation's places, as patches.cpp's formation_place (fn_80083448, its
// tables at 80247CE8): the code at row x (0 the front to 6 the back), column
// c (1 to 5), -2 none.
constexpr u32 kFormationTables = 0x80247CE8;
int formation_place(const u8* base, u32 shape, u32 defence, int x, int c) {
  if (c < 1 || c > 5 || x < 0 || x > 6) return -2;
  auto at = [&](u32 a) { return ppc::load_be<u32>(base + a); };
  const u32 numbers = at(kFormationTables + 0x1F8 + 4 * shape);
  const u32 front = static_cast<u32>(static_cast<gekko::s8>(base[numbers])), middle = static_cast<u32>(static_cast<gekko::s8>(base[numbers + 1])),
            back = static_cast<u32>(static_cast<gekko::s8>(base[numbers + 2]));
  const u32 cu = static_cast<u32>(c);
  if (x == 0) return static_cast<gekko::s8>(base[at(kFormationTables + 0x24C + 4 * back) + cu]);
  if (x <= 3) return static_cast<gekko::s8>(base[at(kFormationTables + 0x3C4 + 4 * middle) + 7u * static_cast<u32>(x - 1) + cu]);
  return static_cast<gekko::s8>(base[at(kFormationTables + 0x4D8 + 4 * (defence + 3 * front)) + 7u * static_cast<u32>(x - 4) + cu]);
}
// A code's column (1-5) in the first formation that has it; 3 if none.
int code_column(const u8* base, int code) {
  for (int f = 0; f < kFormations; ++f)
    for (int x = 0; x < 7; ++x)
      for (int c = 1; c <= 5; ++c)
        if (formation_place(base, static_cast<u32>(f % kShapes), static_cast<u32>(f / kShapes), x, c) == code) return c;
  return 3;
}

constexpr u32 kBenchCode = 41, kOutCode = 42;  // +0x14 bits 14-19 (the squad's +0x10: 0x29, 0x2A)
constexpr u32 kSixteen = 1u << 25;              // +0x14: one of the match's sixteen
u32 with(u32 w, int shift, int bits, u32 value) {
  const u32 mask = ((1u << bits) - 1) << shift;
  return (w & ~mask) | ((value << shift) & mask);
}

std::array<u32, 2> g_country_kept{};     // a carrier's country record whose formation we set (0 none)
std::array<std::array<u8, 2>, 2> g_country_bytes{};
std::array<std::array<u8, 2>, 2> g_side_formation{};  // shape, defence

}  // namespace

void give(u8* base, int side, int carrier, const std::vector<Candidate>& squad, int formation) {
  if (side < 0 || side > 1 || formation < 0 || formation >= kFormations) return;
  const u32 players = ppc::load_be<u32>(base + kPlayersAt), countries = ppc::load_be<u32>(base + kCountriesAt);
  if (!players || !countries || carrier < 0 || carrier >= kMaxTeams) return;
  const Lines lines = formation_lines(formation);
  const u32 shape = static_cast<u32>(formation % kShapes), defence = static_cast<u32>(formation / kShapes);
  std::vector<u8> block(base + players + static_cast<u32>(carrier) * kTeamSize, base + players + static_cast<u32>(carrier + 1) * kTeamSize);
  const auto at = places(squad, lines);
  auto source = [&](int p) -> const u8* {
    const Candidate& c = squad[static_cast<std::size_t>(at[static_cast<std::size_t>(p)])];
    return base + players + static_cast<u32>(c.team) * kTeamSize + static_cast<u32>(c.place) * kRecord;
  };
  // Numbers: each his own (his team's) if free, the stronger first when
  // two have the same (his overall, then place order); then the lowest
  // free, in place order (keepers 1, 12, 23 first). A field player never
  // wears 1 (v1.5 round 18: a forward whose own was taken had the lowest
  // free, 1, when no keeper had it), not even his own.
  std::array<bool, 33> used{};
  std::array<int, kSquad> number{};
  auto keeper = [&](int p) { return squad[static_cast<std::size_t>(at[static_cast<std::size_t>(p)])].position == kGK; };
  std::array<int, kSquad> claims{};
  for (int p = 0; p < kSquad; ++p) claims[static_cast<std::size_t>(p)] = p;
  std::stable_sort(claims.begin(), claims.end(), [&](int a, int b) {
    auto strength = [&](int p) { return at[static_cast<std::size_t>(p)] < 0 ? -1 : squad[static_cast<std::size_t>(at[static_cast<std::size_t>(p)])].overall; };
    return strength(a) > strength(b);
  });
  for (const int p : claims) {
    if (at[static_cast<std::size_t>(p)] < 0) continue;
    const int n = number_of(source(p));
    if (n == 1 && !keeper(p)) continue;
    if (n >= 1 && n <= 32 && !used[static_cast<std::size_t>(n)]) used[static_cast<std::size_t>(n)] = true, number[static_cast<std::size_t>(p)] = n;
  }
  for (int p = 0; p < kSquad; ++p) {
    if (at[static_cast<std::size_t>(p)] < 0 || number[static_cast<std::size_t>(p)]) continue;
    int n = 0;
    for (int k : {1, 12, 23})
      if (keeper(p) && !n && !used[static_cast<std::size_t>(k)]) n = k;
    for (int k = keeper(p) ? 1 : 2; k <= 32 && !n; ++k)
      if (!used[static_cast<std::size_t>(k)]) n = k;
    used[static_cast<std::size_t>(n)] = true;
    number[static_cast<std::size_t>(p)] = n;
  }
  // The starters' codes: the formation's ten places from the back (rows 6
  // to 0), the defence's for places 1.., then the midfield's, the attack's
  // (as places() put them); in a line from the left, its players by the
  // column of their own code (+0x14 bits 8-13: Cafu's on the right, Roberto
  // Carlos's on the left).
  std::vector<std::pair<int, int>> spots;  // (row, column) -> code, back first
  std::vector<int> codes;
  for (int x = 6; x >= 0; --x)
    for (int c = 1; c <= 5; ++c)
      if (const int code = formation_place(base, shape, defence, x, c); code > 0) codes.push_back(code), spots.emplace_back(x, c);
  std::array<int, 11> starter_code{};
  if (codes.size() == 10) {
    const int counts[3] = {lines.df, lines.mf, lines.fw};
    int first = 1, from = 0;
    for (int l = 0; l < 3; ++l) {
      std::vector<int> ps;  // places first..first+count
      for (int k = 0; k < counts[l]; ++k) ps.push_back(first + k);
      std::vector<int> cs(codes.begin() + from, codes.begin() + from + counts[l]);  // left to right within rows
      std::vector<std::pair<int, int>> sp(spots.begin() + from, spots.begin() + from + counts[l]);
      // The line's places ordered by column (then row), its players by their own code's column.
      std::vector<int> order(cs.size());
      for (std::size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
      std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return sp[static_cast<std::size_t>(a)].second < sp[static_cast<std::size_t>(b)].second; });
      std::vector<int> by_column = ps;
      std::stable_sort(by_column.begin(), by_column.end(), [&](int a, int b) {
        auto col = [&](int p) { return at[static_cast<std::size_t>(p)] < 0 ? 3 : code_column(base, static_cast<int>((word(source(p)) >> 8) & 0x3F)); };
        return col(a) < col(b);
      });
      for (std::size_t i = 0; i < by_column.size(); ++i) starter_code[static_cast<std::size_t>(by_column[i])] = cs[static_cast<std::size_t>(order[i])];
      first += counts[l], from += counts[l];
    }
  }
  for (int p = 0; p < kPlaces; ++p) {
    u8* to = block.data() + static_cast<u32>(p) * kRecord;
    if (p < kSquad && at[static_cast<std::size_t>(p)] >= 0) {
      std::memcpy(to, source(p), kRecord);
      u32 w = word(to);
      w = with(w, 26, 6, static_cast<u32>(p));
      w = with(w, 20, 5, static_cast<u32>(number[static_cast<std::size_t>(p)] - 1));
      w = with(w, 14, 6, p == 0 ? 0u : p <= 10 ? static_cast<u32>(starter_code[static_cast<std::size_t>(p)]) : p <= 15 ? kBenchCode : kOutCode);
      w = p < 16 ? (w | kSixteen) : (w & ~kSixteen);
      set_word(to, w);
    } else {
      // Not in the squad: a "Dummy" as the game's own empty places (Japan's).
      std::memset(to, 0, 0x14);
      std::memcpy(to, "Dummy", 5);
      u32 w = with(word(to), 26, 6, static_cast<u32>(p));
      w = with(w, 14, 6, kOutCode) & ~kSixteen;
      set_word(to, w);
    }
  }
  std::lock_guard lock(g_mutex);
  g_side[static_cast<std::size_t>(side)] = std::move(block);
  g_side_formation[static_cast<std::size_t>(side)] = {static_cast<u8>(shape), static_cast<u8>(defence)};
  // The carrier's country record plays the formation (the match and the
  // line-up read it there); put back by clear().
  const u32 record = countries + static_cast<u32>(carrier) * kCountrySize;
  for (std::size_t k = 0; k < 2; ++k)
    if (!g_country_kept[k] || g_country_kept[k] == record) {
      if (!g_country_kept[k]) g_country_bytes[k] = {base[record + 0x4F], base[record + 0x50]}, g_country_kept[k] = record;
      break;
    }
  base[record + 0x4F] = static_cast<u8>(shape);
  base[record + 0x50] = static_cast<u8>(defence);
}

void clear(u8* base) {
  std::lock_guard lock(g_mutex);
  for (auto& s : g_side) s.clear();
  for (std::size_t k = 0; k < 2; ++k)
    if (g_country_kept[k]) base[g_country_kept[k] + 0x4F] = g_country_bytes[k][0], base[g_country_kept[k] + 0x50] = g_country_bytes[k][1], g_country_kept[k] = 0;
}

void side_formations(u8* base) {
  std::lock_guard lock(g_mutex);
  for (u32 side = 0; side < 2; ++side) {
    if (g_side[side].size() != kTeamSize) continue;
    if (const u32 f = ppc::load_be<u32>(base + kSideFormationsAt + 4u * side)) {
      base[f] = g_side_formation[side][0];
      base[f + 4] = g_side_formation[side][1];
    }
  }
}

bool side_formation(int side, u8* shape, u8* defence) {
  if (side < 0 || side > 1) return false;
  std::lock_guard lock(g_mutex);
  if (g_side[static_cast<std::size_t>(side)].size() != kTeamSize) return false;
  *shape = g_side_formation[static_cast<std::size_t>(side)][0];
  *defence = g_side_formation[static_cast<std::size_t>(side)][1];
  return true;
}

void set_side_formation(int side, u8 shape, u8 defence) {
  if (side < 0 || side > 1) return;
  std::lock_guard lock(g_mutex);
  if (g_side[static_cast<std::size_t>(side)].size() != kTeamSize) return;
  g_side_formation[static_cast<std::size_t>(side)] = {shape, defence};
}

bool active(int side) {
  std::lock_guard lock(g_mutex);
  return side >= 0 && side < 2 && !g_side[static_cast<std::size_t>(side)].empty();
}

void after_copy(u8* base, int side) {
  if (side < 0 || side > 1) return;
  const u32 squads = ppc::load_be<u32>(base + kMatchSquadsAt);
  if (!squads) return;
  std::lock_guard lock(g_mutex);
  const auto& s = g_side[static_cast<std::size_t>(side)];
  if (s.size() != kTeamSize) return;
  std::memcpy(base + squads + 8 + static_cast<u32>(side) * kTeamSize, s.data(), kTeamSize);
  // The side's first formation (r13-0x568, a side's: +0 the shape, +4 its
  // defence), as fn_800523D8 set it from the carrier's record.
  if (const u32 f = ppc::load_be<u32>(base + kSideFormationsAt + 4u * static_cast<u32>(side))) {
    base[f] = g_side_formation[static_cast<std::size_t>(side)][0];
    base[f + 4] = g_side_formation[static_cast<std::size_t>(side)][1];
  }
}


}  // namespace vs4_random_selection
