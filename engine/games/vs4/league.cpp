// SPDX-License-Identifier: GPL-3.0-or-later

#include "league.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <tuple>
#include <vector>

#include "menus.h"
#include "ppc/memory.h"
#include "teams.h"

namespace vs4_league {

namespace {

using gekko::u32;
using gekko::u8;

constexpr u32 kR13 = 0x80684B40;
constexpr u32 kMode = kR13 - 0xD00;      // MMD_*: 2 the title, 3 the team selection, 7 the start menu
constexpr u32 kNextMode = kR13 - 0xCF8;  // the mode asked for (the game's fn_80051CF4 sets it)
constexpr u32 kScreen = kR13 - 0xCF4;    // SMD_*: 16 the country selection
constexpr u32 kTitle = 2, kSelector = 3, kStartMenu = 7, kSelectCountry = 16;
constexpr u32 kMenuPressed = 0x8047D3A8;  // the start menu's buttons, pressed this frame
constexpr u32 kLeague = 10;                // MMD_GhostLeague
constexpr u32 kMatch = kR13 - 0xC10;      // the match's record (after_result)
constexpr u32 kPlayerSide = 0xC, kResult = 0x14;
constexpr u32 kWinner = kR13 - 0xBB4;     // the side that won (a byte)
constexpr u8 kFirstWon = 1, kSecondWon = 2, kPlayerWon = 3, kPlayerLost = 4, kSidesDrew = 6, kPlayerDrew = 7;

// The game's texts (Shift-JIS) at their addresses, put in English. `room`:
// the bytes up to the next text, the zero included.
struct Text {
  u32 at;
  u32 room;
  const char* english;
};
constexpr Text kTexts[] = {
    // the start menu: its title, its three entries and what each does
    {0x8025ACA4, 21, "MAIN MENU"},
    {0x8025ABF8, 16, "ARCADE CUP"},
    {0x8025AC08, 24, "Play the Arcade Cup."},
    {0x8025AC20, 16, "LEAGUE"},
    {0x8025AC30, 44, "A league of 2 to 8 teams, player or COM."},
    {0x80688AE0, 8, "QUIT"},
    {0x8025AC5C, 24, "Quit the game."},
    // the league's first screen: the ghosts' rows empty (the cursor stays on
    // the league's, see after_top_cursor)
    {0x8026274C, 20, "\n\n"},
    {0x80262760, 20, "\n\n"},
    {0x80262774, 28, "\n\n"},
    {0x80262790, 64, "LEAGUE /bcffff00/</bcffffff/ %2d TEAMS /bcffff00/>/bcffffff/\n\n"},
    {0x802627D0, 24, "LEAGUE   %2d TEAMS  \n\n"},
    // choosing the teams
    {0x802687C8, 16, "PLAYER/COM"},
    {0x802687D8, 16, "GHOST - RECORD"},  // 802687E0 ("RECORD") is a text of its own
    {0x8068C884, 8, "TEAM"},
    {0x802685D0, 12, "PLAYER"},
    {0x802685DC, 16, "HARD DISK"},
    {0x802685FC, 32, "Choose a country."},
    {0x8026878C, 60, "Lever left/right: PLAYER or COM."},
    {0x80268740, 60, "COM AI: a ghost or the normal AI."},
    {0x80268704, 60, "Choose a ghost to record, or a new one."},
    {0x802686EC, 12, "NO"},
    {0x802686F8, 12, "LEVEL %d"},
    {0x8026877C, 16, "COM LEVEL %d"},
    {0x802686A4, 20, "NEW GHOST\n"},
    {0x802686B8, 28, "Normal COM, level %d.\n"},
    {0x80268694, 16, "PASS: choose\n"},
    {0x8026865C, 16, "LAST %s\n"},
    {0x8026866C, 28, "%3dP %3dW %3dL %3dD\n"},
    {0x80268688, 12, "TYPE %d\n"},
    {0x8026861C, 32, "MADE %2d/%2d/%2d %2d:%2d:%2d\n"},
    {0x8026863C, 32, "SAVED %2d/%2d/%2d %2d:%2d:%2d\n"},
    // the table
    {0x802628B8, 16, "TEAM"},
    {0x8068A2C8, 8, "GD"},
    {0x8068A2D4, 12, "PTS"},
    {0x8026287C, 32, "Pass: on to the match."},
    {0x80262848, 52, "All matches played. Cancel: back."},
    {0x802626C8, 12, "STATS"},
    // regions (the grid's random teams, the table's groups)
    {0x80262660, 12, "EUROPE"},
    {0x8026266C, 12, "AFRICA"},
    {0x80262678, 12, "OCEANIA"},
    {0x80262684, 12, "WORLD"},
    {0x802628D4, 12, "EUROPE"},
    {0x802628E0, 12, "AFRICA"},
    {0x802628EC, 12, "OCEANIA"},
    {0x802628F8, 12, "WORLD"},
    {0x802684E8, 12, "EUROPE"},
    {0x802684F4, 12, "AFRICA"},
    {0x80268500, 12, "OCEANIA"},
    {0x8026850C, 12, "WORLD"},
    {0x80268578, 12, "EUROPE"},
    {0x80268584, 12, "AFRICA"},
    {0x80268590, 12, "OCEANIA"},
    {0x8026859C, 12, "WORLD"},
    {0x8068A240, 8, "ASIA"},
    {0x8068A248, 8, "N.C.AM."},
    {0x8068A250, 8, "S.AM."},
    {0x8068A2E0, 8, "ASIA"},
    {0x8068A2E8, 8, "N.C.AM."},
    {0x8068A2F0, 8, "S.AM."},
    {0x8068A3D8, 8, "ASIA"},
    {0x8068A3E0, 8, "N.C.AM."},
    {0x8068A3E8, 8, "S.AM."},
    {0x8068C7D8, 8, "ASIA"},
    {0x8068C7E0, 8, "N.C.AM."},
    {0x8068C7E8, 8, "S.AM."},
    {0x8068C7F8, 8, "ASIA"},
    {0x8068C800, 8, "N.C.AM."},
    {0x8068C808, 8, "S.AM."},
    {0x8068C820, 8, "COM"},
    {0x8068C844, 8, "INFO\n"},
    {0x8068C858, 8, "REC"},
};

constexpr u32 kHeadings = 0x802687E8;  // the team choice's 5 column headings (pointers)
constexpr u32 kNoText = 0x802687E6;    // an empty text: "GHOST - RECORD"'s zero

// The team choice (SMD_GHOSTLG_SEL_TEAM): its rows of 0x68 bytes, each
// chosen in steps (+4: 0 player or COM, 1 the ghost to record, 2 the COM's
// AI, 3 the team; +8 the row, +0xC the rows). A row's +0x18: the ghost to
// record (+0 its kind, 3 none; +8 its name).
constexpr u32 kRowSize = 0x68, kRowGhost = 0x18, kGhostNone = 3, kGhostName = 0x20, kGhostNameSize = 0x20;
constexpr u32 kStepGhost = 1;

// COM against COM (com_button).
constexpr u32 kLeagueRecord = kR13 - 0x428;  // +0x174 its table, +0x178 its places
constexpr u32 kTable = 0x174, kPlaces = 0x178, kPlaceSize = 0x68, kPlaceCom = 8;  // a place: +8 0 a player, else the COM
// The table: +0xC the round, +0x10 the match in it, +0x28 1 when all are
// played; the matches at +0x12C, 0xC0 a round, 0xC each (+0, +1 the places).
constexpr u32 kRound = 0xC, kRoundMatch = 0x10, kAllPlayed = 0x28, kFixtures = 0x12C, kRoundSize = 0xC0, kFixtureSize = 0xC;
constexpr u32 kSetup = kR13 - 0x5B90;  // a side's team at +0x58, 0x18 apart
constexpr u32 kTableScreen = 40, kGameScreen = 43;
constexpr u32 kPressed = 0x8047D298;  // each player's buttons pressed this frame, 0x14 apart
constexpr gekko::u16 kStart = 0x1000, kShoot = 0x400;
constexpr u32 kPlayState = kR13 - 0xCE8;  // the match's state (PMD_*)
constexpr u32 kTimeUp = 15, kLatterHalfStart = 17;
constexpr u32 kPlayRequest = kR13 - 0xCE0;  // the state asked for next
constexpr u32 kContinue = 20, kNoRequest = 0x22;
constexpr u32 kWin = 21;
constexpr u32 kFlags = kR13 - 0xBBC;      // 0x20000 the second half, 0x80000 golden goal, 0x20000000 over
constexpr u32 kHalfLeft = kR13 - 0xCB8;   // the half's frames left (below 0 its added time)
constexpr u32 kSettings = kR13 - 0xE40;   // +8 + the match's kind: its TIME SET
constexpr u32 kMatchTimes = 0x80247B5C;   // a half's frames for each TIME SET
constexpr u32 kSide = 0x18, kController = 0x48, kGoals = 0x1E, kGoalsToo = 0x20, kKind = 0x11;
constexpr u32 kCom = 2, kPerson = 1;      // a side's controller (+0x48): 1 a person, 2 the COM
constexpr gekko::u16 kSkipButtons = 0x200 | 0x100 | 0x400;  // a pass (short, long) or a shot
// The hint under the table (kTexts' "Pass: on to the match.", 32 bytes).
constexpr u32 kTableHint = 0x8026287C, kTableHintRoom = 32;
constexpr const char* kHintMatch = "Pass: play. Shot: simulate.";
constexpr const char* kHintComMatch = "Pass: watch. Shot: simulate.";

bool g_skip_pending = false;
bool g_skip_whole = false;  // simulated whole (else left: its score set already)
int g_skip_score[2] = {0, 0};

bool g_texts_done = false;
bool g_menu_shown = false;  // since the title: the main menu was shown (or left for the Arcade Cup)

void put_texts(u8* base) {
  for (const Text& t : kTexts) {
    const std::size_t n = std::strlen(t.english);
    if (n + 1 > t.room) {
      std::fprintf(stderr, "[vs4] league: text at %08X too long, left\n", static_cast<unsigned>(t.at));
      continue;
    }
    std::memset(base + t.at, 0, t.room - 1);  // the last byte is the next text's zero or padding
    std::memcpy(base + t.at, t.english, n);
  }
  // The team choice's ghost column (recording a player's play needs the
  // arcade's card): its heading empty, its step skipped (after_step).
  ppc::store_be<u32>(base + kHeadings + 2 * 4, kNoText);
}

// Whose controls play the league's match (ports_swapped): the player who
// went on from the table, and the human side of the match chosen there.
constexpr u32 kTableHold = 90;  // frames the table takes no button as it comes (1.5 s)
constexpr gekko::u16 kAnyButton = 0x1000 | 0x400 | 0x200 | 0x100;
std::atomic<bool> g_swapped{false};
std::atomic<bool> g_quit{false};  // the main menu's QUIT chosen
constexpr u32 kMenuCursor = 0x80684310;  // the main menu's entry (a byte, 0-2)
constexpr u8 kQuitEntry = 2;
int g_starter = 0;         // the player (0, 1) who last pressed a button on the table
int g_human_side = -1;     // the next match's side a person plays (-1 none or both)
u32 g_table_frames = 0;    // since the table came
u32 g_screen_before = 0;

// The next match's side a person plays: -1 if none or both.
int next_human_side(const u8* base) {
  const u32 league = ppc::load_be<u32>(base + kLeagueRecord);
  if (!league) return -1;
  const u32 table = ppc::load_be<u32>(base + league + kTable);
  const u32 places = ppc::load_be<u32>(base + league + kPlaces);
  if (!table || !places || ppc::load_be<u32>(base + table + kAllPlayed)) return -1;
  const u32 fixture = table + kFixtures + ppc::load_be<u32>(base + table + kRound) * kRoundSize +
                      ppc::load_be<u32>(base + table + kRoundMatch) * kFixtureSize;
  int human = -1, count = 0;
  for (u32 side = 0; side < 2; ++side) {
    const int place = static_cast<gekko::s8>(base[fixture + side]);
    if (place < 0 || place >= 8) return -1;
    if (ppc::load_be<u32>(base + places + static_cast<u32>(place) * kPlaceSize + kPlaceCom) == 0) {
      human = static_cast<int>(side);
      ++count;
    }
  }
  return count == 1 ? human : -1;
}

void track_ports(u8* base, u32 mode) {
  const u32 screen = ppc::load_be<u32>(base + kScreen);
  if (mode != kLeague) {
    g_swapped.store(false, std::memory_order_relaxed);
    g_screen_before = 0;
    return;
  }
  if (screen == kTableScreen) {
    if (g_screen_before != kTableScreen) g_table_frames = 0;
    ++g_table_frames;
    g_swapped.store(false, std::memory_order_relaxed);
    // As it comes, the table takes no button: one pressed to get through the
    // match's end would go on to the next match at once.
    for (u32 player = 0; player < 2; ++player) {
      const u32 at = kPressed + player * 0x14;
      const gekko::u16 now = ppc::load_be<gekko::u16>(base + at);
      if (g_table_frames <= kTableHold) ppc::store_be<gekko::u16>(base + at, static_cast<gekko::u16>(now & ~kAnyButton));
      else if (now & kAnyButton) g_starter = static_cast<int>(player);
    }
    g_human_side = next_human_side(base);
  } else if (g_screen_before == kTableScreen && screen != kTableScreen) {
    // On to the match: the player who went on plays its human side. The
    // game reads a side's controls from the player of the same number.
    g_swapped.store(g_human_side >= 0 && g_human_side != g_starter, std::memory_order_relaxed);
  }
  g_screen_before = screen;
}

}  // namespace

bool quit_wanted() { return g_quit.load(std::memory_order_relaxed); }

bool ports_swapped() { return g_swapped.load(std::memory_order_relaxed); }

void state(hw::StateIO& io) {
  io(g_skip_pending);
  io(g_skip_whole);
  io(g_skip_score);
  io(g_menu_shown);
  bool swapped = g_swapped.load(std::memory_order_relaxed);
  io(swapped);
  g_swapped.store(swapped, std::memory_order_relaxed);
  io(g_starter);
  io(g_human_side);
  io(g_table_frames);
  io(g_screen_before);
}

void on_frame(u8* base) {
  if (!g_texts_done) {
    g_texts_done = true;
    put_texts(base);
  }
  const u32 mode = ppc::load_be<u32>(base + kMode);
  track_ports(base, mode);
  if (mode == kStartMenu) {
    // Its buttons (8047D3A0 +8, pressed): 0x100 chooses, 0x200 goes back to
    // the title. A short pass (0x200), which chooses everywhere else,
    // chooses here too. Its third entry (the cursor, 80684310: 2), the
    // game's "back to the title", is "QUIT": chosen, the program ends
    // (quit_wanted), the game does not go to the title.
    gekko::u16 pressed = ppc::load_be<gekko::u16>(base + kMenuPressed);
    if (pressed & 0x200) pressed = static_cast<gekko::u16>((pressed & ~0x200) | 0x100);
    if ((pressed & 0x100) && base[kMenuCursor] == kQuitEntry) {
      pressed = static_cast<gekko::u16>(pressed & ~0x100);
      if (!g_quit.exchange(true)) std::fprintf(stderr, "[vs4] main menu: QUIT\n");
    }
    ppc::store_be<gekko::u16>(base + kMenuPressed, pressed);
  }
  if (mode == kTitle) {
    g_menu_shown = false;
  } else if (mode == kSelector && !g_menu_shown && ppc::load_be<u32>(base + kScreen) == kSelectCountry) {
    // The team selection has set up the players: on to the main menu.
    g_menu_shown = true;
    ppc::store_be<u32>(base + kNextMode, kStartMenu);
  }
}

bool after_step(u8* base, u32 steps) {
  if (ppc::load_be<u32>(base + steps + 4) != kStepGhost) return false;
  const u32 row = ppc::load_be<u32>(base + steps + 0xC) + ppc::load_be<u32>(base + steps + 8) * kRowSize;
  ppc::store_be<u32>(base + row + kRowGhost, kGhostNone);
  std::memset(base + row + kGhostName, 0, kGhostNameSize);
  return true;
}

void after_result(u8* base) {
  if (ppc::load_be<u32>(base + kMode) != kLeague) return;
  const u32 match = ppc::load_be<u32>(base + kMatch);
  if (!match) return;
  const u8 result = base[match + kResult];
  const bool first = base[match + kPlayerSide] == 0;  // the player played the first side
  if (result == kPlayerWon) base[match + kResult] = first ? kFirstWon : kSecondWon;
  else if (result == kPlayerLost) base[match + kResult] = first ? kSecondWon : kFirstWon;
  else if (result == kPlayerDrew) base[match + kResult] = kSidesDrew;
  // The side that won, which the players' reactions at the final whistle
  // follow: the game sets it later (or, here, never), so it was the last
  // match's or the first side's.
  const u8 now = base[match + kResult];
  if (now == kFirstWon || now == kSecondWon) base[kWinner] = now == kFirstWon ? 0 : 1;
}

namespace {

void put_text(u8* base, u32 at, u32 room, const char* text) {
  std::memset(base + at, 0, room - 1);
  std::memcpy(base + at, text, std::min<std::size_t>(std::strlen(text), room - 1));
}

// The table's next match is the COM's against the COM.
bool next_com_match(const u8* base) {
  const u32 league = ppc::load_be<u32>(base + kLeagueRecord);
  if (!league) return false;
  const u32 table = ppc::load_be<u32>(base + league + kTable);
  const u32 places = ppc::load_be<u32>(base + league + kPlaces);
  if (!table || !places || ppc::load_be<u32>(base + table + kAllPlayed)) return false;
  const u32 fixture = table + kFixtures + ppc::load_be<u32>(base + table + kRound) * kRoundSize +
                      ppc::load_be<u32>(base + table + kRoundMatch) * kFixtureSize;
  for (u32 i = 0; i < 2; ++i) {
    const int place = static_cast<gekko::s8>(base[fixture + i]);
    if (place < 0 || place >= 8) return false;
    if (ppc::load_be<u32>(base + places + static_cast<u32>(place) * kPlaceSize + kPlaceCom) == 0) return false;
  }
  return true;
}

// The table has a match still to play (not the league's end).
bool next_match(const u8* base) {
  const u32 league = ppc::load_be<u32>(base + kLeagueRecord);
  const u32 table = league ? ppc::load_be<u32>(base + league + kTable) : 0;
  return table && !ppc::load_be<u32>(base + table + kAllPlayed);
}

// The match under way is the COM's against the COM.
bool com_match(const u8* base) {
  const u32 match = ppc::load_be<u32>(base + kMatch);
  return match && ppc::load_be<u32>(base + match + kController) == kCom &&
         ppc::load_be<u32>(base + match + kSide + kController) == kCom;
}

bool take(u8* base, gekko::u16 button) {
  bool pressed = false;
  for (u32 player = 0; player < 2; ++player) {
    const u32 at = kPressed + player * 0x14;
    const gekko::u16 now = ppc::load_be<gekko::u16>(base + at);
    if (!(now & button)) continue;
    pressed = true;
    ppc::store_be<gekko::u16>(base + at, static_cast<gekko::u16>(now & ~button));
  }
  return pressed;
}

}  // namespace

Skip com_button(u8* base) {
  if (ppc::load_be<u32>(base + kMode) != kLeague) {
    g_skip_pending = false;
    return Skip::none;
  }
  const u32 screen = ppc::load_be<u32>(base + kScreen);
  if (screen == kTableScreen) {
    const bool com = next_com_match(base);
    put_text(base, kTableHint, kTableHintRoom, com ? kHintComMatch : kHintMatch);
    if (!g_skip_pending && next_match(base) && take(base, kShoot)) {
      g_skip_pending = true;
      g_skip_whole = true;
      return Skip::simulate;
    }
  } else if (screen == kGameScreen && com_match(base) && !g_skip_pending) {
    // Not once the match is over (its time up in the second half, or a
    // result shown).
    const u32 state = ppc::load_be<u32>(base + kPlayState);
    const u32 flags = ppc::load_be<u32>(base + kFlags);
    const bool playing = state < kTimeUp || (state > kTimeUp && state <= kLatterHalfStart) ||
                         (state == kTimeUp && !(flags & 0x20000));
    if (playing && !(flags & 0x20000000) && take(base, kStart)) {
      g_skip_pending = true;
      g_skip_whole = false;
      return Skip::leave;
    }
  }
  return Skip::none;
}

int side_team(const u8* base, int side) {
  const u32 setup = ppc::load_be<u32>(base + kSetup);
  return setup ? static_cast<gekko::s8>(base[setup + 0x58 + static_cast<u32>(side) * 0x18]) : 0;
}

void score_so_far(const u8* base, int goals[2], double* left) {
  const u32 match = ppc::load_be<u32>(base + kMatch);
  goals[0] = goals[1] = 0;
  *left = 0;
  if (!match) return;
  for (u32 side = 0; side < 2; ++side) goals[side] = ppc::load_be<gekko::s16>(base + match + side * kSide + kGoals);
  const u32 flags = ppc::load_be<u32>(base + kFlags);
  if (flags & 0x80000) return;  // golden goal: the match's time is over
  // A half's length as the game times it (8006C37C): the TIME SET of the
  // match's kind, or 5 for kind 2.
  const int kind = static_cast<gekko::s8>(base[match + kKind]);
  int set = 5;
  if (kind != 2) set = static_cast<gekko::s8>(base[ppc::load_be<u32>(base + kSettings) + 8 + static_cast<u32>(kind)]);
  const double half = static_cast<double>(ppc::load_be<u32>(base + kMatchTimes + 4u * static_cast<u32>(std::clamp(set, 0, 10))));
  if (half <= 0) return;
  const double in_half = std::clamp(static_cast<double>(ppc::load_be<gekko::s32>(base + kHalfLeft)), 0.0, half);
  *left = ((flags & 0x20000) ? 0.0 : half) + in_half;
  *left /= 2 * half;
}

bool skip_wanted_whole() { return g_skip_pending && g_skip_whole; }

void set_skip_score(int first, int second) {
  g_skip_score[0] = first;
  g_skip_score[1] = second;
}

void before_end_exit(u8* base) {
  if (!g_skip_pending) return;
  g_skip_pending = false;
  const u32 match = ppc::load_be<u32>(base + kMatch);
  if (!match) return;
  for (u32 side = 0; side < 2; ++side) {
    const auto goals = static_cast<gekko::u16>(g_skip_score[side]);
    ppc::store_be<gekko::u16>(base + match + side * kSide + kGoals, goals);
    ppc::store_be<gekko::u16>(base + match + side * kSide + kGoalsToo, goals);
  }
  std::fprintf(stderr, "[vs4] league: match skipped, %d:%d\n", g_skip_score[0], g_skip_score[1]);
}

void after_cell_picked(u8* base, u32 out) {
  if (ppc::load_be<u32>(base + kPlayState) != kWin || ppc::load_be<u32>(base + kMode) != kLeague) return;
  float uv[4];
  for (u32 k = 0; k < 4; ++k) {
    const u32 bits = ppc::load_be<u32>(base + out + 4 * k);
    std::memcpy(&uv[k], &bits, 4);
  }
  auto near = [](float a, float b) { return a > b - 0.004f && a < b + 0.004f; };
  const bool p1 = near(uv[0], 0.0332f) && near(uv[1], 0.5020f);
  const bool p2 = near(uv[0], 0.4395f) && near(uv[1], 0.2520f);
  if (!p1 && !p2) return;
  // Clear in the picture: x 88-108, y 70-120 (between "ER" and "P2").
  const float empty[4] = {90.0f / 256, 72.0f / 256, 106.0f / 256, 118.0f / 256};
  for (u32 k = 0; k < 4; ++k) {
    u32 bits;
    std::memcpy(&bits, &empty[k], 4);
    ppc::store_be<u32>(base + out + 4 * k, bits);
  }
}

void before_music(const u8* base, u32 from, u32* piece) {
  if (from >= 0x800704E8u && from <= 0x8007057Cu && ppc::load_be<u32>(base + kMode) == kLeague) *piece = 0x28;
}

u32 winner_call(const u8* base) {
  if (ppc::load_be<u32>(base + kMode) != kLeague) return 0;
  return 0xA9040200;  // "Winner!"
}

bool person_skips(const u8* base) {
  if (ppc::load_be<u32>(base + kMode) != kLeague) return false;
  const u32 match = ppc::load_be<u32>(base + kMatch);
  if (!match) return false;
  for (u32 player = 0; player < 2; ++player)
    if (ppc::load_be<u32>(base + match + player * kSide + kController) == kPerson &&
        (ppc::load_be<gekko::u16>(base + kPressed + player * 0x14) & kSkipButtons))
      return true;
  return false;
}

gekko::u16 skip_buttons(const u8* base) {
  if (ppc::load_be<u32>(base + kMode) != kLeague) return 0;
  const u32 match = ppc::load_be<u32>(base + kMatch);
  if (!match) return 0;
  gekko::u16 buttons = 0;
  for (u32 player = 0; player < 2; ++player)
    if (ppc::load_be<u32>(base + match + player * kSide + kController) == kPerson)
      buttons |= ppc::load_be<gekko::u16>(base + kPressed + player * 0x14) & kSkipButtons;
  return buttons;
}

void before_match_frame(u8* base) {
  if (ppc::load_be<u32>(base + kMode) != kLeague) return;
  if (ppc::load_be<u32>(base + kPlayRequest) != kContinue) return;
  // Over, as after the winner's cheers (PMD_Win sets the flag the same way):
  // the match screen goes on to the match's end.
  ppc::store_be<u32>(base + kPlayRequest, kNoRequest);
  ppc::store_be<u32>(base + kFlags, ppc::load_be<u32>(base + kFlags) | 0x20000000u);
}

u32 marker_human(const u8* base, int side, u8 human) {
  if (ppc::load_be<u32>(base + kMode) != kLeague) return human;
  const u32 match = ppc::load_be<u32>(base + kMatch);
  if (match && ppc::load_be<u32>(base + match + static_cast<u32>(side) * kSide + kController) == kCom) return 0;
  return human;
}

void after_top_cursor(u8* base, u32 at) { ppc::store_be<u32>(base + at, 3); }

int grid_team(int column, int row) { return row < kGridRows ? vs4_teams::tab_team(column, row) : -1; }

void grid_find(int team, int* column, int* row) {
  *column = 0;
  *row = 0;
  for (int c = 0; c < 8; ++c)
    for (int r = 0; r < kGridRows; ++r)
      if (grid_team(c, r) == team) {
        *column = c;
        *row = r;
        return;
      }
}

void after_grid_cursor(u8* base, u32 at, bool row_moved, int row_before) {
  const int column = static_cast<int>(ppc::load_be<u32>(base + at));
  const int row = static_cast<int>(ppc::load_be<u32>(base + at + 4));
  const int rows = std::min(vs4_teams::tab_size(column), kGridRows);
  if (rows <= 0 || row < rows) return;
  int to = rows - 1;
  if (row_moved && row_before == rows - 1 && row != rows - 2) to = 0;  // down past the last
  ppc::store_be<u32>(base + at + 4, static_cast<u32>(to));
}

void short_name(const char* english, char out[23]) {
  struct Short {
    const char* name;
    const char* shorter;
  };
  static constexpr Short kShort[] = {
      {"Serbia and Montenegro", "Serbia-Monten."}, {"Trinidad and Tobago", "Trinidad&Tob."},
      {"Bosnia-Herzegovina", "Bosnia-Herz."},       {"Ireland Republic", "Ireland"},
      {"Solomon Islands", "Solomon Isl."},          {"United Arab Emirates", "UAE"},
  };
  std::string s(english, strnlen(english, 22));
  for (const Short& k : kShort)
    if (s == k.name) s = k.shorter;
  if (s.size() > 14) s.resize(14);
  std::memset(out, 0, 23);
  std::memcpy(out, s.data(), s.size());
}

// ---------------------------------------------------------------------------
// The league's end: the table's order, the goals scored, the champion.

namespace {

// The table (league + 0x174): +8 the places (a byte), +0x18 the rounds, +0x1C
// the matches a round, +0x2C the places in order (a word each), +0xAC each
// place's position (a word each). Each place's tally at +0x2FAC, 0xE apart:
// +5 its rank (a byte, shown + 1), +6 goals for, +8 against, +0xA points, +0xC
// the difference (halfwords). A match (kFixtures): +0, +1 its places, +4, +5
// their goals, +8 its result (0: not played).
constexpr u32 kPlaceCount = 8, kRounds = 0x18, kRoundMatches = 0x1C, kOrder = 0x2C, kPosition = 0xAC;
constexpr u32 kTally = 0x2FAC, kTallySize = 0xE, kRank = 5, kFor = 6, kPoints = 0xA, kDifference = 0xC;
constexpr u32 kFixtureResult = 8;
// Our texts (menus.h): a cell's, the goals' cell's, the line below.
constexpr u32 kCellText = vs4_menus::kLeagueText, kGoalsText = kCellText + 0x80, kEndText = kCellText + 0x100,
              kPlayerText = kCellText + 0x200, kColumnTexts = kCellText + 0x280;  // 8 of 0x20
constexpr u32 kCountryList = kR13 - 0x360, kCountrySize = 0x6F, kCountryCode = 0x2D;  // a country's code ("BEL")
constexpr u32 kPlaceTeam = 0x10;  // a place's team
constexpr const char* kYellow = "/bcffe028/";
constexpr const char* kWhite = "/bcffffff/";
constexpr gekko::u16 kShortPass = 0x200, kLongPass = 0x100;

struct Standing {
  int place = 0, points = 0, difference = 0, scored = 0;
  int h2h_points = 0, h2h_difference = 0, h2h_scored = 0;  // in the matches among those level
};

u32 table_of(const u8* base) {
  const u32 league = ppc::load_be<u32>(base + kLeagueRecord);
  return league ? ppc::load_be<u32>(base + league + kTable) : 0;
}

int places_of(const u8* base, u32 table) { return std::clamp(static_cast<int>(base[table + kPlaceCount]), 0, 8); }

int tally(const u8* base, u32 table, int place, u32 field) {
  return ppc::load_be<gekko::s16>(base + table + kTally + static_cast<u32>(place) * kTallySize + field);
}

int place_at(const u8* base, u32 table, int position) {
  return std::clamp(static_cast<int>(ppc::load_be<u32>(base + table + kOrder + 4u * static_cast<u32>(position))), 0, 7);
}

int rank_of(const u8* base, u32 table, int place) {
  return base[table + kTally + static_cast<u32>(place) * kTallySize + kRank];
}

bool all_played(const u8* base, u32 table) { return table && ppc::load_be<u32>(base + table + kAllPlayed) != 0; }

auto main_key(const Standing& s) { return std::make_tuple(s.points, s.difference, s.scored); }
auto h2h_key(const Standing& s) { return std::make_tuple(s.h2h_points, s.h2h_difference, s.h2h_scored); }

// The played matches among [first, last): each one's points, difference and
// goals in them.
void head_to_head(const u8* base, u32 table, Standing* first, Standing* last) {
  auto find = [&](int place) -> Standing* {
    for (Standing* s = first; s != last; ++s)
      if (s->place == place) return s;
    return nullptr;
  };
  const int rounds = std::min(static_cast<int>(ppc::load_be<u32>(base + table + kRounds)), 16);
  const int matches = std::min(static_cast<int>(ppc::load_be<u32>(base + table + kRoundMatches)), 16);
  for (int r = 0; r < rounds; ++r)
    for (int m = 0; m < matches; ++m) {
      const u32 f = table + kFixtures + static_cast<u32>(r) * kRoundSize + static_cast<u32>(m) * kFixtureSize;
      if (ppc::load_be<u32>(base + f + kFixtureResult) == 0) continue;
      Standing* a = find(static_cast<gekko::s8>(base[f]));
      Standing* b = find(static_cast<gekko::s8>(base[f + 1]));
      if (!a || !b) continue;
      const int ga = static_cast<gekko::s8>(base[f + 4]), gb = static_cast<gekko::s8>(base[f + 5]);
      a->h2h_scored += ga;
      b->h2h_scored += gb;
      a->h2h_difference += ga - gb;
      b->h2h_difference += gb - ga;
      a->h2h_points += ga > gb ? 3 : ga == gb ? 1 : 0;
      b->h2h_points += gb > ga ? 3 : ga == gb ? 1 : 0;
    }
}

// At the end: the champions' places (rank 0), none if all are level.
int champions(const u8* base, u32 table, int places[8]) {
  if (!all_played(base, table)) return 0;
  const int n = places_of(base, table);
  int count = 0;
  for (int i = 0; i < n; ++i)
    if (rank_of(base, table, place_at(base, table, i)) == 0) places[count++] = place_at(base, table, i);
  return count == n ? 0 : count;
}

}  // namespace

void after_sort(u8* base, u32 table) {
  if (ppc::load_be<u32>(base + kMode) != kLeague || !table) return;
  const int n = places_of(base, table);
  if (n < 2) return;
  std::vector<Standing> s(static_cast<std::size_t>(n));
  for (int i = 0; i < n; ++i) {
    Standing& t = s[static_cast<std::size_t>(i)];
    t.place = place_at(base, table, i);  // the game's order, which ties keep
    t.points = tally(base, table, t.place, kPoints);
    t.difference = tally(base, table, t.place, kDifference);
    t.scored = tally(base, table, t.place, kFor);
  }
  std::stable_sort(s.begin(), s.end(), [](const Standing& a, const Standing& b) { return main_key(a) > main_key(b); });
  for (std::size_t i = 0; i < s.size();) {
    std::size_t j = i + 1;
    while (j < s.size() && main_key(s[j]) == main_key(s[i])) ++j;
    if (j - i > 1) {
      head_to_head(base, table, s.data() + i, s.data() + j);
      std::stable_sort(s.begin() + static_cast<std::ptrdiff_t>(i), s.begin() + static_cast<std::ptrdiff_t>(j),
                       [](const Standing& a, const Standing& b) { return h2h_key(a) > h2h_key(b); });
    }
    i = j;
  }
  // At the end teams level on everything share their place.
  const bool end = all_played(base, table);
  int rank = 0;
  for (int i = 0; i < n; ++i) {
    const Standing& t = s[static_cast<std::size_t>(i)];
    const Standing* before = i > 0 ? &s[static_cast<std::size_t>(i - 1)] : nullptr;
    if (!(end && before && main_key(*before) == main_key(t) && h2h_key(*before) == h2h_key(t))) rank = i;
    ppc::store_be<u32>(base + table + kOrder + 4u * static_cast<u32>(i), static_cast<u32>(t.place));
    ppc::store_be<u32>(base + table + kPosition + 4u * static_cast<u32>(t.place), static_cast<u32>(i));
    base[table + kTally + static_cast<u32>(t.place) * kTallySize + kRank] = static_cast<u8>(rank);
  }
}

int champion_places(const u8* base, int places[8]) { return champions(base, table_of(base), places); }

int champion_teams(const u8* base, int teams[8]) {
  int places[8];
  const int n = champion_places(base, places);
  const u32 league = ppc::load_be<u32>(base + kLeagueRecord);
  const u32 list = league ? ppc::load_be<u32>(base + league + kPlaces) : 0;
  if (!list) return 0;
  for (int i = 0; i < n; ++i)
    teams[i] = static_cast<int>(ppc::load_be<u32>(base + list + static_cast<u32>(places[i]) * kPlaceSize + kPlaceTeam));
  return n;
}

u32 end_text(u8* base, const std::vector<std::string>& names) {
  std::string line;
  if (names.empty()) {
    line = std::string(kYellow) + "DRAW - no champion." + kWhite;
  } else {
    std::string list;
    for (std::size_t i = 0; i < names.size(); ++i) list += (i == 0 ? "" : i + 1 == names.size() ? " & " : ", ") + names[i];
    line = std::string(kYellow) + (names.size() == 1 ? "CHAMPION: " : "CHAMPIONS: ") + list + kWhite;
  }
  line += "\nPass: new league. Shot: main menu.";
  line.resize(std::min<std::size_t>(line.size(), 0xFF));
  std::memset(base + kEndText, 0, 0x100);
  std::memcpy(base + kEndText, line.data(), line.size());
  return kEndText;
}

u32 champion_cell(u8* base, u32 league, int row, u32 text) {
  if (row <= 0 || !text || !league || ppc::load_be<u32>(base + kMode) != kLeague) return text;
  const u32 table = ppc::load_be<u32>(base + league + kTable);
  int places[8];
  if (row > places_of(base, table) || champions(base, table, places) == 0) return text;
  if (rank_of(base, table, place_at(base, table, row - 1)) != 0) return text;
  std::string s(kYellow);
  for (u32 k = 0; k < 0x60 && base[text + k]; ++k) s += static_cast<char>(base[text + k]);
  std::memset(base + kCellText, 0, 0x80);
  std::memcpy(base + kCellText, s.data(), std::min<std::size_t>(s.size(), 0x7F));
  return kCellText;
}

u32 player_text(u8* base, u32 league, int row, u32 text) {
  const u32 table = league ? ppc::load_be<u32>(base + league + kTable) : 0;
  const u32 places = league ? ppc::load_be<u32>(base + league + kPlaces) : 0;
  if (row <= 0 || !text || !table || !places || row > places_of(base, table)) return champion_cell(base, league, row, text);
  auto is_com = [&](int place) { return ppc::load_be<u32>(base + places + static_cast<u32>(place) * kPlaceSize + kPlaceCom) != 0; };
  // The game's text: its colour (a COM's grey), then "<place>P".
  std::string s;
  for (u32 k = 0; k < 0x60 && base[text + k]; ++k) s += static_cast<char>(base[text + k]);
  const std::size_t p = s.rfind('P');
  if (p == std::string::npos || p == 0 || !std::isdigit(static_cast<unsigned char>(s[p - 1]))) return champion_cell(base, league, row, text);
  std::size_t first = p - 1;
  while (first > 0 && std::isdigit(static_cast<unsigned char>(s[first - 1]))) --first;
  const int place = place_at(base, table, row - 1);
  std::string label = "C";
  if (!is_com(place)) {
    int person = 1;
    for (int other = 0; other < place; ++other) person += is_com(other) ? 0 : 1;
    label = "P" + std::to_string(person);
  }
  s.replace(first, p + 1 - first, label);
  std::memset(base + kPlayerText, 0, 0x80);
  std::memcpy(base + kPlayerText, s.data(), std::min<std::size_t>(s.size(), 0x7F));
  return champion_cell(base, league, row, kPlayerText);
}

u32 column_text(u8* base, u32 league, int column, u32 text) {
  const u32 table = league ? ppc::load_be<u32>(base + league + kTable) : 0;
  const u32 places = league ? ppc::load_be<u32>(base + league + kPlaces) : 0;
  const u32 countries = ppc::load_be<u32>(base + kCountryList);
  if (!text || !table || !places || !countries || column < 0 || column >= places_of(base, table)) return text;
  // The column's place (in the rows' order) and its team (+0x10; 65-71: a
  // region's random one, left as the game's).
  const int place = place_at(base, table, column);
  const int team = static_cast<int>(ppc::load_be<u32>(base + places + static_cast<u32>(place) * kPlaceSize + kPlaceTeam));
  if (team < 0 || (team >= 65 && team <= 71) || team > 255) return text;
  char code[4] = {};
  std::memcpy(code, base + countries + static_cast<u32>(team) * kCountrySize + kCountryCode, 3);
  if (!code[0]) return text;
  // The game's text: its colour (a COM's grey), then "<place>P".
  std::string s;
  for (u32 k = 0; k < 0x60 && base[text + k]; ++k) s += static_cast<char>(base[text + k]);
  const std::size_t p = s.rfind('P');
  if (p == std::string::npos || p == 0 || !std::isdigit(static_cast<unsigned char>(s[p - 1]))) return text;
  std::size_t first = p - 1;
  while (first > 0 && std::isdigit(static_cast<unsigned char>(s[first - 1]))) --first;
  s.replace(first, p + 1 - first, code);
  const u32 out = kColumnTexts + static_cast<u32>(column) * 0x20;
  std::memset(base + out, 0, 0x20);
  std::memcpy(base + out, s.data(), std::min<std::size_t>(s.size(), 0x1F));
  return out;
}

u32 goals_for_text(u8* base, u32 league, int row) {
  std::string s = "GF";
  const u32 table = league ? ppc::load_be<u32>(base + league + kTable) : 0;
  if (row > 0 && table && row <= places_of(base, table)) s = std::to_string(tally(base, table, place_at(base, table, row - 1), kFor));
  std::memset(base + kGoalsText, 0, 0x80);
  std::memcpy(base + kGoalsText, s.data(), std::min<std::size_t>(s.size(), 0x7F));
  return champion_cell(base, league, row, kGoalsText);
}

End end_button(u8* base) {
  if (ppc::load_be<u32>(base + kMode) != kLeague || ppc::load_be<u32>(base + kScreen) != kTableScreen) return End::none;
  if (!all_played(base, table_of(base))) return End::none;
  if (take(base, kShortPass) | take(base, kLongPass)) return End::new_league;
  if (take(base, kShoot)) {
    ppc::store_be<u32>(base + kNextMode, kStartMenu);
    return End::main_menu;
  }
  return End::none;
}

bool end_call_due(const u8* base) {
  static bool called = false;
  const u32 table = table_of(base);
  if (ppc::load_be<u32>(base + kMode) != kLeague || ppc::load_be<u32>(base + kScreen) != kTableScreen || !all_played(base, table)) {
    called = false;
    return false;
  }
  if (called) return false;
  called = true;
  int places[8];
  return champions(base, table, places) > 0;
}

}  // namespace vs4_league
