// SPDX-License-Identifier: GPL-3.0-or-later

#include "league.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "menus.h"
#include "random_menu.h"
#include "scenario.h"
#include "os/utf8.h"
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
constexpr u32 kRowTeam = 0x10;  // a row's team (its record at +0xC, the team at +4)
constexpr int kRandomFirst = 65, kRandomLast = 71;  // a region's random team
constexpr u32 kChooseHint = 0x802685FC, kChooseHintRoom = 32;  // kTexts' "Choose a country."
u32 g_choice_steps = 0;     // the team choice's record (after_step)
bool g_taken_shown = false;  // the hint says the team is taken

void put_text(u8* base, u32 at, u32 room, const char* text) {
  std::memset(base + at, 0, room - 1);
  std::memcpy(base + at, text, std::min<std::size_t>(std::strlen(text), room - 1));
}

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
constexpr u32 kMatchOpening = 1, kTimeUp = 15, kLatterHalfStart = 17, kNormalPlay = 4, kPkBattle = 18;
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

// The main menu's four entries (recomp.toml makes the game read them here,
// 16 bytes each: text, help, a mode or -1, what choosing it calls) and our
// texts for EXHIBITION. The game's own three stay at 8025AC74.
constexpr u32 kMenuEntries = vs4_menus::kLeagueText + 0x800;
// (v1.5 SCENARIO: nine entries, 0x90 bytes; the texts after them.)
constexpr u32 kExhibitionText = kMenuEntries + 0xC0, kExhibitionHelp = kMenuEntries + 0xE0;
constexpr u32 kPenaltiesText = kMenuEntries + 0x120, kPenaltiesHelp = kMenuEntries + 0x140;
constexpr u32 kTournamentText = kMenuEntries + 0x180, kTournamentHelp = kMenuEntries + 0x1A0;
constexpr u32 kFreeCupText = kMenuEntries + 0x1E0, kFreeCupHelp = kMenuEntries + 0x200;  // to +0x240
constexpr u32 kRandomText = kMenuEntries + 0x240, kRandomHelp = kMenuEntries + 0x260;    // to +0x2C0
constexpr u32 kScenarioText = kMenuEntries + 0x2C0, kScenarioHelp = kMenuEntries + 0x2E0;  // to +0x340
constexpr u32 kSegaLevelAt = vs4_menus::kLeagueText + 0x7FC;  // the lever's cursor (a word, sega_level_at)
constexpr u32 kGameMenuEntries = 0x8025AC74, kMenuEntrySize = 0x10;
constexpr u32 kMenuCursor = 0x80684310;  // the main menu's entry (a byte, 0-8)
constexpr u32 kExhibitionCall = 0xA9021400;  // "Exhibition match" (A902_14)
constexpr u32 kPkMatchCall = 0xA9026200;     // "PK match" (A902_62)
constexpr u32 kChampionshipCall = 0xA9022800;  // "VS4 championship" (A902_28)
constexpr u32 kSpecialMatchCall = 0xA9022900;  // "Special match" (A902_29)
constexpr u8 kFreeCupEntry = 1, kExhibitionEntry = 2, kRandomEntry = 3, kScenarioEntry = 4, kPenaltiesEntry = 5, kTournamentEntry = 6,
             kLeagueEntry = 7, kQuitEntry = 8;
// Exhibition: one match, two teams chosen as in the league (each a player
// or the COM). It is the league's own run with two teams: its first screen
// (38: row +4, 3 the league; +8 the number of teams) is passed at once with
// two, the table (40) goes on to the match by itself, and once it is played
// the main menu comes back.
bool g_exhibition = false;
// RANDOM SELECTION (random_menu.h): its screens are done, the table told to go on.
bool g_random_done = false, g_random_pressed = false;
// SCENARIO (scenario.h): one chosen, the table told to go on.
bool g_scenario_go = false;
// Penalties: an exhibition whose match is a penalty shoot-out only (the
// game's PMD_PK_Battle asked for as play begins; its shooters as REAL PK).
bool g_penalties = false;
bool g_shoot_out_asked = false;
// Tournament: the league's run made a knock-out cup of 4 or 8 teams. Its
// first screen offers only those; the table's matches are set up as the
// cup's (round 0 the places 0-1, 2-3, ...; each later round the winners in
// pairs) and the advance from one match to the next (fn_8017F7C4) is steered
// so that each round has its own number of matches (before_advance).
// Every match is decided (a golden goal, then penalties).
bool g_tournament = false;
// Free cup: the Arcade Cup without its play-off (see free_cup()).
bool g_free_cup = false;
// The announcer's call due for the main menu's entry just chosen (menu_call_due).
u32 g_menu_call = 0;
// The main menu's entry last chosen, and whether Y went back from its
// screens: the menu's cursor is put on it again.
int g_menu_entry = -1;
bool g_backed_out = false;
unsigned g_menu_frames = 0;  // since the mode changed
// Its COM's level (the main menu's SEGA CUP line, lever left/right): 0 the
// Arcade Cup's own (5, see sega_cup_level), 1-5 LEVEL 0-4, 6 RANDOM.
int g_sega_level = 0;
constexpr int kSegaLevels = 7;
bool g_cup_set_up = false;
int g_cup_teams = 0;
u32 g_cup_last_count = 4;
constexpr u32 kTableRounds = 0x18, kTableRoundMatches = 0x1C;  // the table's rounds, matches in a round
int g_cup_winners[3][4];      // each round's winners (places)
int g_last_winner_side = -1;  // the last match's (after_result), -1 none
u32 g_exhibition_screen_before = 0;
constexpr u32 kLeagueTopScreen = 38, kTeamChoiceScreen = 39;
constexpr u32 kTopRow = 4, kTeamCount = 8, kLeagueRow = 3;
constexpr u32 kLeaguePressed = 0x8047D298;  // player 1's buttons pressed this frame
constexpr gekko::u16 kConfirm = 0x100, kBack = 0x40;
// Home and away (the league only): each pair meets twice, the second time
// with the other at home. Chosen on the league's first screen (lever up or
// down: its rows above the league's, the ghosts' in the game, say so); the
// table's rounds are then laid out a second time with the places swapped as
// the table first comes (legs_frame). Kept until the program ends.
bool g_home_away = false;
bool g_legs_done = false;
// The champion's ceremony (ceremony_frame): 0 not yet in this match, 1 its
// end seen (the champion's side found, -1 none), 2-6 waiting, 7 asked for or passed.
int g_ceremony = 0, g_ceremony_side = -1;
u8 g_ceremony_byte = 0;  // the match's +0x1C before the ceremony
int g_top_frames = 0, g_toggled_at = -100;  // frames on the first screen, the last change's
constexpr u32 kTopRowTexts[2] = {0x80262760, 0x80262774};  // the rows 1 and 2 (20 and 28 bytes)
constexpr u32 kTopHint = vs4_menus::kLeagueText + 0xC00, kTopHintRoom = 0x40;  // ours: the league's hint (top_hint)
bool g_texts_done = false;
bool g_menu_shown = false;  // since the title: the main menu was shown (or left for the Arcade Cup)
bool g_menu_music_due = false;  // the main menu has come back from the league's mode (menu_music_due)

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
  // The main menu's entries: ARCADE CUP, FREE CUP, EXHIBITION, RANDOM
  // SELECTION, SCENARIO, PENALTIES, TOURNAMENT (the league's), LEAGUE, QUIT.
  std::memset(base + kExhibitionText, 0, 0x180);
  auto text = [&](u32 at, const char* t) { std::memcpy(base + at, t, std::strlen(t)); };
  text(kExhibitionText, "EXHIBITION");
  text(kExhibitionHelp, "One match: any two teams, player or COM.");
  text(kPenaltiesText, "PENALTIES");
  text(kPenaltiesHelp, "A penalty shoot-out: any two teams.");
  text(kTournamentText, "TOURNAMENT");
  text(kTournamentHelp, "A knock-out cup of 4 or 8 teams.");
  text(kFreeCupHelp, "16 teams, no play-off. Lever left/right: COM level.");
  std::memset(base + kRandomText, 0, 0x80);
  text(kRandomText, "RANDOM SELECTION");
  text(kRandomHelp, "Squads drawn from the world's players.");
  std::memset(base + kScenarioText, 0, 0x80);
  text(kScenarioText, "SCENARIOS");
  text(kScenarioHelp, "Play famous matches and situations.");
  auto entry = [&](u32 index, u32 game_index) {
    std::memcpy(base + kMenuEntries + index * kMenuEntrySize, base + kGameMenuEntries + game_index * kMenuEntrySize, kMenuEntrySize);
  };
  entry(0, 0);  // ARCADE CUP
  entry(1, 0);  // FREE CUP: the Arcade Cup's, our texts
  entry(2, 1);  // EXHIBITION: the league's, our texts
  entry(3, 1);  // RANDOM SELECTION: the league's, our texts (random_menu.h)
  entry(4, 1);  // SCENARIO: the league's, our texts (scenario.h)
  entry(5, 1);  // PENALTIES: the league's, our texts
  entry(6, 1);  // TOURNAMENT: the league's, our texts
  entry(7, 1);  // LEAGUE
  entry(8, 2);  // QUIT
  auto texts = [&](u32 index, u32 text_at, u32 help_at) {
    ppc::store_be<u32>(base + kMenuEntries + index * kMenuEntrySize, text_at);
    ppc::store_be<u32>(base + kMenuEntries + index * kMenuEntrySize + 4, help_at);
  };
  texts(kFreeCupEntry, kFreeCupText, kFreeCupHelp);
  texts(kExhibitionEntry, kExhibitionText, kExhibitionHelp);
  texts(kPenaltiesEntry, kPenaltiesText, kPenaltiesHelp);
  texts(kTournamentEntry, kTournamentText, kTournamentHelp);
  texts(kRandomEntry, kRandomText, kRandomHelp);
  texts(kScenarioEntry, kScenarioText, kScenarioHelp);
}


