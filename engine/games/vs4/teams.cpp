// SPDX-License-Identifier: GPL-3.0-or-later

#include "teams.h"

#include <algorithm>
#include <array>
#include <string>
#include <cstdio>
#include <cstring>
#include <vector>

#include "ppc/memory.h"
#include "disc/disc.h"
#include "new_teams.h"
#include "league.h"
#include "panels.h"
#include "rev_a.h"
#include "shirts.h"
#include "stadium.h"
#include "voices.h"

namespace vs4_teams {

namespace {

using gekko::u32;
using gekko::u8;

constexpr u32 kR13 = 0x80684B40;
constexpr u32 kCountries = kR13 - 0x360;  // the game's pointer to its countries
constexpr u32 kPlayers = 0x80683F60;      // and to its players

constexpr int kGameTeams = 65;   // 0-63 and the referee (64)
constexpr int kReferee = 64;
constexpr int kFirstNew = 72;    // 65-71: the game's "random team of ..." numbers
constexpr int kMaxTeams = 128;

constexpr u32 kCountrySize = 0x6F;
constexpr u32 kPlayerSize = 0x4C;
constexpr u32 kTeamPlayers = 33;
constexpr u32 kTeamSize = kTeamPlayers * kPlayerSize;  // 0x9CC

// The spare memory (guest addresses; physical after the shirts' 8 MiB).
constexpr u32 kSpare = ppc::MEM1_CACHED | (0x01800000 + vs4_shirts::kSpareMemory);
constexpr u32 kNumberLists = kSpare;                 // 2 x 256 entries of 16 bytes
constexpr u32 kSelectData = kSpare + 0x10000;         // recomp.toml: 0x18 a team
constexpr u32 kSelectFloats = kSpare + 0x11000;       // recomp.toml: a float a team
constexpr u32 kCallsA = kSpare + 0x12000;             // recomp.toml: 8028EF70's
constexpr u32 kCallsB = kSpare + 0x12200;             // recomp.toml: 8028F074's
constexpr u32 kKitParts = kSpare + 0x14000;           // 14 lists of 128 pointers
constexpr u32 kCountryTable = kSpare + 0x18000;       // 128 x 0x6F
constexpr u32 kPlayerTable = kSpare + 0x20000;        // 128 x 0x9CC
constexpr u32 kResources = kSpare + 0x70000;          // recomp.toml: 528 x 12
constexpr u32 kResourceTexts = kSpare + 0x72000;      // file names of our own
static_assert(kPlayerTable + kMaxTeams * kTeamSize <= kResources);

// The pictures and layouts the game loads by number (fn_8011BE74,
// fn_8011DE6C, fn_8011E0AC): 263 entries of 12 bytes (+0 loaded, +4 the file's
// name, +8 its data). recomp.toml moves them here, every team's select panel
// at kPanel1 + team and kPanel2 + team (the game's: 0x6B + team, 0xAB + team).
constexpr u32 kGameResources = 0x8042D4CC;
constexpr int kGameResourceCount = 263;
constexpr int kGamePanel1 = 0x6B, kGamePanel2 = 0xAB;
constexpr int kPanel1 = 0x110, kPanel2 = 0x190;
constexpr int kResourceCount = kPanel2 + kMaxTeams;
static_assert(kResourceTexts >= kResources + kResourceCount * 12);

// The game's tables (in its program).
constexpr u32 kGameSelectData = 0x80609970;
constexpr u32 kGameSelectFloats = 0x80609F88;
constexpr u32 kGameCallsA = 0x8028EF70;
constexpr u32 kGameCallsB = 0x8028F074;
constexpr u32 kKitPartLists = 0x80292070;  // 9 parts x 2 kits: a list of 65 per team, or 0
constexpr u32 kSelectLists = 0x8060A08C;   // 8 tabs x 10 teams
constexpr u32 kSelectCounts = kR13 - 0x354;
constexpr int kTabs = 8, kTabRows = 10;

constexpr int kNewCount = static_cast<int>(sizeof(kNewTeams) / sizeof(kNewTeams[0]));
constexpr int kTeams = kFirstNew + kNewCount;  // numbers in use, the new ones included

bool g_ready = false;  // the tables are made (spare memory is there)

u32 load32(const u8* base, u32 addr) { return ppc::load_be<u32>(base + addr); }
void store32(u8* base, u32 addr, u32 v) { ppc::store_be<u32>(base + addr, v); }

// A team the game has no number for here (65-71) takes the referee's records.
int source_of(int team) {
  if (team < kGameTeams) return team;
  if (team < kFirstNew) return kReferee;
  return kNewTeams[team - kFirstNew].donor;
}

void put_text(u8* to, std::size_t size, const char* text) {
  std::memset(to, 0, size);
  std::memcpy(to, text, std::min(std::strlen(text), size - 1));
}

void make_countries(u8* base) {
  const u32 game = load32(base, kCountries);
  for (int t = 0; t < kMaxTeams; ++t) {
    const int from = t < kTeams ? source_of(t) : kReferee;
    std::memcpy(base + kCountryTable + t * kCountrySize, base + game + from * kCountrySize, kCountrySize);
  }
  for (int i = 0; i < kNewCount; ++i) {
    const NewTeam& n = kNewTeams[i];
    u8* r = base + kCountryTable + (kFirstNew + i) * kCountrySize;
    put_text(r, 0x16, n.name);
    put_text(r + 0x16, 0x17, n.japanese);
    char upper[4] = {};
    for (int k = 0; k < 3; ++k) upper[k] = static_cast<char>(n.code[k] - 'a' + 'A');
    put_text(r + 0x2D, 4, upper);
    put_text(r + 0x31, 4, n.code);
    r[0x35] = n.confederation;
    r[0x36] = n.tab;
    // The kits' colours (0x37-0x4E: per kit the colours of shirt, shorts and
    // socks, which the game compares to avoid a clash): new_teams.h.
    std::memcpy(r + 0x37, kKitColours[i].data(), kKitColours[i].size());
  }
  // The Japanese names (only the league shows them: league.h) in English, short.
  for (int t = 0; t < kTeams; ++t) {
    u8* r = base + kCountryTable + t * kCountrySize;
    char name[23];
    vs4_league::short_name(reinterpret_cast<const char*>(r), name);
    if (name[0]) std::memcpy(r + 0x16, name, 0x17);
  }
  // 65-71 and the unused ones are no one's: out of every tab.
  for (int t = kGameTeams; t < kMaxTeams; ++t)
    if (t < kFirstNew || t >= kTeams) base[kCountryTable + t * kCountrySize + 0x36] = 0xFF;
  store32(base, kCountries, kCountryTable);
}

void make_kit_parts(u8* base) {
  int n = 0;
  for (u32 slot = 0; slot < 18; ++slot) {
    const u32 list = load32(base, kKitPartLists + slot * 4);
    if (!list) continue;
    const u32 ours = kKitParts + static_cast<u32>(n++) * kMaxTeams * 4;
    for (int t = 0; t < kMaxTeams; ++t)
      store32(base, ours + t * 4, load32(base, list + (t < kTeams ? source_of(t) : kReferee) * 4));
    store32(base, kKitPartLists + slot * 4, ours);
  }
}

// The announcer's calls: a new team's from Virtua Striker 2002 if there is
// one (voices.h), else none.
void make_calls(u8* base) {
  for (int t = 0; t < kMaxTeams; ++t) {
    const bool game = t < kGameTeams, ours = t >= kFirstNew && t < kTeams;
    store32(base, kCallsA + t * 4, game ? load32(base, kGameCallsA + t * 4) : ours ? vs4_voices::call(t - kFirstNew, 0) : 0);
    store32(base, kCallsB + t * 4, game ? load32(base, kGameCallsB + t * 4) : ours ? vs4_voices::call(t - kFirstNew, 1) : 0);
  }
}

bool g_resources = false;
std::vector<std::array<std::string, 2>> g_panel_files;  // per new team: its panels' files (prepare)
bool g_list_flags = false;  // the list's flags laid over the disc (prepare)
bool g_in_group[kNewCount] = {};  // a new team has joined a qualifying group (this draw)
std::vector<int> g_full[8];  // each tab's whole list (after_select_lists)
int g_offset[8] = {};        // and the first of it the game's list of 10 shows
// A kit icon: its sheet (texture 48 + sheet) and its top left there.
struct Icon {
  int sheet = -1, x = 0, y = 0;
};
Icon g_icons[kMaxTeams][2];  // each team's, home and away
std::vector<int> g_rows[kTabs];  // the game's teams of each tab, in its rows (the icon tracks' order)
bool g_taller = false;           // the sheets are made taller (vs4_panels::make_icons)
struct IconTrack {
  u32 at;
  int tab, copy, keys;
};
std::vector<IconTrack> g_icon_tracks;  // the team select layout's kit icon tracks
// The cells the two players' icons are shown with (home, away): the list's
// flags' cells no list uses any more (vs4_panels::make_list_flags).
constexpr int kIconCells[2][2] = {{230, 231}, {232, 233}};
u32 g_select = 0;                      // the team select's record (fn_801716B8's r3), once drawn

void put_cell(u8* base, int cell, const vs4_panels::Cell& c);  // a cell of the team select's layout
u32 g_layout = 0;           // the team select's layout, once bound

// The statistics board (bmp/stats.acb, vs4_panels::make_stats_codes): its
// header made pointers when bound (cells at 0x640, 12 nodes, 74 cells), and
// the new team whose code a node being drawn shows (-1 none).
constexpr u32 kStatsCells = 0x640;
constexpr int kStatsLastCode = 73;  // the cell any number from 63 on shows (Latvia's)
bool g_stats_codes = false;
u32 g_stats = 0;
int g_stats_team = -1;

}  // namespace

void prepare(u8* base, const disc::Image& disc) {
  std::vector<vs4_panels::Team> teams;
  // Their own panels where Virtua Striker 4 (Rev A) had the team (rev_a.h).
  const disc::Image* rev_a = vs4_rev_a::image(disc);
  for (const NewTeam& n : kNewTeams) {
    vs4_panels::Team t{n.code, n.label, {}, -1};
    if (rev_a)
      for (const vs4_rev_a::Team& r : vs4_rev_a::kTeams)
        if (std::string(r.code) == n.code) t.original_flag = r.flag;
    if (rev_a)
      for (int k = 0; k < 2; ++k)
        rev_a->read_file("bmp/cdata_" + std::string(n.code) + (k ? "_2P.txb" : "_1P.txb"), &t.original[static_cast<std::size_t>(k)]);
    teams.push_back(std::move(t));
  }
  g_panel_files = vs4_panels::make(base, disc, teams);
  g_list_flags = vs4_panels::make_list_flags(disc, teams, rev_a);
  vs4_stadium::complete(base, disc);
  std::vector<std::string> codes;
  for (const NewTeam& n : kNewTeams) {
    std::string c = n.code;
    for (char& ch : c) ch = static_cast<char>(ch >= 'a' && ch <= 'z' ? ch - 'a' + 'A' : ch);
    codes.push_back(c);
  }
  g_stats_codes = vs4_panels::make_stats_codes(disc, codes);

  // The game's teams of each tab in its rows (by name): the order of the kit
  // icon tracks, whose keys say where each team's icons are (on_layout_bound).
  std::vector<u8> countries;
  if (!disc.read_file("excel/country_data.tbb", &countries) || countries.size() < 0x40 + kGameTeams * kCountrySize) return;
  std::vector<std::pair<std::string, int>> tabs[kTabs];
  for (int t = 0; t < kReferee; ++t) {
    const u8* r = countries.data() + 0x40 + t * kCountrySize;
    if (r[0x36] < kTabs)
      tabs[r[0x36]].push_back({std::string(reinterpret_cast<const char*>(r), strnlen(reinterpret_cast<const char*>(r), 0x16)), t});
  }
  for (int tab = 0; tab < kTabs; ++tab) {
    std::sort(tabs[tab].begin(), tabs[tab].end());
    g_rows[tab].clear();
    for (const auto& [name, t] : tabs[tab]) g_rows[tab].push_back(t);
  }
  // The new teams' icons, made from their kits: the kit file's pictures of
  // shirt and shorts as the donor's kit parts name them (the first list of
  // each kit at 80292070: picture 0 the shirt, 4 the shorts).
  if (!g_list_flags) return;  // their cells are the list's flags' old ones
  std::vector<vs4_panels::IconTeam> icons;
  for (const NewTeam& n : kNewTeams) {
    vs4_panels::IconTeam it;
    it.code = n.code;
    it.tab = n.tab;
    for (int kit = 0; kit < 2; ++kit) {
      const u32 list = load32(base, kKitPartLists + static_cast<u32>(kit) * 4);
      const u32 parts = list ? load32(base, list + static_cast<u32>(n.donor) * 4) : 0;
      if (!parts) return;
      it.shirt[kit] = base[parts];
      it.shorts[kit] = base[parts + 4];
    }
    if (rev_a)
      for (const vs4_rev_a::Team& r : vs4_rev_a::kTeams)
        if (std::string(r.code) == n.code)
          for (int kit = 0; kit < 2; ++kit)
            it.original[kit].sheet = r.icons[kit].sheet, it.original[kit].x = r.icons[kit].x, it.original[kit].y = r.icons[kit].y;
    icons.push_back(it);
  }
  const std::vector<vs4_panels::IconPlace> places = vs4_panels::make_icons(base, disc, icons, rev_a);
  g_taller = !places.empty() && places[0].sheet >= 0;
  for (int i = 0; i < kNewCount; ++i)
    if (static_cast<std::size_t>(i) < places.size() && places[static_cast<std::size_t>(i)].sheet >= 0) {
      const auto& p = places[static_cast<std::size_t>(i)];
      g_icons[kFirstNew + i][0] = {p.sheet, p.x, p.y};
      g_icons[kFirstNew + i][1] = {p.sheet, p.x + 64, p.y};
    }
}

void on_layout_bound(u8* base, u32 data) {
  if (load32(base, data + 0xC) == data + kStatsCells && load32(base, data + 0x10) == 0xC &&
      load32(base, data + 0x14) == kStatsLastCode + 1) {
    g_stats = data;
    return;
  }
  // The team select's layout (bmp/teamsel.acb): its header, made pointers
  // when bound, has its cells at 0x61C0.
  const u32 cells = load32(base, data + 0xC);
  if (cells != data + vs4_panels::kLayoutCells || load32(base, data + 0x10) != 0xC3) return;
  g_layout = data;
  // The kit icon tracks: per tab (texture 48 + tab: the tab's sheet), keys of
  // 8 bytes (texture, cell 234-249, time), one track for each player and a
  // third copy, in that order. A tab of more than 8 teams goes on with icons
  // of another tab's sheet (one with room: Oceania's, N.&C. America's), in
  // the same track.
  g_icon_tracks.clear();
  int seen[kTabs] = {};
  auto is_key = [&](u32 at) {
    const u32 texture = ppc::load_be<gekko::u16>(base + at), cell = ppc::load_be<gekko::u16>(base + at + 2);
    return texture >= 48 && texture <= 55 && cell >= 234 && cell <= 249;
  };
  for (u32 at = data + 0x5F300; at < data + 0x60600;) {
    if (!is_key(at)) {
      at += 2;
      continue;
    }
    const int tab = ppc::load_be<gekko::u16>(base + at) - 48;
    IconTrack track{at, tab, seen[tab]++, 0};
    for (; is_key(at); at += 8) ++track.keys;
    g_icon_tracks.push_back(track);
  }
  // The game's teams' icons: where their row's keys of the first player's
  // track show them.
  for (const IconTrack& t : g_icon_tracks) {
    if (t.copy != 0) continue;
    for (std::size_t row = 0; row < g_rows[t.tab].size(); ++row)
      for (int kit = 0; kit < 2; ++kit) {
        const int k = static_cast<int>(row) * 2 + kit;
        if (k >= t.keys) continue;
        const u32 key = t.at + static_cast<u32>(k) * 8;
        const int cell = ppc::load_be<gekko::u16>(base + key + 2) - 234;
        g_icons[g_rows[t.tab][row]][kit] = {ppc::load_be<gekko::u16>(base + key) - 48, (cell % 4) * 64, (cell / 4) * 64};
      }
  }
  // Taller sheets: the game's cells (234-249) keep showing their icons.
  if (g_taller)
    for (int cell = 234; cell <= 249; ++cell) {
      const u32 at = data + vs4_panels::kLayoutCells + static_cast<u32>(cell) * 16;
      for (int k : {1, 3}) {
        float v;
        u32 bits = load32(base, at + static_cast<u32>(k) * 4);
        std::memcpy(&v, &bits, 4);
        v = v * 256.0f / vs4_panels::kSheetHeight;
        std::memcpy(&bits, &v, 4);
        store32(base, at + static_cast<u32>(k) * 4, bits);
      }
    }
}

void before_list_drawn(u8* base, u32 select, int player) {
  if (!g_ready || !g_list_flags || !g_layout || player < 0 || player > 1) return;
  const u32 tab = load32(base, select + static_cast<u32>(player) * 0x18 + 0x50);
  if (tab >= kTabs) return;
  const int count = static_cast<gekko::s8>(base[kSelectCounts + tab]);
  for (int row = 0; row < kTabRows; ++row) {
    int team = -1;
    if (row < count) {
      const int t = base[kSelectLists + tab * kTabRows + row];
      team = t < kReferee ? t : t >= kFirstNew ? kReferee + (t - kFirstNew) : -1;
    }
    const vs4_panels::Cell c = vs4_panels::atlas_cell(team);
    put_cell(base, vs4_panels::list_cell(player, row), c);
  }
  g_select = select;
  update_icons(base, player);
}

void refresh_icons(u8* base) {
  if (!g_ready || !g_layout) return;
  update_icons(base, 0);
  update_icons(base, 1);
}

namespace {
// The team select's layout is still where it was bound (its header): it is
// freed after the screen, and another layout (the bracket's, 1.4 round 28)
// can take its place; the cursor's move (fn_800C8C60) also comes there.
bool select_layout_live(const u8* base) {
  return g_layout && load32(base, g_layout + 0xC) == g_layout + vs4_panels::kLayoutCells &&
         load32(base, g_layout + 0x10) == 0xC3;
}

// A kit icon's key (texture 48 + a tab, its cell: the game's 234-249 or a
// player's, kIconCells).
bool icon_key(const u8* base, u32 at) {
  const u32 texture = ppc::load_be<gekko::u16>(base + at), cell = ppc::load_be<gekko::u16>(base + at + 2);
  return texture >= 48 && texture <= 55 && cell >= 230 && cell <= 249;
}
}  // namespace

void update_icons(u8* base, int player) {
  if (!g_select || !g_list_flags || player < 0 || player > 1) return;
  if (!select_layout_live(base)) {  // the screen is gone: until its list is drawn again
    g_select = 0;
    return;
  }
  const u32 select = g_select;
  const u32 tab = load32(base, select + static_cast<u32>(player) * 0x18 + 0x50);
  if (tab >= kTabs) return;
  // The kit icons: the team the player's cursor is on shows its own (home on
  // the even keys, away on the odd: the game picks key row * 2 + kit).
  const u32 row = load32(base, select + static_cast<u32>(player) * 0x18 + 0x54);
  if (row >= kTabRows) return;
  const int team = base[kSelectLists + tab * kTabRows + row];
  if (g_icons[team][0].sheet < 0 || g_icons[team][1].sheet < 0) return;
  // Its icons into the player's two cells; every key of the player's track
  // shows one of them.
  const float height = g_taller ? static_cast<float>(vs4_panels::kSheetHeight) : 256.0f;
  for (int kit = 0; kit < 2; ++kit) {
    const Icon& i = g_icons[team][kit];
    put_cell(base, kIconCells[player][kit],
             {(i.x + 0.5f) / 256.0f, (i.y + 0.5f) / height, (i.x + 64.5f) / 256.0f, (i.y + 64.5f) / height});
  }
  for (const IconTrack& t : g_icon_tracks) {
    if (t.tab != static_cast<int>(tab) || (t.copy == 1) != (player == 1) || t.copy > 1) continue;
    for (int k = 0; k < t.keys; ++k) {
      const u32 key = t.at + static_cast<u32>(k) * 8;
      if (!icon_key(base, key)) break;  // not the track any more
      // The last key also stands for the rows past the track's end: home.
      const int kit = k + 1 < t.keys ? k % 2 : 0;
      ppc::store_be<gekko::u16>(base + key, static_cast<gekko::u16>(48 + g_icons[team][kit].sheet));
      ppc::store_be<gekko::u16>(base + key + 2, static_cast<gekko::u16>(kIconCells[player][kit]));
    }
  }
}

void before_node_drawn(u8* base, u32 node, double time) {
  g_stats_team = -1;
  if (!g_stats_codes || !g_stats) return;
  // The time it is drawn at: its own (flag 0x10000, at +0xC) or the one
  // given. A code's node is drawn at the team's number.
  if (load32(base, node) & 0x10000) {
    float own;
    const u32 bits = load32(base, node + 0xC);
    std::memcpy(&own, &bits, 4);
    time = own;
  }
  if (!(time > kFirstNew - 0.5 && time < kTeams - 0.5)) return;
  g_stats_team = static_cast<int>(time + 0.5) - kFirstNew;
}

void after_node_drawn() { g_stats_team = -1; }

void after_cell_picked(u8* base, u32 layout, u32 cell, u32 out) {
  if (g_stats_team < 0 || (cell & 0xFFFF) != kStatsLastCode || load32(base, layout + 0x10) != g_stats + kStatsCells)
    return;
  const vs4_panels::Cell c = vs4_panels::stats_cell(g_stats_team);
  const float uv[4] = {c.u0, c.v0, c.u1, c.v1};
  for (int k = 0; k < 4; ++k) {
    u32 b;
    std::memcpy(&b, &uv[k], 4);
    store32(base, out + static_cast<u32>(k) * 4, b);
  }
}

namespace {
void put_cell(u8* base, int cell, const vs4_panels::Cell& c) {
  const u32 at = g_layout + vs4_panels::kLayoutCells + static_cast<u32>(cell) * 16;
  const float uv[4] = {c.u0, c.v0, c.u1, c.v1};
  for (int k = 0; k < 4; ++k) {
    u32 bits;
    std::memcpy(&bits, &uv[k], 4);
    store32(base, at + static_cast<u32>(k) * 4, bits);
  }
}
}  // namespace

void make_resources(u8* base) {
  if (g_resources) return;
  g_resources = true;
  std::memcpy(base + kResources, base + kGameResources, kGameResourceCount * 12);
  std::memset(base + kResources + kGameResourceCount * 12, 0, (kResourceCount - kGameResourceCount) * 12);
  // Every team's panels; a new team's from the files prepare() laid them over,
  // or the game's empty ones (bmp/cdata_1p.txb, _2p) for any other number.
  const char* empty[2] = {"bmp/cdata_1p.txb", "bmp/cdata_2p.txb"};
  for (int k = 0; k < 2; ++k) put_text(base + kResourceTexts + k * 32, 32, empty[k]);
  for (int t = 0; t < kMaxTeams; ++t) {
    for (int k = 0; k < 2; ++k) {
      const u32 to = kResources + static_cast<u32>((k ? kPanel2 : kPanel1) + t) * 12;
      if (t < kReferee) {
        std::memcpy(base + to, base + kGameResources + static_cast<u32>((k ? kGamePanel2 : kGamePanel1) + t) * 12, 12);
        continue;
      }
      u32 name = kResourceTexts + k * 32;
      const std::size_t i = static_cast<std::size_t>(t - kFirstNew);
      if (t >= kFirstNew && i < g_panel_files.size() && !g_panel_files[i][static_cast<std::size_t>(k)].empty()) {
        name = kResourceTexts + 64 + static_cast<u32>(i * 2 + k) * 32;
        put_text(base + name, 32, g_panel_files[i][static_cast<std::size_t>(k)].c_str());
      }
      store32(base, to + 4, name);
    }
  }
}

void on_countries_loaded(u8* base) {
  if (!load32(base, kCountries)) return;
  if (ppc::g_mem1_size < (kSpare & ~ppc::MEM1_CACHED) + kSpareMemory) {
    std::fprintf(stderr, "[vs4] teams: no spare memory, only the game's teams\n");
    return;
  }
  make_countries(base);
  make_kit_parts(base);
  make_calls(base);
  g_ready = true;
  std::fprintf(stderr, "[vs4] teams: %d new team(s), numbers %d-%d\n", kNewCount, kFirstNew, kTeams - 1);
}

void on_players_loaded(u8* base) {
  const u32 game = load32(base, kPlayers);
  if (!game || !g_ready || game == kPlayerTable) return;
  for (int t = 0; t < kMaxTeams; ++t)
    std::memcpy(base + kPlayerTable + t * kTeamSize, base + game + (t < kTeams ? source_of(t) : kReferee) * kTeamSize,
                kTeamSize);
  // A new team's players go to the donor's places by position (the donor's
  // places keep their strengths), in the order listed: the first 11 start.
  // Each keeps its own shirt number (new_teams.h).
  for (int i = 0; i < kNewCount; ++i) {
    const NewTeam& n = kNewTeams[i];
    bool used[29] = {};
    for (u32 place = 0; place < 29; ++place) {
      u8* r = base + kPlayerTable + (kFirstNew + i) * kTeamSize + place * kPlayerSize;
      // The bits (from the top): 0-5 the place, 7-11 the number - 1, 30-31 the position.
      u32 bits = ppc::load_be<u32>(r + 0x14);
      const int pos = static_cast<int>(bits & 3);
      std::size_t pick = n.players.size();
      for (std::size_t p = 0; p < n.players.size() && pick == n.players.size(); ++p)
        if (!used[p] && n.players[p].pos == pos) pick = p;
      for (std::size_t p = 0; p < n.players.size() && pick == n.players.size(); ++p)
        if (!used[p]) pick = p;
      used[pick] = true;
      put_text(r, 20, n.players[pick].name);
      const u32 number = n.players[pick].number ? n.players[pick].number - 1u : place;
      bits = (bits & ~(0x1Fu << 20)) | ((number & 0x1Fu) << 20);
      ppc::store_be<u32>(r + 0x14, bits);
    }
  }
  store32(base, kPlayers, kPlayerTable);
}

void after_select_lists(u8* base) {
  if (!g_ready) return;
  // The game's teams' data as the game made it, the new ones their donors';
  // their kits' colour sets (shirt, shorts, socks of kit 0 and 1, each a
  // word with a bit a colour) from their own colours (make_countries).
  for (int t = 0; t < kMaxTeams; ++t) {
    const int from = t < kTeams ? source_of(t) : kReferee;
    std::memcpy(base + kSelectData + t * 0x18, base + kGameSelectData + from * 0x18, 0x18);
    if (t >= kFirstNew && t < kTeams) {
      const auto& c = kKitColours[t - kFirstNew];
      for (int kit = 0; kit < 2; ++kit)
        for (int part = 0; part < 3; ++part) {
          u32 set = 0;
          for (int k = 0; k < 3; ++k)
            if (const u8 colour = c[static_cast<std::size_t>(5 + kit * 9 + part * 3 + k)]; colour < 8) set |= 1u << colour;
          store32(base, kSelectData + static_cast<u32>(t) * 0x18 + static_cast<u32>(part * 2 + kit) * 4, set);
        }
    }
    std::memcpy(base + kSelectFloats + t * 4, base + kGameSelectFloats + from * 4, 4);
  }
  // The lists: every team but the referee and 65-71, by tab, in the order of
  // their names (as the game sorts them).
  const u32 table = load32(base, kCountries);
  std::vector<int> tabs[kTabs];
  for (int t = 0; t < kTeams; ++t) {
    if (t >= kReferee && t < kFirstNew) continue;
    const u8 tab = base[table + t * kCountrySize + 0x36];
    if (tab < kTabs) tabs[tab].push_back(t);
  }
  for (int tab = 0; tab < kTabs; ++tab) {
    auto& v = tabs[tab];
    std::sort(v.begin(), v.end(), [&](int a, int b) {
      return std::strcmp(reinterpret_cast<const char*>(base + table + a * kCountrySize),
                         reinterpret_cast<const char*>(base + table + b * kCountrySize)) < 0;
    });
    g_full[tab] = v;
    g_offset[tab] = 0;
    show_window(base, tab);
  }
}

// ---- Scrolling: a tab with more than 10 teams ------------------------------------
//
// The game's list of a tab has 10 places (and the list shows 10 rows): it gets
// a window of the tab's whole list, from the tab's offset. The cursor moves in
// the window (fn_800C8C60); where the game would wrap it from the last row to
// the first or back, the window moves instead while there is more to see, and
// wraps at the whole list's ends. The offset is the tab's, for both players.

void show_window(u8* base, int tab) {
  const auto& v = g_full[tab];
  const int offset = g_offset[tab];
  for (int row = 0; row < kTabRows; ++row) {
    const std::size_t i = static_cast<std::size_t>(offset + row);
    base[kSelectLists + tab * kTabRows + row] = i < v.size() ? static_cast<u8>(v[i]) : 0;
  }
  base[kSelectCounts + tab] = static_cast<u8>(std::min<std::size_t>(v.size(), kTabRows));
}

void after_cursor_moved(u8* base, u32 row_at, int before) {
  if (!g_ready) return;
  const u32 tab = load32(base, row_at - 4);
  if (tab >= kTabs) return;
  const int n = static_cast<int>(g_full[tab].size());
  if (n <= kTabRows) return;
  const int after = static_cast<int>(load32(base, row_at));
  int& offset = g_offset[tab];
  if (before == kTabRows - 1 && after == 0) {  // down past the last row
    if (offset + kTabRows < n) {
      ++offset;
      store32(base, row_at, kTabRows - 1);
    } else {
      offset = 0;
    }
  } else if (before == 0 && after == kTabRows - 1) {  // up past the first row
    if (offset > 0) {
      --offset;
      store32(base, row_at, 0);
    } else {
      offset = n - kTabRows;
    }
  } else {
    return;
  }
  show_window(base, static_cast<int>(tab));
}

void before_find(u8* base, int team) {
  if (!g_ready) return;
  for (int tab = 0; tab < kTabs; ++tab) {
    const auto& v = g_full[tab];
    const auto it = std::find(v.begin(), v.end(), team);
    if (it == v.end() || v.size() <= kTabRows) continue;
    const int i = static_cast<int>(it - v.begin());
    int& offset = g_offset[tab];
    if (i < offset) offset = i;
    if (i >= offset + kTabRows) offset = i - (kTabRows - 1);
    show_window(base, tab);
  }
}

namespace {
char g_lent[4] = {};  // the referee's code while it is lent
}  // namespace

bool lend_code(u8* base, int team) {
  if (!g_ready || team < kFirstNew || team >= kTeams) return false;
  const u32 table = load32(base, kCountries);
  u8* referee = base + table + kReferee * kCountrySize + 0x31;
  std::memcpy(g_lent, referee, 4);
  std::memcpy(referee, base + table + static_cast<u32>(team) * kCountrySize + 0x31, 4);
  return true;
}

void restore_code(u8* base) {
  std::memcpy(base + load32(base, kCountries) + kReferee * kCountrySize + 0x31, g_lent, 4);
}

u32 group_with_new_teams(u8* base, u32 list, int count, int* new_count) {
  if (!g_ready || count < 3 || count > 16) return 0;
  const u32 table = load32(base, kCountries);
  auto confederation = [&](int team) { return base[table + static_cast<u32>(team) * kCountrySize + 0x35]; };
  const int first = static_cast<gekko::s8>(base[list]);
  if (first < 0 || first >= kReferee) return 0;
  const u8 conf = confederation(first);
  for (int i = 0; i < count; ++i) {
    const int t = static_cast<gekko::s8>(base[list + static_cast<u32>(i) * 4]);
    if (t < 0 || t >= kTeams || confederation(t) != conf) return 0;  // not one confederation's group
  }
  constexpr u32 kGroup = kSpare + 0x13000;  // 64 entries of 4 bytes
  int n = count;
  std::memcpy(base + kGroup, base + list, static_cast<std::size_t>(count) * 4);
  // Each new team in one group of its confederation (Europe and Asia have
  // several): at most 3 join a large group, 2 a small one.
  const int room = count >= 6 ? 3 : 2;
  for (int i = 0; i < kNewCount && n < 64 && n - count < room; ++i) {
    if (kNewTeams[i].confederation != conf || g_in_group[i]) continue;
    g_in_group[i] = true;
    const u32 at = kGroup + static_cast<u32>(n++) * 4;
    base[at] = static_cast<u8>(kFirstNew + i);
    base[at + 1] = base[at + 2] = base[at + 3] = 0;
  }
  if (n == count) return 0;
  *new_count = n;
  return kGroup;
}

void before_qualifying() {
  for (bool& b : g_in_group) b = false;
}

void group_played(u8* base, u32 ours, u32 list, int count) {
  std::memcpy(base + list, base + ours, static_cast<std::size_t>(count) * 4);
}

bool is_new(int team) { return g_ready && team >= kFirstNew && team < kTeams; }

int tab_size(int tab) { return tab >= 0 && tab < kTabs ? static_cast<int>(g_full[tab].size()) : 0; }

int tab_team(int tab, int row) { return row >= 0 && row < tab_size(tab) ? g_full[tab][static_cast<std::size_t>(row)] : -1; }

u32 name_call(const u8* base, int team) {
  if (team < 0 || team >= kMaxTeams) return 0;
  if (g_ready) return load32(base, kCallsA + static_cast<u32>(team) * 4);
  return team < kGameTeams ? load32(base, kGameCallsA + static_cast<u32>(team) * 4) : 0;
}

u32 japanese_name(u8* base, int team) {
  if (!g_ready || team < kFirstNew || team >= kTeams) return 0;
  return load32(base, kCountries) + static_cast<u32>(team) * kCountrySize + 0x16;
}

void before_numbers(u8* base, u32 numbers) {
  if (!numbers || !g_ready) return;
  const u32 count = ppc::load_be<u32>(base + numbers);
  if (count != 240) return;
  const u32 entries = ppc::load_be<u32>(base + numbers + 4);
  static u32 next = 0;
  constexpr u32 kEntry = 16;
  const u32 list = kNumberLists + (next++ % 2) * 256 * kEntry;
  for (u32 i = 0; i < 256; ++i) {
    const u32 kit = i / 64, number = std::min<u32>((i % 64) / 2, 29), look = i % 2;
    std::memcpy(base + list + i * kEntry, base + entries + (kit * 60 + number * 2 + look) * kEntry, kEntry);
  }
  ppc::store_be<u32>(base + numbers, 256);
  ppc::store_be<u32>(base + numbers + 4, list);
  std::fprintf(stderr, "[vs4] teams: numbers file of 240 pictures (numbers 1-30) laid out as 256\n");
}

void state(hw::StateIO& io) {
  // The new teams' tables are made as the game loads its countries, at its
  // start, which a loaded state has long left behind.
  io(g_ready);
  io(g_resources);
  io(g_icons);
  io(g_in_group);
  for (std::vector<int>& v : g_full) io.vector(v);
  io(g_offset);
  for (std::vector<int>& v : g_rows) io.vector(v);
  io(g_taller);
  io.vector(g_icon_tracks);
  io(g_select);
  io(g_layout);
  io(g_stats_codes);
  io(g_stats);
  io(g_stats_team);
}

}  // namespace vs4_teams