// Whose controls play the league's match (ports_swapped): the player who
// went on from the table, and the human side of the match chosen there.
constexpr u32 kTableHold = 90;  // frames the table takes no button as it comes (1.5 s)
constexpr u32 kExhibitionTableFrames = 1;  // the exhibition's table goes on after these
constexpr gekko::u16 kAnyButton = 0x1000 | 0x400 | 0x200 | 0x100;
std::atomic<bool> g_swapped{false};
std::atomic<bool> g_quit{false};  // the main menu's QUIT chosen
int g_starter = 0;         // the player (0, 1) who last pressed a button on the table
int g_human_side = -1;     // the next match's side a person plays (-1 none or both)
u32 g_table_frames = 0;    // since the table came
u32 g_screen_before = 0;

}  // namespace

// The league's next match (its table's round and match, as fn_8017F904
// reads them): whether a person plays each side (its place's +8 0, as
// fn_80160EBC reads it when it sets the match's controllers).
bool next_match_people(const u8* base, bool people[2]) {
  if (ppc::load_be<u32>(base + kMode) != kLeague) return false;
  const u32 league = ppc::load_be<u32>(base + kLeagueRecord);
  if (!league) return false;
  const u32 table = ppc::load_be<u32>(base + league + kTable);
  const u32 places = ppc::load_be<u32>(base + league + kPlaces);
  if (!table || !places || ppc::load_be<u32>(base + table + kAllPlayed)) return false;
  const u32 fixture = table + kFixtures + ppc::load_be<u32>(base + table + kRound) * kRoundSize +
                      ppc::load_be<u32>(base + table + kRoundMatch) * kFixtureSize;
  for (u32 side = 0; side < 2; ++side) {
    const int place = static_cast<gekko::s8>(base[fixture + side]);
    if (place < 0 || place >= 8) return false;
    people[side] = ppc::load_be<u32>(base + places + static_cast<u32>(place) * kPlaceSize + kPlaceCom) == 0;
  }
  return true;
}

namespace {

// The next match's side a person plays: -1 if none or both.
int next_human_side(const u8* base) {
  bool people[2];
  if (!next_match_people(base, people) || people[0] == people[1]) return -1;
  return people[0] ? 0 : 1;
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

// Exhibition (see g_exhibition), each frame in the league's mode.
void exhibition_frame(u8* base) {
  const u32 screen = ppc::load_be<u32>(base + kScreen);
  const u32 league = ppc::load_be<u32>(base + kLeagueRecord);
  const u32 before = g_exhibition_screen_before;
  g_exhibition_screen_before = screen;
  if (!league) return;
  auto press = [&](gekko::u16 button) {
    ppc::store_be<gekko::u16>(base + kLeaguePressed, static_cast<gekko::u16>(ppc::load_be<gekko::u16>(base + kLeaguePressed) | button));
  };
  if (screen == kLeagueTopScreen) {
    if (before == kTeamChoiceScreen) {
      press(kBack);  // backed out of the team choice: to the main menu
    } else {
      ppc::store_be<u32>(base + league + kTopRow, kLeagueRow);
      ppc::store_be<u32>(base + league + kTeamCount, 2);
      press(kConfirm);
    }
  } else if (screen == kGameScreen && g_penalties) {
    // The match begins (its first state: the teams' huddles, 1 or 2): the
    // shoot-out at once, without huddles, faces and kick-off.
    const u32 state = ppc::load_be<u32>(base + kPlayState);
    if (state >= kMatchOpening && state <= kNormalPlay && !g_shoot_out_asked) {
      ppc::store_be<u32>(base + kPlayRequest, kPkBattle);
      g_shoot_out_asked = true;
    }
  } else if (screen == kTableScreen) {
    g_shoot_out_asked = false;
    const u32 table = ppc::load_be<u32>(base + league + kTable);
    // SCENARIO: its result and list there (the table played) instead.
    if (vs4_scenario::on()) {
      if (g_scenario_go && !g_random_pressed && !(table && ppc::load_be<u32>(base + table + kAllPlayed)))
        press(0x200), g_random_pressed = true;
    } else if (table && ppc::load_be<u32>(base + table + kAllPlayed)) {
      ppc::store_be<u32>(base + kNextMode, kStartMenu);
    }
    // Its one match's table is not shown: on to the match-ups at once (a
    // short pass: play, or watch). RANDOM SELECTION's screens first.
    else if (vs4_random_menu::on()) {
      if (g_random_done && !g_random_pressed) press(0x200), g_random_pressed = true;
    } else if (g_table_frames == kExhibitionTableFrames) press(0x200);
  } else if (screen != kTableScreen) {
    g_random_pressed = false;
  }
}

// The league's first screen's line (kTexts): LEAGUE, or TOURNAMENT.
void cup_texts(u8* base, bool cup) {
  static bool shown = false;
  if (cup == shown) return;
  shown = cup;
  // Each must fit its room (64 and 24 bytes, the zero included).
  const char* chosen = cup ? "CUP /bcffff00/</bcffffff/ %2d TEAMS /bcffff00/>/bcffffff/\n\n"
                           : "LEAGUE /bcffff00/</bcffffff/ %2d TEAMS /bcffff00/>/bcffffff/\n\n";
  const char* plain = cup ? "CUP      %2d TEAMS  \n\n" :"LEAGUE   %2d TEAMS  \n\n";
  std::memset(base + 0x80262790u, 0, 63);
  std::memcpy(base + 0x80262790u, chosen, std::strlen(chosen));
  std::memset(base + 0x802627D0u, 0, 23);
  std::memcpy(base + 0x802627D0u, plain, std::strlen(plain));
}

// Tournament (see g_tournament), each frame in the league's mode.
void tournament_frame(u8* base) {
  const u32 screen = ppc::load_be<u32>(base + kScreen);
  const u32 league = ppc::load_be<u32>(base + kLeagueRecord);
  if (!league) return;
  if (screen == kLeagueTopScreen) {
    // Its line says TOURNAMENT (put back for the league by cup_texts).
    cup_texts(base, true);
    // Only 4 or 8 teams: a step from 4 goes to 8 and back.
    const u32 count = ppc::load_be<u32>(base + league + kTeamCount);
    const u32 now = count <= 4 ? 4 : count >= 8 ? 8 : (g_cup_last_count == 4 ? 8 : 4);
    ppc::store_be<u32>(base + league + kTeamCount, now);
    g_cup_last_count = now;
    g_cup_set_up = false;
  } else if (screen == kTableScreen && !g_cup_set_up) {
    const u32 table = ppc::load_be<u32>(base + league + kTable);
    if (!table) return;
    g_cup_teams = static_cast<int>(ppc::load_be<u32>(base + league + kTeamCount));
    if (g_cup_teams != 4 && g_cup_teams != 8) return;
    ppc::store_be<u32>(base + table + kTableRounds, g_cup_teams == 8 ? 3 : 2);
    ppc::store_be<u32>(base + table + kTableRoundMatches, static_cast<u32>(g_cup_teams / 2));
    ppc::store_be<u32>(base + table + kRound, 0);
    ppc::store_be<u32>(base + table + kRoundMatch, 0);
    for (u32 r = 0; r < 3; ++r)
      for (u32 m = 0; m < 4; ++m) std::memset(base + table + kFixtures + r * kRoundSize + m * kFixtureSize, 0, kFixtureSize);
    for (int m = 0; m < g_cup_teams / 2; ++m) {
      const u32 f = table + kFixtures + static_cast<u32>(m) * kFixtureSize;
      base[f] = static_cast<u8>(2 * m);
      base[f + 1] = static_cast<u8>(2 * m + 1);
    }
    g_cup_set_up = true;
    g_last_winner_side = -1;
    std::fprintf(stderr, "[vs4] tournament: %d teams\n", g_cup_teams);
  }
}

}  // namespace

bool quit_wanted() { return g_quit.load(std::memory_order_relaxed); }

std::atomic<bool> g_back_pressed{false};
void back_pressed() { g_back_pressed.store(true, std::memory_order_relaxed); }

bool exhibition() { return g_exhibition; }

bool penalties() { return g_exhibition && g_penalties; }

bool tournament() { return g_tournament; }

bool free_cup() { return g_free_cup; }

int random_level() {
  static std::mt19937 random{std::random_device{}()};
  return std::uniform_int_distribution<int>(0, kRandomComLevel - 1)(random);
}

namespace {

// The SEGA CUP's list (league.h): the bracket's 16 slots (the cup's record at
// r13-0x7FB0, +0x2D a team each, in the bracket's order: the left column top
// to bottom, then the right), each one's level (as g_sega_level), the
// player's slot (left out of the list) and the team chosen in it.
constexpr u32 kCupRecordAt = kR13 - 0x7FB0, kCupRound = 4, kCupTeams = 0x2D;
constexpr u32 kMatchAt = kR13 - 0xC10, kScreenAt = kR13 - 0xCF4;
constexpr u32 kArcadeMode = 4, kTourMap = 24;
constexpr u32 kSegaLabels = vs4_menus::kSegaText, kSegaLabelSize = 0x20;  // 16
constexpr u32 kSegaTeamLine = kSegaLabels + 0x200, kSegaHelpLine = kSegaLabels + 0x280;  // 0x80 each
constexpr u32 kSegaCursorAt = kSegaLabels + 0x3F8, kSegaListLevelAt = kSegaLabels + 0x3FC;  // words
constexpr u32 kSegaCountries = kR13 - 0x360, kSegaCountrySize = 0x6F;  // a country's name at +0x16
constexpr const char* kSegaYellow = "/bcffe028/";
constexpr const char* kSegaWhite = "/bcffffff/";
bool g_sega_list = false, g_sega_list_done = false, g_sega_list_made = false;
int g_sega_cursor = 0;
int g_sega_player_slot = -1;
int g_sega_slot_team[16] = {};
int g_sega_slot_level[16] = {};

int level_of(int code) {
  if (code <= 0 || code >= kSegaLevels) return -1;
  return code == kSegaLevels - 1 ? random_level() : code - 1;
}

int player_team(const u8* base) {
  const u32 match = ppc::load_be<u32>(base + kMatchAt);
  if (!match) return -1;
  const u32 side = base[match + 0xC] & 1u;
  return static_cast<gekko::s8>(base[match + 0x1D + 0x18 * side]);
}

// The list's entries: the slots but the player's.
int slot_of(int entry) {
  int n = 0;
  for (int slot = 0; slot < 16; ++slot) {
    if (slot == g_sega_player_slot) continue;
    if (n++ == entry) return slot;
  }
  return -1;
}

}  // namespace

int sega_cup_level(int team) {
  if (g_sega_list_made && team >= 0)
    for (int slot = 0; slot < 16; ++slot)
      if (g_sega_slot_team[slot] == team) return level_of(g_sega_slot_level[slot]);
  return level_of(g_sega_level);
}

void sega_cup_new() { g_sega_list = g_sega_list_done = g_sega_list_made = false; }

bool sega_list_open(u8* base) {
  const u32 cup = ppc::load_be<u32>(base + kCupRecordAt);
  const bool open = g_free_cup && !g_sega_list_done && cup && ppc::load_be<u32>(base + kMatchAt) &&
                    ppc::load_be<u32>(base + kMode) == kArcadeMode &&
                    ppc::load_be<u32>(base + kScreenAt) == kTourMap && base[cup + kCupRound] == 1;
  if (!open) {
    if (g_sega_list) g_sega_list_done = true;
    g_sega_list = false;
    return false;
  }
  if (!g_sega_list) {
    g_sega_list = g_sega_list_made = true;
    const int player = player_team(base);
    g_sega_player_slot = -1;
    for (int slot = 0; slot < 16; ++slot) {
      g_sega_slot_team[slot] = static_cast<gekko::s8>(base[cup + kCupTeams + static_cast<u32>(slot)]);
      g_sega_slot_level[slot] = g_sega_level;
      if (g_sega_player_slot < 0 && g_sega_slot_team[slot] == player) g_sega_player_slot = slot;
    }
    // The cursor first on the first opponent (the player's slot's pair).
    const int first = g_sega_player_slot >= 0 ? g_sega_player_slot ^ 1 : 0;
    g_sega_cursor = first - (g_sega_player_slot >= 0 && first > g_sega_player_slot ? 1 : 0);
    std::fprintf(stderr, "[vs4] sega cup: the list of its COM teams' levels (player's slot %d)\n", g_sega_player_slot);
  }
  return true;
}

int sega_list_count() { return g_sega_player_slot >= 0 ? 15 : 16; }

u32 sega_list_cursor_at(u8* base) {
  ppc::store_be<u32>(base + kSegaCursorAt, static_cast<u32>(g_sega_cursor));
  return kSegaCursorAt;
}

u32 sega_list_level_at(u8* base) {
  const int slot = slot_of(g_sega_cursor);
  ppc::store_be<u32>(base + kSegaListLevelAt, static_cast<u32>(slot >= 0 ? g_sega_slot_level[slot] : 0));
  return kSegaListLevelAt;
}

void after_sega_list(u8* base, bool cursor_moved) {
  if (cursor_moved) {
    g_sega_cursor = std::clamp(static_cast<int>(ppc::load_be<u32>(base + kSegaCursorAt)), 0, sega_list_count() - 1);
    return;
  }
  const int slot = slot_of(g_sega_cursor);
  if (slot >= 0)
    g_sega_slot_level[slot] = std::clamp(static_cast<int>(ppc::load_be<u32>(base + kSegaListLevelAt)), 0, kSegaLevels - 1);
}

namespace {

int g_sega_com_team = -1;
u32 g_sega_com_at = 0, g_sega_com_arcade = 0;

void put_com_level(u8* base) {
  if (!g_sega_com_at) return;
  const int level = sega_cup_level(g_sega_com_team);
  ppc::store_be<u32>(base + g_sega_com_at, level >= 0 ? static_cast<u32>(level) : g_sega_com_arcade);
  std::fprintf(stderr, "[vs4] sega cup: COM team %d, level %d\n", g_sega_com_team,
               static_cast<int>(ppc::load_be<u32>(base + g_sega_com_at)));
}

}  // namespace

void sega_com_made(u8* base, int team, u32 at) {
  g_sega_com_team = team;
  g_sega_com_at = at;
  g_sega_com_arcade = ppc::load_be<u32>(base + at);
  put_com_level(base);
}

void close_sega_list(u8* base) {
  if (!g_sega_list) return;
  g_sega_list_done = true;
  put_com_level(base);
  std::string levels;
  for (int slot = 0; slot < 16; ++slot) levels += " " + std::to_string(g_sega_slot_team[slot]) + ":" + std::to_string(g_sega_slot_level[slot]);
  std::fprintf(stderr, "[vs4] sega cup: kick-off, levels (team:choice)%s\n", levels.c_str());
}

bool sega_list_shown() { return g_sega_list && !g_sega_list_done; }

std::vector<SegaText> sega_list_texts(u8* base) {
  std::vector<SegaText> texts;
  if (!sega_list_shown()) return texts;
  const u32 countries = ppc::load_be<u32>(base + kSegaCountries);
  auto put = [&](u32 at, u32 size, const std::string& s) {
    std::memset(base + at, 0, size);
    std::memcpy(base + at, s.data(), std::min<std::size_t>(s.size(), size - 1));
  };
  auto short_level = [](int code) {
    return code == 0 ? std::string("ARC") : code == kSegaLevels - 1 ? std::string("RND") : "LV" + std::to_string(code - 1);
  };
  auto long_level = [](int code) {
    return code == 0 ? std::string("ARCADE") : code == kSegaLevels - 1 ? std::string("RANDOM") : "LEVEL " + std::to_string(code - 1);
  };
  const int chosen = slot_of(g_sega_cursor);
  for (int slot = 0; slot < 16; ++slot) {
    if (slot == g_sega_player_slot) continue;
    const u32 at = kSegaLabels + static_cast<u32>(slot) * kSegaLabelSize;
    put(at, kSegaLabelSize, std::string(slot == chosen ? kSegaYellow : kSegaWhite) + short_level(g_sega_slot_level[slot]));
    texts.push_back({slot < 8 ? 212.0f : 584.0f, 96.0f + 38.0f * static_cast<float>(slot % 8), at, true});
  }
  if (chosen >= 0) {
    const int team = g_sega_slot_team[chosen];
    std::string name = countries && team >= 0 && team < 128
                           ? std::string(reinterpret_cast<const char*>(base + countries + static_cast<u32>(team) * kSegaCountrySize + 0x16))
                           : std::string();
    for (char& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    put(kSegaTeamLine, 0x80, std::string(kSegaYellow) + name + kSegaWhite + "   COM: " + long_level(g_sega_slot_level[chosen]));
    texts.push_back({320.0f, 392.0f, kSegaTeamLine, true});
  }
  put(kSegaHelpLine, 0x80, "Lever: team / COM level.  Start: kick off.");
  texts.push_back({320.0f, 416.0f, kSegaHelpLine, true});
  return texts;
}

u32 sega_level_at(u8* base) {
  if (ppc::load_be<u32>(base + kMode) != kStartMenu || base[kMenuCursor] != kFreeCupEntry) return 0;
  ppc::store_be<u32>(base + kSegaLevelAt, static_cast<u32>(g_sega_level));
  return kSegaLevelAt;
}

namespace {

std::string g_sega_file;  // where the main menu's SEGA CUP level is kept (set_user_dir)

std::string sega_level_name(int code) {
  return code == 0 ? "\"arcade\"" : code == kSegaLevels - 1 ? "\"random\"" : std::to_string(code - 1);
}

void save_sega_level() {
  if (g_sega_file.empty()) return;
  const std::filesystem::path path = os::utf8_path(g_sega_file), temp = os::utf8_path(g_sega_file + ".new");
  const std::string text = "# The SEGA CUP's COM level as chosen in the main menu: \"arcade\", 0 to 4 or \"random\".\n"
                           "com_level = " + sega_level_name(g_sega_level) + "\n";
  bool written = false;
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    written = out && out.write(text.data(), static_cast<std::streamsize>(text.size())) && out.flush();
  }
  if (written) {
    std::error_code error;
    std::filesystem::rename(temp, path, error);
    if (!error) return;
  }
  std::fprintf(stderr, "[vs4] sega cup: its level could not be saved (%s)\n", g_sega_file.c_str());
}

}  // namespace

void set_user_dir(const std::string& user_dir) {
  if (!g_sega_file.empty()) return;  // read once, at start-up
  g_sega_file = user_dir + "/sega_cup_vs4.toml";
  std::ifstream in(os::utf8_path(g_sega_file), std::ios::binary);
  std::string s;
  while (std::getline(in, s)) {
    if (s.rfind("com_level", 0) != 0) continue;
    const std::size_t eq = s.find('=');
    if (eq == std::string::npos) continue;
    std::string value;
    for (char c : s.substr(eq + 1))
      if (!std::isspace(static_cast<unsigned char>(c)) && c != '"') value += c;
    if (value == "arcade") g_sega_level = 0;
    else if (value == "random") g_sega_level = kSegaLevels - 1;
    else if (value.size() == 1 && value[0] >= '0' && value[0] <= '4') g_sega_level = value[0] - '0' + 1;
    else std::fprintf(stderr, "[vs4] sega cup: unknown com_level \"%s\" in %s\n", value.c_str(), g_sega_file.c_str());
  }
}

void after_sega_level(u8* base) {
  const int level = std::clamp(static_cast<int>(ppc::load_be<u32>(base + kSegaLevelAt)), 0, kSegaLevels - 1);
  if (level == g_sega_level) return;
  g_sega_level = level;
  save_sega_level();
}

namespace {

void put_sega_text(u8* base) {
  std::string level = g_sega_level == 0                ? "ARCADE"
                      : g_sega_level == kSegaLevels - 1 ? "RANDOM"
                                                        : "LEVEL " + std::to_string(g_sega_level - 1);
  const std::string line = "SEGA CUP  < " + level + " >";
  std::memset(base + kFreeCupText, 0, 0x20);
  std::memcpy(base + kFreeCupText, line.data(), std::min<std::size_t>(line.size(), 0x1F));
}

}  // namespace

void before_advance(u8* base, u32 table) {
  if (!g_tournament || !g_cup_set_up) return;
  const int round = static_cast<int>(ppc::load_be<u32>(base + table + kRound));
  const int match = static_cast<int>(ppc::load_be<u32>(base + table + kRoundMatch));
  const int rounds = g_cup_teams == 8 ? 3 : 2;
  const int matches = (g_cup_teams / 2) >> round;
  if (round < 0 || round >= rounds || match < 0 || match >= matches) return;
  const u32 f = table + kFixtures + static_cast<u32>(round) * kRoundSize + static_cast<u32>(match) * kFixtureSize;
  // The winner: by the goals, else (level: penalties) by the match's result.
  const int goals[2] = {static_cast<gekko::s8>(base[f + 4]), static_cast<gekko::s8>(base[f + 5])};
  // A simulated match level (no penalties played): a coin decides.
  static unsigned coin = 0x9E3779B9u;
  coin = coin * 1664525u + 1013904223u;
  const int side = goals[0] > goals[1]   ? 0
                   : goals[1] > goals[0] ? 1
                   : g_last_winner_side >= 0 ? g_last_winner_side
                                             : static_cast<int>((coin >> 16) & 1);
  g_cup_winners[round][match] = static_cast<gekko::s8>(base[f + side]);
  g_last_winner_side = -1;
  std::fprintf(stderr, "[vs4] tournament: round %d match %d, %d:%d, winner place %d\n", round, match, goals[0], goals[1],
               g_cup_winners[round][match]);
  if (match + 1 < matches) return;  // the round goes on
  // The round is over: on to the next (its matches set up), or, after the
  // final, all played.
  ppc::store_be<u32>(base + table + kRoundMatch, ppc::load_be<u32>(base + table + kTableRoundMatches) - 1);
  if (round + 1 >= rounds) {
    ppc::store_be<u32>(base + table + kRound, ppc::load_be<u32>(base + table + kTableRounds) - 1);
    return;
  }
  for (int m = 0; m < matches / 2; ++m) {
    const u32 n = table + kFixtures + static_cast<u32>(round + 1) * kRoundSize + static_cast<u32>(m) * kFixtureSize;
    std::memset(base + n, 0, kFixtureSize);
    base[n] = static_cast<u8>(g_cup_winners[round][2 * m]);
    base[n + 1] = static_cast<u8>(g_cup_winners[round][2 * m + 1]);
  }
}

bool ports_swapped() { return g_swapped.load(std::memory_order_relaxed); }

void state(hw::StateIO& io) {
  io(g_skip_pending);
  io(g_skip_whole);
  io(g_skip_score);
  io(g_menu_shown);
  io(g_free_cup);
  io(g_sega_level);
  io(g_sega_list);
  io(g_sega_list_done);
  io(g_sega_list_made);
  io(g_sega_cursor);
  io(g_sega_player_slot);
  io(g_sega_com_team);
  io(g_sega_com_at);
  io(g_sega_com_arcade);
  for (int& team : g_sega_slot_team) io(team);
  for (int& level : g_sega_slot_level) io(level);
  bool swapped = g_swapped.load(std::memory_order_relaxed);
  io(swapped);
  g_swapped.store(swapped, std::memory_order_relaxed);
  io(g_starter);
  io(g_human_side);
  io(g_table_frames);
  io(g_screen_before);
  io(g_home_away);
  io(g_legs_done);
  io(g_ceremony);
  io(g_ceremony_side);
  io(g_ceremony_byte);
}

// The league's first screen's rows above its own (home and away), and the
// second legs once its table comes.
void legs_frame(u8* base) {
  const u32 screen = ppc::load_be<u32>(base + kScreen);
  const u32 league = ppc::load_be<u32>(base + kLeagueRecord);
  const bool plain = !g_tournament && !g_exhibition;
  if (screen == kLeagueTopScreen) {
    g_legs_done = false;
    ++g_top_frames;
    // The rows above the league's stay empty; its hint comes below it
    // (top_hint).
    put_text(base, kTopRowTexts[0], 20, "\n\n");
    put_text(base, kTopRowTexts[1], 28, "\n\n");
    put_text(base, kTopHint, kTopHintRoom,
             g_home_away ? "\n\n\nHOME AND AWAY: YES\n\nLEVER UP/DOWN\n" : "\n\n\nHOME AND AWAY: NO\n\nLEVER UP/DOWN\n");
    return;
  }
  g_top_frames = 0, g_toggled_at = -100;  // counted anew for each visit
  if (screen != kTableScreen || g_legs_done || !plain || !league) return;
  g_legs_done = true;
  if (!g_home_away) return;
  const u32 table = ppc::load_be<u32>(base + league + kTable);
  if (!table) return;
  const u32 rounds = ppc::load_be<u32>(base + table + kTableRounds);
  const u32 matches = ppc::load_be<u32>(base + table + kTableRoundMatches);
  if (rounds == 0 || 2 * rounds * kRoundSize > 0x2FACu - kFixtures  /* the tallies follow */ || matches * kFixtureSize > kRoundSize) return;
  for (u32 r = 0; r < rounds; ++r)
    for (u32 m = 0; m < matches; ++m) {
      const u32 from = table + kFixtures + r * kRoundSize + m * kFixtureSize;
      const u32 to = table + kFixtures + (rounds + r) * kRoundSize + m * kFixtureSize;
      std::memset(base + to, 0, kFixtureSize);
      base[to] = base[from + 1];
      base[to + 1] = base[from];
    }
  ppc::store_be<u32>(base + table + kTableRounds, 2 * rounds);
  std::fprintf(stderr, "[vs4] league: home and away, %u rounds of %u matches\n", 2 * rounds, matches);
}

void on_frame(u8* base) {
  if (!g_texts_done) {
    g_texts_done = true;
    put_texts(base);
  }
  const u32 mode = ppc::load_be<u32>(base + kMode);
  // RANDOM SELECTION's screens on the table take its buttons first.
  if (mode == kLeague && vs4_random_menu::on()) g_random_done = vs4_random_menu::frame(base);
  else if (mode == kStartMenu || mode == kTitle) vs4_random_menu::leave(base);
  // SCENARIO's screens likewise (scenario.h).
  if (mode == kLeague && vs4_scenario::on()) g_scenario_go = vs4_scenario::frame(base);
  else if (mode == kStartMenu || mode == kTitle) vs4_scenario::leave(base);
  track_ports(base, mode);
  static u32 mode_before = 0;
  ++g_menu_frames;
  if (mode != mode_before) {
    g_menu_frames = 0;
    if (mode == kStartMenu && mode_before == kLeague) g_menu_music_due = true;
    mode_before = mode;
  }
  if (mode == kStartMenu) {
    // Back from an entry's screens: the cursor on that entry (the menu puts
    // it on its first as it begins).
    if (g_backed_out && g_menu_entry >= 0 && g_menu_frames < 3) base[kMenuCursor] = static_cast<u8>(g_menu_entry);
    if (g_menu_frames >= 3) g_backed_out = false;
    put_sega_text(base);
    // Its buttons (8047D3A0 +8, pressed): 0x100 chooses, 0x200 goes back to
    // the title. A short pass (0x200), which chooses everywhere else,
    // chooses here too. Its third entry (the cursor, 80684310: 2), the
    // game's "back to the title", is "QUIT": chosen, the program ends
    // (quit_wanted), the game does not go to the title.
    gekko::u16 pressed = ppc::load_be<gekko::u16>(base + kMenuPressed);
    if (pressed & 0x200) pressed = static_cast<gekko::u16>((pressed & ~0x200) | 0x100);
    if (pressed & 0x100) {
      // Each entry chosen says anew whether an exhibition follows.
      const u8 entry = base[kMenuCursor];
      g_menu_entry = entry;
      g_exhibition = entry == kExhibitionEntry || entry == kPenaltiesEntry || entry == kRandomEntry || entry == kScenarioEntry;
      vs4_random_menu::choose(entry == kRandomEntry);
      vs4_scenario::choose(entry == kScenarioEntry);
      g_penalties = entry == kPenaltiesEntry;
      g_shoot_out_asked = false;
      g_tournament = entry == kTournamentEntry;
      g_free_cup = entry == kFreeCupEntry;
      g_cup_set_up = false;
      // EXHIBITION: "Exhibition match" at once, as the match-up says it;
      // PENALTIES "PK match", as the shoot-out's start may; TOURNAMENT and
      // LEAGUE "VS4 championship"; RANDOM SELECTION "Special match" (as the
      // game says it before a special match). The others have none.
      g_menu_call = entry == kExhibitionEntry                             ? kExhibitionCall
                    : entry == kRandomEntry || entry == kScenarioEntry    ? kSpecialMatchCall
                    : entry == kPenaltiesEntry                            ? kPkMatchCall
                    : entry == kTournamentEntry || entry == kLeagueEntry ? kChampionshipCall
                                                                          : 0;
    }
    if ((pressed & 0x100) && base[kMenuCursor] == kQuitEntry) {
      pressed = static_cast<gekko::u16>(pressed & ~0x100);
      if (!g_quit.exchange(true)) std::fprintf(stderr, "[vs4] main menu: QUIT\n");
    }
    ppc::store_be<gekko::u16>(base + kMenuPressed, pressed);
  }
  // Y / Triangle: back (back_pressed). In the league's first screen and its
  // team choice the game's own back (a step back; from the first screen,
  // as from the exhibition's, to the main menu); in the team selection the
  // Arcade and the Sega Cup begin with, to the main menu as at start-up.
  if (g_back_pressed.exchange(false, std::memory_order_relaxed)) {
    const u32 screen = ppc::load_be<u32>(base + kScreen);
    if (mode == kLeague && (screen == kLeagueTopScreen || screen == kTeamChoiceScreen)) {
      ppc::store_be<gekko::u16>(base + kLeaguePressed,
                                static_cast<gekko::u16>(ppc::load_be<gekko::u16>(base + kLeaguePressed) | kBack));
      std::fprintf(stderr, "[vs4] league: back (screen %u)\n", screen);
      g_backed_out = true;
    } else if (mode == kSelector && screen == kSelectCountry && g_menu_shown) {
      std::fprintf(stderr, "[vs4] team selection: back to the main menu (asked %u)\n", ppc::load_be<u32>(base + kNextMode));
      ppc::store_be<u32>(base + kNextMode, kStartMenu);
      g_backed_out = true;
    }
  }
  if (mode == kLeague && g_exhibition) exhibition_frame(base);
  if (mode == kLeague && g_tournament) tournament_frame(base);
  else if (mode == kLeague) cup_texts(base, false);
  if (mode == kLeague) legs_frame(base);
  if (mode == kTitle) {
    g_menu_shown = false;
    g_exhibition = g_penalties = g_tournament = g_free_cup = false;
    vs4_random_menu::choose(false);
    vs4_scenario::choose(false);
  } else if (mode == kSelector && !g_menu_shown && ppc::load_be<u32>(base + kScreen) == kSelectCountry) {
    // The team selection has set up the players: on to the main menu.
    g_menu_shown = true;
    ppc::store_be<u32>(base + kNextMode, kStartMenu);
  }
}

bool after_step(u8* base, u32 steps) {
  g_choice_steps = steps;
  if (g_taken_shown) {
    g_taken_shown = false;
    put_text(base, kChooseHint, kChooseHintRoom, "Choose a country.");
  }
  if (ppc::load_be<u32>(base + steps + 4) != kStepGhost) return false;
  const u32 row = ppc::load_be<u32>(base + steps + 0xC) + ppc::load_be<u32>(base + steps + 8) * kRowSize;
  ppc::store_be<u32>(base + row + kRowGhost, kGhostNone);
  std::memset(base + row + kGhostName, 0, kGhostNameSize);
  return true;
}

int choice_teams(const u8* base, int teams[8]) {
  if (!g_choice_steps || ppc::load_be<u32>(base + kMode) != kLeague || ppc::load_be<u32>(base + kScreen) != kTeamChoiceScreen)
    return 0;
  const u32 rows = ppc::load_be<u32>(base + g_choice_steps + 0xC);
  const u32 current = ppc::load_be<u32>(base + g_choice_steps + 8);
  if (!rows || current > 8) return 0;
  const int shown = std::min(8, static_cast<int>(current) + 1);
  for (int r = 0; r < shown; ++r)
    teams[r] = static_cast<u32>(r) < current ? static_cast<int>(ppc::load_be<u32>(base + rows + static_cast<u32>(r) * kRowSize + kRowTeam)) : -1;
  return shown;
}

int choice_rows(const u8* base) {
  if (!g_choice_steps) return 0;
  return static_cast<int>(ppc::load_be<u32>(base + g_choice_steps + 0x10));
}

ChoiceGrid choice_grid(int rows) {
  rows = std::clamp(rows, 2, 8);
  constexpr int kTop = 64, kBottom = 244, kRow = 24;  // below TEAM SELECT, above the tables under it
  const int game_top = 104 - 12 * (rows - 2) - kRow / 2;
  const int top = std::max(game_top, kTop);
  const int row = std::min(kRow, (kBottom - top) / (rows + 1));
  return {top + row / 2, row};
}

bool team_taken(u8* base, int team) {
  if (team < 0 || (team >= kRandomFirst && team <= kRandomLast) || !g_choice_steps) return false;
  // RANDOM SELECTION: the team is only the kit (both sides may have it).
  if (vs4_random_menu::on()) return false;
  const u32 rows = ppc::load_be<u32>(base + g_choice_steps + 0xC);
  const u32 current = ppc::load_be<u32>(base + g_choice_steps + 8);
  if (!rows || current >= 8) return false;
  for (u32 r = 0; r < current; ++r) {
    if (static_cast<int>(ppc::load_be<u32>(base + rows + r * kRowSize + kRowTeam)) != team) continue;
    put_text(base, kChooseHint, kChooseHintRoom, "Taken: choose another one.");
    g_taken_shown = true;
    return true;
  }
  return false;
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
  if (now == kFirstWon || now == kSecondWon) g_last_winner_side = now == kFirstWon ? 0 : 1;
}

namespace {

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
  // The champion's ceremony comes (ceremony_frame: the match's end seen, a
  // champion's side found): its own call (CONGRATULATIONS) says it, the
  // two at once were muddled.
  if (g_ceremony >= 1 && g_ceremony_side >= 0) return kNoWinnerCall;
  return 0xA9040200;  // "Winner!"
}

u32 top_hint(const u8* base) {
  if (ppc::load_be<u32>(base + kMode) != kLeague || ppc::load_be<u32>(base + kScreen) != kLeagueTopScreen) return 0;
  return g_tournament || g_exhibition ? 0 : kTopHint;
}

bool menu_music_due(const u8*) {
  const bool due = g_menu_music_due;
  g_menu_music_due = false;
  return due;
}

bool person_skips(const u8* base) {
  const u32 match = ppc::load_be<u32>(base + kMatch);
  if (!match) return false;
  for (u32 player = 0; player < 2; ++player)
    if (ppc::load_be<u32>(base + match + player * kSide + kController) == kPerson &&
        (ppc::load_be<gekko::u16>(base + kPressed + player * 0x14) & kSkipButtons))
      return true;
  return false;
}

gekko::u16 skip_buttons(const u8* base) {
  const u32 match = ppc::load_be<u32>(base + kMatch);
  if (!match) return 0;
  gekko::u16 buttons = 0;
  for (u32 player = 0; player < 2; ++player)
    if (ppc::load_be<u32>(base + match + player * kSide + kController) == kPerson)
      buttons |= ppc::load_be<gekko::u16>(base + kPressed + player * 0x14) & kSkipButtons;
  return buttons;
}

bool ceremony_frame(u8* base);  // below

void before_match_frame(u8* base) {
  if (ppc::load_be<u32>(base + kMode) != kLeague) return;
  if (ceremony_frame(base)) return;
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

void after_top_cursor(u8* base, u32 at) {
  // The league's: a move up or down changes home and away.
  // (Once a move: the lever held repeats the cursor.)
  if (ppc::load_be<u32>(base + at) != kLeagueRow && !g_tournament && !g_exhibition &&
      g_top_frames > 5 && g_top_frames - g_toggled_at >= 20) {  // (on entry the game puts it on row 0)
    g_toggled_at = g_top_frames;
    g_home_away = !g_home_away;
    std::fprintf(stderr, "[vs4] league: home and away %s (row %u, frame %d)\n", g_home_away ? "on" : "off",
                 ppc::load_be<u32>(base + at), g_top_frames);
  }
  ppc::store_be<u32>(base + at, kLeagueRow);
}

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
constexpr const char* kGrey = "/bc909090/";
constexpr u32 kCupTexts = kCellText + 0xA00, kCupTextSize = 0x20;  // the bracket's (cup_bracket), 33 at most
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
  if (g_tournament && g_cup_set_up) {  // the cup's: the final's winner
    places[0] = g_cup_winners[g_cup_teams == 8 ? 2 : 1][0];
    return 1;
  }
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

int table_rows(const u8* base, TableRow rows[8]) {
  if (g_tournament) return 0;
  const u32 league = ppc::load_be<u32>(base + kLeagueRecord);
  const u32 table = table_of(base);
  const u32 list = league ? ppc::load_be<u32>(base + league + kPlaces) : 0;
  if (!table || !list) return 0;
  const int n = places_of(base, table);
  auto is_com = [&](int place) { return ppc::load_be<u32>(base + list + static_cast<u32>(place) * kPlaceSize + kPlaceCom) != 0; };
  int champions_list[8];
  const int champions_count = all_played(base, table) ? champion_places(base, champions_list) : 0;
  for (int row = 0; row < n; ++row) {
    const int place = place_at(base, table, row);
    TableRow& r = rows[row];
    r.team = static_cast<int>(ppc::load_be<u32>(base + list + static_cast<u32>(place) * kPlaceSize + kPlaceTeam));
    r.person = 0;
    if (!is_com(place)) {
      r.person = 1;
      for (int other = 0; other < place; ++other) r.person += is_com(other) ? 0 : 1;
    }
    r.first = row == 0 && tally(base, table, place, kPoints) > 0;
    r.champion = std::find(champions_list, champions_list + champions_count, place) != champions_list + champions_count;
  }
  return n;
}

// The table's pages (table_page_at): the page at a word of our texts.
constexpr u32 kTablePageAt = vs4_menus::kLeagueText + 0x1FFC;
constexpr u32 kFixtureTexts = vs4_menus::kLeagueText + 0x2000, kFixtureTextSize = 0x60, kFixtureTextCount = 96;  // to +0x4400
constexpr int kRoundsAPage = 7;

bool table_shown(const u8* base) {
  return !g_tournament && !g_exhibition && ppc::load_be<u32>(base + kMode) == kLeague &&
         ppc::load_be<u32>(base + kScreen) == kTableScreen && table_of(base) != 0;
}

bool home_cells_only(const u8* base) {
  return g_home_away && !g_tournament && !g_exhibition && ppc::load_be<u32>(base + kMode) == kLeague;
}

float match_word_v(const u8* base) {
  if (vs4_scenario::match_up_call() && ppc::load_be<u32>(base + kMode) == kLeague) return 172.5f;  // a scenario's final: FINALE
  if (ppc::load_be<u32>(base + kMode) == kLeague && g_exhibition && (vs4_random_menu::on() || vs4_scenario::on())) return 228.5f;  // SPECIAL MATCH
  if (ppc::load_be<u32>(base + kMode) != kLeague || g_exhibition) return -1;
  if (!g_tournament) return 214.5f;  // DIVISION
  const u32 table = table_of(base);
  const bool final = table && ppc::load_be<u32>(base + table + kRound) + 1 >= ppc::load_be<u32>(base + table + kRounds);
  return final ? 172.5f : 228.5f;  // FINALE, SPECIAL
}

u32 match_up_call(const u8* base) {
  constexpr u32 kRoundCalls[] = {0xA9021200, 0xA9021100, 0xA9021000, 0xA9020F00};  // final, semi, quarter, last 16
  if (const u32 call = vs4_scenario::match_up_call(); call && ppc::load_be<u32>(base + kMode) == kLeague) return call;  // its round
  if (ppc::load_be<u32>(base + kMode) == kLeague && g_exhibition && (vs4_random_menu::on() || vs4_scenario::on())) return kSpecialMatchCall;
  if (ppc::load_be<u32>(base + kMode) != kLeague || g_exhibition) return kExhibitionCall;
  if (!g_tournament) return 0;
  const u32 table = table_of(base);
  if (!table) return 0;
  const u32 round = ppc::load_be<u32>(base + table + kRound), rounds = ppc::load_be<u32>(base + table + kRounds);
  const u32 left = rounds > round ? rounds - round : 1;  // this one counted
  return kRoundCalls[std::min<u32>(left, 4) - 1];
}

int table_pages(const u8* base) {
  const u32 table = table_of(base);
  if (!table) return 1;
  const int rounds = std::clamp(static_cast<int>(ppc::load_be<u32>(base + table + kRounds)), 0, 62);
  return 2 + (rounds + kRoundsAPage - 1) / kRoundsAPage;  // the table, the fixtures, the statistics
}

bool stats_page(const u8* base) {
  const int page = table_page(base);
  return page > 0 && page == table_pages(base) - 1;
}

namespace {

// The statistics page's cells (fixtures_cells).
void stats_cells(u8* base, u32 table, u32 list, u32 countries, const std::function<u32(const std::string&)>& text,
                 std::vector<CupCell>& cells) {
  const int n = places_of(base, table);
  const int rounds = std::clamp(static_cast<int>(ppc::load_be<u32>(base + table + kRounds)), 0, 62);
  const int matches = std::clamp(static_cast<int>(ppc::load_be<u32>(base + table + kRoundMatches)), 0, 16);
  struct Stat {
    int played = 0, won = 0, drawn = 0, lost = 0, scored = 0, against = 0;
    std::string form;  // W D L, in order
  } stats[8];
  for (int r = 0; r < rounds; ++r)
    for (int m = 0; m < matches; ++m) {
      const u32 f = table + kFixtures + static_cast<u32>(r) * kRoundSize + static_cast<u32>(m) * kFixtureSize;
      if (ppc::load_be<u32>(base + f + kFixtureResult) == 0) continue;
      const int a = static_cast<gekko::s8>(base[f]), b = static_cast<gekko::s8>(base[f + 1]);
      if (a < 0 || a > 7 || b < 0 || b > 7) continue;
      const int ga = static_cast<gekko::s8>(base[f + 4]), gb = static_cast<gekko::s8>(base[f + 5]);
      for (const auto& [me, mine, theirs] : {std::tuple<int, int, int>{a, ga, gb}, {b, gb, ga}}) {
        Stat& s = stats[me];
        ++s.played;
        s.scored += mine;
        s.against += theirs;
        const char result = mine > theirs ? 'W' : mine < theirs ? 'L' : 'D';
        (result == 'W' ? s.won : result == 'L' ? s.lost : s.drawn) += 1;
        s.form += result;
      }
    }
  auto code = [&](int place) -> std::string {
    const int team = static_cast<int>(ppc::load_be<u32>(base + list + static_cast<u32>(place) * kPlaceSize + kPlaceTeam));
    if (!countries || team < 0 || team > 255 || (team >= 65 && team <= 71)) return "---";
    char c[4] = {};
    std::memcpy(c, base + countries + static_cast<u32>(team) * kCountrySize + kCountryCode, 3);
    return c[0] ? std::string(c) : std::string("---");
  };
  // The table's middle (x 320, y 210), rows of 28: TEAM, P W D L GF GA, FORM.
  constexpr int kRowH = 0x1C, kTeamW = 64, kNumW = 40, kFormW = 120;
  const int width = kTeamW + 6 * kNumW + kFormW;
  const int x0 = 320 - width / 2, y0 = 210 - (n + 1) * kRowH / 2;
  static constexpr const char* kHeads[] = {"P", "W", "D", "L", "GF", "GA"};
  cells.push_back({x0, y0, kTeamW, kRowH, text(std::string(kYellow) + "TEAM"), false});
  for (int c = 0; c < 6; ++c) cells.push_back({x0 + kTeamW + c * kNumW, y0, kNumW, kRowH, text(std::string(kYellow) + kHeads[c]), false});
  cells.push_back({x0 + kTeamW + 6 * kNumW, y0, kFormW, kRowH, text(std::string(kYellow) + "LAST 5"), false});
  for (int row = 0; row < n; ++row) {
    const int place = place_at(base, table, row);
    const Stat& s = stats[place];
    const int y = y0 + (row + 1) * kRowH;
    cells.push_back({x0, y, kTeamW, kRowH, text(code(place)), false});
    const int values[6] = {s.played, s.won, s.drawn, s.lost, s.scored, s.against};
    for (int c = 0; c < 6; ++c) cells.push_back({x0 + kTeamW + c * kNumW, y, kNumW, kRowH, text(std::to_string(values[c])), false});
    std::string form;
    const std::string last = s.form.size() > 5 ? s.form.substr(s.form.size() - 5) : s.form;
    for (char r : last) form += std::string(r == 'W' ? kYellow : r == 'L' ? "/bcff6060/" : kWhite) + r + " ";
    if (form.empty()) form = std::string(kGrey) + "-";
    cells.push_back({x0 + kTeamW + 6 * kNumW, y, kFormW, kRowH, text(form + kWhite), false});
  }
}

}  // namespace

int table_page(const u8* base) {
  if (!table_shown(base)) return 0;
  return std::clamp(static_cast<int>(ppc::load_be<u32>(base + kTablePageAt)), 0, table_pages(base) - 1);
}

u32 table_page_at(u8* base) {
  static bool was_shown = false;
  const bool shown = table_shown(base);
  if (shown && !was_shown) ppc::store_be<u32>(base + kTablePageAt, 0);  // the table first, each time
  was_shown = shown;
  if (!shown) return 0;
  ppc::store_be<u32>(base + kTablePageAt, static_cast<u32>(table_page(base)));
  return kTablePageAt;
}

bool fixtures_cells(u8* base, u32 league, std::vector<CupCell>& cells) {
  cells.clear();
  const int page = table_page(base);
  if (page == 0 || !league) return false;
  const u32 table = table_of(base);
  const u32 list = ppc::load_be<u32>(base + league + kPlaces);
  const u32 countries = ppc::load_be<u32>(base + kCountryList);
  if (!table || !list) return false;
  if (stats_page(base)) {
    u32 next_text = kFixtureTexts;
    stats_cells(base, table, list, countries,
                [&](const std::string& s) {
                  if (next_text >= kFixtureTexts + kFixtureTextSize * kFixtureTextCount) return kFixtureTexts;
                  const u32 at = next_text;
                  next_text += kFixtureTextSize;
                  std::memset(base + at, 0, kFixtureTextSize);
                  std::memcpy(base + at, s.data(), std::min<std::size_t>(s.size(), kFixtureTextSize - 1));
                  return at;
                },
                cells);
    return true;
  }
  const int rounds = std::clamp(static_cast<int>(ppc::load_be<u32>(base + table + kRounds)), 0, 62);
  const int matches = std::clamp(static_cast<int>(ppc::load_be<u32>(base + table + kRoundMatches)), 0, 4);
  const int first = (page - 1) * kRoundsAPage, last = std::min(rounds, first + kRoundsAPage);
  const bool over = all_played(base, table);
  const int now_round = static_cast<int>(ppc::load_be<u32>(base + table + kRound));
  const int now_match = static_cast<int>(ppc::load_be<u32>(base + table + kRoundMatch));
  u32 next = kFixtureTexts;
  auto text = [&](const std::string& s) {
    if (next >= kFixtureTexts + kFixtureTextSize * kFixtureTextCount) return kFixtureTexts;
    const u32 at = next;
    next += kFixtureTextSize;
    std::memset(base + at, 0, kFixtureTextSize);
    std::memcpy(base + at, s.data(), std::min<std::size_t>(s.size(), kFixtureTextSize - 1));
    return at;
  };
  auto code = [&](int place) -> std::string {
    if (place < 0 || place > 7) return "---";
    const int team = static_cast<int>(ppc::load_be<u32>(base + list + static_cast<u32>(place) * kPlaceSize + kPlaceTeam));
    if (!countries || team < 0 || team > 255 || (team >= 65 && team <= 71)) return "---";
    char c[4] = {};
    std::memcpy(c, base + countries + static_cast<u32>(team) * kCountrySize + kCountryCode, 3);
    return c[0] ? std::string(c) : std::string("---");
  };
  // A round a row: its number, then its matches ("JPN 3-1 TAH", the home
  // team first), around the table's middle (x 320, y 210).
  constexpr int kRowH = 0x1C, kLabelW = 64, kMatchW = 132;
  const int shown = last - first;
  const int width = kLabelW + std::max(matches, 1) * kMatchW;
  const int x0 = 320 - width / 2, y0 = 210 - (shown + 1) * kRowH / 2;
  cells.push_back({x0, y0, kLabelW, kRowH, text(std::string(kYellow) + "ROUND"), false});
  for (int m = 0; m < matches; ++m)
    cells.push_back({x0 + kLabelW + m * kMatchW, y0, kMatchW, kRowH, text(std::string(kYellow) + "HOME - AWAY"), false});
  const int half = g_home_away && rounds % 2 == 0 ? rounds / 2 : 0;  // the second legs from here
  for (int r = first; r < last; ++r) {
    const int y = y0 + (r - first + 1) * kRowH;
    std::string label = std::to_string(r + 1);
    if (half && r >= half) label = std::string(kGrey) + label + kWhite + "*";
    cells.push_back({x0, y, kLabelW, kRowH, text(label), false});
    for (int m = 0; m < matches; ++m) {
      const u32 f = table + kFixtures + static_cast<u32>(r) * kRoundSize + static_cast<u32>(m) * kFixtureSize;
      const bool played = ppc::load_be<u32>(base + f + kFixtureResult) != 0;
      const bool lit = !over && r == now_round && m == now_match;
      const std::string home = code(static_cast<gekko::s8>(base[f])), away = code(static_cast<gekko::s8>(base[f + 1]));
      std::string s;
      if (played)
        s = home + " " + std::to_string(static_cast<gekko::s8>(base[f + 4])) + "-" +
            std::to_string(static_cast<gekko::s8>(base[f + 5])) + " " + away;
      else
        s = std::string(lit ? kWhite : "/bcc0c0c0/") + home + " - " + away;  // light grey: still to play
      cells.push_back({x0 + kLabelW + m * kMatchW, y, kMatchW, kRowH, text(s), lit});
    }
  }
  return true;
}

namespace {

// The champion's ceremony (PMD_Champion, 27: CONGRATULATIONS, the trophy,
// the team's cheers; the Arcade Cup's after its final), after the league's
// last match or the tournament's final, for the champion's side of it (the
// match's player side, +0xC, is the side the ceremony shows). Then the
// match ends as any other (not the Arcade Cup's ending, 28).
constexpr u32 kChampionState = 27, kEndingState = 28, kLoseState = 23, kDrawState = 25;

// The side of the match under way that is the champion once it ends with
// its score so far, -1 none (not the last match, or the first places level).
int champion_side(const u8* base) {
  const u32 table = table_of(base);
  const u32 match = ppc::load_be<u32>(base + kMatch);
  if (!table || !match || all_played(base, table)) return -1;
  const u32 round = ppc::load_be<u32>(base + table + kRound), now = ppc::load_be<u32>(base + table + kRoundMatch);
  if (round + 1 != ppc::load_be<u32>(base + table + kRounds)) return -1;
  if (g_tournament) {  // the final: who won it (a byte, 0 or 1)
    const int winner = static_cast<gekko::s8>(base[kWinner]);
    return winner == 0 || winner == 1 ? winner : -1;
  }
  if (now + 1 != ppc::load_be<u32>(base + table + kRoundMatches)) return -1;
  const u32 f = table + kFixtures + round * kRoundSize + now * kFixtureSize;
  const int sides[2] = {static_cast<gekko::s8>(base[f]), static_cast<gekko::s8>(base[f + 1])};
  const int goals[2] = {ppc::load_be<gekko::s16>(base + match + kGoals), ppc::load_be<gekko::s16>(base + match + kSide + kGoals)};
  const int n = places_of(base, table);
  std::vector<std::tuple<int, int, int, int>> keys;  // points, difference, scored, place
  for (int place = 0; place < n; ++place) {
    int points = tally(base, table, place, kPoints), difference = tally(base, table, place, kDifference),
        scored = tally(base, table, place, kFor);
    for (int s = 0; s < 2; ++s)
      if (sides[s] == place) {
        points += goals[s] > goals[s ^ 1] ? 3 : goals[s] == goals[s ^ 1] ? 1 : 0;
        difference += goals[s] - goals[s ^ 1];
        scored += goals[s];
      }
    keys.emplace_back(points, difference, scored, place);
  }
  std::sort(keys.begin(), keys.end(), std::greater<>());
  if (keys.size() < 2 || std::make_tuple(std::get<0>(keys[0]), std::get<1>(keys[0]), std::get<2>(keys[0])) ==
                             std::make_tuple(std::get<0>(keys[1]), std::get<1>(keys[1]), std::get<2>(keys[1])))
    return -1;
  const int first = std::get<3>(keys[0]);
  return first == sides[0] ? 0 : first == sides[1] ? 1 : -1;
}

}  // namespace

bool ceremony_frame(u8* base) {

  if (!g_exhibition) {
    const u32 state = ppc::load_be<u32>(base + kPlayState);
    if (state == kNormalPlay) g_ceremony = 0;
    const u32 match = ppc::load_be<u32>(base + kMatch);
    const bool end = state == kWin || state == kLoseState || state == kDrawState;
    if (g_ceremony == 0 && match && end) {
      // The match's end (the winner's still the game's): the champion's side.
      g_ceremony = 1;
      g_ceremony_side = champion_side(base);
    } else if (g_ceremony >= 1 && g_ceremony < 6) {
      ++g_ceremony;  // the end state's entry runs a frame or two after the state is set
    } else if (g_ceremony == 6) {
      // Some frames on, the end state's entry (fn_8006EBF8 for a win) has set the
      // side the ceremony shows (r13-0xBB4, from the match's record): the
      // champion's put there, and the ceremony asked for.
      g_ceremony = 7;
      if (g_ceremony_side >= 0 && match && end) {
        base[match + kPlayerSide] = static_cast<u8>(g_ceremony_side);
        base[kWinner] = static_cast<u8>(g_ceremony_side);
        // The ceremony's entry (fn_8006EBF8) sets the side it shows anew, 1
        // when the match's +0x1C is 0: that byte (kept, put back after).
        g_ceremony_byte = base[match + 0x1C];
        base[match + 0x1C] = g_ceremony_side == 1 ? 0 : 1;
        ppc::store_be<u32>(base + kPlayRequest, kChampionState);
        std::fprintf(stderr, "[vs4] league: the champion's ceremony (side %d)\n", g_ceremony_side);
        return true;
      }
    }
    if (state == kChampionState && ppc::load_be<u32>(base + kPlayRequest) == kEndingState) {
      if (match) base[match + 0x1C] = g_ceremony_byte;
      ppc::store_be<u32>(base + kPlayRequest, kNoRequest);  // not the Arcade Cup's ending: the match ends
      ppc::store_be<u32>(base + kFlags, ppc::load_be<u32>(base + kFlags) | 0x20000000u);
      return true;
    }
  }
  return false;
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
  line += g_tournament ? "\nPass: new cup. Shot: main menu." : "\nPass: new league. Shot: main menu.";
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
  if (places[0] != place_at(base, table, row - 1) && (g_tournament || rank_of(base, table, place_at(base, table, row - 1)) != 0))
    return text;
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

bool cup_bracket(u8* base, u32 league, const std::function<std::string(int)>& name, std::vector<CupCell>& cells,
                 std::vector<CupFlag>* flags) {
  cells.clear();
  if (flags) flags->clear();
  if (!g_tournament || !g_cup_set_up || !league || ppc::load_be<u32>(base + kMode) != kLeague) return false;
  const u32 table = ppc::load_be<u32>(base + league + kTable);
  const u32 list = ppc::load_be<u32>(base + league + kPlaces);
  if (!table || !list || (g_cup_teams != 4 && g_cup_teams != 8)) return false;
  const int teams = g_cup_teams, rounds = teams == 8 ? 3 : 2;
  // The table's rows' height, its middle (fn_80161620: rows from 0xD2 less
  // half their height, x about 320). A team's row: its flag, its name, its
  // goals; the next round's column a gap to the right.
  constexpr int kRowH = 0x1C, kFlagW = 26, kNameW = 110, kGoalsW = 18, kGap = 4, kChampW = 116;
  constexpr int kColumn = kFlagW + kNameW + kGoalsW + kGap;
  const int x0 = 320 - (rounds * kColumn + kFlagW + kChampW) / 2, y0 = 0xD2 - (teams + 1) * kRowH / 2;
  const bool over = all_played(base, table);
  const int now_round = static_cast<int>(ppc::load_be<u32>(base + table + kRound));
  const int now_match = static_cast<int>(ppc::load_be<u32>(base + table + kRoundMatch));
  u32 next = kCupTexts;
  auto text = [&](const std::string& s) {
    if (!name) return u32{0};
    const u32 at = next;
    next += kCupTextSize;
    std::memset(base + at, 0, kCupTextSize);
    std::memcpy(base + at, s.data(), std::min<std::size_t>(s.size(), kCupTextSize - 1));
    return at;
  };
  auto team = [&](int place) {
    if (!name) return std::string();
    char shorter[23];
    short_name(name(place).c_str(), shorter);
    return std::string(shorter);
  };
  auto is_com = [&](int place) { return ppc::load_be<u32>(base + list + static_cast<u32>(place) * kPlaceSize + kPlaceCom) != 0; };
  auto flag = [&](int x, int y, int place, bool champion) {
    if (!flags || place < 0 || place >= 8) return;
    int person = 0;
    if (!is_com(place)) {
      person = 1;
      for (int other = 0; other < place; ++other) person += is_com(other) ? 0 : 1;
    }
    const int t = static_cast<int>(ppc::load_be<u32>(base + list + static_cast<u32>(place) * kPlaceSize + kPlaceTeam));
    flags->push_back({x, y, kFlagW, kRowH, champion ? kFlagW + kChampW : kFlagW + kNameW + kGoalsW, t, std::min(person, 3), champion});
  };
  static constexpr const char* kHeads[] = {"QUARTER-FINALS", "SEMI-FINALS", "FINAL"};
  for (int r = 0; r < rounds; ++r)
    cells.push_back({x0 + r * kColumn, y0, kFlagW + kNameW + kGoalsW, kRowH, text(kHeads[r + 3 - rounds]), false});
  const int champ_x = x0 + rounds * kColumn;
  cells.push_back({champ_x, y0, kFlagW + kChampW, kRowH, text("CHAMPION"), false});
  for (int r = 0; r < rounds; ++r) {
    const int matches = (teams / 2) >> r;
    const int span = teams / (2 * matches);  // the first round's rows a team's cell stands for
    const bool known = r <= now_round;       // its matches set up (before_advance)
    for (int m = 0; m < matches; ++m) {
      const u32 f = table + kFixtures + static_cast<u32>(r) * kRoundSize + static_cast<u32>(m) * kFixtureSize;
      const bool played = known && ppc::load_be<u32>(base + f + kFixtureResult) != 0;
      const bool lit = known && !over && r == now_round && m == now_match;
      for (int side = 0; side < 2; ++side) {
        const int slot = 2 * m + side;
        const int y = y0 + kRowH + span * slot * kRowH + (span - 1) * kRowH / 2;
        const int place = static_cast<gekko::s8>(base[f + static_cast<u32>(side)]);
        std::string who, goals;
        const int x = x0 + r * kColumn;
        if (known && place >= 0 && place < 8) {
          who = team(place);
          if (played && g_cup_winners[r][m] != place) who = kGrey + who;
          if (played) goals = std::to_string(static_cast<gekko::s8>(base[f + 4 + static_cast<u32>(side)]));
          flag(x, y, place, false);
        }
        cells.push_back({x + kFlagW, y, kNameW, kRowH, text(who), lit});
        cells.push_back({x + kFlagW + kNameW, y, kGoalsW, kRowH, text(goals), lit});
      }
    }
  }
  std::string champion;
  const int champ_y = y0 + kRowH + (teams - 1) * kRowH / 2;
  if (over) {
    champion = kYellow + team(g_cup_winners[rounds - 1][0]);
    flag(champ_x, champ_y, g_cup_winners[rounds - 1][0], true);
  }
  cells.push_back({champ_x + kFlagW, champ_y, kChampW, kRowH, text(champion), false});
  return true;
}

End end_button(u8* base) {
  if (ppc::load_be<u32>(base + kMode) != kLeague || g_exhibition || ppc::load_be<u32>(base + kScreen) != kTableScreen) return End::none;
  if (!all_played(base, table_of(base))) return End::none;
  if (take(base, kShortPass) | take(base, kLongPass)) return End::new_league;
  if (take(base, kShoot)) {
    ppc::store_be<u32>(base + kNextMode, kStartMenu);
    return End::main_menu;
  }
  return End::none;
}

u32 menu_call_due() { return std::exchange(g_menu_call, 0u); }

bool end_call_due(const u8* base) {
  static bool called = false;
  const u32 table = table_of(base);
  // Not the exhibition's (or PENALTIES'): its one match's table, all played, passes on its way to the
  // main menu (exhibition_frame); the winner's cheers had their call.
  if (ppc::load_be<u32>(base + kMode) != kLeague || g_exhibition || ppc::load_be<u32>(base + kScreen) != kTableScreen || !all_played(base, table)) {
    called = false;
    return false;
  }
  if (called) return false;
  called = true;
  int places[8];
  return champions(base, table, places) > 0;
}

}  // namespace vs4_league
