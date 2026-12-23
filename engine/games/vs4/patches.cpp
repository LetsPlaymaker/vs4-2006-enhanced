// SPDX-License-Identifier: GPL-3.0-or-later
//
// Virtua Striker 4 Ver.2006 (GVSJ8P): replacements for recompiled functions.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <iterator>
#include <thread>
#include <type_traits>
#include <random>
#include <optional>
#include <vector>
#include <map>
#include <utility>

#include "balls.h"
#include "league.h"
#include "menus.h"
#include "music.h"
#include "names.h"
#include "random_menu.h"
#include "scenario.h"
#include "random_selection.h"
#include "shirts.h"
#include "teams.h"
#include "titles.h"
#include "os/reboot.h"
#include "os/utf8.h"
#include "app/launcher.h"
#include "save_states.h"
#include "ppc/memory.h"
#include "triforce/io_ports.h"
#include "triforce/vs4.h"
#include "ppc_recomp_shared.h"
#include "widescreen.h"

namespace guest {

namespace {

// The picture's width in pixels (640, from the render mode) and half of it,
// set at 8007FA5C.
constexpr gekko::u32 kScreenWidth = 0x80684030;
constexpr gekko::u32 kHalfScreenWidth = 0x80684038;

// Where the game keeps its camera's address (r13-0xEC8).
constexpr gekko::u32 kCamera = 0x80684B40u - 0xEC8u;

// How much wider than the game's 4:3 picture the widescreen one is (1 in 4:3).
float widescreen_factor() {
  const gekko::u32 side = gx::Frontend::g_widescreen_side.load(std::memory_order_relaxed);
  return static_cast<float>(640 + 2 * side) / 640.0f;
}

float load_float(const gekko::u8* p) {
  const gekko::u32 bits = ppc::load_be<gekko::u32>(p);
  float f;
  std::memcpy(&f, &bits, sizeof(f));
  return f;
}

void store_float(gekko::u8* p, float f) {
  gekko::u32 bits;
  std::memcpy(&bits, &f, sizeof(bits));
  ppc::store_be<gekko::u32>(p, bits);
}

// Runs `original` with the float at `address` (a width the game measures the
// picture by) as much wider as the widescreen picture, and puts it back.
template <typename Original>
void with_wide(gekko::u8* base, gekko::u32 address, Original original) {
  const float factor = widescreen_factor();
  if (factor == 1.0f) {
    original();
    return;
  }
  gekko::u8* p = base + address;
  const float width = load_float(p);
  store_float(p, width * factor);
  original();
  store_float(p, width);
}

// Free play (the launcher's setting): SegaBoot's coin settings as the game
// keeps them, a copy of the arcade library's block (the same layout as the
// backup's, from its 0x01C), at 804767D4. Its byte 7 is the game's own free
// play: the coin display shows "FREE PLAY" (800305FC), a start needs no
// credits (80031170, 8002F388), and the bookkeeping counts free games
// (80137394). The operator sets it in SegaBoot's menu, which VS4 v.2006 Enhanced has not.
constexpr gekko::u32 kCoinSettings = 0x804767D4;
std::atomic<bool> g_free_play{false};
std::atomic<int> g_operator_free_play{-1};  // the operator's setting, once the game has copied it

// The match camera's distance (the launcher's setting), 1 for the game's.
std::atomic<float> g_camera_distance{1.0f};
// "Time of day" (Settings::time_of_day): 0 the game's choice by the clock,
// else 1 day, 2 evening, 3 night (see fn_800DBBE0).
std::atomic<int> g_time_of_day{0};

// "Camera distance": how much more of the pitch the side camera shows. The
// camera stays where the game puts it and its view widens: the tangent of
// half its angle grows by the setting (see widen_view), so the stadium is
// seen from the game's own place (its fog, textures' detail levels, light
// cones and glows as at 1.00). Moving the camera back instead let the
// game's full-screen glow wash the picture out at night.
float camera_widening() { return g_camera_distance.load(std::memory_order_relaxed); }

// Whether the match's side camera that follows the ball is the one in use:
// the camera function (fn_800225D4, its camera at r13-0xEC8: kind at +0x00,
// the match camera's state at +0x118). In the match (kind 0) the side camera
// is states 1 and 2; set pieces (3-5), the walk-on (19) and replays (other
// kinds) keep the game's view.
bool side_camera(const gekko::u8* base) {
  const gekko::u32 camera = ppc::load_be<gekko::u32>(base + kCamera);
  if (camera == 0) return false;  // none yet (the game is starting)
  const gekko::u8 state = base[camera + 0x118];
  return base[camera] == 0 && (state == 1 || state == 2);
}

// The ball the matches are played with: its index (0 Teamgeist, 1 F50,
// 2 Telstar, 3 Pelias 2, 4 Pelias, 5 Fevernova, 6 Roteiro) at r13-0xB5C, or
// -1 to leave the game's own.
constexpr gekko::u32 kBall = 0x80684B40u - 0xB5Cu;
std::atomic<int> g_ball{-1};

// Time limits (the launcher's setting; off: the screens where the player
// chooses wait). The game counts three timers down by one a frame, in
// frames, in two places: the main loop (fn_80051D18) the screen's (r13-0xCD8,
// shown as the screen's TIME) while a screen (r13-0xCF4, the game's SMD_*)
// is up, and the match's state machine (fn_80075EE4) the match state's
// (r13-0xCD4) while no new state is asked for (r13-0xCE0). Each screen and
// state moves on when its timer is 0. With time limits off, the hooks add
// one to the timer first, so that it stays, while the player has not
// confirmed: confirming, the game sets the timer to 0 or 1 itself (team
// selection), at most 140 (the coach's name), or marks it done (changing
// players): then it runs on as in the game.
constexpr gekko::u32 kR13 = 0x80684B40;
constexpr gekko::u32 kScreen = kR13 - 0xCF4;        // the screen (SMD_*), 45: none
constexpr gekko::u32 kScreenTimer = kR13 - 0xCD8;   // its timer
constexpr gekko::u32 kPlayState = kR13 - 0xCE8;     // the match's state (PMD_*)
constexpr gekko::u32 kPlayRequest = kR13 - 0xCE0;   // the state asked for next, 0x22: none
constexpr gekko::u32 kPlayTimer = kR13 - 0xCD4;     // its timer
constexpr gekko::u32 kPlayersDone = kR13 - 0x978;   // changing players: 1 when both are done
constexpr gekko::u32 kMatch = kR13 - 0xC10;         // the match: its players (below)
// Each player's buttons pressed this frame: a halfword at +8, 0x14 apart.
constexpr gekko::u32 kPressed = 0x8047D298;
constexpr gekko::u16 kStart = 0x1000, kShortPass = 0x200, kLongPass = 0x100, kShoot = 0x400;
// The screens: selecting the country (one player, two players), the coach's
// name and the card's management (with a card only).
constexpr gekko::u32 kSelectCountry = 16, kSelectVsCountry = 17, kCoachName = 18, kManagement = 19;
// The league's screens before a match (league.h): 38 its first (the number
// of teams), 39 choosing the teams, 40 the table, 41 the match-up, 42 the
// players' changes (37 is the league's start, passed at once). Each starts a
// timer and moves on when it runs out (the first ones after 1260 frames, 21 s).
// The match-up takes no button: here a pass, a shot or Start goes on.
constexpr gekko::u32 kLeagueTop = 37, kLeagueTable = 40, kLeagueVersus = 41;
constexpr gekko::u32 kLeagueRecord = kR13 - 0x428, kTableShown = 0x17C, kFrameCount = kR13 - 0xCC4;
// The match's states: the set pieces, changing players, half time, continue,
// name entry.
constexpr gekko::u32 kThrowIn = 7, kGoalKick = 8, kCornerKick = 9, kFreeKick = 10, kPenaltyKick = 11;
constexpr gekko::u32 kMemberChange = 12, kHalfTime = 16, kContinue = 20, kNameEntry = 28;
constexpr gekko::u32 kNoContinueEnd = 31;  // the end of a game lost, without a continue
// The title's opening (the logos and the advertising film, screens 2-7, 75 s
// at start-up and again in each round of the title's loop): a pass or a shot
// goes on to the title (screen 8) at once. Each of these screens goes on to
// the next when its timer runs out, and what each one sets up as it starts
// is needed later (straight from a logo to the film or the title, a game
// cannot be started any more): the button ends their timers, so that they
// all go by in a few frames. Start does the same there (in the game, it
// started a game from the third logo on). On the title, its opening (the
// logo comes in, the announcer calls the game's name: 225 frames, measured)
// is not cut short; after it, and on the title loop's further screens, any
// of these buttons is Start: with a credit (or free play) a game begins.
constexpr gekko::u32 kMode = kR13 - 0xD00;          // MMD_*: 2 the title
constexpr gekko::u32 kOpeningTimer = kR13 - 0xCDC;  // the opening's screen's timer
constexpr gekko::u32 kTitleMode = 2, kFirstLogo = 2, kFilm = 7, kTitle = 8;
constexpr gekko::u32 kTitleCall = 225;  // frames
constexpr gekko::u16 kTitleButtons = kStart | kShortPass | kLongPass | kShoot;
bool g_skipping = false;     // a button has ended the opening
gekko::u32 g_title_frames = 0;  // since the title (screen 8) came
constexpr gekko::u32 kNoRequest = 0x22;
constexpr gekko::u32 kGoalReplay = 14;  // the match state of a replay (a goal's, see fn_8009472C)
bool g_goal_replay = false;             // a goal's replay is under way (game thread)
// A confirmed screen runs out from at most this (2.3 s); the half time
// keeps its first 5.5 s (its statistics come up at 330).
constexpr gekko::u32 kConfirmed = 140, kHalfTimeHold = 300;
std::atomic<bool> g_time_limits{true};

// How long a match lasts (the launcher's setting): the test menu's TIME SET
// (the game's settings at r13-0xE40, +0x08 against the computer, +0x09 for
// two players) is an index into a table of each half's playing time in
// frames (1'15" to 5'00", 4500 to 18000) at 80247B5C, which everything that
// times a match reads (the clock, half time, the end, the computer's play;
// the golden goal's time and penalties have their own).
// The setting multiplies the table, between matches (no match state), so a
// match never changes length on the way; the game's settings and backup
// keep the operator's choice.
constexpr gekko::u32 kMatchTimes = 0x80247B5C;
constexpr int kMatchTimeCount = 11;
constexpr gekko::u32 kNoPlayState = 34;
std::atomic<int> g_match_length{100};  // percent
int g_match_length_applied = 100;
gekko::u32 g_match_times[kMatchTimeCount];  // the game's own, once read

void apply_match_length(gekko::u8* base) {
  int percent = g_match_length.load(std::memory_order_relaxed);
  if (percent == g_match_length_applied || ppc::load_be<gekko::u32>(base + kPlayState) != kNoPlayState) return;
  if (!g_match_times[0])
    for (int i = 0; i < kMatchTimeCount; ++i) g_match_times[i] = ppc::load_be<gekko::u32>(base + kMatchTimes + 4u * i);
  for (int i = 0; i < kMatchTimeCount; ++i)
    ppc::store_be<gekko::u32>(base + kMatchTimes + 4u * i, g_match_times[i] * static_cast<gekko::u32>(percent) / 100u);
  g_match_length_applied = percent;
}

gekko::u16 pressed(const gekko::u8* base, int player) {
  return ppc::load_be<gekko::u16>(base + kPressed + 0x14u * static_cast<gekko::u32>(player));
}

// Whether a player (0, 1) is played by a person in this match.
bool human(const gekko::u8* base, int player) {
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
  return match && ppc::load_be<gekko::u32>(base + match + (player ? 0x60u : 0x48u)) == 1;
}

// Adds one to a timer when it is above `floor` and at most `ceiling` (the
// game takes it away).
void hold(gekko::u8* base, gekko::u32 timer, gekko::s32 floor, gekko::s32 ceiling = 0x7FFFFFFF) {
  const gekko::s32 t = static_cast<gekko::s32>(ppc::load_be<gekko::u32>(base + timer));
  if (t > floor && t <= ceiling) ppc::store_be<gekko::u32>(base + timer, static_cast<gekko::u32>(t + 1));
}

void set_timer(gekko::u8* base, gekko::u32 timer, gekko::u32 frames) { ppc::store_be<gekko::u32>(base + timer, frames); }

void apply_free_play(gekko::u8* base) {
  gekko::u8* settings = base + kCoinSettings;
  if (settings[0] == 0) return;  // not copied yet (the first byte is never 0 then)
  int operator_setting = g_operator_free_play.load(std::memory_order_relaxed);
  if (operator_setting < 0) g_operator_free_play.store(operator_setting = settings[7], std::memory_order_relaxed);
  settings[7] = g_free_play.load(std::memory_order_relaxed) ? 1 : static_cast<gekko::u8>(operator_setting);
}

}  // namespace

void vs4_set_free_play(gekko::u8* base, bool on) {
  g_free_play.store(on, std::memory_order_relaxed);
  apply_free_play(base);
}

void vs4_set_camera_distance(gekko::u8*, int percent) {
  g_camera_distance.store(static_cast<float>(percent) / 100.0f, std::memory_order_relaxed);
}

// Settings::ball (kBalls' order: original, teamgeist, f50, telstar,
// telstar_inv, pelias2, ...) to the game's index; Telstar (Inv.) is the
// game's Telstar with its sheet turned (balls.h).
void vs4_set_ball(gekko::u8* base, int ball) {
  constexpr int kTelstarInv = 4;
  g_ball.store(ball <= 0 ? -1 : ball <= kTelstarInv ? std::min(ball, kTelstarInv - 1) - 1 : ball - 2, std::memory_order_relaxed);
  vs4_balls::set_inverted(base, ball == kTelstarInv);
}

void vs4_set_time_limits(gekko::u8*, bool on) { g_time_limits.store(on, std::memory_order_relaxed); }

void vs4_set_match_length(gekko::u8*, int percent) { g_match_length.store(percent, std::memory_order_relaxed); }

void vs4_set_time_of_day(gekko::u8*, int time) { g_time_of_day.store(time, std::memory_order_relaxed); }

// "COM strength" (Settings::com_level): -1 the game's own, else 0 to 4. The
// COM's AI is made by fn_8015E764 (r5 its level: 0 to 4, or 5 "from the test
// menu's difficulty and the round", as the Arcade Cup asks; the league asks
// for the level the player chose, which stays).
std::atomic<int> g_com_level{-1};

void vs4_set_com_level(gekko::u8*, int level) { g_com_level.store(level, std::memory_order_relaxed); }

// The COM's goalkeeper (Settings::com_keeper): the COM's level (fn_8015E6D8)
// is asked for its outfield players only; a goalkeeper's play goes by three
// values of his record (personal_data, 0x4C bytes): the high and low halves
// of +0x2B and the high half of +0x2C (read in fn_800F5088, fn_800F496C,
// fn_800F5E74 and others; the game's keepers have 6 to 9, outfield players 1
// or 2). For a match the game copies both squads to 805BE0F0 (0x9CC each);
// a player's record there is [[player +0x1630] +8].
std::atomic<int> g_com_keeper{0};
constexpr int kKeeperValues[] = {0, 5, 7, 9, 11};  // kComKeepers
constexpr gekko::u32 kMatchSquads = 0x805BE0F0, kSquadSize = 0x9CC;

void vs4_set_com_keeper(gekko::u8*, int keeper) { g_com_keeper.store(keeper, std::memory_order_relaxed); }

bool com_side(const gekko::u8* base, int side);

// Each frame: the COM's sides' goalkeepers (position 0 in +0x14's low bits)
// among the players on the pitch (11 a side at r13-0x998) get the chosen values.
void com_keeper_frame(gekko::u8* base) {
  const int choice = g_com_keeper.load(std::memory_order_relaxed);
  if (choice <= 0 || choice >= static_cast<int>(std::size(kKeeperValues))) return;
  const gekko::u32 players = ppc::load_be<gekko::u32>(base + kR13 - 0x998);
  if (!players) return;
  const auto value = static_cast<gekko::u8>(kKeeperValues[choice]);
  for (int side = 0; side < 2; ++side) {
    if (!com_side(base, side)) continue;
    for (gekko::u32 i = 0; i < 11; ++i) {
      const gekko::u32 player = ppc::load_be<gekko::u32>(base + players + 4u * (11u * static_cast<gekko::u32>(side) + i));
      const gekko::u32 info = player ? ppc::load_be<gekko::u32>(base + player + 0x1630) : 0;
      const gekko::u32 record = info ? ppc::load_be<gekko::u32>(base + info + 8) : 0;
      if (record < kMatchSquads || record + 0x4C > kMatchSquads + 2 * kSquadSize) continue;
      if ((ppc::load_be<gekko::u32>(base + record + 0x14) & 3u) != 0) continue;  // not a goalkeeper
      base[record + 0x2B] = static_cast<gekko::u8>(value << 4 | value);
      base[record + 0x2C] = static_cast<gekko::u8>(value << 4 | (base[record + 0x2C] & 0xF));
    }
  }
}

// The match clock (Settings::match_clock): 0 the game's (a half's time left,
// "01:30" down to "00:00", then LOSS TIME, G GOAL), 1 football's: the first
// half 00:00 up to 45:00, the second 45:00 to 90:00, added time and a golden
// goal counting on (46:20, 91:05), however long a half really lasts; a
// goal's time "21'" (in added time "45+2'") in place of "21sec".
// The clock is drawn by fn_8016AB1C (each line by fn_8016A688): from the
// half's frames left (r13-0xCB8, never below 0); added time is flag 0x4000
// of r13-0xBBC (its frames left at r13-0xCB4, which grow with stoppages), a
// golden goal 0x80000 (its frames played at r13-0xCAC), the second half
// 0x20000. The time keeper (fn_8006C464) counts every frame it times at
// r13-0xB9C, through a whole match: with the count as the half began
// (kClockStart) it gives the added time played.
// A goal's time goes into the last three goals' list (fn_8016A0A0: 8 bytes
// each at 80609140, +4 seconds of the match, at most 999, the end of the half
// in added time); fn_801691D0 writes it ("%2dsec" by fn_80088260). Here the
// football minute is kept there in its place (kGoalMinute | minute << 5 |
// the added minute), which nothing else reads.
std::atomic<int> g_match_clock{0};
constexpr gekko::u32 kClockText = vs4_menus::kClockText;       // the clock's line (0x10 bytes)
constexpr gekko::u32 kClockStart = kClockText + 0x10;          // a word: r13-0xB9C as the half began
constexpr gekko::u32 kGoalTimeText = kClockText + 0x20;        // a goal's time (0x10 bytes)
constexpr gekko::u32 kExtraTime = kClockText + 0xC8;           // a word: extra time's half (see fn_80071B40)
constexpr gekko::u32 kHalfLeft = kR13 - 0xCB8, kTimed = kR13 - 0xB9C, kGoldenPlayed = kR13 - 0xCAC;
constexpr gekko::u32 kClockFlags = kR13 - 0xBBC, kMatchSettings = kR13 - 0xE40;
constexpr gekko::u32 kAddedTime = 0x4000, kSecondHalf = 0x20000, kGoldenGoal = 0x80000;
constexpr gekko::u32 kClockDraw = 0x8016AB1C, kClockDrawEnd = 0x8016AFB0;
constexpr gekko::u32 kLossTime = 0x80262FA8 + 0x194, kInjTime = 0x80262FA8 + 0x1A0, kGoldenText = 0x8068D020 - 0x2900;
constexpr gekko::u32 kGoalList = 0x80609140, kGoalEntry = 8, kGoalCount = 3;
constexpr gekko::u32 kNoText = 0x8068D020 - 0x29EC + 6;  // the end of the game's "%2dsec": ""
constexpr gekko::u16 kGoalMinute = 0x4000;
constexpr int kHalfSeconds = 45 * 60;

void vs4_set_match_clock(gekko::u8*, int clock) { g_match_clock.store(clock, std::memory_order_relaxed); }

// Substitutions in a match (Settings::substitutions): 0 three, 1 five; see
// limit_substitutions below.
std::atomic<int> g_substitutions{0};
void vs4_set_substitutions(gekko::u8*, int subs) { g_substitutions.store(subs, std::memory_order_relaxed); }

// The line-up before the match (Settings::line_up): 0 by itself, 1 after
// Start; see lineup_frame below.
std::atomic<int> g_line_up{0};
void vs4_set_line_up(gekko::u8*, int line_up) { g_line_up.store(line_up, std::memory_order_relaxed); }
bool line_up_on_start() { return g_line_up.load(std::memory_order_relaxed) == 1; }

// The squads (Settings::squads): 0 the game's, 1 complete; see
// complete_squads below.
std::atomic<int> g_squads{0};
void vs4_set_squads(gekko::u8*, int squads) { g_squads.store(squads, std::memory_order_relaxed); }

// The offside rule (Settings::offside). The match's normal play (fn_80075A8C,
// PMD_NormalPlay; its only caller) asks fn_80036384 each frame whether
// offside is called: it remembers a player in an offside position when the
// ball is played (the match at r13-0xE38: +0xC0 the player or -2, +0xC4 his
// side, +0xC8 a countdown of 64 frames, +0xD0 and +0xDC each player's flag
// and place) and says yes when the countdown has run out; the caller makes
// it a free kick at that place (PMD_Foul, then the offside replay, whose
// camera reads +0xCC). Nothing else reads these. Off: the answer is no and
// no player is remembered (+0xC0 -2, +0xC8 0, as the function's own reset),
// so that turning it on again in a match starts afresh.
std::atomic<bool> g_offside{true};
void vs4_set_offside(gekko::u8*, bool on) { g_offside.store(on, std::memory_order_relaxed); }

PPC_FUNC(fn_80036384) {
  if (g_offside.load(std::memory_order_relaxed)) {
    __imp__fn_80036384(ctx, base);
    return;
  }
  const gekko::u32 match = static_cast<gekko::u32>(ctx.gpr[3]);
  ppc::store_be<gekko::u32>(base + match + 0xC0, static_cast<gekko::u32>(-2));
  ppc::store_be<gekko::u32>(base + match + 0xC8, 0);
  ctx.gpr[3] = 0;
}

bool football_clock() { return g_match_clock.load(std::memory_order_relaxed) == 1; }

// A half's frames (as fn_8006C37C times it: the TIME SET of the match's
// kind, kind 2 the fifth), 0 without a match.
gekko::s32 half_frames(const gekko::u8* base) {
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
  const gekko::u32 settings = ppc::load_be<gekko::u32>(base + kMatchSettings);
  if (!match || !settings) return 0;
  const int kind = static_cast<gekko::s8>(base[match + 0x11]);
  const int set = kind == 2 ? 5 : static_cast<gekko::s8>(base[settings + 8 + static_cast<gekko::u32>(kind)]);
  return static_cast<gekko::s32>(ppc::load_be<gekko::u32>(base + kMatchTimes + 4u * static_cast<gekko::u32>(std::clamp(set, 0, kMatchTimeCount - 1))));
}

void lineup_frame(gekko::u8* base);  // below, with the change of players before the kick-off
bool pre_line_up_on(const gekko::u8* base);  // below: the line-up screen before the match-up is up
void keep_line_up_starters(const gekko::u8* base, int side);  // below, with it
void keep_team_line_up(const gekko::u8* base, int side);     // below, with the formations
bool apply_suspensions(ppc::Context& ctx, gekko::u8* base, int side, bool to_bench);  // below, with the cards

// Each frame: while a half's time runs, the count the half began with.
void clock_frame(gekko::u8* base) {
  const gekko::u32 flags = ppc::load_be<gekko::u32>(base + kClockFlags);
  const gekko::s32 left = static_cast<gekko::s32>(ppc::load_be<gekko::u32>(base + kHalfLeft));
  const gekko::s32 half = half_frames(base);
  if (half <= 0 || left <= 0 || left > half || (flags & (kAddedTime | kGoldenGoal))) return;
  ppc::store_be<gekko::u32>(base + kClockStart, ppc::load_be<gekko::u32>(base + kTimed) - static_cast<gekko::u32>(half - left));
}

// The time keeper (fn_8006C464, each frame of a match) counts the time down
// in every state, a set piece's too. Without the time limits a person may
// hold the ball at a set piece as long as they like (fn_80075EE4 holds its
// timer): then the clock stands still until the ball is played (the set
// piece's state ends). The half's frames left, the added time's and the
// golden goal's, and the count the added time is reckoned from stay as
// they were; the keeper's own frame count (r13-0xBA0) goes on.
constexpr gekko::u32 kAddedLeft = kR13 - 0xCB4, kGoldenLeft = kR13 - 0xCB0;
bool set_piece_held(const gekko::u8* base);  // below, with the match's state machine
void extra_time_keeper(::ppc::Context& ctx, gekko::u8* base);  // below, with the draws

PPC_FUNC(fn_8006C464) {
  if (!set_piece_held(base)) {
    extra_time_keeper(ctx, base);
    return;
  }
  constexpr gekko::u32 kept[] = {kHalfLeft, kAddedLeft, kGoldenLeft, kGoldenPlayed, kTimed};
  gekko::u32 values[std::size(kept)];
  for (std::size_t i = 0; i < std::size(kept); ++i) values[i] = ppc::load_be<gekko::u32>(base + kept[i]);
  __imp__fn_8006C464(ctx, base);
  for (std::size_t i = 0; i < std::size(kept); ++i) ppc::store_be<gekko::u32>(base + kept[i], values[i]);
}

// The football time now, in seconds of the match, and of it in added time
// (`added`; 0 outside it). False without a half's length.
bool football_time(const gekko::u8* base, int* seconds, int* added) {
  const gekko::s32 half = half_frames(base);
  if (half <= 0) return false;
  const gekko::u32 flags = ppc::load_be<gekko::u32>(base + kClockFlags);
  const auto scaled = [half](gekko::s64 frames) {
    return static_cast<int>(std::max<gekko::s64>(frames, 0) * kHalfSeconds / half);
  };
  *added = 0;
  if (flags & kGoldenGoal) {
    const int extra_half = ppc::load_be<gekko::u32>(base + kExtraTime) == 2 ? kHalfSeconds / 3 : 0;
    *seconds = 2 * kHalfSeconds + extra_half + scaled(static_cast<gekko::s32>(ppc::load_be<gekko::u32>(base + kGoldenPlayed)));
    return true;
  }
  const int start = (flags & kSecondHalf) ? kHalfSeconds : 0;
  if (flags & kAddedTime) {
    const gekko::u32 played = ppc::load_be<gekko::u32>(base + kTimed) - ppc::load_be<gekko::u32>(base + kClockStart);
    *added = std::max(scaled(static_cast<gekko::s32>(played) - half), 0);
    *seconds = start + kHalfSeconds + *added;
    return true;
  }
  const gekko::s32 left = std::clamp(static_cast<gekko::s32>(ppc::load_be<gekko::u32>(base + kHalfLeft)), 0, half);
  *seconds = start + scaled(half - left);
  return true;
}

void put_line(gekko::u8* base, gekko::u32 at, const char* text) {
  std::memset(base + at, 0, 0x10);
  std::memcpy(base + at, text, std::min<std::size_t>(std::strlen(text), 0xF));
}

// The clock's line (from fn_8016AB1C): its time (written at its r1 +8 or
// +0x10), LOSS TIME, INJ. TIME or G GOAL become the football time.
PPC_FUNC(fn_8016A688) {
  const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
  if (football_clock() && from > kClockDraw && from < kClockDrawEnd) {
    const gekko::u32 text = static_cast<gekko::u32>(ctx.gpr[3]), frame = static_cast<gekko::u32>(ctx.gpr[1]);
    int seconds = 0, added = 0;
    if ((text == kLossTime || text == kInjTime || text == kGoldenText || text == frame + 8 || text == frame + 0x10) &&
        football_time(base, &seconds, &added)) {
      char line[16];
      std::snprintf(line, sizeof line, "%02d:%02d", seconds / 60, seconds % 60);
      put_line(base, kClockText, line);
      ctx.gpr[3] = kClockText;
    }
  }
  __imp__fn_8016A688(ctx, base);
}

// The replay banner's scorer line (fn_8008A688, the place of the next
// text: f1 x, f2 y; from 801677B8 to 80167A74), by the banner's side: his
// position at x 455 or 27, his number ("%d", the last) at 481 or 53, his
// name (or the line in its place) at 496 or 68, his country below at 455
// or 27. The position left out (see fn_80088260's hook), number and name
// move left by kBannerShift: the number where the position was, the line
// in line with the country.
constexpr double kBannerNumberX[2] = {481.0, 53.0}, kBannerNameX[2] = {496.0, 68.0}, kBannerShift = 26.0;
extern bool g_walk_on_rows_hidden;  // below
PPC_FUNC(fn_8008A688) {
  if (g_walk_on_rows_hidden && ctx.lr == 0x80174808u) return;  // the walk-on's teams' names, while a superstar is shown
  if (const gekko::u32 from = static_cast<gekko::u32>(ctx.lr); from > 0x801677B8u && from <= 0x80167A74u) {
    const double x = ctx.fpr[1].d0();
    if (x == kBannerNumberX[0] || x == kBannerNumberX[1] || x == kBannerNameX[0] || x == kBannerNameX[1])
      ctx.fpr[1].set0(x - kBannerShift);
  }
  __imp__fn_8008A688(ctx, base);
}

// A goal (fn_8016A0A0, the scorer's side in r3): its entry in the list gets
// the football minute.
PPC_FUNC(fn_8016A0A0) {
  __imp__fn_8016A0A0(ctx, base);
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
  int seconds = 0, added = 0;
  if (!football_clock() || !match || !football_time(base, &seconds, &added)) return;
  // The entry as fn_8016A0A0 chooses it: the goals so far less one, the
  // last of three once there are more (the list moved up).
  const gekko::u32 goals = static_cast<gekko::u32>(ppc::load_be<gekko::s16>(base + match + 0x1E) + ppc::load_be<gekko::s16>(base + match + 0x36));
  if (goals == 0) return;
  const gekko::u32 entry = kGoalList + kGoalEntry * (goals > kGoalCount ? kGoalCount - 1 : goals - 1);
  const gekko::u32 flags = ppc::load_be<gekko::u32>(base + kClockFlags);
  int minute = seconds / 60 + 1, added_minute = 0;
  if (!(flags & kGoldenGoal)) {
    const int end = ((flags & kSecondHalf) ? 90 : 45);
    if (added > 0) added_minute = std::min(added / 60 + 1, 31);
    minute = std::min(minute, end);
  }
  ppc::store_be<gekko::u16>(base + entry + 4, static_cast<gekko::u16>(kGoalMinute | std::min(minute, 127) << 5 | added_minute));
}

// The half time's statistics (fn_8017649C) list each side's goals of a
// half from the match's statistics (fn_800DDD38 records them: 805C2988, 0x1F0
// a match (+0xD), 0xF8 a side; +0x18 / +0x1A the first / second half's
// count, at most 10, +0x90 / +0xA4 their seconds in the half), by fn_80166E70
// (r3 the number; r20 the half, r23 the side, r22 the goal), "sec" after it
// (fn_801058C4). Those statistics stay as they are (the game keeps them);
// the football minute of each goal is kept here beside them (kStatsMinutes:
// a byte a goal, 0x10 a half, 0x20 a side), and is drawn in their place.
constexpr gekko::u32 kStats = 0x805C2988, kStatsMatch = 0x1F0, kStatsSide = 0xF8;
constexpr gekko::u32 kStatsMinutes = kClockText + 0x40;  // to +0x80
constexpr gekko::u32 kStatsNumber = 0x80176638, kStatsSec = 0x80176670;

PPC_FUNC(fn_800DDD38) {
  const gekko::u32 side = static_cast<gekko::u32>(ctx.gpr[3]) & 1u;
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
  const gekko::u32 flags = ppc::load_be<gekko::u32>(base + kClockFlags);
  const gekko::u32 half = (flags & (kSecondHalf | kGoldenGoal)) ? 1u : 0u;
  const gekko::u32 record = match ? kStats + kStatsMatch * static_cast<gekko::u32>(static_cast<gekko::s8>(base[match + 0xD])) + kStatsSide * side : 0;
  const gekko::u16 before = record ? ppc::load_be<gekko::u16>(base + record + 0x18 + 2 * half) : 0;
  __imp__fn_800DDD38(ctx, base);
  int seconds = 0, added = 0;
  if (!record || before >= 10 || !football_time(base, &seconds, &added)) return;
  const int minute = (flags & kGoldenGoal) ? seconds / 60 + 1 : std::min(seconds / 60 + 1, half ? 90 : 45);
  base[kStatsMinutes + 0x20 * side + 0x10 * half + before] = static_cast<gekko::u8>(std::min(minute, 255));
}

// A walk-on's list rows left out while a superstar is shown (fn_80174304's
// numbers 80174554, names 80174584, positions 80174598; below).
bool g_walk_on_rows_hidden = false;
PPC_FUNC(fn_80166E70) {
  if (g_walk_on_rows_hidden && static_cast<gekko::u32>(ctx.lr) == 0x80174558u) return;
  if (static_cast<gekko::u32>(ctx.lr) == kStatsNumber && football_clock()) {
    const gekko::u32 side = static_cast<gekko::u32>(ctx.gpr[23]) & 1u, half = ctx.gpr[20] ? 1u : 0u;
    const gekko::u32 goal = static_cast<gekko::u32>(ctx.gpr[22]) & 0xFu;
    if (const gekko::u8 minute = base[kStatsMinutes + 0x20 * side + 0x10 * half + goal]; minute && goal < 10)
      ctx.gpr[3] = minute;
  }
  __imp__fn_80166E70(ctx, base);
}

PPC_FUNC(fn_80173E34) {
  if (g_walk_on_rows_hidden && static_cast<gekko::u32>(ctx.lr) == 0x8017459Cu) return;
  __imp__fn_80173E34(ctx, base);
}

bool power_gauge_hidden(gekko::u32 from);  // below
// A line-up row's cards (fn_801967D8: the red at x+0x121 from 80197178, the
// yellows from x+0x129 from 80197250 and 80197358; its sprite's x at +4)
// moved to just after his name (v1.4 round 30, asked for: there they were
// where his overall is now; below, fn_801967D8, g_name_end), kCardGap
// after it, as they were to each other; at the latest so that a red and two
// yellows (x+0x121 to x+0x133) end before his stamina's bar (x+0xDE): a
// long name's end then under them.
extern bool g_overall_row;
extern double g_name_end, g_row_x;
constexpr double kCardGap = 3.0, kCardsLatest = 0xDE - 2 - (0x133 - 0x121);
PPC_FUNC(fn_801058C4) {
  if (static_cast<gekko::u32>(ctx.lr) == kStatsSec && football_clock()) return;  // no "sec" after a minute
  if (power_gauge_hidden(static_cast<gekko::u32>(ctx.lr))) return;
  if (const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
      g_overall_row && g_name_end >= 0.0 && (from == 0x8019717Cu || from == 0x80197254u || from == 0x8019735Cu)) {
    const gekko::u32 sprite = static_cast<gekko::u32>(ctx.gpr[3]);
    const double shift = std::min(g_name_end + kCardGap, g_row_x + kCardsLatest) - (g_row_x + 0x121);
    store_float(base + sprite + 4, static_cast<float>(load_float(base + sprite + 4) + shift));
  }
  __imp__fn_801058C4(ctx, base);
}

// What these hooks keep of their own, in a save state (save_states.h): the
// title's opening, a goal's replay, the match length put in force.
void vs4_patches_state(hw::StateIO& io) {
  io(g_skipping);
  io(g_title_frames);
  io(g_goal_replay);
  io(g_match_length_applied);
  io(g_match_times);
  int operator_free_play = g_operator_free_play.load(std::memory_order_relaxed);
  io(operator_free_play);
  g_operator_free_play.store(operator_free_play, std::memory_order_relaxed);
}

PPC_FUNC(fn_8015E764) {
  const int level = g_com_level.load(std::memory_order_relaxed);
  if (ctx.gpr[5] == 5 && level >= 0 && level <= 4) ctx.gpr[5] = static_cast<gekko::u32>(level);
  __imp__fn_8015E764(ctx, base);
}

// "Draws" (Settings::draws): 0 the game's settings, 1 a penalty shoot-out,
// 2 a golden goal and then a penalty shoot-out. The test menu's GAME
// ASSIGNMENTS have both, each for a match against the COM and for two
// players, in the game's settings (at r13-0xE40): +0x0A + the match's kind
// (+0x11 of the match: 0 against the COM, 1 two players) the golden goal's
// time, an index into the table at 80247B88 of its frames (0: none, 900,
// 1800 ...); +0x0C + the kind the shoot-out: 0 none, 1-3 three to five
// shooters and then a draw, 4 "REAL PK" (five, then one each until a
// winner). A match level at its end (8006C464) goes to the golden goal if
// set, then to the shoot-out if set, else ends drawn.
// The game writes these settings to its backup too (they are the first 0x2B
// bytes of what fn_80205DD8 writes, from r13-0xEE4): the player's choice is
// put in only while a match is played (not the league's, where a draw counts - an exhibition's is decided -
// nor the title's attract), the operator's put back after it, and
// the backup always gets the operator's. The golden goal lasts a third of
// a half, each half of extra time (below): the match's TIME SET in the match times at 80247B5C, the match
// length applied; the golden goal table's entries 1 (against the COM) and
// 2 (two players) are set to that while the player's choice is in.
constexpr gekko::u32 kGameSettings = kR13 - 0xE40;
constexpr gekko::u32 kBackupBuffer = kR13 - 0xEE4;
constexpr gekko::u32 kDrawSettings = 0x0A;  // golden goal COM, two players; shoot-out COM, two players
constexpr gekko::u32 kGoldenGoalTimes = 0x80247B88;
constexpr gekko::u32 kGoldenGoalFrames[] = {0, 900, 1800};  // the table's first entries in the game
constexpr gekko::u8 kRealPk = 4;
constexpr gekko::u32 kGhostLeague = 10;  // the league's mode (league.h)
std::atomic<int> g_draws{0};
gekko::u8 g_operator_draws[4];  // the operator's, as the game read them from its backup
bool g_have_operator_draws = false;
bool g_draws_put = false;  // the player's choice is in the game's settings
bool g_extra_time = false;  // with it, extra time (below)

void vs4_set_draws(gekko::u8*, int draws) { g_draws.store(draws, std::memory_order_relaxed); }

void apply_draws(gekko::u8* base) {
  const gekko::u32 settings = ppc::load_be<gekko::u32>(base + kGameSettings);
  if (!settings || !g_have_operator_draws) return;
  // PENALTIES (league.h): its shoot-out always REAL PK.
  // A tournament's and a free cup's matches are always decided (golden goal,
  // then penalties).
  const int draws = vs4_league::penalties()                               ? 1
                    : vs4_league::tournament() || vs4_league::free_cup() ? 2
                                                                         : g_draws.load(std::memory_order_relaxed);
  const gekko::u32 mode = ppc::load_be<gekko::u32>(base + kMode);
  gekko::u8* bytes = base + settings + kDrawSettings;
  if (vs4_scenario::no_draw_rules() && ppc::load_be<gekko::u32>(base + kPlayState) != kNoPlayState) {
    // SCENARIO: a draw stays a draw (not cleared): no golden goal, no shoot-out.
    for (gekko::u32 kind = 0; kind < 2; ++kind) bytes[kind] = 0, bytes[2 + kind] = 0;
    g_draws_put = true;
    g_extra_time = false;
  } else if (draws != 0 && ppc::load_be<gekko::u32>(base + kPlayState) != kNoPlayState && mode != kTitleMode &&
      (mode != kGhostLeague || vs4_league::exhibition() || vs4_league::tournament())) {
    for (gekko::u32 kind = 0; kind < 2; ++kind) {
      const gekko::u32 time_set = std::min<gekko::u32>(base[settings + 8 + kind], kMatchTimeCount - 1);
      const gekko::u32 half = ppc::load_be<gekko::u32>(base + kMatchTimes + 4u * time_set);
      ppc::store_be<gekko::u32>(base + kGoldenGoalTimes + 4u * (1 + kind), half / 3);
      bytes[kind] = draws == 2 ? static_cast<gekko::u8>(1 + kind) : 0;
      bytes[2 + kind] = kRealPk;
    }
    g_draws_put = true;
    g_extra_time = draws == 2;
  } else if (g_draws_put) {
    std::memcpy(bytes, g_operator_draws, sizeof g_operator_draws);
    for (gekko::u32 i = 1; i < 3; ++i) ppc::store_be<gekko::u32>(base + kGoldenGoalTimes + 4u * i, kGoldenGoalFrames[i]);
    g_draws_put = false;
    g_extra_time = false;
  }
}

// Extra time (with "Golden goal + penalties", and in a tournament's and a
// Sega Cup's matches): the game goes from the second half's added time
// straight on into its golden goal (fn_8006C464 sets flag 0x80000 when the
// added time runs out with the score level), one period, then penalties.
// Here it is as in football: the final whistle, a break, two halves of extra
// time with a break between them, each a third of a half (15 of 45 minutes);
// a goal in either ends the match (the game's golden goal), and after them
// the penalties.
// How: at the end of the second half the time keeper blows the final
// whistle (flag 0x100000) as at any half's end (below). The time up (15, its entry
// fn_80071B40) has fn_8006C0AC decide what comes (the match's +0x13: 1 the
// first half, 3 the second, 0xA penalties, 0xB the end); its update goes to
// the half time (16) with 3, 7 or 9, and from there come the change of
// players (12) and the second half's start (17: substitutions shown, sides
// changed, flag 0x20000 turned over) and the kick-off (3, fn_80074280: the
// times set again, the golden goal's frames left r13-0xCB0 from the table;
// with +0x13 7 or 9 the game's own "golden goal" call). So at the final
// whistle +0x13 becomes 7 and after the first half of extra time 9; at each
// of their kick-offs the golden goal's flag is set. The time up's exit
// takes the flag away again (fn_800718B0).
// Ours, a word in spare memory: 0 none, 1 the first half of extra time
// (from the final whistle on), 2 the second.
constexpr gekko::u32 kTimeUpFlag = 0x100000;
constexpr gekko::u8 kSecondHalfPhase = 3, kExtraTimeBreak1 = 7, kExtraTimeBreak2 = 9, kPenaltiesPhase = 0xA;

// The time up's entry: after the second half or the first half of extra
// time, level, a break and (more) extra time in place of the penalties.
PPC_FUNC(fn_80071B40) {
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
  const gekko::u8 phase = match ? base[match + 0x13] : 0;
  __imp__fn_80071B40(ctx, base);
  if (!match || !g_extra_time || base[match + 0x13] != kPenaltiesPhase) return;
  const gekko::u32 extra = ppc::load_be<gekko::u32>(base + kExtraTime);
  if (phase == kSecondHalfPhase && extra == 1) {
    base[match + 0x13] = kExtraTimeBreak1;
  } else if (phase == kExtraTimeBreak1 && extra == 1) {
    base[match + 0x13] = kExtraTimeBreak2;
    ppc::store_be<gekko::u32>(base + kExtraTime, 2);
  } else {
    return;
  }
  base[match + 0x14] = 0;
}

// The time keeper at the end of the second half's added time: with the
// score level it would go on into the golden goal (8006C534: the golden
// goal's setting of the match's kind, at +0x0A of the game's settings, not
// 0). For that call the setting reads 0: the keeper blows the final whistle
// as at any half's end (flag 0x100000, not while a kick-off, a set piece, a
// foul or a shoot-out is under way: it asks again the next frame), and the
// extra time is to come.
void extra_time_keeper(::ppc::Context& ctx, gekko::u8* base) {
  const gekko::u32 flags = ppc::load_be<gekko::u32>(base + kClockFlags);
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
  const gekko::u32 settings = ppc::load_be<gekko::u32>(base + kGameSettings);
  if (!g_extra_time || !match || !settings || !(flags & kAddedTime) || !(flags & kSecondHalf) || (flags & kGoldenGoal)) {
    __imp__fn_8006C464(ctx, base);
    return;
  }
  gekko::u8& golden = base[settings + kDrawSettings + std::min<gekko::u32>(base[match + 0x11], 2u)];  // as the keeper reads it
  const gekko::u8 kept = golden;
  golden = 0;
  __imp__fn_8006C464(ctx, base);
  golden = kept;
  if (ppc::load_be<gekko::u32>(base + kClockFlags) & kTimeUpFlag) ppc::store_be<gekko::u32>(base + kExtraTime, 1);
}

// A kick-off in extra time: its half is the golden goal's.
void extra_time_kick_off(gekko::u8* base) {
  if (!ppc::load_be<gekko::u32>(base + kExtraTime)) return;
  ppc::store_be<gekko::u32>(base + kClockFlags, ppc::load_be<gekko::u32>(base + kClockFlags) | kGoldenGoal);
}

// Start-up: the game's settings read from the backup (or made new, see
// fn_80036018): the operator's draws are kept.
PPC_FUNC(fn_800128B8) {
  __imp__fn_800128B8(ctx, base);
  if (const gekko::u32 settings = ppc::load_be<gekko::u32>(base + kGameSettings)) {
    std::memcpy(g_operator_draws, base + settings + kDrawSettings, sizeof g_operator_draws);
    g_have_operator_draws = true;
  }
}

// Writes a backup block (r3 0 or 1, r4 the data): the game's settings with
// the operator's draws.
PPC_FUNC(fn_80205DD8) {
  const gekko::u32 data = ctx.gpr[4];
  if (g_draws_put && data && data == ppc::load_be<gekko::u32>(base + kBackupBuffer))
    std::memcpy(base + data + kDrawSettings, g_operator_draws, sizeof g_operator_draws);
  __imp__fn_80205DD8(ctx, base);
}

void title_buttons(gekko::u8* base) {
  const gekko::u32 screen = ppc::load_be<gekko::u32>(base + kScreen);
  if (ppc::load_be<gekko::u32>(base + kMode) != kTitleMode || screen < kFirstLogo) {
    g_skipping = false;
    g_title_frames = 0;
    return;
  }
  const bool opening = screen <= kFilm;
  const bool calling = screen == kTitle && g_title_frames < kTitleCall;
  if (screen == kTitle) ++g_title_frames;
  else if (opening) g_title_frames = 0;
  for (gekko::u32 player = 0; player < 2; ++player) {
    const gekko::u32 at = kPressed + player * 0x14;
    const gekko::u16 pressed = ppc::load_be<gekko::u16>(base + at);
    if (!(pressed & kTitleButtons)) continue;
    if (opening) g_skipping = true;
    // Not yet (Start ends the opening, or waits for the call), or as Start.
    const gekko::u16 now = opening || calling ? pressed & ~kStart : pressed | kStart;
    ppc::store_be<gekko::u16>(base + at, now);
  }
  if (opening && g_skipping) ppc::store_be<gekko::u32>(base + kOpeningTimer, 0);
  if (!opening) g_skipping = false;
}

// A match simulated by the game's own simulation (fn_800525CC: r3, r4 the
// teams, r5 0, f1 1.0 as the qualifying groups' other matches have it; it
// writes the result and each team's goals to bytes at r6, r7, r8). Called
// from the guest's code, on a frame of its own below the caller's.
void simulate_match(::ppc::Context& ctx, gekko::u8* base, int first, int second, int goals[2]) {
  const ::ppc::Context saved = ctx;
  const gekko::u32 sp = ctx.gpr[1] - 0x40;
  ppc::store_be<gekko::u32>(base + sp, ctx.gpr[1]);  // the back chain
  ctx.gpr[1] = sp;
  ctx.gpr[3] = static_cast<gekko::u32>(first);
  ctx.gpr[4] = static_cast<gekko::u32>(second);
  ctx.gpr[5] = 0;
  ctx.gpr[6] = sp + 0xA;
  ctx.gpr[7] = sp + 0x8;
  ctx.gpr[8] = sp + 0x9;
  ctx.fpr[1].fill(1.0);
  fn_800525CC(ctx, base);
  goals[0] = base[sp + 0x8];
  goals[1] = base[sp + 0x9];
  ctx = saved;
}

// The league's COM against COM (league.h): a shot on the table simulates
// the next match, Start while one is watched leaves it; either goes to the
// match's end screen (44).
// The league's end: "Winner!", then the champion's name (frames after the
// table came; the match's start leaves 130 frames between a name and the
// next word, the calls being about a second long).
constexpr gekko::u32 kWinnerCallAt = 0x1E, kChampionCallAt = 0x5A, kChampionCallGap = 0x50;
void league_skip(::ppc::Context& ctx, gekko::u8* base) {
  // The league's end (league.h): its buttons, and "Winner!" for the champion.
  if (vs4_league::end_button(base) == vs4_league::End::new_league) {
    const ::ppc::Context saved = ctx;
    ctx.gpr[3] = 38;  // the league's first screen
    fn_80051CD0(ctx, base);
    ctx = saved;
  }
  if (vs4_league::end_call_due(base)) {
    // fn_8008EF0C: a call (r3) after a delay (r4, frames).
    auto call = [&](gekko::u32 sound, gekko::u32 delay) {
      const ::ppc::Context saved = ctx;
      ctx.gpr[3] = sound;
      ctx.gpr[4] = delay;
      fn_8008EF0C(ctx, base);
      ctx = saved;
    };
    call(0xA9040200, kWinnerCallAt);
    int teams[8];
    const int n = std::min(vs4_league::champion_teams(base, teams), 4);
    for (int i = 0; i < n; ++i)
      if (const gekko::u32 name = vs4_teams::name_call(base, teams[i])) call(name, kChampionCallAt + kChampionCallGap * static_cast<gekko::u32>(i));
  }
  // SCENARIO's screens (scenario.h): the table instead of the team choice,
  // the league's first screen for a new run.
  if (const gekko::u32 screen = vs4_scenario::screen_due(base)) {
    const ::ppc::Context saved = ctx;
    ctx.gpr[3] = screen;
    fn_80051CD0(ctx, base);
    ctx = saved;
    std::fprintf(stderr, "[vs4] scenario: screen %u asked for\n", screen);
  }
  const vs4_league::Skip skip = vs4_league::com_button(base);
  if (skip == vs4_league::Skip::none) return;
  if (skip == vs4_league::Skip::leave) {
    // The score so far, each simulated goal kept as likely as the time left.
    int so_far[2], whole[2];
    double left = 0;
    vs4_league::score_so_far(base, so_far, &left);
    simulate_match(ctx, base, vs4_league::side_team(base, 0), vs4_league::side_team(base, 1), whole);
    static std::mt19937 random{std::random_device{}()};
    std::bernoulli_distribution keep(std::clamp(left, 0.0, 1.0));
    for (int side = 0; side < 2; ++side)
      for (int g = 0; g < whole[side]; ++g) so_far[side] += keep(random) ? 1 : 0;
    vs4_league::set_skip_score(so_far[0], so_far[1]);
  }
  const ::ppc::Context saved = ctx;
  ctx.gpr[3] = 44;  // the match's end
  fn_80051CD0(ctx, base);
  ctx = saved;
}

// The markers' labels in the league (recomp.toml, league.h): "lbz r0, 6/7(r29)".
PPC_HOOK(Vs4MarkerLabelFirst) {
  ctx.gpr[0] = vs4_league::marker_human(base, 0, base[ctx.gpr[29] + 6]);
}

PPC_HOOK(Vs4MarkerLabelSecond) {
  ctx.gpr[0] = vs4_league::marker_human(base, 1, base[ctx.gpr[29] + 7]);
}

// The league's table (league.h). Its order after each match (r3 the table).
PPC_FUNC(fn_8017F620) {
  const gekko::u32 table = static_cast<gekko::u32>(ctx.gpr[3]);
  __imp__fn_8017F620(ctx, base);
  vs4_league::after_sort(base, table);
}

// Its drawing (fn_80161620, r31 the league, r19 the row, 0 the headings, r18
// its x, r20 its y). A cell (fn_80189D78: r3 x, r4 y, r5 the text, r8 r9 its
// size) of a champion's row is yellow; the second column names the COM "C",
// the results' headings are the teams' codes.
constexpr gekko::u32 kTableDrawRows = 0x80161744, kTableDrawEnd = 0x80161A30;
constexpr gekko::u32 kTableDrawPlayer = 0x8016184C;  // the second column's cell (league.h)
constexpr gekko::u32 kTableDrawColumn = 0x8016192C;  // a results column's heading (r25 its column)
// A match's result in the table (fn_80161248 draws it twice: the home
// team's row first, from 8016139C/801613EC, then mirrored, from 801614BC/
// 80161510).
constexpr gekko::u32 kMirroredResult[2] = {0x801614C0, 0x80161514};

PPC_FUNC(fn_80189D78) {
  if ((ctx.lr == kMirroredResult[0] || ctx.lr == kMirroredResult[1]) && vs4_league::home_cells_only(base))
    return;  // home and away: the mirrored cell is the other leg's
  if (ctx.lr == kTableDrawColumn && ctx.gpr[19] == 0)
    ctx.gpr[5] = vs4_league::column_text(base, static_cast<gekko::u32>(ctx.gpr[31]), static_cast<int>(ctx.gpr[25]),
                                         static_cast<gekko::u32>(ctx.gpr[5]));
  else if (ctx.lr == kTableDrawPlayer)
    ctx.gpr[5] = vs4_league::player_text(base, static_cast<gekko::u32>(ctx.gpr[31]), static_cast<int>(ctx.gpr[19]),
                                         static_cast<gekko::u32>(ctx.gpr[5]));
  else if (ctx.lr >= kTableDrawRows && ctx.lr <= kTableDrawEnd)
    ctx.gpr[5] = vs4_league::champion_cell(base, static_cast<gekko::u32>(ctx.gpr[31]), static_cast<int>(ctx.gpr[19]),
                                           static_cast<gekko::u32>(ctx.gpr[5]));
  __imp__fn_80189D78(ctx, base);
}

// Before its goal difference: the column of goals scored (recomp.toml makes the
// results' columns 48 wide, not 52, and the table 0x26 wider for it).
PPC_HOOK(Vs4TableGoalsFor) {
  constexpr gekko::u32 kWidth = 0x26;
  const ::ppc::Context saved = ctx;
  ctx.gpr[3] = saved.gpr[18];
  ctx.gpr[4] = saved.gpr[20];
  ctx.gpr[5] = vs4_league::goals_for_text(base, static_cast<gekko::u32>(saved.gpr[31]), static_cast<int>(saved.gpr[19]));
  ctx.gpr[6] = 0;
  ctx.gpr[7] = 1;
  ctx.gpr[8] = kWidth;
  ctx.gpr[9] = 0x1C;
  ctx.lr = 0;
  fn_80189D78(ctx, base);
  ctx = saved;
  ctx.gpr[18] = static_cast<gekko::u32>(static_cast<gekko::s16>(saved.gpr[18] + kWidth));
}

// The line below the table once all matches are played ("addi r3, r27,
// 0x1E8", r27 the texts, r31 the league): the champion and the buttons.
namespace {

// A league place's team's name (as the table's TEAM column, fn_801BB02C).
std::string place_name(::ppc::Context& ctx, gekko::u8* base, gekko::u32 league, int place) {
  const gekko::u32 records = ppc::load_be<gekko::u32>(base + league + 0x178);  // the places, 0x68 bytes each
  if (!records || place < 0 || place >= 8) return {};
  const ::ppc::Context saved = ctx;
  ctx.gpr[3] = records + static_cast<gekko::u32>(place) * 0x68 + 0xC;
  ctx.lr = 0;
  fn_801BB02C(ctx, base);
  const gekko::u32 at = static_cast<gekko::u32>(ctx.gpr[3]);
  ctx = saved;
  return at ? std::string(reinterpret_cast<const char*>(base + at), strnlen(reinterpret_cast<const char*>(base + at), 22)) : std::string();
}

gekko::u32 table_end_text(::ppc::Context& ctx, gekko::u8* base, gekko::u32 league) {
  int places[8];
  const int count = vs4_league::champion_places(base, places);
  std::vector<std::string> names;
  for (int i = 0; i < count; ++i) names.push_back(place_name(ctx, base, league, places[i]));
  return vs4_league::end_text(base, names);
}

}  // namespace

PPC_HOOK(Vs4TableEndText) { ctx.gpr[3] = table_end_text(ctx, base, static_cast<gekko::u32>(ctx.gpr[31])); }

// The tournament's table is its bracket (league.h): the line below as the
// table's, then the bracket's cells in place of the table's.
PPC_FUNC(fn_80161620) {
  // RANDOM SELECTION's screens there (random_menu.h): their cells.
  std::vector<vs4_random_menu::Cell> random_cells;
  if (vs4_random_menu::layout(base, &random_cells, nullptr, nullptr)) {
    const ::ppc::Context saved = ctx;
    for (const vs4_random_menu::Cell& c : random_cells) {
      ctx.gpr[3] = static_cast<gekko::u32>(c.x);
      ctx.gpr[4] = static_cast<gekko::u32>(c.y);
      ctx.gpr[5] = c.text;
      ctx.gpr[6] = c.lit ? 1 : 0;
      ctx.gpr[7] = c.frame ? 1 : 0;
      ctx.gpr[8] = static_cast<gekko::u32>(c.w);
      ctx.gpr[9] = static_cast<gekko::u32>(c.h);
      ctx.lr = 0;
      fn_80189D78(ctx, base);
    }
    ctx = saved;
    return;
  }
  // The exhibition's (and PENALTIES') table of its one match is passed at
  // once (league.cpp): not drawn for the frames it is up.
  if (vs4_league::exhibition()) return;
  const gekko::u32 league = static_cast<gekko::u32>(ctx.gpr[3]);
  std::vector<vs4_league::CupCell> cells;
  const auto name = [&](int place) { return place_name(ctx, base, league, place); };
  if (!vs4_league::cup_bracket(base, league, name, cells) && !vs4_league::fixtures_cells(base, league, cells)) {
    __imp__fn_80161620(ctx, base);
    return;
  }
  const ::ppc::Context saved = ctx;
  const gekko::u32 table = ppc::load_be<gekko::u32>(base + league + 0x174);
  const bool over = table && ppc::load_be<gekko::u32>(base + table + 0x28) != 0;
  ctx.gpr[3] = over ? table_end_text(ctx, base, league) : 0x8026287Cu;  // the table's hint (com_button)
  ctx.lr = 0;
  fn_8018A0CC(ctx, base);
  for (const vs4_league::CupCell& c : cells) {
    ctx.gpr[3] = static_cast<gekko::u32>(c.x);
    ctx.gpr[4] = static_cast<gekko::u32>(c.y);
    ctx.gpr[5] = c.text;
    ctx.gpr[6] = c.lit ? 1 : 0;
    ctx.gpr[7] = 1;
    ctx.gpr[8] = static_cast<gekko::u32>(c.w);
    ctx.gpr[9] = static_cast<gekko::u32>(c.h);
    ctx.lr = 0;
    fn_80189D78(ctx, base);
  }
  ctx = saved;
}


// The match's end screen's exit puts the match in the league's table: a
// simulated one's score first (league.h). Leaving the table the match was set
// up (its teams), so a simulated one is simulated here.

// A line of text is drawn (r3 the text): the top row of a screen made nicer is
// drawn yellow (menus.h; the text's colour at 8048DD88, RGBA).
PPC_FUNC(fn_800882F8) {
  const bool yellow = vs4_menus::heading(base);
  const gekko::u32 colour = ppc::load_be<gekko::u32>(base + 0x8048DD88);
  if (yellow) ppc::store_be<gekko::u32>(base + 0x8048DD88, 0xFFE02800u | (colour & 0xFF));
  __imp__fn_800882F8(ctx, base);
  if (yellow) ppc::store_be<gekko::u32>(base + 0x8048DD88, colour);
}


// A replay's display (fn_8016D688, the match display's for replays: "REPLAY",
// the goal's scorer and rating) also showed, for each side a person plays,
// its tactics (fn_8016F840, one call a row) and the name of the player on the
// ball (fn_80167AB4), as during play: in a replay they are left out.
constexpr gekko::u32 kReplayDisplay = 0x8016D688, kReplayDisplayEnd = 0x8016E120;
bool in_replay_display(const ::ppc::Context& ctx) { return ctx.lr > kReplayDisplay && ctx.lr < kReplayDisplayEnd; }


// The match display's parts (Settings::hud_*, Game::set_hud): 1 the
// players' names along the foot (fn_80167AB4 from the play's display
// fn_8016FDC4, their panels 0x1A, 0x1B and 0x34 to 0x39 of the match
// display's layout, 4), 2 the tactics and formations (fn_8016F840 from it,
// panels 0x18, 0x19, 0x26 to 0x2F), 4 the radar (fn_8016AFB0 from it at
// 80170238, panel 0x17), 8 the scoreboard (fn_8016F9A0 the clock, panels
// 0x1C to 0x25: the sides' boxes, flags and digits, the clock's box, the
// half): their layout's nodes left out as they are drawn (fn_80237420). 16
// the players' markers and the bar beside them (GXLoadPosMtxImm), 32 the
// power gauge over a name (fn_801058C4 from fn_8016BEC4).
std::atomic<int> g_hud{63};
void vs4_set_hud(gekko::u8*, int shown) { g_hud.store(shown, std::memory_order_relaxed); }
constexpr int kHudNames = 1, kHudTactics = 2, kHudRadar = 4, kHudScoreboard = 8, kHudMarkers = 16, kHudGauge = 32;
bool star_showing();  // a RANDOM SELECTION superstar shown: his close-up without the scoreboard (round 18)
bool hud_hidden(int part) { return (g_hud.load(std::memory_order_relaxed) & part) == 0 || (part == kHudScoreboard && star_showing()); }
constexpr gekko::u32 kPlayDisplay = 0x8016FDC4, kPlayDisplayEnd = 0x801704DC;
// A node of the match display's layout by its animation: the part it is
// of (0: none of them). Left out as it is drawn (fn_80237420).
int hud_part_of(int animation) {
  if (animation == 0x17) return kHudRadar;
  if (animation == 0x1A || animation == 0x1B || (animation >= 0x34 && animation <= 0x39)) return kHudNames;
  if (animation == 0x18 || animation == 0x19 || (animation >= 0x26 && animation <= 0x2F)) return kHudTactics;
  if (animation >= 0x1C && animation <= 0x25) return kHudScoreboard;
  return 0;
}
PPC_FUNC(fn_8016AFB0) {
  if (ctx.lr == 0x8017023Cu && hud_hidden(kHudRadar)) return;
  __imp__fn_8016AFB0(ctx, base);
}

// At a penalty (PMD_PK, 11: the kicker's run-up and kick; and in a penalty
// shoot-out) the play's display (fn_8016FDC4, from 80170278 to 801703C4 a
// side's tactics: its attacking and defending tactic and its two formations,
// a row each) leaves the tactics out and switches their panels off after it
// (their boxes 0x18 and 0x19, their rows 0x26 to 0x2F; the names' and the
// radar's stay).
constexpr gekko::u32 kPlayTactics = 0x80170278, kPlayTacticsEnd = 0x801703C4;
bool penalty_now(const gekko::u8* base) {
  if (ppc::load_be<gekko::u32>(base + kPlayState) == kPenaltyKick) return true;
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
  return match && base[match + 0x13] == kPenaltiesPhase;
}

// fn_8016BEC4 (from the play's display, a side) draws its player's FAR or
// NEAR badge above his name (fn_8016817C, from 8016BFC4 and 8016BFE8) or,
// while a pass's, a cross's or a shot's button is held, the power gauge
// ("L.PASS", its bar: fn_801058C4 from 8016C19C, 8016C334, 8016C480) in
// its place; fn_8016B8A0 after it the COM's gauge in the same way
// (fn_801058C4 from 8016BA80, 8016BC8C, 8016BE08). Only the drawing is left
// out: the functions run (the badge's counter).
bool power_gauge_hidden(gekko::u32 from) {
  return (from == 0x8016C1A0u || from == 0x8016C338u || from == 0x8016C484u || from == 0x8016BA84u ||
          from == 0x8016BC90u || from == 0x8016BE0Cu) &&
         hud_hidden(kHudGauge);
}
PPC_FUNC(fn_8016817C) {
  if ((ctx.lr == 0x8016BFC8u || ctx.lr == 0x8016BFECu) && hud_hidden(kHudNames)) return;
  __imp__fn_8016817C(ctx, base);
}
PPC_FUNC(fn_8016F840) {
  if (in_replay_display(ctx)) return;
  if (ctx.lr > kPlayTactics && ctx.lr < kPlayTacticsEnd && (penalty_now(base) || hud_hidden(kHudTactics))) return;
  __imp__fn_8016F840(ctx, base);
}

PPC_FUNC(fn_80167AB4) {
  if (in_replay_display(ctx)) return;
  if (ctx.lr > kPlayDisplay && ctx.lr < kPlayDisplayEnd && hud_hidden(kHudNames)) return;
  __imp__fn_80167AB4(ctx, base);
}

// Their panels are animations of the match display's layout (4): the
// replay's display switches on the name's (0x1A, 0x1B) and the tactics' (0x26
// to 0x2F) each frame (fn_8011BA1C and others), and the panels' frames (0x17
// to 0x19, 0x34 to 0x39) stay on from the play's display (fn_8016FDC4, which
// switches them all off first and on again). Switched off after it
// (fn_8011BDEC).
void lower_panels_off(::ppc::Context& ctx, gekko::u8* base) {
  const ::ppc::Context saved = ctx;
  for (gekko::u32 animation : {0x17u, 0x18u, 0x19u, 0x1Au, 0x1Bu, 0x26u, 0x27u, 0x28u, 0x29u, 0x2Au, 0x2Bu, 0x2Cu, 0x2Du, 0x2Eu,
                               0x2Fu, 0x34u, 0x35u, 0x36u, 0x37u, 0x38u, 0x39u}) {
    ctx.gpr[3] = 4;
    ctx.gpr[4] = animation;
    fn_8011BDEC(ctx, base);
  }
  ctx = saved;
}

PPC_FUNC(fn_8016D688) {
  __imp__fn_8016D688(ctx, base);
  lower_panels_off(ctx, base);
}

// Those panels as they were before a superstar's show switched them off (the
// match display's set-up, fn_80173A94, starts some once: 0x34, 0x35 - the
// tactics' and the name's backgrounds - so they stayed off after it). An
// animation of a layout (the layouts at r13+0x46C, 0x40 each, the match
// display's number at 0x8042D388 + 4 * 0xC + 1; its animations at +8, 0x80
// each, +0xC of them) runs while its +8 is set, its sequence at +6; started
// again as fn_8011BE20 starts it (r5 that sequence, r6 4: as given).
constexpr gekko::u32 kPanelScene = kR13 + 0x46C, kPanelLayouts = 0x8042D388u;
constexpr gekko::u32 kLowerPanels[] = {0x17u, 0x18u, 0x19u, 0x1Au, 0x1Bu, 0x26u, 0x27u, 0x28u, 0x29u, 0x2Au, 0x2Bu,
                                       0x2Cu, 0x2Du, 0x2Eu, 0x2Fu, 0x34u, 0x35u, 0x36u, 0x37u, 0x38u, 0x39u};
struct PanelBefore {
  bool on = false;
  gekko::u8 sequence = 0;
};
PanelBefore g_panels_before[std::size(kLowerPanels)];
bool g_panels_kept = false;

gekko::u32 panel_animation(const gekko::u8* base, gekko::u32 animation) {
  const gekko::u32 layouts = ppc::load_be<gekko::u32>(base + kPanelScene);
  if (!layouts) return 0;
  const gekko::u32 layout = layouts + 0x40u * base[kPanelLayouts + 4 * 0xC + 1];
  const gekko::u32 animations = ppc::load_be<gekko::u32>(base + layout + 8);
  if (!animations || animation >= ppc::load_be<gekko::u32>(base + layout + 0xC)) return 0;
  return animations + 0x80u * animation;
}

void keep_lower_panels(const gekko::u8* base) {
  if (g_panels_kept) return;
  g_panels_kept = true;
  for (std::size_t i = 0; i < std::size(kLowerPanels); ++i) {
    const gekko::u32 a = panel_animation(base, kLowerPanels[i]);
    g_panels_before[i] = {a && ppc::load_be<gekko::u32>(base + a + 8) != 0, a ? base[a + 6] : gekko::u8{0}};
  }
}

void lower_panels_back(::ppc::Context& ctx, gekko::u8* base) {
  if (!g_panels_kept) return;
  g_panels_kept = false;
  const ::ppc::Context saved = ctx;
  for (std::size_t i = 0; i < std::size(kLowerPanels); ++i) {
    const gekko::u32 a = panel_animation(base, kLowerPanels[i]);
    if (!g_panels_before[i].on || !a || ppc::load_be<gekko::u32>(base + a + 8)) continue;
    ctx.lr = 0, ctx.gpr[3] = 4, ctx.gpr[4] = kLowerPanels[i], ctx.gpr[5] = g_panels_before[i].sequence, ctx.gpr[6] = 4;
    fn_8011BE20(ctx, base);
  }
  ctx = saved;
}

// After a goal (PMD_Goal, 13), while the players celebrate, the match display
// (fn_801704DC: the scoreboard, then from 801707C8 the lower part,
// fn_8016FDC4: tactics, names, radar) shows only the scoreboard, as a replay
// does: the lower part is left out and its panels switched off.
// RANDOM SELECTION's superstars at the kick-off (below) the same: their
// lines instead.
constexpr gekko::u32 kGoal = 13;
bool star_show_on(const gekko::u8* base);
void star_show_lines(::ppc::Context& ctx, gekko::u8* base);
PPC_FUNC(fn_8016FDC4) {
  if (ctx.lr == 0x801707CCu)
    if (const int cover = vs4_scenario::cover_due(base)) vs4_menus::cover(ctx, base, cover);
  if (ctx.lr == 0x801707CCu && ppc::load_be<gekko::u32>(base + kPlayState) == kGoal) {
    lower_panels_off(ctx, base);
    return;
  }
  if (ctx.lr == 0x801707CCu && star_show_on(base)) {
    keep_lower_panels(base);
    lower_panels_off(ctx, base);
    star_show_lines(ctx, base);
    return;
  }
  __imp__fn_8016FDC4(ctx, base);
  if (!penalty_now(base)) return;
  const ::ppc::Context saved = ctx;
  for (gekko::u32 animation : {0x18u, 0x19u, 0x26u, 0x27u, 0x28u, 0x29u, 0x2Au, 0x2Bu, 0x2Cu, 0x2Du, 0x2Eu, 0x2Fu}) {
    ctx.gpr[3] = 4;
    ctx.gpr[4] = animation;
    fn_8011BDEC(ctx, base);
  }
  ctx = saved;
}

// Skipping a replay, the cheers or the draw (fn_800774B8, r3 the side whose
// person may skip; true if one pressed a pass or a shot): in any match any
// person playing may (league.h).
PPC_FUNC(fn_800774B8) {
  __imp__fn_800774B8(ctx, base);
  if (static_cast<gekko::s8>(ctx.gpr[3]) == 0 && vs4_league::person_skips(base)) ctx.gpr[3] = 1;
}

// The highlights after the final whistle (PMD_GoalRush's update) end on the
// winner's player's pass or shot: in any match any person's is put to both
// players for it (league.h).
//
// After a penalty shoot-out the highlights are only its last kick (8009472C
// as the shoot-out ends, fn_80070674): they end at once, as if skipped (the
// state's time, r13-0xCD4, 0), and the winner's cheers come.
PPC_FUNC(fn_80070210) {
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
  if (match && base[match + 0x13] == kPenaltiesPhase) ppc::store_be<gekko::u32>(base + kPlayTimer, 0);
  const gekko::u16 buttons = vs4_league::skip_buttons(base);
  if (!buttons) {
    __imp__fn_80070210(ctx, base);
    return;
  }
  gekko::u16 was[2];
  for (gekko::u32 player = 0; player < 2; ++player) {
    was[player] = ppc::load_be<gekko::u16>(base + kPressed + player * 0x14);
    ppc::store_be<gekko::u16>(base + kPressed + player * 0x14, static_cast<gekko::u16>(was[player] | buttons));
  }
  __imp__fn_80070210(ctx, base);
  for (gekko::u32 player = 0; player < 2; ++player) ppc::store_be<gekko::u16>(base + kPressed + player * 0x14, was[player]);
}

// The announcer's call on the winner's cheers (league.h): the league's own,
// queued at once (fn_8008EF0C, r4 0 frames; the game's own waits 0x1E): in
// the league, the exhibition and PENALTIES the cheers are often left before
// that (a button, or the match's end after them), and the call came on the
// next screen, the main menu.
PPC_FUNC(fn_8006B324) {
  const gekko::u32 call = vs4_league::winner_call(base);
  if (call == vs4_league::kNoWinnerCall) return;
  if (!call) {
    __imp__fn_8006B324(ctx, base);
    return;
  }
  ctx.gpr[3] = call;
  ctx.gpr[4] = 0;
  fn_8008EF0C(ctx, base);
}

// QUIT MATCH (the options menu, Game::quit_match). A person against the
// COM: lost 0:3; two persons, or the COM against the COM: not counted.
// - The league's (its tournament's and exhibition's too): on to the match's
//   end screen (44), as the COM's match left with Start (league_skip). Its
//   exit (fn_8015F8C4) puts the match in the table (fn_8017F8A8) and goes on
//   to the next (fn_8017F7C4): not counted, neither, the next match the same.
// - Elsewhere the match ends as at its final whistle: in the second half
//   (the match's phase +0x13 3), the time up's flag set and the referee's
//   whistle (the play's sub-state, +0x16B of r13-0xE38: from 3 on, normal
//   play asks for the time up, 15, fn_80075AD4 on). That is normal play's
//   (4): from a kick-off or a set piece play is asked for first; other
//   states (a foul, a goal and its replay) go on to one by themselves. Lost,
//   the game's own way follows (lost 22, the continue or the end); not
//   counted, what the time up asks for next (the winner 21, lost 22, a draw
//   25, extra time or penalties) becomes the end without a continue (31).
// Not counted, a suspension served in it is given back (unserve_suspensions).
void unserve_suspensions(gekko::u8* base);  // below, with the suspensions
constexpr gekko::u32 kLeagueMode = 10, kMatchEndScreen = 44;
constexpr gekko::u32 kPlaySub = kR13 - 0xE38, kPlaySubWhistle = 0x16B, kTimeUpState = 15;
bool in_play(gekko::u32 state);  // below: from the kick-off to the time up
constexpr gekko::u32 kQuitKickOff = 3, kQuitPlay = 4;  // (kKickOffState, kInPlayState below)
std::atomic<bool> g_quit_asked{false};
enum class Quit { none, waiting, whistled };
Quit g_quit = Quit::none;
bool g_quit_counted = false;
bool g_quit_league_uncounted = false;  // the league's end screen: not in the table
void vs4_quit_match() { g_quit_asked.store(true, std::memory_order_relaxed); }

// Who plays: the persons' count, and the side of the one against the COM.
int quit_persons(const gekko::u8* base, int* person_side) {
  int persons = 0;
  for (int side = 0; side < 2; ++side)
    if (human(base, side)) ++persons, *person_side = side;
  return persons;
}

void set_quit_score(gekko::u8* base, int person_side) {
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
  for (gekko::u32 side = 0; side < 2; ++side) {
    const gekko::u16 goals = static_cast<int>(side) == person_side ? 0 : 3;
    ppc::store_be<gekko::u16>(base + match + side * 0x18 + 0x1E, goals);
    ppc::store_be<gekko::u16>(base + match + side * 0x18 + 0x20, goals);
  }
}

// Each frame, from the main loop.
void quit_frame(::ppc::Context& ctx, gekko::u8* base) {
  const bool asked = g_quit_asked.exchange(false, std::memory_order_relaxed);
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
  const gekko::u32 state = ppc::load_be<gekko::u32>(base + kPlayState);
  if (!match) {
    g_quit = Quit::none;
    return;
  }
  // (Not the title's demo, mode 2: the menu doesn't offer it there either.)
  if (asked && g_quit == Quit::none && in_play(state) && ppc::load_be<gekko::u32>(base + kMode) != 2) {
    int person_side = 0;
    g_quit_counted = quit_persons(base, &person_side) == 1;
    if (!g_quit_counted) unserve_suspensions(base);  // not counted: no suspension served in it
    std::fprintf(stderr, "[vs4] quit match (%s, state %u)\n", g_quit_counted ? "lost 0:3" : "not counted", state);
    if (ppc::load_be<gekko::u32>(base + kMode) == kLeagueMode) {
      if (g_quit_counted) set_quit_score(base, person_side);
      g_quit_league_uncounted = !g_quit_counted;
      const ::ppc::Context saved = ctx;
      ctx.gpr[3] = kMatchEndScreen;
      fn_80051CD0(ctx, base);
      ctx = saved;
      return;
    }
    g_quit = Quit::waiting;
  }
  switch (g_quit) {
    case Quit::none:
      return;
    case Quit::waiting:
      if (state == kQuitPlay) {
        int person_side = 0;
        if (g_quit_counted && quit_persons(base, &person_side) == 1) set_quit_score(base, person_side);
        base[match + 0x13] = kSecondHalfPhase;
        const gekko::u32 flags = ppc::load_be<gekko::u32>(base + kClockFlags);
        ppc::store_be<gekko::u32>(base + kClockFlags, (flags | kSecondHalf | kTimeUpFlag) & ~(kAddedTime | kGoldenGoal));
        ppc::store_be<gekko::u32>(base + kHalfLeft, 0);
        ppc::store_be<gekko::u32>(base + kAddedLeft, 0);
        base[ppc::load_be<gekko::u32>(base + kPlaySub) + kPlaySubWhistle] = 3;
        g_quit = Quit::whistled;
      } else if (state == kQuitKickOff || (state >= kThrowIn && state <= kPenaltyKick)) {
        if (ppc::load_be<gekko::u32>(base + kPlayRequest) == kNoRequest) ppc::store_be<gekko::u32>(base + kPlayRequest, kQuitPlay);
      } else if (!in_play(state)) {
        g_quit = Quit::none;  // (over meanwhile)
      }
      return;
    case Quit::whistled:
      if (state == kTimeUpState) {
        const gekko::u32 request = ppc::load_be<gekko::u32>(base + kPlayRequest);
        if (!g_quit_counted && request != kNoRequest && request != kNoContinueEnd)
          ppc::store_be<gekko::u32>(base + kPlayRequest, kNoContinueEnd);
      } else if (state != kQuitPlay) {
        g_quit = Quit::none;
      }
      return;
  }
}

PPC_FUNC(fn_8015F8C4) {
  if (g_quit_league_uncounted) {
    g_quit_league_uncounted = false;  // the match not in the table, the next the same
    return;
  }
  if (vs4_league::skip_wanted_whole()) {
    int goals[2];
    simulate_match(ctx, base, vs4_league::side_team(base, 0), vs4_league::side_team(base, 1), goals);
    vs4_league::set_skip_score(goals[0], goals[1]);
  }
  vs4_league::before_end_exit(base);
  __imp__fn_8015F8C4(ctx, base);
}

// The league's table goes on to its next match (r3 the table): a
// tournament's rounds are steered there (league.h).
PPC_FUNC(fn_8017F7C4) {
  vs4_league::before_advance(base, static_cast<gekko::u32>(ctx.gpr[3]));
  __imp__fn_8017F7C4(ctx, base);
}

// The main loop (see kScreenTimer): the screens where the player chooses,
// and the TIME shown while changing players, wait. Between matches, the match
// length is put in place (see kMatchTimes). The title's opening can be
// skipped, and on the title any button starts (see kFilm).

void instant_replay_frame(::ppc::Context& ctx, gekko::u8* base);  // below
void replay_video_frame(const gekko::u8* base);                   // below
void vs4_instant_replay();
void marker_frame(gekko::u8* base);  // below: the marker
PPC_FUNC(fn_80051D18) {
  // Save states are taken and put back here, at the top of a frame
  // (save_states.h): every other guest thread waits in the same place then.
  save_states::frame_point(ctx);
  marker_frame(base);
  instant_replay_frame(ctx, base);
  replay_video_frame(base);
  quit_frame(ctx, base);
  vs4_names::on_frame(base);
  title_buttons(base);
  vs4_league::on_frame(base);
  if (const gekko::u32 call = vs4_league::menu_call_due()) {
    // fn_8008EF0C: a call (r3) after a delay (r4, frames).
    const ::ppc::Context saved = ctx;
    ctx.gpr[3] = call;
    ctx.gpr[4] = 0;
    fn_8008EF0C(ctx, base);
    ctx = saved;
  }
  vs4_music::on_frame(base);
  vs4_titles::on_frame(base, ppc::load_be<gekko::u32>(base + kExtraTime) != 0);
  com_keeper_frame(base);
  // The main menu's SEGA CUP line: lever left/right chooses its COM's level.
  if (const gekko::u32 at = vs4_league::sega_level_at(base)) {
    const ::ppc::Context saved = ctx;
    ctx.gpr[3] = 0;  // player 1
    ctx.gpr[4] = at;
    ctx.gpr[5] = 0;
    ctx.gpr[6] = 6;
    ctx.gpr[7] = 0xB;  // left and right, as the team choice's columns
    ctx.lr = 0;
    fn_800C8C60(ctx, base);
    ctx = saved;
    vs4_league::after_sega_level(base);
  }
  // The SEGA CUP's list over its bracket (league.h): either player's lever.
  if (vs4_league::sega_list_open(base)) {
    const ::ppc::Context saved = ctx;
    for (gekko::u32 player = 0; player < 2; ++player) {
      ctx.gpr[3] = player;
      ctx.gpr[4] = vs4_league::sega_list_cursor_at(base);
      ctx.gpr[5] = 0;
      ctx.gpr[6] = static_cast<gekko::u32>(vs4_league::sega_list_count() - 1);
      ctx.gpr[7] = 0xA;  // up and down
      ctx.lr = 0;
      fn_800C8C60(ctx, base);
      vs4_league::after_sega_list(base, true);
      ctx.gpr[3] = player;
      ctx.gpr[4] = vs4_league::sega_list_level_at(base);
      ctx.gpr[5] = 0;
      ctx.gpr[6] = 6;
      ctx.gpr[7] = 0xB;  // left and right
      ctx.lr = 0;
      fn_800C8C60(ctx, base);
      vs4_league::after_sega_list(base, false);
    }
    ctx = saved;
    if ((pressed(base, 0) | pressed(base, 1)) & (kStart | kShortPass)) vs4_league::close_sega_list(base);
    else hold(base, kScreenTimer, 0);
  }
  // The league table's pages (league.h): either player's lever left/right.
  if (const gekko::u32 at = vs4_league::table_page_at(base)) {
    const ::ppc::Context saved = ctx;
    for (gekko::u32 player = 0; player < 2; ++player) {
      ctx.gpr[3] = player;
      ctx.gpr[4] = at;
      ctx.gpr[5] = 0;
      ctx.gpr[6] = static_cast<gekko::u32>(vs4_league::table_pages(base) - 1);
      ctx.gpr[7] = 0xB;  // left and right
      ctx.lr = 0;
      fn_800C8C60(ctx, base);
    }
    ctx = saved;
  }
  league_skip(ctx, base);
  apply_match_length(base);
  apply_draws(base);
  clock_frame(base);
  lineup_frame(base);
  if (ppc::load_be<gekko::u32>(base + kPlayState) != kGoalReplay) g_goal_replay = false;  // see fn_8009472C
  if (!g_time_limits.load(std::memory_order_relaxed)) {
    const gekko::u32 screen = ppc::load_be<gekko::u32>(base + kScreen);
    if (screen == kSelectCountry || screen == kSelectVsCountry || screen == kCoachName || screen == kManagement)
      hold(base, kScreenTimer, kConfirmed);
    else if (screen >= kLeagueTop && screen <= kLeagueTable) {
      hold(base, kScreenTimer, 0);
      // The table (fn_8015FE98) also goes on by itself 900 frames after it
      // came (the frame count at r13-0xCC4 against the league's +0x17C, set
      // as it comes): its start moves on with the count.
      const gekko::u32 league = ppc::load_be<gekko::u32>(base + kLeagueRecord);
      if (screen == kLeagueTable && league)
        ppc::store_be<gekko::u32>(base + league + kTableShown, ppc::load_be<gekko::u32>(base + kFrameCount));
    }
    else if (screen == kLeagueVersus) {
      if ((pressed(base, 0) | pressed(base, 1)) & (kStart | kShortPass | kLongPass | kShoot)) set_timer(base, kScreenTimer, 1);
      else hold(base, kScreenTimer, 0);
    }
    else if (pre_line_up_on(base) && ppc::load_be<gekko::u32>(base + kPlayersDone) != 1)
      hold(base, kScreenTimer, 0);
    else if (ppc::load_be<gekko::u32>(base + kPlayState) == kMemberChange &&
             ppc::load_be<gekko::u32>(base + kPlayersDone) != 1 && (human(base, 0) || human(base, 1)))
      hold(base, kScreenTimer, 0);
  }
  vs4_menus::before_update(ctx, base);
  __imp__fn_80051D18(ctx, base);
}

// The match's state machine (see kPlayTimer): changing players, the half
// time, continue and the name entry wait. The half time waits with its
// statistics up: Start changes players (the game's own), a pass or a shot
// goes on to the second half. Continue waits at its first second: Start
// continues (the game's own), a long pass or a shot ends the game at once.
// A button counts from a player a person plays (at the half time) or the one
// continuing. A set piece (throw-in, goal kick, corner, free kick, penalty)
// waits too: the game takes a person's at the end of its timer (6 s) by
// itself; the computer takes its own when it chooses, whatever the timer.
// A match nobody plays (the league's COM against COM, watched) keeps the
// game's own timers: nobody would press on at the half time.
bool set_piece_held(const gekko::u8* base) {
  if (g_time_limits.load(std::memory_order_relaxed) || !(human(base, 0) || human(base, 1))) return false;
  const gekko::u32 state = ppc::load_be<gekko::u32>(base + kPlayState);
  return state >= kThrowIn && state <= kPenaltyKick;
}

// The SEGA CUP's list over its bracket (league.h) keeps the bracket up as
// long as it is open, while the match goes on behind it (screen 24's update
// runs the state machine): it asks for the versus display (2) after its
// time (from the time before the match, 0), whose entry (fn_80074A50) loads
// its pictures into the heap the bracket still fills (fn_8011BFD8: no room,
// OSPanic); also after the list is closed the bracket still ends (its
// lines drawn on, held while the list was open). That request waits while
// the bracket's screen (24) is up: its heap is free after it.
constexpr gekko::u32 kVersusShown = 2, kBracketScreen = 24;
bool g_versus_waits = false;
bool scenario_intro(::ppc::Context& ctx, gekko::u8* base);  // below (SCENARIOS' opening)

PPC_FUNC(fn_80075EE4) {
  vs4_league::before_match_frame(base);
  vs4_scenario::match_frame(ctx, base);
  scenario_intro(ctx, base);
  if (const int cover = vs4_scenario::cover_due(base)) vs4_menus::cover(ctx, base, cover);  // (the first frame's too: no display drawn yet)
  {
    const gekko::u32 state = ppc::load_be<gekko::u32>(base + kPlayState);
    const gekko::u32 request = ppc::load_be<gekko::u32>(base + kPlayRequest);
    const bool bracket = ppc::load_be<gekko::u32>(base + kScreen) == kBracketScreen;
    if (bracket && request == kVersusShown) {
      g_versus_waits = true;
      ppc::store_be<gekko::u32>(base + kPlayRequest, kNoRequest);
    } else if (g_versus_waits && !bracket) {
      g_versus_waits = false;
      if (state != kVersusShown && request == kNoRequest) ppc::store_be<gekko::u32>(base + kPlayRequest, kVersusShown);
    }
  }
  // The Sega Cup (league.h, free_cup) has no continue (the Arcade Cup's
  // only): lost is out. The game asks for its continue (PMD 20) after a match
  // lost, or for the end without one (31) when its setting has none (the
  // settings' +6 1: 8006E490); the continue's countdown run out asks for
  // that too (8006FE34). Here it is asked for at once.
  if (vs4_league::free_cup() && ppc::load_be<gekko::u32>(base + kPlayRequest) == kContinue) {
    ppc::store_be<gekko::u32>(base + kPlayRequest, kNoContinueEnd);
    std::fprintf(stderr, "[vs4] sega cup: lost, no continue\n");
  }
  if (!g_time_limits.load(std::memory_order_relaxed) && (human(base, 0) || human(base, 1)) &&
      ppc::load_be<gekko::u32>(base + kPlayRequest) == kNoRequest) {
    switch (ppc::load_be<gekko::u32>(base + kPlayState)) {
      case kMemberChange:
        if (ppc::load_be<gekko::u32>(base + kPlayersDone) != 1) hold(base, kPlayTimer, 0);
        break;
      case kThrowIn:
      case kGoalKick:
      case kCornerKick:
      case kFreeKick:
      case kPenaltyKick:
        hold(base, kPlayTimer, 0);
        break;
      case kHalfTime: {
        bool go_on = false;
        for (int player = 0; player < 2; ++player)
          go_on |= human(base, player) && (pressed(base, player) & (kShortPass | kLongPass | kShoot)) &&
                   !(pressed(base, player) & kStart);
        if (go_on) set_timer(base, kPlayTimer, 1);  // out this frame: the second half
        else hold(base, kPlayTimer, 0, kHalfTimeHold);
        break;
      }
      case kContinue: {
        const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
        const int player = match ? static_cast<gekko::s8>(base[match + 0xC]) : 0;
        if ((player == 0 || player == 1) && (pressed(base, player) & (kLongPass | kShoot))) set_timer(base, kPlayTimer, 1);
        else hold(base, kPlayTimer, 0);
        break;
      }
      case kNameEntry:
        hold(base, kPlayTimer, 5, 0xFF0);  // confirmed: 5; from 0xFF0 down it looks for that
        break;
      default: break;
    }
  }
  __imp__fn_80075EE4(ctx, base);
}

// __OSDBJump (801C1184) is the SDK's "bla 0x60": the template OSInit copies
// into low memory as the jump to a debugger. It is never meant to run where it
// is; if it is called, say so and carry on instead of jumping to 0x60.
PPC_FUNC(__OSDBJump) {
  std::fprintf(stderr, "[vs4] __OSDBJump called (from %08X): the jump to 0x60 is skipped\n", ctx.lr);
}

// The culling frustum builder: from the camera's position (r3) and vertical
// field of view (f1) it makes the four planes at 80489434 that
// fn_8005E2AC tests bounding spheres against (the players' models among
// them: 8007DA90, 8007B080). Its horizontal angle comes from the
// picture's width over its height, so in widescreen the players in the side
// strips were left out while their shadows (not culled) stayed, and in
// replays they popped in at the 4:3 edges. For the call, the width is the
// widescreen picture's (the projection, made elsewhere, is unchanged).
// The side camera's view widened (see camera_widening): the angle in degrees
// (f1) the view setups 8007F934 and 8007FCAC give the projection
// (fn_800F313C, from 8007FBD4 and 8007FDE4) and the culling (below).
void widen_view(::ppc::Context& ctx, const gekko::u8* base) {
  const float widen = camera_widening();
  if (widen == 1.0f || !side_camera(base)) return;
  const double half = ctx.fpr[1].d0() * 3.14159265358979 / 360.0;
  ctx.fpr[1].set0(std::atan(std::tan(half) * widen) * 360.0 / 3.14159265358979);
}

PPC_FUNC(fn_800F313C) {
  if (ctx.lr == 0x8007FBD4u || ctx.lr == 0x8007FDE4u) widen_view(ctx, base);
  __imp__fn_800F313C(ctx, base);
}

PPC_FUNC(fn_8005E3B8) {
  if (ctx.lr == 0x8007FBE4u || ctx.lr == 0x8007FDF4u) widen_view(ctx, base);
  with_wide(base, kScreenWidth, [&] { __imp__fn_8005E3B8(ctx, base); });
}

// The markers' size (the launcher's setting), 1 for the game's. While
// fn_80033E74 draws them, each position matrix it loads (GXLoadPosMtxImm, r3)
// has its rotation and scale part shrunk; the marker's lowest piece stays
// where the game puts it (over the player's head, or at the picture's edge)
// and the others move towards it by as much (see below).
std::atomic<float> g_marker_scale{1.0f};
bool g_drawing_markers = false;  // game thread only
float g_marker_anchor[3];        // the current marker's first piece, in view space
bool g_marker_anchored = false;  // ... found (each player's call starts without)

void vs4_set_marker_size(gekko::u8*, int percent) {
  g_marker_scale.store(static_cast<float>(percent) / 100.0f, std::memory_order_relaxed);
}

PPC_FUNC(GXLoadPosMtxImm) {
  const float scale = g_marker_scale.load(std::memory_order_relaxed);
  // The game places each marker from the head's place on the screen
  // (GXProject, with the projection in use) back in view space with its own
  // view angle, then draws it with the projection: with the side camera's
  // view widened (see camera_widening) that put the markers closer to the
  // picture's middle by as much, and smaller (they lagged behind their
  // players). Their x and y in view space grow by as much again, so they sit
  // over the heads at the size they have from the game's view.
  const float widen = g_drawing_markers && side_camera(base) ? camera_widening() : 1.0f;
  // The markers off (Settings::hud_markers): their pieces' matrix zero,
  // the piece drawn to nothing. Loaded from (the return address) 80034384
  // the arrow at the picture's edge, 8003450C the arrow under the marker,
  // 800345B8 the marker (P1, COM), 800346D4 and 80034734 the bar beside it
  // (the dash's), its frame and its bar.
  if (g_drawing_markers) {
    const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
    if ((from == 0x80034384u || from == 0x8003450Cu || from == 0x800345B8u || from == 0x800346D4u ||
         from == 0x80034734u) && hud_hidden(kHudMarkers)) {
      gekko::u8* m = base + static_cast<gekko::u32>(ctx.gpr[3]);
      float saved[12];
      for (int i = 0; i < 12; ++i) {
        saved[i] = load_float(m + 4 * i);
        store_float(m + 4 * i, 0.0f);
      }
      __imp__GXLoadPosMtxImm(ctx, base);
      for (int i = 0; i < 12; ++i) store_float(m + 4 * i, saved[i]);
      return;
    }
  }
  if (!g_drawing_markers || (scale == 1.0f && widen == 1.0f)) {
    __imp__GXLoadPosMtxImm(ctx, base);
    return;
  }
  gekko::u8* m = base + static_cast<gekko::u32>(ctx.gpr[3]);  // 3 rows of 4 floats
  float saved[12];
  for (int i = 0; i < 12; ++i) {
    saved[i] = load_float(m + 4 * i);
    if (i % 4 != 3) store_float(m + 4 * i, saved[i] * scale);
  }
  // A marker's pieces (the arrow, the name and the gauge, loaded from
  // 8003450C on) keep their places relative to its first, the lowest,
  // shrunk as much, so the marker stays together over the head. The mark
  // loaded from 80034384 (at the feet) only shrinks around its own place.
  if (ctx.lr != 0x80034384u) {
    if (!g_marker_anchored) {
      for (int k = 0; k < 3; ++k) g_marker_anchor[k] = saved[4 * k + 3];
      g_marker_anchored = true;
    }
    for (int k = 0; k < 3; ++k)
      store_float(m + 16 * k + 12, g_marker_anchor[k] + (saved[4 * k + 3] - g_marker_anchor[k]) * scale);
  }
  for (int i = 0; i < 8; ++i) store_float(m + 4 * i, load_float(m + 4 * i) * widen);  // rows x and y
  __imp__GXLoadPosMtxImm(ctx, base);
  for (int i = 0; i < 12; ++i) store_float(m + 4 * i, saved[i]);
}

// The players' markers (P1/P2 over their heads): a player outside the
// picture's half width gets an arrow at its edge instead. In widescreen that
// edge is the wide picture's, so a player in a side strip keeps the marker
// over its head, and the arrow points from the real edge.
PPC_FUNC(fn_80033E74) {
  g_drawing_markers = true;  // their size (GXLoadPosMtxImm, below)
  g_marker_anchored = false;
  with_wide(base, kHalfScreenWidth, [&] { __imp__fn_80033E74(ctx, base); });
  g_drawing_markers = false;
}

// The replay after a goal (the launcher's setting). The game shows its long
// one, the goal again up to three times (a pass counter at r13-0xA44, each
// pass its own stretch of the goal: 80094CA4), when the goal's rating
// (r13-0x9AC) is the day's best (a halfword at 804BB100) and over 100; a
// rating of 300 or more makes it "super best" (its own music). The goal's
// replay is built by 8009472C (other replays, of fouls or offside, by other
// functions); the check is made in setting up each pass (80094CA4, also
// from 8009472C) and in the start's choice of music (800726C4, between
// fn_80090C00, which works the rating out again, and the music; with the
// check true it then keeps the rating in the scorer's record).
// With Best, for a goal's replay only, the check sees a day's best equal to
// the rating, and the rating at least 101, for exactly those moments: in
// 80094CA4 (which changes neither), and from the end of fn_80090C00 to the
// music. Afterwards both, and the scorers' records, are the game's again, so
// the day's best, the ratings and the records stay the game's own (it also
// updates the day's best itself, outside these moments), and a real
// "super best" stays one. Skipping the replay (a pass or a shot) is checked
// apart from this and works as before.
constexpr gekko::u32 kRating = kR13 - 0x9AC, kDayBest = 0x804BB100;
std::atomic<bool> g_best_replays{false};

void vs4_set_best_replays(gekko::u8*, bool best) { g_best_replays.store(best, std::memory_order_relaxed); }

// The check made true: the rating and the day's best as they were.
struct BestCheck {
  gekko::u32 rating;
  gekko::u16 day_best;
};

BestCheck force_best(gekko::u8* base) {
  const BestCheck was{ppc::load_be<gekko::u32>(base + kRating), ppc::load_be<gekko::u16>(base + kDayBest)};
  const gekko::s32 shown = std::max<gekko::s32>(static_cast<gekko::s32>(was.rating), 101);
  ppc::store_be<gekko::u32>(base + kRating, static_cast<gekko::u32>(shown));
  ppc::store_be<gekko::u16>(base + kDayBest, static_cast<gekko::u16>(shown));
  return was;
}

void unforce_best(gekko::u8* base, const BestCheck& was) {
  ppc::store_be<gekko::u32>(base + kRating, was.rating);
  ppc::store_be<gekko::u16>(base + kDayBest, was.day_best);
}

bool best_replay_now(const gekko::u8* base) {
  return g_goal_replay && g_best_replays.load(std::memory_order_relaxed) &&
         ppc::load_be<gekko::u32>(base + kPlayState) == kGoalReplay;
}

// Instant replay (v1.4, the options menu's INSTANT REPLAY): the last seconds
// of the match again, the game's own replay as it plays one for an offside.
// The game records each frame of a match in a ring (the recorder r13-0xA70:
// 640 frames, 10.7 s); fn_8009736C (r3 the recorder, r4 the ball's touches
// r13-0xED8) makes the scene of it, then state 14 (kGoalReplay) plays it:
// "REPLAY" and the game's cameras. A replay of the game's ends in a
// kick-off: here the match as it was before is kept in memory
// (save_states::request_keep) and put back when the player leaves the
// replay, and it goes on where it was, the same moment.
//
// The replay's play (fn_8009354C, each frame: r3 the recorder): the scene's
// place, frames from its start, a float at +0x3C, goes on by the game's
// replay speed (a float at r13-0xCA4, 1.0) and puts players, ball and camera
// where they were then (fn_80096780, fn_800954F0). The speed set around the
// call plays it backward (-1) or stands it (0: the replay does not end then).
// The camera: the camera's (r13-0xEC8) replay camera, a byte at +0x1E0,
// chosen as the replay begins (fn_8009BD34 from fn_8009354C: fn_8009B718 by
// the scene) and followed each frame, so another one there takes at once.
// The game's are 2-0xF and 0x41, each a set of places it cuts between as
// the ball goes; Long pass goes through the game's choice and
// kReplayCameras. Left out: 5, 6 and 0xF stay close on one player (the ball
// out of the picture), 2 stands low behind the boards, the others are much
// like those kept.
//
// The player steers it (the host's input; the game gets none meanwhile):
// a gamepad's right trigger (or the lever right) plays it on twice as fast,
// the left trigger (or the lever left) back (let go: on again), Short pass
// stands it and plays it on, Switch player / Dash a frame back / on (and it
// stands), Long pass the next camera, Start back to the match. At either
// end it stands. A gamepad's right stick turns the view round the ball
// (left, right) and brings it nearer or farther (up, down): fn_8007F818
// below. It begins with the match's camera (as the player saw the match,
// fn_800225D4 below), then the game's choice and the others. It says
// nothing (fn_8008EF0C: the game's "So close" at its start, ours
// "Nice save").
constexpr gekko::u32 kRecorder = kR13 - 0xA70, kReplaySpeed = kR13 - 0xCA4, kBallTouches = kR13 - 0xED8;
constexpr gekko::u32 kScenePlace = 0x3C, kReplayCamera = 0x1E0;
constexpr float kReplayFast = 2.0f;  // the lever right
// The free camera at full stick: a quarter turn in under a second, the
// distance halved or doubled in about one; from a sixth to 2.5 times it
// (its near plane made for it: fn_800F2E70).
constexpr float kIrTurnRate = 0.03f, kIrZoomRate = 0.012f, kIrZoomMin = 0.16f, kIrZoomMax = 2.5f;
// 3 high behind the play, 7 lower and closer, 4 and 9 from the stands and
// high (cutting), 0x41 the whole pitch from high behind a goal.
constexpr gekko::u8 kReplayCameras[] = {3, 7, 4, 9, 0x41};
enum class Ir { idle, keeping, playing, leaving };
Ir g_ir = Ir::idle;                    // game thread
std::atomic<bool> g_ir_on{false};      // the replay has the controls (any thread)
std::atomic<bool> g_ir_asked{false};   // the menu asked for one
std::atomic<int> g_menu_change{0};     // the options menu's CHANGE PLAYERS: the player + 1 (below)
// The host's input while it has them: the lever (-1, 0, 1) and presses.
std::atomic<int> g_ir_lever{0};
std::atomic<float> g_ir_turn{0.0f}, g_ir_near{0.0f};  // a gamepad's right stick (right, up: -1 to 1)
std::atomic<unsigned> g_ir_toggle{0}, g_ir_back{0}, g_ir_on_step{0}, g_ir_camera{0}, g_ir_leave{0};
struct IrPlay {
  unsigned toggle = 0, back = 0, step = 0, camera_presses = 0, leave = 0;  // presses taken
  bool standing = false;
  int camera = 0;        // 0 the match's camera, 1 the game's choice, else kReplayCameras[camera - 2]
  int game_camera = -1;  // the game's choice, once known
  gekko::u8 match_camera = 1;  // the match's camera's state as the menu was opened (1 or 2)
  int frames = 0;
  int calls = 0;         // its play's (fn_8009354C)
  float turn = 0.0f, zoom = 1.0f;  // the free camera (fn_8007F818): radians round the ball, its distance times
};
IrPlay g_ir_play;

// 30 seconds: the game's ring holds 640 frames (10.7 s), 40 blocks of 16
// frames, 0x318 bytes each, at the recorder's +0x1C (fn_8009713C writes a
// frame each frame of play: +0x24 the next one, +0x28 and +0x2C the ring's
// first and last, +0x38 set once it went round; the scene from +0x30, the
// oldest whole block, to +0x34, the block being written). Each block it
// writes is copied into a ring of ours of kReplayBlocks (kReplayRing, in
// guest memory: a save state has it too), and so are the blocks before it
// still in the game's ring: the game writes into earlier frames too (who
// had the ball, once a pass is taken; left as it was, the replay found a
// player -2 and crashed). The instant replay puts ours
// in the recorder before the game makes its scene (the match, the recorder
// with it, is put back after the replay). The replay begins at the
// ring's start: up to 30 seconds before the menu was opened.
constexpr gekko::u32 kRingBlock = 0x318, kRingBlockFrames = 16, kGameRingLast = 0x27F;
constexpr gekko::u32 kReplayRing = vs4_menus::kReplayRing, kReplayBlocks = 114;  // 30.4 s
constexpr gekko::u32 kReplayRingLast = kReplayBlocks * kRingBlockFrames - 1;
// After the blocks, words: the game's ring and its block last copied, its
// next frame then, ours: the block, the next frame, gone round (a byte),
// the game's gone round then (a byte); at +0x18 the blocks copied since
// the game's ring began.
constexpr gekko::u32 kReplayRingState = kReplayRing + kReplayBlocks * kRingBlock;
constexpr gekko::u32 kReplayLaidOut = vs4_menus::kReplayRing + 0x18000;
constexpr gekko::u32 kPlayScene = 0x8049E3C0, kPlaySceneRing = 0x8049ECC0;
static_assert(kReplayRingState + 0x20 <= vs4_menus::kReplayRing + 0x18000 && kReplayBlocks * kRingBlock <= 0x18000);

void mirror_replay_ring(gekko::u8* base, gekko::u32 rec) {
  if (!rec || rec != ppc::load_be<gekko::u32>(base + kRecorder)) return;
  const gekko::u32 ring = ppc::load_be<gekko::u32>(base + rec + 0x1C), next = ppc::load_be<gekko::u32>(base + rec + 0x24);
  if (!ring || ppc::load_be<gekko::u32>(base + rec + 0x28) != 0 || ppc::load_be<gekko::u32>(base + rec + 0x2C) != kGameRingLast ||
      next > kGameRingLast)
    return;  // (not the game's own ring: ours, in a replay)
  const gekko::u32 s = kReplayRingState;
  const bool round = base[rec + 0x38] != 0;
  const gekko::u32 seen_ring = ppc::load_be<gekko::u32>(base + s), seen_next = ppc::load_be<gekko::u32>(base + s + 8);
  if (ring == seen_ring && next == seen_next) return;  // nothing written
  const gekko::u32 written = next == 0 ? kGameRingLast : next - 1;
  const gekko::u32 block = written / kRingBlockFrames;
  gekko::u32 ours = ppc::load_be<gekko::u32>(base + s + 0xC), blocks = ppc::load_be<gekko::u32>(base + s + 0x18);
  bool ours_round = base[s + 0x14] != 0;
  if (ring != seen_ring || (!round && next < seen_next) || (base[s + 0x15] && !round)) {
    ours = 0;  // the game's ring begun again
    ours_round = false;
    blocks = 0;
  } else if (block != ppc::load_be<gekko::u32>(base + s + 4) && ++ours == kReplayBlocks) {
    ours = 0;
    ours_round = true;
  }
  if (block != ppc::load_be<gekko::u32>(base + s + 4) || blocks == 0) ++blocks;
  constexpr gekko::u32 kGameBlocks = (kGameRingLast + 1) / kRingBlockFrames;
  for (gekko::u32 k = 0; k < std::min(blocks, kGameBlocks); ++k)
    std::memcpy(base + kReplayRing + (ours + kReplayBlocks - k) % kReplayBlocks * kRingBlock,
                base + ring + (block + kGameBlocks - k) % kGameBlocks * kRingBlock, kRingBlock);
  gekko::u32 ours_next = ours * kRingBlockFrames + written % kRingBlockFrames + 1;
  if (ours_next > kReplayRingLast) {
    ours_next = 0;
    ours_round = true;
  }
  ppc::store_be<gekko::u32>(base + s, ring);
  ppc::store_be<gekko::u32>(base + s + 4, block);
  ppc::store_be<gekko::u32>(base + s + 8, next);
  ppc::store_be<gekko::u32>(base + s + 0xC, ours);
  ppc::store_be<gekko::u32>(base + s + 0x10, ours_next);
  base[s + 0x14] = ours_round;
  base[s + 0x15] = round;
  ppc::store_be<gekko::u32>(base + s + 0x18, std::min(blocks, kReplayBlocks));
}

PPC_FUNC(fn_8009713C) {
  const gekko::u32 rec = static_cast<gekko::u32>(ctx.gpr[3]);
  __imp__fn_8009713C(ctx, base);
  mirror_replay_ring(base, rec);
}

// Before the instant replay's scene: ours in the recorder, when it holds
// more than the game's (and is up to date).
void replay_ring_in(gekko::u8* base) {
  const gekko::u32 rec = ppc::load_be<gekko::u32>(base + kRecorder);
  if (!rec) return;
  const gekko::u32 s = kReplayRingState;
  const gekko::u32 ring = ppc::load_be<gekko::u32>(base + rec + 0x1C), next = ppc::load_be<gekko::u32>(base + rec + 0x24);
  if (ppc::load_be<gekko::u32>(base + rec + 0x2C) != kGameRingLast || ring != ppc::load_be<gekko::u32>(base + s) ||
      next != ppc::load_be<gekko::u32>(base + s + 8))
    return;
  const gekko::u32 frames_game = base[rec + 0x38] ? kGameRingLast + 1 - kRingBlockFrames : next & ~(kRingBlockFrames - 1);
  const gekko::u32 ours_next = ppc::load_be<gekko::u32>(base + s + 0x10);
  const bool ours_round = base[s + 0x14] != 0;
  const gekko::u32 end = ours_next & ~(kRingBlockFrames - 1);
  const gekko::u32 start = ours_round ? (end + kRingBlockFrames) % (kReplayRingLast + 1) : 0;
  const gekko::u32 frames = ours_round ? kReplayRingLast + 1 - kRingBlockFrames : end;
  if (frames <= frames_game) return;
  // The scene's ring is its +0x54. The replay (fn_8009472C) lays it out
  // from its start in the ring of the scene it plays (fn_80092A50:
  // kPlayScene, its own of 1280 frames at most, 0x8049ECC0, larger ones ran
  // over into the game's data): that one gets ours, kReplayLaidOut.
  const gekko::u32 scene = ppc::load_be<gekko::u32>(base + rec + 0x4C);
  if (!scene || ppc::load_be<gekko::u32>(base + scene + 0x54) != ring ||
      ppc::load_be<gekko::u32>(base + kPlayScene + 0x54) != kPlaySceneRing)
    return;
  ppc::store_be<gekko::u32>(base + scene + 0x54, kReplayRing);
  ppc::store_be<gekko::u32>(base + kPlayScene + 0x54, kReplayLaidOut);
  ppc::store_be<gekko::u32>(base + rec + 0x1C, kReplayRing);
  ppc::store_be<gekko::u32>(base + rec + 0x24, ours_next);
  ppc::store_be<gekko::u32>(base + rec + 0x28, 0);
  ppc::store_be<gekko::u32>(base + rec + 0x2C, kReplayRingLast);
  ppc::store_be<gekko::u32>(base + rec + 0x30, start);
  ppc::store_be<gekko::u32>(base + rec + 0x34, end);
  base[rec + 0x38] = ours_round;
  std::fprintf(stderr, "[replay] %u frames (the game's %u)\n", frames, frames_game);
}

// The states a replay can be asked in: play and its stoppages (kick-off to
// the set pieces), not a replay, the half time, the end.
bool instant_replay_allowed(const gekko::u8* base) {
  const gekko::u32 ps = ppc::load_be<gekko::u32>(base + kPlayState);
  return (ps == 4 || (ps >= 7 && ps <= 11)) && ppc::load_be<gekko::u32>(base + kRecorder) != 0;
}

void vs4_instant_replay() { g_ir_asked.store(true, std::memory_order_relaxed); }
bool vs4_instant_replay_on() { return g_ir_on.load(std::memory_order_relaxed); }
// A screenshot asked for in the instant replay (Y / Keeper out; the
// launcher's Game::screenshot_asked, taken once).
std::atomic<bool> g_ir_shot{false};
bool vs4_screenshot_asked() { return g_ir_shot.exchange(false, std::memory_order_relaxed); }

// From the host's input (vs4_own_buttons): while the replay has the
// controls, they are its, and the game gets none.
// The replays' videos (the launcher's, Game::replay_shown): a replay of the
// game's is shown (1: the match's state 14, a goal's or a chance's, or 19,
// the highlights after the final whistle; 2: the instant replay), from the
// main loop's top each frame. While one is, the save key (a menu's down:
// D-pad down, the cursor key down) asks for its video (Game::replay_save_asked).
constexpr gekko::u32 kHighlightsState = 19;  // PMD_GoalRush
std::atomic<int> g_replay_shown{0};
std::atomic<bool> g_replay_save{false};
void replay_video_frame(const gekko::u8* base) {
  int shown = 0;
  if (g_ir != Ir::idle) shown = 2;
  else if (ppc::load_be<gekko::u32>(base + kMatch) && ppc::load_be<gekko::u32>(base + kMode) != 2) {  // (not the title's demo)
    const gekko::u32 state = ppc::load_be<gekko::u32>(base + kPlayState);
    if (state == kGoalReplay || state == kHighlightsState) shown = 1;
  }
  g_replay_shown.store(shown, std::memory_order_relaxed);
}
int vs4_replay_shown() { return g_replay_shown.load(std::memory_order_relaxed); }
bool vs4_replay_save_asked() { return g_replay_save.exchange(false, std::memory_order_relaxed); }
void replay_save_key(const triforce::Controls& c) {
  static bool held = true;  // held as a replay comes: not a press
  bool down = false;
  for (const triforce::PlayerControls& p : c.players) down |= p.menu_y < -0.5f;
  if (!g_replay_shown.load(std::memory_order_relaxed)) {
    held = down;
    return;
  }
  if (down && !held) g_replay_save.store(true, std::memory_order_relaxed);
  held = down;
}

void instant_replay_controls(triforce::Controls& c) {
  static bool held[6] = {};
  if (!g_ir_on.load(std::memory_order_relaxed)) {
    for (bool& h : held) h = true;  // a button held as it comes is not a press
    return;
  }
  float lever = 0.0f;
  bool now[6] = {};
  for (const triforce::PlayerControls& p : c.players) {
    if (std::abs(p.lever_x) > std::abs(lever)) lever = p.lever_x;
    now[0] |= p.short_pass;
    // (Not while a trigger winds it: Dash may be the right trigger, FIFA
    // style. A gamepad's shoulders step it whatever they are bound to.)
    if (c.pad_left_trigger <= 0.5f && c.pad_right_trigger <= 0.5f) {
      now[1] |= p.switch_player;
      now[2] |= p.dash;
    }
    now[3] |= p.long_pass;
    now[4] |= p.start;  // (Back: the launcher's, game.instant_replay)
    now[5] |= p.keeper_out;  // Y: a screenshot
  }
  now[4] |= c.start;
  now[1] |= c.pad_left_shoulder;
  now[2] |= c.pad_right_shoulder;
  std::atomic<unsigned>* const counts[5] = {&g_ir_toggle, &g_ir_back, &g_ir_on_step, &g_ir_camera, &g_ir_leave};
  for (int i = 0; i < 5; ++i) {
    if (now[i] && !held[i]) counts[i]->fetch_add(1, std::memory_order_relaxed);
    held[i] = now[i];
  }
  if (now[5] && !held[5]) g_ir_shot.store(true, std::memory_order_relaxed);
  held[5] = now[5];
  int way = lever > 0.5f ? 1 : lever < -0.5f ? -1 : 0;
  if (c.pad_right_trigger > 0.5f) way = 1;
  if (c.pad_left_trigger > 0.5f) way = -1;
  g_ir_lever.store(way, std::memory_order_relaxed);
  // The right stick, past a dead zone of a fifth.
  const auto stick = [](float v) { return std::fabs(v) < 0.2f ? 0.0f : (v - std::copysign(0.2f, v)) / 0.8f; };
  g_ir_turn.store(stick(c.pad_right_x), std::memory_order_relaxed);
  g_ir_near.store(stick(c.pad_right_y), std::memory_order_relaxed);
  const triforce::Controls none;
  c.start = false;
  c.players = none.players;
}

// Each frame, from the main loop (after the save states' point).
void instant_replay_frame(::ppc::Context& ctx, gekko::u8* base) {
  const bool asked = g_ir_asked.exchange(false, std::memory_order_relaxed);
  switch (g_ir) {
    case Ir::idle:
      if (!asked) return;
      if (!instant_replay_allowed(base)) {
        std::fprintf(stderr, "[replay] not now (match state %u)\n", ppc::load_be<gekko::u32>(base + kPlayState));
        return;
      }
      save_states::request_keep();
      g_ir = Ir::keeping;
      return;
    case Ir::keeping: {
      if (save_states::keeping()) return;
      if (!save_states::kept() || !instant_replay_allowed(base)) {
        // (Not kept, or the match went on meanwhile: a goal, a foul.)
        std::fprintf(stderr, "[replay] not now (%s, match state %u)\n", save_states::kept() ? "the match went on" : "no state",
                     ppc::load_be<gekko::u32>(base + kPlayState));
        save_states::drop_kept();
        g_ir = Ir::idle;
        return;
      }
      replay_ring_in(base);
      const ::ppc::Context saved = ctx;
      ctx.gpr[3] = ppc::load_be<gekko::u32>(base + kRecorder);
      ctx.gpr[4] = ppc::load_be<gekko::u32>(base + kBallTouches);
      ctx.lr = 0;
      fn_8009736C(ctx, base);
      ctx = saved;
      ppc::store_be<gekko::u32>(base + kPlayRequest, kGoalReplay);
      g_ir_play = IrPlay{};
      g_ir_play.toggle = g_ir_toggle.load(std::memory_order_relaxed);
      g_ir_play.back = g_ir_back.load(std::memory_order_relaxed);
      g_ir_play.step = g_ir_on_step.load(std::memory_order_relaxed);
      g_ir_play.camera_presses = g_ir_camera.load(std::memory_order_relaxed);
      g_ir_play.leave = g_ir_leave.load(std::memory_order_relaxed);
      if (const gekko::u32 camera = ppc::load_be<gekko::u32>(base + kCamera); camera && (base[camera + 0x118] == 1 || base[camera + 0x118] == 2))
        g_ir_play.match_camera = base[camera + 0x118];
      g_ir_on.store(true, std::memory_order_relaxed);
      g_ir = Ir::playing;
      std::fprintf(stderr, "[replay] on (match state %u)\n", ppc::load_be<gekko::u32>(base + kPlayState));
      return;
    }
    case Ir::playing: {
      const unsigned leave = g_ir_leave.load(std::memory_order_relaxed);
      const bool ended = ++g_ir_play.frames > 30 && ppc::load_be<gekko::u32>(base + kPlayState) != kGoalReplay;
      if (leave == g_ir_play.leave && !ended && !asked) return;
      if (ended) std::fprintf(stderr, "[replay] the game left the replay (state %u)\n", ppc::load_be<gekko::u32>(base + kPlayState));
      save_states::request_restore();
      g_ir = Ir::leaving;
      return;
    }
    case Ir::leaving:
      if (save_states::restoring()) return;
      save_states::drop_kept();
      g_ir_on.store(false, std::memory_order_relaxed);
      g_ir = Ir::idle;
      std::fprintf(stderr, "[replay] back to the match\n");
      return;
  }
}

PPC_FUNC(fn_8009354C) {
  if (g_ir != Ir::playing || ppc::load_be<gekko::u32>(base + kPlayState) != kGoalReplay) {
    __imp__fn_8009354C(ctx, base);
    return;
  }
  const gekko::u32 rec = static_cast<gekko::u32>(ctx.gpr[3]);
  IrPlay& p = g_ir_play;
  const auto take = [](std::atomic<unsigned>& count, unsigned& taken) {
    const unsigned now = count.load(std::memory_order_relaxed);
    const int n = static_cast<int>(now - taken);
    taken = now;
    return n;
  };
  if (take(g_ir_toggle, p.toggle) % 2) p.standing = !p.standing;
  const int steps = take(g_ir_on_step, p.step) - take(g_ir_back, p.back);
  const int cameras = take(g_ir_camera, p.camera_presses);
  int lever = g_ir_lever.load(std::memory_order_relaxed);
  float speed = 1.0f;
  if (lever < 0) speed = -1.0f;
  else if (lever > 0) {
    p.standing = false;
    speed = kReplayFast;
  }
  else if (p.standing) speed = 0.0f;
  float place = load_float(base + rec + kScenePlace);
  if (steps) {
    p.standing = true;
    speed = 0.0f;
    place += static_cast<float>(steps);
  }
  // Either end: it stands there. The scene in the ring: from its start
  // (+0x30) to its end (+0x34), the ring's last frame at +0x2C.
  const float ring = static_cast<float>(ppc::load_be<gekko::u32>(base + rec + 0x2C) + 1);
  const float first = static_cast<float>(ppc::load_be<gekko::u32>(base + rec + 0x30));
  float length = static_cast<float>(ppc::load_be<gekko::u32>(base + rec + 0x34)) - first;
  if (length < 0.0f) length += ring;
  const float last = length - 2.0f;  // (at its end the game ends the replay)
  ++p.calls;
  const float into = place - first;
  float to = std::clamp(into, 0.0f, last);
  if (to + speed < 0.0f) speed = -to;
  if (to + speed > last) speed = last - to;
  place += to - into;
  store_float(base + rec + kScenePlace, place);
  const float game_speed = load_float(base + kReplaySpeed);
  store_float(base + kReplaySpeed, speed * game_speed);
  // Other than on at its speed (back, faster, a step): each player's pose
  // made anew from the scene (as at its first frame, r4 1). The game's
  // following one (r4 0) goes on from the last frame's, one frame on,
  // and stood or jumped (the players twitched).
  if (speed != 1.0f || steps) ctx.gpr[4] = 1;
  __imp__fn_8009354C(ctx, base);
  store_float(base + kReplaySpeed, game_speed);
  // The free camera: the right stick each frame; another camera sets it back.
  if (cameras) p.turn = 0.0f, p.zoom = 1.0f;
  p.turn = std::remainder(p.turn + kIrTurnRate * g_ir_turn.load(std::memory_order_relaxed), 6.2831853f);
  p.zoom = std::clamp(p.zoom * std::exp(-kIrZoomRate * g_ir_near.load(std::memory_order_relaxed)), kIrZoomMin, kIrZoomMax);
  // The camera (after the call: its first frame chooses the game's).
  if (const gekko::u32 camera = ppc::load_be<gekko::u32>(base + kR13 - 0xEC8)) {
    if (p.game_camera < 0) p.game_camera = base[camera + kReplayCamera];
    constexpr int kChoices = 2 + static_cast<int>(sizeof kReplayCameras);
    p.camera = (p.camera + cameras) % kChoices;
    // (The game's own is skipped in the list: it comes second.)
    if (p.camera > 1 && kReplayCameras[p.camera - 2] == p.game_camera) p.camera = (p.camera + 1) % kChoices;
    base[camera + kReplayCamera] = p.camera <= 1 ? static_cast<gekko::u8>(p.game_camera) : kReplayCameras[p.camera - 2];
    // Back from the match's camera: the replay's again, at once.
    if (p.camera != 0 && base[camera] == 0 && (base[camera + 0x118] == 1 || base[camera + 0x118] == 2)) base[camera + 0x118] = 10;
  }
}
// The match's camera in the instant replay (its first choice, as the
// player saw the match): the camera function (fn_800225D4) runs the match's
// camera (kind 0) by its state (+0x118, fn_80024520), which in the match's
// states 14, 19 and 28 (a replay) it sets to 10, the replay's camera
// (kReplayCamera). Here it runs as in play (state 4): the side camera that
// follows the ball, in the state it had, with the player's camera distance.
PPC_FUNC(fn_800225D4) {
  const gekko::u32 camera = ppc::load_be<gekko::u32>(base + kCamera);
  if (g_ir != Ir::playing || g_ir_play.camera != 0 || !camera || base[camera] != 0 ||
      ppc::load_be<gekko::u32>(base + kPlayState) != kGoalReplay) {
    __imp__fn_800225D4(ctx, base);
    return;
  }
  if (base[camera + 0x118] != 1 && base[camera + 0x118] != 2) base[camera + 0x118] = g_ir_play.match_camera;
  ppc::store_be<gekko::u32>(base + kPlayState, 4);
  __imp__fn_800225D4(ctx, base);
  ppc::store_be<gekko::u32>(base + kPlayState, kGoalReplay);
}
// The instant replay's free camera (the right stick, IrPlay::turn and
// zoom): the view's look-at (fn_8007F818, called from the camera function
// at 80023008 with r4 the eye and r5 the point looked at, copies of the
// camera's +0x04 and +0x1C): the eye is turned round the upright through
// the point (the replay's cameras look at the ball, or close by: the
// match's ball, r13-0xE38, stands still in a replay, the replay's own is
// another) and its distance from it scaled; whatever camera is chosen, the
// view goes round the ball. The eye stays above the grass. It stays so on the
// stack: the camera function makes the view's angles of it next (801FBFE4:
// the camera's +0x28E, +0x290), by which the stadium (fn_80079278) chooses
// which of each stand's four copies (as made, turned, mirrored, both) to
// draw; with the game's eye there the stand behind its side camera was left
// out (the picture black).
float g_ir_eye_height = 0.0f;  // the free camera's eye's height (0: the game's eye)
PPC_FUNC(fn_8007F818) {
  if (ctx.lr != 0x80023008u || g_ir != Ir::playing || (g_ir_play.turn == 0.0f && g_ir_play.zoom == 1.0f)) {
    if (ctx.lr == 0x80023008u) g_ir_eye_height = 0.0f;  // the game's eye: its near plane
    __imp__fn_8007F818(ctx, base);
    return;
  }
  gekko::u8* const eye = base + static_cast<gekko::u32>(ctx.gpr[4]);
  const gekko::u8* const point = base + static_cast<gekko::u32>(ctx.gpr[5]);
  const float bx = load_float(point), by = load_float(point + 4), bz = load_float(point + 8);
  const float c = std::cos(g_ir_play.turn), s = std::sin(g_ir_play.turn);
  const float dx = load_float(eye) - bx, dy = load_float(eye + 4) - by, dz = load_float(eye + 8) - bz;
  const float z = g_ir_play.zoom;
  store_float(eye, bx + z * (dx * c - dz * s));
  store_float(eye + 4, std::max(by + z * dy, 0.6f));
  store_float(eye + 8, bz + z * (dx * s + dz * c));
  g_ir_eye_height = load_float(eye + 4);
  __imp__fn_8007F818(ctx, base);
}

// The near plane of the match's view: the frame's draw (fn_8007C7EC, at
// 8007C944) makes it of the camera's eye (+0x08, its height) less 0.1,
// between 0.1 and 10 (0.1 if r13-0xB54 is set): the eye looks down, so the
// grass nearer it than that is not in the picture. The free camera's eye
// (on the stack only, fn_8007F818) is lower and nearer than the camera's:
// with the camera's plane (up to 9.5 m) the players' shadows nearer the eye
// than it were cut away (the grass itself is drawn otherwise). Made of the
// free camera's eye, as the game makes it of its own.
constexpr gekko::u32 kCloseNear = kR13 - 0xB54;
PPC_FUNC(fn_800F2E70) {
  if (ctx.lr == 0x8007C948u && g_ir == Ir::playing && g_ir_eye_height > 0.0f && !ppc::load_be<gekko::u32>(base + kCloseNear))
    ctx.fpr[1].set0(std::clamp(g_ir_eye_height - 0.1f, 0.1f, 10.0f));
  __imp__fn_800F2E70(ctx, base);
}
PPC_FUNC(fn_8009472C) {
  g_goal_replay = ppc::load_be<gekko::u32>(base + kPlayState) == kGoalReplay && g_ir == Ir::idle;  // (not an instant replay)
  __imp__fn_8009472C(ctx, base);
}

PPC_FUNC(fn_80094CA4) {
  if (!best_replay_now(base)) {
    __imp__fn_80094CA4(ctx, base);
    return;
  }
  const BestCheck was = force_best(base);
  __imp__fn_80094CA4(ctx, base);
  unforce_best(base, was);
}

bool g_in_replay_start = false;  // 800726C4 is running (game thread)
bool g_start_forced = false;     // ... and the check is made true
bool g_start_changed = false;    // ... and that changed the game's choice
BestCheck g_start_was{};

PPC_FUNC(fn_80090C00) {
  __imp__fn_80090C00(ctx, base);
  if (g_in_replay_start && best_replay_now(base)) {
    g_start_was = force_best(base);
    g_start_forced = true;
    // Whether the game would have chosen the long replay anyway.
    g_start_changed = !(g_start_was.rating == g_start_was.day_best && g_start_was.day_best > 100);
  }
}

PPC_FUNC(fn_8008E3F0) {  // the music (r3): the check has been made
  vs4_league::before_music(base, static_cast<gekko::u32>(ctx.lr), &ctx.gpr[3]);
  if (g_start_forced) {
    unforce_best(base, g_start_was);
    g_start_forced = false;
  }
  __imp__fn_8008E3F0(ctx, base);
}

// The main menu's music (the team select's: Start on the title goes through
// the team select, league.h, and its music goes on) is stopped (fn_8008ECC8,
// both music streams at once) as a mode starts: from the main menu, the
// league's (10, from 80050B04: its screens were silent until the match) and
// the team select's (3, the Arcade Cup's, from 8005101C). Coming from the
// main menu (the mode before, r13-0xCFC, 7) it goes on, until the match's
// own music.
constexpr gekko::u32 kModeBefore = kR13 - 0xCFC, kStartMenuMode = 7;
PPC_FUNC(fn_8008ECC8) {
  const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
  const bool mode_start = from == 0x80050B08u || from == 0x80051020u;
  if (mode_start && ppc::load_be<gekko::u32>(base + kModeBefore) == kStartMenuMode) return;
  __imp__fn_8008ECC8(ctx, base);
}

// The main menu's cursor (its update fn_800FCA54 moves the entry, a byte at
// r13-0x830, with the lever up/down) makes no sound in the game: the start
// menu was its programmers'. Moved, it plays the team select's cursor sound
// (8008EFBC A9000400, as fn_800C8C60 does for a column's move).
// Back from the league's run (league.h), it starts the menu's music: the
// team select's (piece 0x3B, select_2006, as the team select plays it:
// fn_8008E5B4, r4 0, from 800CB810).
constexpr gekko::u32 kStartMenuCursor = kR13 - 0x830, kCursorSound = 0xA9000400, kMenuMusic = 0x3B;
PPC_FUNC(fn_800FCA54) {
  if (vs4_league::menu_music_due(base)) {
    const ::ppc::Context saved = ctx;
    ctx.gpr[3] = kMenuMusic;
    ctx.gpr[4] = 0;
    ctx.lr = 0;
    fn_8008E5B4(ctx, base);
    ctx = saved;
  }
  const gekko::u8 before = base[kStartMenuCursor];
  __imp__fn_800FCA54(ctx, base);
  if (base[kStartMenuCursor] == before) return;
  const ::ppc::Context saved = ctx;
  ctx.gpr[3] = kCursorSound;
  ctx.lr = 0;
  fn_8008EFBC(ctx, base);
  ctx = saved;
}



PPC_FUNC(fn_800726C4) {
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
  gekko::u32 records[2] = {};
  for (int i = 0; i < 2; ++i)
    if (match) records[i] = ppc::load_be<gekko::u32>(base + match + 0x18u * static_cast<gekko::u32>(i) + 0x24u);
  g_in_replay_start = true;
  g_start_changed = false;
  __imp__fn_800726C4(ctx, base);
  g_in_replay_start = false;
  if (g_start_forced) {  // no music after all
    unforce_best(base, g_start_was);
    g_start_forced = false;
  }
  // With the check made true, the game kept the rating in the scorer's
  // record: not its own choice, so the records are put back.
  if (g_start_changed && match)
    for (int i = 0; i < 2; ++i) ppc::store_be<gekko::u32>(base + match + 0x18u * static_cast<gekko::u32>(i) + 0x24u, records[i]);
}

// The ball's trail (the launcher's "Ball trail in replays"), from the ball's
// drawing (fn_8006C9FC) every frame: r3 the trail, a flag at +0 (it is on),
// a count at +8 and the ball's last 32 positions from +0xC. The game turns
// it on in a replay (state 14) when the goal is the day's best by its own
// check (the rating, the day's best and a flag at r13-0xBBC, as they are:
// not Best's forced check, see fn_80094CA4), or in "goal rush" (state 19)
// by checks of its own, while the replay's time (r13-0xA70, +0x24) is before
// one the scorer's record keeps. Turning on, it plays a sound (8008EFBC, each
// pass its own), and while on it draws the trail (fn_801394E4).
// Off: in a replay the trail stays off, as when the game's check is false.
std::atomic<bool> g_ball_trail{true};

void vs4_set_ball_trail(gekko::u8*, bool on) { g_ball_trail.store(on, std::memory_order_relaxed); }

PPC_FUNC(fn_801397C4) {
  if (!g_ball_trail.load(std::memory_order_relaxed) && ppc::load_be<gekko::u32>(base + kPlayState) == kGoalReplay) {
    base[static_cast<gekko::u32>(ctx.gpr[3])] = 0;
    return;
  }
  __imp__fn_801397C4(ctx, base);
}

// The button hints (the launcher's "Button hints"): at a set piece or with
// the goalkeeper holding the ball, the panel showing which button does what
// ("SHORT PASS", "LONG PASS" and their buttons) on the player's side, and in
// it the seconds left to choose. The match's 2D layout (the game's layout 4:
// table 8042D388, 12 bytes each, its 2D object at +1; the objects 0x40 bytes
// from r13+0x46C, each with its parts, 0x80 bytes, from +8 and their count at
// +0xC) has the panel as part 0x65 (player 1, left) or 0x66 (player 2, right)
// and the seconds as parts of their own, 0x67 and 0x68. Each frame a part's
// player (fn_802363A8) moves its animation on and draws it with
// fn_80236558 (r3 the part), which only draws. Off: the panels are not
// drawn; the seconds, the time to choose and the buttons stay as they are.
constexpr gekko::u32 kLayouts = 0x8042D388, kMatchLayout = 4, kScene = kR13 + 0x46C;
constexpr gekko::u32 kHintPanels[] = {0x65, 0x66};
// At a free kick also the goalkeeper's panel ("P1 GK" / "P2 GK", the lever
// that moves him), 0x69 and 0x6A, set up with the others (fn_8016E344).
constexpr gekko::u32 kKeeperPanels[] = {0x69, 0x6A};
constexpr gekko::u32 kHintSeconds[] = {0x67, 0x68};
std::atomic<bool> g_button_hints{true};

void vs4_set_button_hints(gekko::u8*, bool on) { g_button_hints.store(on, std::memory_order_relaxed); }

// Which of the match layout's parts in `list` (one per side) `part` is: its
// side (0 left, the home side; 1 right), -1 none.
int match_part(const gekko::u8* base, gekko::u32 part, const gekko::u32 (&list)[2]) {
  const gekko::u32 scene = ppc::load_be<gekko::u32>(base + kScene);
  if (!scene) return -1;
  const gekko::u32 object = scene + 0x40u * base[kLayouts + 12 * kMatchLayout + 1];
  const gekko::u32 parts = ppc::load_be<gekko::u32>(base + object + 8);
  const gekko::u32 count = ppc::load_be<gekko::u32>(base + object + 0xC);
  for (int side = 0; side < 2; ++side)
    if (list[side] < count && part == parts + 0x80u * list[side]) return side;
  return -1;
}

// A hint panel (the buttons', the goalkeeper's): its side, -1 none.
int hint_panel(const gekko::u8* base, gekko::u32 part) {
  const int side = match_part(base, part, kHintPanels);
  return side >= 0 ? side : match_part(base, part, kKeeperPanels);
}

// A side the COM plays (its controller, +0x48 of the side's part of the
// match, 0x18 apart: 2) has no hints: in the league the game counts the
// COM's side as a player's and showed them (e.g. its goalkeeper's at a free
// kick against it), nor its seconds.
bool com_side(const gekko::u8* base, int side) {
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
  return match && ppc::load_be<gekko::u32>(base + match + 0x18u * static_cast<gekko::u32>(side) + 0x48) == 2;
}

// (The match display's parts: see fn_80237420.)
constexpr gekko::u32 kChildrenDrawnFrom = 0x802365A8;
bool g_hud_parent_hidden = false, g_hud_last_hidden = false;  // game thread
PPC_FUNC(fn_80236558) {
  const int side = hint_panel(base, static_cast<gekko::u32>(ctx.gpr[3]));
  if (side >= 0 && (!g_button_hints.load(std::memory_order_relaxed) || com_side(base, side))) return;
  // The COM's side's seconds to choose, too.
  const int seconds = match_part(base, static_cast<gekko::u32>(ctx.gpr[3]), kHintSeconds);
  if (seconds >= 0 && com_side(base, seconds)) return;
  // A node's children left out with it (the match display's parts, below).
  const bool parent_was = g_hud_parent_hidden;
  g_hud_parent_hidden = ctx.lr == kChildrenDrawnFrom && g_hud_last_hidden;
  __imp__fn_80236558(ctx, base);
  g_hud_parent_hidden = parent_was;
}

// Names on shirts (shirts.h): fn_800AC80C draws a player (r3, his record);
// while it does, his team's shirt picture is loaded as his own copy. The
// texture object's picture address (+0xC, in 32-byte units) is changed for
// the load and put back, as the game itself sets the number's (800ACEE8).
PPC_FUNC(fn_800AC80C) {
  vs4_shirts::set_player(static_cast<gekko::u32>(ctx.gpr[3]));
  __imp__fn_800AC80C(ctx, base);
  vs4_shirts::set_player(0);
}

PPC_FUNC(GXLoadTexObj) {
  const gekko::u32 obj = static_cast<gekko::u32>(ctx.gpr[3]);
  const gekko::u32 own = vs4_shirts::image_for(base, obj);
  if (!own) {
    __imp__GXLoadTexObj(ctx, base);
    return;
  }
  const gekko::u32 word = ppc::load_be<gekko::u32>(base + obj + 0xC);
  ppc::store_be<gekko::u32>(base + obj + 0xC, (word & ~0x1FFFFFu) | (own >> 5));
  __imp__GXLoadTexObj(ctx, base);
  ppc::store_be<gekko::u32>(base + obj + 0xC, word);
}

// The test menu goes by the cabinet's buttons: SERVICE moves to the next
// item, TEST chooses it, and the tactics buttons U and D move up and down.
// While it is open, the lever up and down (either player's; the arrow keys,
// the stick) are tactics U and D too, and a short pass or Start (Enter)
// TEST: the game reads the buttons' presses itself. (Not SERVICE: in INPUT
// TEST that leaves the page, and the lever is tested there.) The game opens
// the test menu only by a reboot that keeps memory for it, and leaves it by
// a reboot that does not (see next_boot in app/launcher.cpp): booted with
// kept memory, this process is the test menu.
void vs4_test_menu_controls(triforce::Controls& c) {
  if (!os::g_previous_boot || os::g_previous_boot->region.empty()) return;
  for (triforce::PlayerControls& p : c.players) {
    if (p.lever_y > 0.5f) p.tactics_up = true;
    if (p.lever_y < -0.5f) p.tactics_down = true;
    if (p.short_pass) c.test = true;
  }
  if (c.start) c.test = true;
}

// The game's settings get their defaults (r3: the settings, 0x2B bytes),
// which it then saves (fn_80012830). Its only caller, start-up (800128B8),
// does this when the backup holds no valid settings (a fresh or broken one)
// and when the region has changed; a valid backup is kept as it is. On top of
// the game's defaults, VS4 v.2006 Enhanced switches the card readers off and calibrates
// the levers (triforce/vs4.h), and saves again.
PPC_FUNC(fn_80036018) {
  const gekko::u32 settings = ctx.gpr[3];
  __imp__fn_80036018(ctx, base);
  triforce::apply_vs4_settings_defaults(base + settings);
  fn_80012830(ctx, base);
  std::fprintf(stderr, "[vs4] new settings: the game's defaults, card readers off, levers calibrated\n");
}

// The game gets its table of players (personal_data.tbb, the 7th table of its
// loaded "excel" files) and keeps where it is at 80683F60: it gets one with
// room for the new teams (teams.h), and the names in it can be the player's
// own ("Edited data", names.h).
PPC_FUNC(fn_8006AE20) {
  __imp__fn_8006AE20(ctx, base);
  vs4_teams::on_players_loaded(base);
  if (const gekko::u32 table = ppc::load_be<gekko::u32>(base + 0x80683F60u)) vs4_names::on_table_loaded(base, table);
}

// RANDOM SELECTION (random_selection.h): a side's team copied into the
// match's squads (fn_800523D8 side r3, team r4; fn_80192178 for a line-up
// made anew, whose copy fn_8018ACF0 is the first to read) gets the side's
// drawn squad instead.
PPC_FUNC(fn_800523D8) {
  const int side = static_cast<gekko::s8>(ctx.gpr[3]);
  __imp__fn_800523D8(ctx, base);
  vs4_random_selection::after_copy(base, side);
}
PPC_FUNC(fn_8018ACF0) {
  if (static_cast<gekko::u32>(ctx.lr) == 0x801921E8u) vs4_random_selection::after_copy(base, static_cast<gekko::s8>(ctx.gpr[3]));
  __imp__fn_8018ACF0(ctx, base);
}

// The coin display, drawn every frame (and the first thing to show credits):
// free play is put in place before it (see apply_free_play).
PPC_FUNC(fn_8002FD1C) {
  apply_free_play(base);
  __imp__fn_8002FD1C(ctx, base);
}

// Loads the common models (other/ot_cmn), among them the ball by the index
// at r13-0xB5C, with its detail level "_L". The game calls it (8007E994)
// after setting the index, 0 normally, or in a special mode (state 0x1C, or
// a flag at r13-0xBBC) the byte +0x7BC of its record holds; in play only
// once, as it starts, so attract, matches, replays and penalties all have
// that ball. The player's ball replaces the index for good (a table per ball
// at 80273238 and the record read it too); "Original" leaves the game's.
PPC_FUNC(fn_80078FBC) {
  const int ball = g_ball.load(std::memory_order_relaxed);
  if (ball >= 0) ppc::store_be<gekko::u32>(base + kBall, static_cast<gekko::u32>(ball));
  __imp__fn_80078FBC(ctx, base);
}

// A stage loads (r3 the stadium, or r4 a record with it at +5): the stage
// record (r13-0x930) takes the time of day the game chose by the clock
// (+8: 0 day, 2 evening, 3 night; 1 morning it never uses) as the one to
// load (+6), and the stage's files from table 80259030 by both. "Time of
// day" puts its own there first. Every stadium has a day, evening and night
// version, except 16 (a small test stage, day only: there it stays day);
// morning is never chosen (most stadiums have no complete one).
constexpr gekko::u32 kStage = kR13 - 0x930;
// "Stadium" (Settings::stadium): -1 the game's choice, -2 a random one for
// each match, else a load slot. The match's stadium is chosen by fn_80052AF4
// (the Arcade Cup draws all five rounds' at its first match, in the list at
// 80481360, one for each round, r13-0xC48 the round; two players and the
// league one), which loads it last (80052E3C, r3 the list's entry): the
// player's goes in there, and in the list (a continued match loads it again).
constexpr gekko::u32 kStadiumChoiceLoad = 0x80052E40;  // the return address of that call
constexpr gekko::u32 kRoundStadiums = 0x80481360, kRound = kR13 - 0xC48;
constexpr int kTestStage = 16, kStadiumSlots = 19;
std::atomic<int> g_stadium{-1};
std::mt19937 g_stadium_random{std::random_device{}()};
int g_match_stadium = -1;  // the slot last loaded there (stadium_caption)

void vs4_set_stadium(gekko::u8*, int stadium) { g_stadium.store(stadium, std::memory_order_relaxed); }

// FREE CUP (league.h): the first match's set-up (screen 22's start,
// fn_80055228) as after the play-off won (fn_80054284: the flag 0x80000000 at
// r13-0xBB8, the record's round +4 and the match's +0xD on, the other side the
// record's next opponent, +0x28 a round): screen 22 goes on to the bracket.
constexpr gekko::u32 kCupRecord = kR13 - 0x7FB0, kArcadeMode = 4;
PPC_FUNC(fn_80055228) {
  const gekko::u32 cup = ppc::load_be<gekko::u32>(base + kCupRecord);
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kR13 - 0xC10);
  if (vs4_league::free_cup() && cup && match && base[cup + 4] == 0 &&
      ppc::load_be<gekko::u32>(base + kR13 - 0xD00) == kArcadeMode) {
    ppc::store_be<gekko::u32>(base + kR13 - 0xBB8, ppc::load_be<gekko::u32>(base + kR13 - 0xBB8) | 0x80000000u);
    base[cup + 4] = 1;
    base[match + 0xD] = 1;
    const ::ppc::Context saved = ctx;
    ctx.gpr[3] = static_cast<gekko::u32>(base[match + 0xC] ^ 1);  // the player's side's other
    ctx.gpr[4] = static_cast<gekko::u32>(static_cast<gekko::s32>(static_cast<gekko::s8>(base[cup + 0x28 + 1])));
    ctx.lr = 0;
    fn_800523D8(ctx, base);
    ctx = saved;
    vs4_league::sega_cup_new();
    std::fprintf(stderr, "[vs4] free cup: no play-off, round 1\n");
  }
  __imp__fn_80055228(ctx, base);
}

// A COM's AI is made for a side (fn_80029A94, r5 its level; fn_8006B178 makes
// it: from 8006B224 the league's, the place's choice; from 8006B27C every
// other match's but the title's demo, 5): RANDOM drawn for this match, a free
// cup's chosen level (league.h).
PPC_FUNC(fn_80029A94) {
  const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
  if (from == 0x8006B224u && static_cast<int>(ctx.gpr[5]) == vs4_league::kRandomComLevel) {
    ctx.gpr[5] = static_cast<gekko::u32>(vs4_league::random_level());
  } else if (from == 0x8006B27Cu && vs4_league::free_cup()) {
    // r4 the side's control (+0 its side, the team its match's: +0x1D, 0x18 a
    // side; +8 its level's word at r13-0x430, which the AI keeps: fn_8015E764
    // puts it there, for 5 the Arcade Cup's from its table). The level is put
    // there after (league.h: the list may change it before the first match).
    const gekko::u32 control = static_cast<gekko::u32>(ctx.gpr[4]);
    const gekko::u32 match = ppc::load_be<gekko::u32>(base + kR13 - 0xC10);
    const gekko::u32 side = base[control] & 1u;
    const int team = match ? static_cast<gekko::s8>(base[match + 0x1D + 0x18 * side]) : -1;
    const int index = static_cast<gekko::s8>(base[control + 8]);
    __imp__fn_80029A94(ctx, base);
    if (index >= 0 && index < 4) vs4_league::sega_com_made(base, team, kR13 - 0x430 + 4u * static_cast<gekko::u32>(index));
    return;
  }
  __imp__fn_80029A94(ctx, base);
}

// The team choice's COM column (fn_801BB64C draws it: r27 the column, 3 the
// COM's, r26 the row, r24 the chooser, +0x14B0 0 for the COM's AI): its sixth
// row, empty in the game, says RANDOM (an empty cell is drawn from 801BB8DC).
constexpr gekko::u32 kRandomText = vs4_menus::kStadiumText + 0x780, kRandomHelp = kRandomText + 0x10;
PPC_FUNC(fn_80189A3C) {
  if (static_cast<gekko::u32>(ctx.lr) == 0x801BB8E0u && ctx.gpr[27] == 3 && ctx.gpr[26] == 6 &&
      ppc::load_be<gekko::u32>(base + static_cast<gekko::u32>(ctx.gpr[24]) + 0x14B0) == 0) {
    std::memset(base + kRandomText, 0, 0x10);
    std::memcpy(base + kRandomText, "RANDOM", 6);
    ctx.gpr[5] = kRandomText;
  }
  __imp__fn_80189A3C(ctx, base);
}

// The box beside it (fn_801BB344, "Normal COM, level %d." from 801BB628, r29
// the chooser): for RANDOM its own line.
PPC_FUNC(fn_80088260) {
  if (g_walk_on_rows_hidden && ctx.lr == 0x80174828u) return;  // (the same: its text)
  if (static_cast<gekko::u32>(ctx.lr) == 0x801BB62Cu &&
      ppc::load_be<gekko::u32>(base + static_cast<gekko::u32>(ctx.gpr[29]) + 0x14AC) == 6) {
    static constexpr char kLine[] = "Random COM level,\nnew for each match.\n";
    std::memset(base + kRandomHelp, 0, 0x40);
    std::memcpy(base + kRandomHelp, kLine, sizeof kLine - 1);
    ctx.gpr[3] = kRandomHelp;
  }
  // A goal's time in the goals' list (fn_801691D0: r25 the entry's +4, at
  // 801692F4 the first half's, at 80169360 the second's): the football
  // minute kept there (fn_8016A0A0's hook).
  if (const gekko::u32 from = static_cast<gekko::u32>(ctx.lr); from == 0x801692F8u || from == 0x80169364u) {
    const auto kept = static_cast<gekko::u16>(ctx.gpr[25]);
    if ((kept & 0xC000u) == kGoalMinute) {
      char line[16];
      const int minute = (kept >> 5) & 0x7F, added = kept & 0x1F;
      if (added) std::snprintf(line, sizeof line, "%d+%d'", minute, added);
      else std::snprintf(line, sizeof line, "%d'", minute);
      put_line(base, kGoalTimeText, line);
      ctx.gpr[3] = kGoalTimeText;
    }
  }
  // The goals' list (fn_801691D0, after a goal at the kick-off): no
  // position before the scorer's name ("GK ", "DF ", "MF ", "FW " from
  // 8016951C, 8016952C, 8016953C, 8016954C): an empty line (the end of
  // "%2dsec").
  if (const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
      from == 0x80169520u || from == 0x80169530u || from == 0x80169540u || from == 0x80169550u)
    ctx.gpr[3] = kNoText;
  // The replay's banner ("REPLAY Goal!", the scorer; from 801676E0): the
  // same ("GK " .. "FW " from 80167784, 80167794, 801677A4, 801677B4); his
  // number and name are drawn in its place (fn_8008A688's hook).
  if (const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
      from == 0x80167788u || from == 0x80167798u || from == 0x801677A8u || from == 0x801677B8u)
    ctx.gpr[3] = kNoText;
  // A highlight's caption (fn_8017889C at 80178B54: "%s %dsec", r4 the half,
  // "1st" or "2nd", r5 its seconds in the half): the football minute, as
  // the goals' list has it ("2nd 119sec" with two minutes a half: 90').
  if (static_cast<gekko::u32>(ctx.lr) == 0x80178B58u && football_clock()) {
    const gekko::u32 half_text = static_cast<gekko::u32>(ctx.gpr[4]);
    const char first = static_cast<char>(base[half_text]);
    const gekko::s32 half = half_frames(base);
    const int seconds = static_cast<gekko::s16>(ctx.gpr[5]);
    if (half > 0 && seconds >= 0 && (first == '1' || first == '2')) {
      const int start = first == '1' ? 0 : 45;
      const gekko::s64 frames = static_cast<gekko::s64>(seconds) * 60;
      char line[16];
      if (frames < half) {
        std::snprintf(line, sizeof line, "%.3s %d'", reinterpret_cast<const char*>(base + half_text),
                      start + static_cast<int>(frames * 45 / half) + 1);
      } else {
        std::snprintf(line, sizeof line, "%.3s %d+%d'", reinterpret_cast<const char*>(base + half_text), start + 45,
                      std::min(static_cast<int>((frames - half) * 45 / half) + 1, 31));
      }
      put_line(base, kGoalTimeText, line);
      ctx.gpr[3] = kGoalTimeText;
    }
  }
  const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
  __imp__fn_80088260(ctx, base);
  // The league's first screen (league.h): after its row (LEAGUE < n TEAMS >,
  // printed from 80160A28), the hint below it, in the grey of the rows
  // not chosen (r2-0x2DC4, as fn_80160888 has it).
  if (from == 0x80160A2Cu) {
    if (const gekko::u32 hint = vs4_league::top_hint(base)) {
      const ::ppc::Context saved = ctx;
      ctx.gpr[3] = static_cast<gekko::u32>(saved.gpr[2]) - 0x2DC4u;
      ctx.lr = 0;
      fn_8008A84C(ctx, base);
      ctx.gpr[3] = hint;
      ctx.lr = 0;
      __imp__fn_80088260(ctx, base);
      ctx = saved;
    }
  }
}

// Chosen (fn_801BBC3C, the chooser's end: +4 1 chosen, +0x14A8 the column,
// +0x14AC the row, +0x14B4 the place's AI: +4 the level, +8 the name the
// team choice shows, "COM LEVEL 5" for RANDOM): the name says RANDOM.
PPC_FUNC(fn_801BBC3C) {
  const gekko::u32 chooser = static_cast<gekko::u32>(ctx.gpr[3]);
  const bool random = chooser && ppc::load_be<gekko::u32>(base + chooser + 4) == 1 &&
                      ppc::load_be<gekko::u32>(base + chooser + 0x14A8) == 3 &&
                      ppc::load_be<gekko::u32>(base + chooser + 0x14AC) == 6;
  const gekko::u32 ai = chooser ? ppc::load_be<gekko::u32>(base + chooser + 0x14B4) : 0;
  __imp__fn_801BBC3C(ctx, base);
  if (random && ai) {
    std::memset(base + ai + 8, 0, 0x20);
    std::memcpy(base + ai + 8, "COM RANDOM", 10);
  }
}

// The game loads its stadiums' list (stage/stadium.txt): the names file's
// names and capacities (names.h).
PPC_FUNC(fn_800DD0C4) {
  __imp__fn_800DD0C4(ctx, base);
  vs4_names::on_stadiums_loaded(base);
}

// The walk-on (screen 23, before the Arcade Cup's and two players' matches;
// fn_80177100 draws it, also other screens): the stadium's name and capacity
// in a line at the bottom, between the line-ups and the coin line, in the
// lettering of the teams' names there (fn_80176DB0's: the text's state at
// 8048DD78 reset, font 2, spacing, centred, then the line). A league's match
// shows them on its MATCH UPS instead (the game's own).
constexpr gekko::u32 kCaptionText = vs4_menus::kStadiumText + 0x700, kCaptionColour = kCaptionText + 0x40;
constexpr gekko::u32 kWalkOnScreen = 23;

// A line of text (guest, "/bcRRGGBB/" colours it) at x, y (640x480) in that
// lettering, white.
void text_line(::ppc::Context& ctx, gekko::u8* base, gekko::u32 text, double x, double y, bool centred) {
  ppc::store_be<gekko::u32>(base + kCaptionColour, 0xFFFFFFFFu);
  const ::ppc::Context saved = ctx;
  auto call = [&](void (*fn)(::ppc::Context&, gekko::u8*)) {
    ctx.lr = 0;
    fn(ctx, base);
  };
  call(fn_8008A8C0);  // the text's state as new
  ctx.gpr[3] = 2;     // its font
  call(fn_8008A878);
  ctx.gpr[3] = kCaptionColour;
  call(fn_8008A84C);
  ctx.fpr[1].fill(load_float(base + static_cast<gekko::u32>(saved.gpr[2]) - 0x254C));  // the walk-on's spacing
  call(fn_8008A7F8);
  ctx.gpr[3] = 0x80000000u;
  call(fn_8008A7D0);
  call(fn_8008A784);
  ctx.gpr[3] = centred ? 1 : 0;
  call(fn_8008A7C0);
  ctx.fpr[1].fill(x);
  ctx.fpr[2].fill(y);
  call(fn_8008A688);
  ctx.gpr[3] = text;
  call(fn_800882F8);
  ctx = saved;
}
// The league's team choice (league.h, choice_grid): its grid (fn_801BC718,
// r22 its record, +0x10 the rows): the headings' row's centre ("subfic r0",
// r0, y of the row before it), each cell's height (r9 for fn_80189A3C) and
// a row's step (r27 after "addi r27, r27, 0x18").
int choice_grid_rows(const gekko::u8* base, const ::ppc::Context& ctx) {
  return static_cast<int>(ppc::load_be<gekko::u32>(base + static_cast<gekko::u32>(ctx.gpr[22]) + 0x10));
}
PPC_HOOK(Vs4ChoiceGridTop) {
  ctx.gpr[0] = static_cast<gekko::u32>(vs4_league::choice_grid(choice_grid_rows(base, ctx)).header_y);
}
PPC_HOOK(Vs4ChoiceGridCell) {
  ctx.gpr[9] = static_cast<gekko::u32>(vs4_league::choice_grid(choice_grid_rows(base, ctx)).row);
}
PPC_HOOK(Vs4ChoiceGridStep) {
  ctx.gpr[27] = static_cast<gekko::u32>(static_cast<int>(ctx.gpr[27]) - 0x18 + vs4_league::choice_grid(choice_grid_rows(base, ctx)).row);
}

// The bracket's animation after its first moments (fn_8017D3A4: from
// 8017D47C the round's lines drawn on and its banner) waits while the SEGA
// CUP's list is open.
bool bracket_animation_waits(const ::ppc::Context& ctx) {
  const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
  return from >= 0x8017D480u && from <= 0x8017D4ACu && vs4_league::sega_list_shown();
}
PPC_FUNC(fn_8017CA20) {
  if (bracket_animation_waits(ctx)) return;
  __imp__fn_8017CA20(ctx, base);
}
PPC_FUNC(fn_8017C2A8) {
  if (bracket_animation_waits(ctx)) return;
  __imp__fn_8017C2A8(ctx, base);
}
PPC_FUNC(fn_8017BFE0) {
  if (bracket_animation_waits(ctx)) return;
  __imp__fn_8017BFE0(ctx, base);
}

// The bracket's update (screen 24, fn_80054AE0) goes on at a button
// (fn_80077288 from 80054AEC): not while the SEGA CUP's list is open.
bool circle_skipped(gekko::u8* base);  // below, RANDOM SELECTION's circle
PPC_FUNC(fn_80077288) {
  const bool list = static_cast<gekko::u32>(ctx.lr) == 0x80054AF0u && vs4_league::sega_list_shown();
  const bool circle = static_cast<gekko::u32>(ctx.lr) == 0x800750B0u || static_cast<gekko::u32>(ctx.lr) == 0x80074A10u;
  __imp__fn_80077288(ctx, base);
  if (list) ctx.gpr[3] = 0;
  if (circle && static_cast<gekko::s8>(ctx.gpr[3]) && circle_skipped(base)) ctx.gpr[3] = 0;
}

// Changing players before the kick-off: while the teams line up on the
// pitch (match states 1 PMD_Circle, 2 PMD_VersusDisp, before 3
// PMD_KickOff; 0 is the time before, on the screens) the half time's change
// of players (12 PMD_MemberChange) comes before the kick-off, with the
// setting "With Start" (line_up_on_start), for the person who pressed Start
// then (but in a shoot-out alone; the other can join there, as at half
// time); a line at the bottom says so (fn_80174304). With Auto the line-up
// comes before the match-up instead (pre_match_line_up below). The game asks
// for it only at half time (fn_80071604: r13-0x300
// the person, 0 or 1), and its end asks for the second half (17); here the
// kick-off comes instead, as after the walk-on (its entry, fn_80074280,
// starts the half's time when the state before, r13-0xCE4, was 1, 2, 16 or
// 17). The change's set-up (fn_80198AA4) heads it CHANGE PLAYERS when the
// scene (r13-0xE6C) is the half time's (0x24), else SUSPENSION (the card's
// suspended players): it is set so for it. Its layouts go into the heap the
// match's display takes from the kick-off on (r13-0xD80): before the kick-off
// there is room, as at half time.
constexpr gekko::u32 kSwitchPerson = kR13 - 0x300;   // a halfword: who asked (0, 1)
constexpr gekko::u32 kPreviousState = kR13 - 0xCE4, kSceneNow = kR13 - 0xE6C, kHalfTimeScene = 0x24;
constexpr gekko::u32 kCircleState = 1, kVersusState = 2, kKickOffState = 3, kLatterHalfStart = 17;
// Ours, in spare memory (so in save states): a word, 0 nothing, 1 or 2
// player 1 or 2 asked, 3 the change is on, 4 the kick-off comes after it.
constexpr gekko::u32 kLineup = kClockText + 0x80;
constexpr gekko::u32 kLineupNone = 0, kLineupOn = 3, kLineupKickOff = 4;
constexpr gekko::u32 kLineupHint = kClockText + 0x90;  // its line (0x30 bytes)
// Changing players during the match: a person's Start while the ball is in
// play (or at a stoppage) asks for it, again Start takes it back; it comes
// at the next stoppage, when the game asks for a set piece (7 a throw-in, 8
// a goal kick, 9 a corner, 10 a free kick, 11 a penalty) or, after a goal,
// for the kick-off (3): the half time's change (12) comes first, then that
// state. The match's display (score, clock, panels) fills the heap the
// change needs: it is taken away first (fn_8016D320, as the time up's end
// does) and made again after (fn_8016F6A4, as a kick-off's entry does; the
// kick-off makes it itself). A kick-off entered from 12 keeps the half's
// time (fn_80074280 starts it only after 1, 2, 16 or 17).
// Ours: a word, 0 nothing, 1 or 2 player 1 or 2 asked, 3 the change is on,
// 5 the substitutes' walk-on after it (below), 4 the stoppage comes after
// it; the next word that state.
constexpr gekko::u32 kInPlay = kClockText + 0x84, kInPlayResume = kClockText + 0x88;
constexpr gekko::u32 kInPlayOn = 3, kInPlayResuming = 4, kInPlayScene = 5;
constexpr gekko::u32 kGoalState = 13, kReplayState = 14;  // kThrowIn to kPenaltyKick above
void hint_line(::ppc::Context& ctx, gekko::u8* base, const char* text, double y, double x = 320.0, gekko::u32 colour = 0xFFFFFFFFu);  // below

// While the match is played: from the kick-off to the time up (the goal's
// celebration and replay among it).
bool in_play(gekko::u32 state) { return state >= kKickOffState && state <= kReplayState && state != kMemberChange; }

// What the game shows, for the log's [perf] lines (Game::scene): which
// scenes cost the frames on a slow computer (a player's log: drops every
// 10 to 40 seconds, one or two seconds long, of what it did not say).
const char* vs4_scene(const gekko::u8* base) {
  if (g_ir_on.load(std::memory_order_relaxed)) return "instant replay";
  const gekko::u32 state = ppc::load_be<gekko::u32>(base + kPlayState);
  switch (state) {
    case kCircleState: case kVersusState: return "walk-on";
    case kKickOffState: return "kick-off";
    case 4: return "play";  // kInPlayState (below)
    case kThrowIn: return "throw-in";
    case kGoalKick: return "goal kick";
    case kCornerKick: return "corner";
    case kFreeKick: return "free kick";
    case kPenaltyKick: return "penalty";
    case kMemberChange: return "change players";
    case kGoalState: return "goal";
    case kReplayState: return "goal replay";
    case kHalfTime: return "half time";
    case kLatterHalfStart: return "second half";
    case kNoPlayState: return "menus";
    default: return "match, other";
  }
}

// Substitutions. CHANGE PLAYERS (state 12: set up by fn_80193864, run by
// fn_80192A3C) lets each side bring on at most three: a byte per side at
// r13-0x2E0, on the screen, counted down as a bench player is paired with
// one on the pitch (up again when the pair is undone; at 0 the game refuses
// another). Its set-up makes it the bench players who may come on (player
// +0xC bit 0x40, not 0x08), at most three; again for a side whose person
// joins later (fn_80192A3C, r13-0x2DA that side, then -2). The game has the
// change at half time only, so three a match. With the changes at a
// stoppage, each team's substitutions are counted over the match here and
// what is left limited to the setting's three or five (each change still at
// most three); a change before the kick-off is free.
constexpr gekko::u32 kSubsLeft = kR13 - 0x2E0, kSubsJoining = kR13 - 0x2DA;
// Ours: a byte per side, the match's substitutions; a byte per side, those
// left as this change began; a byte, 1 when this change counts.
constexpr gekko::u32 kSubsUsed = kClockText + 0xC0, kSubsStart = kClockText + 0xC2, kSubsCounted = kClockText + 0xC4;

int substitutions_left(const gekko::u8* base, int side) {
  const int limit = g_substitutions.load(std::memory_order_relaxed) == 1 ? 5 : 3;
  return std::max(0, limit - static_cast<int>(base[kSubsUsed + side]));
}

// A side's bench: the players of its squad (0x21 words a side at 80617478,
// each a player's info) marked for the bench (+0xC bit 0x40), not on the
// pitch (0x80) nor suspended (0x08).
constexpr gekko::u32 kSquadInfos = 0x80617478, kSquadInfoSide = 0x84, kSquadInfoCount = 32;
int bench_players(const gekko::u8* base, int side) {
  int count = 0;
  for (gekko::u32 k = 0; k < kSquadInfoCount; ++k) {
    const gekko::u32 info = ppc::load_be<gekko::u32>(base + kSquadInfos + kSquadInfoSide * static_cast<gekko::u32>(side) + 4u * k);
    if (info && (base[info + 0xC] & 0xC8u) == 0x40u) ++count;
  }
  return count;
}

void limit_substitutions(gekko::u8* base, int side) {
  gekko::u8& left = base[kSubsLeft + side];
  if (base[kSubsCounted]) left = static_cast<gekko::u8>(std::min<int>(left, substitutions_left(base, side)));
  else left = static_cast<gekko::u8>(std::max<int>(left, bench_players(base, side)));  // the line-up: the whole bench
  base[kSubsStart + side] = left;
}

// As the change ends: what each side used of it.
void count_substitutions(gekko::u8* base) {
  if (!base[kSubsCounted]) return;
  for (int side = 0; side < 2; ++side)
    if (base[kSubsStart + side] > base[kSubsLeft + side])
      base[kSubsUsed + side] = static_cast<gekko::u8>(base[kSubsUsed + side] + base[kSubsStart + side] - base[kSubsLeft + side]);
  base[kSubsCounted] = 0;
}

// LAST on the change's screen (fn_801907DC, a side's count, read for it by
// its entry fn_80198AA4 and each frame by fn_80198578): before the kick-off
// the line-up is free (the count there is the bench); shown is what the
// match allows, the setting's three or five.
PPC_FUNC(fn_801907DC) {
  const int side = static_cast<gekko::s16>(ctx.gpr[3]);
  const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
  __imp__fn_801907DC(ctx, base);
  if ((side == 0 || side == 1) && from >= 0x80198578u && from < 0x80198D64u &&
      ((!base[kSubsCounted] && ppc::load_be<gekko::u32>(base + kLineup) == kLineupOn) || pre_line_up_on(base)))
    ctx.gpr[3] = static_cast<gekko::u32>(substitutions_left(base, side));
}

extern int g_match_cursor[2];
PPC_FUNC(fn_80193864) {
  __imp__fn_80193864(ctx, base);
  base[kClockText + 0xE4] = base[kClockText + 0xE5] = 0xFF;  // kLineUpPick below: none (match_change_cursor)
  g_match_cursor[0] = g_match_cursor[1] = -1;
  base[kSubsCounted] = ppc::load_be<gekko::u32>(base + kLineup) == kLineupOn ? 0 : 1;
  for (int side = 0; side < 2; ++side) limit_substitutions(base, side);
}

// The formation on CHANGE PLAYERS in the match (fn_80192A3C, its sides
// from 80618608 as the line-up's: +8 a side's byte, 1 when it is done; +2 *
// side a halfword, the frames its note stays up): a person's side's lever
// left or right changes it as on the line-up (change_formation), and the
// team takes it as the change ends (formation_now).
constexpr gekko::u32 kChangeSides = 0x80618608;
bool change_formation(gekko::u8* base, int side);
void play_sound(::ppc::Context& ctx, gekko::u8* base, gekko::u32 sound);
void formation_now(::ppc::Context& ctx, gekko::u8* base, int side);
constexpr gekko::u32 kFormationSound = 0xA9000800;  // the line-up cursor's
bool g_formation_changed[2] = {false, false};  // on this change's screen
bool side_short(const gekko::u8* base, int side);  // below
// The game's frame of CHANGE PLAYERS runs (fn_80192A3C): while our cursor
// is the one, its cursor's sound is not (it moves its cursor off a player
// sent off each frame, a sound each time).
bool g_change_cursor_muted = false;
void match_change_cursor(::ppc::Context& ctx, gekko::u8* base, int side);  // below
void match_change_cursor_after(gekko::u8* base, int side);
extern int g_match_cursor[2];
extern bool g_cursor_ours[2];
extern const gekko::u32 kRefuseSound;

PPC_FUNC(fn_80192A3C) {
  const gekko::s16 joining = static_cast<gekko::s16>(ppc::load_be<gekko::u16>(base + kSubsJoining));
  if (ppc::load_be<gekko::u32>(base + kMatch))
    for (int side = 0; side < 2; ++side) {
      const gekko::u32 s = static_cast<gekko::u32>(side);
      if (!human(base, side) || base[kChangeSides + 8 + s]) continue;
      match_change_cursor(ctx, base, side);  // the game's takes its buttons while its note is up, too
      if (ppc::load_be<gekko::u16>(base + kChangeSides + 2 * s)) continue;
      if (side_short(base, side)) {
        const gekko::u32 input = kPressed - 8 + 0x14u * s;
        const gekko::u16 lever = ppc::load_be<gekko::u16>(base + input + 0x10) | ppc::load_be<gekko::u16>(base + input + 0x12);
        if (lever & (0x1 | 0x2)) play_sound(ctx, base, kRefuseSound);  // the lever left/right (kLeverLeft, kLeverRight)
        continue;
      }
      if (change_formation(base, side)) {
        play_sound(ctx, base, kFormationSound);
        g_formation_changed[side] = true;
      }
    }
  g_change_cursor_muted = g_cursor_ours[0] || g_cursor_ours[1];
  __imp__fn_80192A3C(ctx, base);
  g_change_cursor_muted = false;
  for (int side = 0; side < 2; ++side) match_change_cursor_after(base, side);
  if ((joining == 0 || joining == 1) && static_cast<gekko::s16>(ppc::load_be<gekko::u16>(base + kSubsJoining)) == -2)
    limit_substitutions(base, joining);
}

// Complete squads (Settings::squads): a team's squad in the match has 32
// places (kSquadInfos), the game puts eleven on the pitch (+0xC 0x80) and
// the next five on the bench (0x40); the others (0x07) are left out. Its
// database has 29 players for nearly every team (Japan 16, then "Dummy"),
// the places after them are fillers ("POU"). With complete squads every real
// player is put on the bench as the teams walk on, once a match.
// CHANGE PLAYERS lists the bench below the starters, five rows from y 0x112
// (fn_80190FE4; a row drawn by fn_80191C8C, the bench's cursor by
// fn_80197660), and its cursor runs over five (fn_80192A3C: the cursor
// r13-0x2EC, a halfword a side, kept "mod 5"). Here the cursor runs over the
// whole bench (recomp.toml: Vs4BenchCursor) and the list shows five rows of
// it around the cursor, with "6-10/18" by its heading.
constexpr gekko::u32 kRealPlaces = 29, kBenchRows = 5, kBenchY = 0x112, kRowHeight = 0xC;
constexpr gekko::u32 kBenchCursor = kR13 - 0x2EC;
// Ours: a halfword a side, the bench's first row shown; a byte, 1 once this
// match's squads are complete.
constexpr gekko::u32 kBenchTop = kClockText + 0xD0, kSquadsDone = kClockText + 0xD4;

gekko::u32 squad_info(const gekko::u8* base, int side, gekko::u32 place) {
  return ppc::load_be<gekko::u32>(base + kSquadInfos + kSquadInfoSide * static_cast<gekko::u32>(side) + 4u * place);
}

// The change's substitutions put in place (fn_80190EC4, side r3, how r4: 2
// at the change's end): each player on the pitch (+0xC bit 0x80) whose +1
// names a squad place (-2 none) gives way to that player. A COM side's are
// chosen by the game without the count above (two or so each time): with
// the changes at a stoppage it brought on more than the setting allows. In
// a change that counts, and at a half time nobody changed in (its entry,
// fn_80071604, puts the COM's in place itself), a COM side's pairs are
// taken while it has substitutions left (and counted), the rest let go.
// A change a person asked for at a stoppage of the first half (kInPlay) is
// theirs alone: the COM's are let go there (it changed each time with them,
// even in the first minutes); from the half time on it changes as above.
bool com_holds_changes(const gekko::u8* base) {
  const bool first_half = !(ppc::load_be<gekko::u32>(base + kClockFlags) & kSecondHalf) && !ppc::load_be<gekko::u32>(base + kExtraTime);
  return first_half && ppc::load_be<gekko::u32>(base + kInPlay) != 0;
}
PPC_FUNC(fn_80190EC4) {
  const int side = static_cast<gekko::s16>(ctx.gpr[3]);
  const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
  // The line-up screen ends with 1 (fn_80054918 in the Arcade Cup,
  // fn_800584C8 in the league: only a suspended player's change, and the
  // squads kept for its card); ours with 2 (every change), as the screen's
  // other ending (fn_8015FAA0) and the half time.
  if (ctx.gpr[4] == 1 && pre_line_up_on(base) &&
      (from == 0x800549E0u || from == 0x800549ECu || from == 0x80058584u || from == 0x80058590u))
    ctx.gpr[4] = 2;
  // The line-up's end: its starters kept (below: made again after the
  // match-up's set-up, and for the team's next line-up).
  const bool line_up_end = ctx.gpr[4] == 2 && pre_line_up_on(base) && (side == 0 || side == 1) &&
                           (from == 0x8015FB5Cu || from == 0x8015FB68u || from == 0x80058584u || from == 0x80058590u ||
                            from == 0x800549E0u || from == 0x800549ECu);
  const bool counts = base[kSubsCounted] || from == 0x800717A8u || from == 0x800717B4u;
  if (ctx.gpr[4] == 2 && counts && (side == 0 || side == 1) && !human(base, side)) {
    int left = substitutions_left(base, side);
    if (base[kSubsCounted]) left = std::min<int>(left, base[kSubsLeft + side]);  // its LAST on the screen
    if (com_holds_changes(base)) left = 0;
    for (gekko::u32 place = 0; place < kSquadInfoCount; ++place) {
      const gekko::u32 info = squad_info(base, side, place);
      if (!info || !(base[info + 0xC] & 0x80u) || static_cast<gekko::s8>(base[info + 1]) == -2) continue;
      if (left > 0) {
        --left;
        ++base[kSubsUsed + side];
      } else {
        base[info + 1] = 0xFE;
      }
    }
  }
  const bool change_end = ctx.gpr[4] == 2;
  __imp__fn_80190EC4(ctx, base);
  if (change_end && (side == 0 || side == 1) && g_formation_changed[side] && !pre_line_up_on(base)) {
    g_formation_changed[side] = false;
    formation_now(ctx, base, side);
  }
  if (line_up_end) {
    if (from != 0x800549E0u && from != 0x800549ECu) keep_line_up_starters(base, side);
    keep_team_line_up(base, side);
  }
}

void complete_squads(gekko::u8* base) {
  for (int side = 0; side < 2; ++side)
    for (gekko::u32 place = 16; place < kRealPlaces; ++place) {
      const gekko::u32 info = squad_info(base, side, place);
      const gekko::u32 record = info ? ppc::load_be<gekko::u32>(base + info + 8) : 0;
      bool dummy = record && std::strncmp(reinterpret_cast<const char*>(base + record), "Dummy", 5) == 0;
      if (!record || dummy) continue;
      if (!(base[info + 0xC] & 0xC0u)) base[info + 0xC] |= 0x40u;
    }
}

// The bench's players (bench_players above counts those who may come on).
int bench_rows(const gekko::u8* base, int side) {
  int count = 0;
  for (gekko::u32 k = 0; k < kSquadInfoCount; ++k) {
    const gekko::u32 info = squad_info(base, side, k);
    if (info && (base[info + 0xC] & 0x40u)) ++count;
  }
  return count;
}

// The bench's cursor moved (r22 its halfword; "raw" the cursor plus the move
// plus five, as the game has it before "mod 5"): over the whole bench.
gekko::u32 bench_cursor(const gekko::u8* base, gekko::u32 at, gekko::u32 raw) {
  const int side = at == kBenchCursor + 2 ? 1 : 0;
  const int rows = std::max(static_cast<int>(kBenchRows), bench_rows(base, side));  // five: as the game
  const int moved = static_cast<int>(static_cast<gekko::s16>(raw)) - static_cast<int>(kBenchRows);
  return static_cast<gekko::u32>(((moved % rows) + rows) % rows);
}

// "sth r8, 0(r22)" (80192F24, r12 raw) and "sth r12, 0(r22)" (80193000, r18
// raw: the next one when that player may not come on).
PPC_HOOK(Vs4BenchCursor) {
  ctx.gpr[8] = bench_cursor(base, static_cast<gekko::u32>(ctx.gpr[22]), static_cast<gekko::u32>(ctx.gpr[12]));
}
PPC_HOOK(Vs4BenchCursorNext) {
  ctx.gpr[12] = bench_cursor(base, static_cast<gekko::u32>(ctx.gpr[22]), static_cast<gekko::u32>(ctx.gpr[18]));
}

// The first row shown: the cursor in view.
int bench_top(gekko::u8* base, int side) {
  const int rows = bench_rows(base, side);
  if (rows <= static_cast<int>(kBenchRows)) return 0;
  const int cursor = static_cast<gekko::s16>(ppc::load_be<gekko::u16>(base + kBenchCursor + 2u * static_cast<gekko::u32>(side)));
  int top = static_cast<gekko::s16>(ppc::load_be<gekko::u16>(base + kBenchTop + 2u * static_cast<gekko::u32>(side)));
  top = std::clamp(top, cursor - static_cast<int>(kBenchRows) + 1, cursor);
  top = std::clamp(top, 0, rows - static_cast<int>(kBenchRows));
  ppc::store_be<gekko::u16>(base + kBenchTop + 2u * static_cast<gekko::u32>(side), static_cast<gekko::u16>(top));
  return top;
}

// The free line-up cursor's picked player (below, free_line_up): his row
// has a bar of its own, orange, as the cursor's (fn_80197710 a starter's,
// fn_80197660 one of the bench's, in view), while the side chooses.
constexpr gekko::u32 kPickBar = 0xFF9000FFu;
void line_up_pick_bar(::ppc::Context& ctx, gekko::u8* base, const ::ppc::Context& entry, int side);

// The line-up's screens (LINE UP, CHANGE PLAYERS: their lists drawn,
// fn_80190FE4) were up at this time (steady clock, ms): there the "menu"
// directions (the D-pad) are the lever, and no tactics.
std::atomic<long long> g_line_up_seen{-1000};
long long now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
// The list (r3 the side): the bench's rows count by its heading.
PPC_FUNC(fn_80190FE4) {
  const int side = static_cast<gekko::s16>(ctx.gpr[3]) == 1 ? 1 : 0;
  const ::ppc::Context entry = ctx;
  __imp__fn_80190FE4(ctx, base);
  g_line_up_seen.store(now_ms(), std::memory_order_relaxed);
  const int rows = bench_rows(base, side);
  if (rows > static_cast<int>(kBenchRows)) {
    const int top = bench_top(base, side);
    char text[24];
    std::snprintf(text, sizeof text, "%d-%d/%d", top + 1, top + static_cast<int>(kBenchRows), rows);
    ::ppc::Context draw = entry;
    hint_line(draw, base, text, kBenchY - 0xF, side == 0 ? 268.0 : 588.0);
  }
  // In the match's CHANGE PLAYERS (the line-up's note says it before the
  // match) the formation's lever, in the band below ENTER/CANCEL/END.
  if (side == 1 && ppc::load_be<gekko::u32>(base + kMatch) && !pre_line_up_on(base) &&
      (human(base, 0) || human(base, 1))) {
    ::ppc::Context draw = entry;
    hint_line(draw, base, "ENTER A PLAYER, THEN ANOTHER: SWAPPED   LEFT/RIGHT: FORMATION", 428.0);
  }
  line_up_pick_bar(ctx, base, entry, side);
}

// A bench row (from 801914EC: r24 its place on the bench, its y at 0xC(r1)):
// drawn in the window, else not.
PPC_FUNC(fn_80191C8C) {
  if (ctx.lr == 0x801914F0u) {
    const int side = static_cast<gekko::s16>(ctx.gpr[3]) == 1 ? 1 : 0;
    const int row = static_cast<int>(static_cast<gekko::s16>(ctx.gpr[24])) - bench_top(base, side);
    if (row < 0 || row >= static_cast<int>(kBenchRows)) return;
    ppc::store_be<gekko::u32>(base + static_cast<gekko::u32>(ctx.gpr[1]) + 0xC, kBenchY + kRowHeight * static_cast<gekko::u32>(row));
  }
  __imp__fn_80191C8C(ctx, base);
}

// A player's overall (v1.4 round 30) on the line-ups' rows (LINE UP before
// the match, CHANGE PLAYERS, the half time's), right of his strong foot. A
// row's texts and icons are drawn by fn_801967D8 (r3 his squad place, whose
// +8 is his record of the database, personal_data's 0x4C bytes; r4 the
// side's x, 0 or 0x132; r5 the row's y): his number at x+0x2A, the foot's
// letter at x+0x10C (13 wide, from the record's +0x1A bits 0x70: 1 L, 3 R)
// in its box. The game keeps no overall: the record has 16 values of a
// player's abilities, 1-9 (nibbles at +0x23 to +0x2A; the first high for
// forwards, the eighth for defenders) and a goalkeeper's 3 (the first three
// nibbles at +0x2B; 7-9 for keepers, 1-2 for the others). The overall is
// their mean times 11 (10-99): Ronaldinho 85, Zidane 82, Buffon 99.
// v1.5: the overall of the position the row plays (its place's code, +0x10:
// 0 the keeper, a formation's place, else the bench: his own position),
// each position weighing its own values more (random_squads.h
// position_overall): Buffon in goal 99, in the attack 38.
// Its y: the row's less 6 (centred on it). Dimmed as the row's number is
// (r6 set: the game's colour at r2-0x1E10; a side not choosing, one who may
// not play), else white.
// Its x: centred at x+0x126, just right of the foot's box (to x+0x11D),
// where the game drew the cards (x+0x121 on; now after the name, above).
constexpr double kOverallX = 0x126, kOverallY = -6.0;
// Coloured by its value (v1.4 round 30, asked for): from 80 green, under 60
// red, else white (RGBA).
constexpr int kOverallHigh = 80, kOverallLow = 60;
constexpr gekko::u32 kOverallHighColour = 0x50E650FFu, kOverallLowColour = 0xFF5A46FFu;
bool g_overall_row = false;
double g_row_x = 0.0;  // the row's side's x (fn_801967D8 r4)
// A line-up row's name (fn_80167510 from 80192040 or 80192054: r3 the
// record, its name at +0, "\ddd" an escaped character; r4 its x): drawn,
// its width measured in its lettering (fn_80087B34 r3 0, r4 the text: f1),
// for the cards after it (fn_801058C4 above). -1: none known.
double g_name_end = -1.0;
bool star_name(::ppc::Context& ctx, gekko::u8* base);  // below, the walk-on's superstar
PPC_FUNC(fn_80167510) {
  const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
  if (g_walk_on_rows_hidden && from == 0x80174588u) return;
  const ::ppc::Context entry = ctx;
  if (star_name(ctx, base)) return;
  __imp__fn_80167510(ctx, base);
  if (from != 0x80192040u && from != 0x80192054u) return;
  g_name_end = -1.0;
  const gekko::u32 record = static_cast<gekko::u32>(entry.gpr[3]);
  if (record < 0x80000000u || record >= 0x81800000u - 0x14) return;
  char name[0x30] = {};
  for (gekko::u32 i = 0, n = 0; i < 0x14 && base[record + i] && n + 1 < sizeof name;) {
    const gekko::u8* c = base + record + i;
    if (c[0] == '\\' && i + 3 < 0x14 && c[1] && c[2] && c[3]) {
      name[n++] = static_cast<char>(((c[1] - '0') << 6) + ((c[2] - '0') << 3) + (c[3] - '0'));
      i += 4;
    } else {
      name[n++] = static_cast<char>(c[0]);
      ++i;
    }
  }
  std::memcpy(base + kLineupHint, name, sizeof name);
  ::ppc::Context measure = entry;
  measure.lr = 0, measure.gpr[3] = 0, measure.gpr[4] = kLineupHint;
  fn_80087B34(measure, base);
  g_name_end = static_cast<gekko::s16>(entry.gpr[4]) + measure.fpr[1].d0();
}
int code_spot(const gekko::u8* base, int code);  // below, with the formations
// The line a squad place plays (0 GK, 1 DF, 2 MF, 3 FW; -1: the bench or
// none, his own): its code's row (0 the front: FW; 1-3 MF; 4-6 DF).
int place_line(const gekko::u8* base, gekko::u32 place) {
  static int spots[64];
  static bool made = false;
  const int code = base[place + 0x10];
  if (code == 0) return 0;
  if (code >= 64) return -1;
  if (!made) {
    for (int c = 0; c < 64; ++c) spots[c] = code_spot(base, c);
    made = true;
  }
  const int spot = spots[code];
  if (spot == 0xFF) return -1;
  const int row = spot / 8;
  return row == 0 ? 3 : row <= 3 ? 2 : 1;
}
int row_overall(const gekko::u8* base, gekko::u32 place) {
  const gekko::u32 record = ppc::load_be<gekko::u32>(base + place + 8);
  if (record < 0x80000000u || record >= 0x81800000u - 0x4C) return -1;
  const int line = place_line(base, place);
  return vs4_random_selection::overall_at(base + record, line >= 0 ? line : (base[record + 0x17] & 3));
}
PPC_FUNC(fn_801967D8) {
  const ::ppc::Context entry = ctx;
  const gekko::u32 place = static_cast<gekko::u32>(entry.gpr[3]);
  const bool known = place >= 0x80000000u && place < 0x81800000u;
  const int overall = known ? row_overall(base, place) : -1;
  g_overall_row = overall >= 0;
  g_row_x = static_cast<gekko::s16>(entry.gpr[4]);
  __imp__fn_801967D8(ctx, base);
  g_overall_row = false;
  g_name_end = -1.0;
  if (overall < 0) return;
  char text[4];
  std::snprintf(text, sizeof text, "%d", overall);
  ::ppc::Context draw = entry;
  const double x = static_cast<gekko::s16>(entry.gpr[4]) + kOverallX;
  const double y = static_cast<gekko::s16>(entry.gpr[5]) + kOverallY;
  gekko::u32 colour = overall >= kOverallHigh ? kOverallHighColour : overall < kOverallLow ? kOverallLowColour : 0xFFFFFFFFu;
  if (entry.gpr[6]) {  // dimmed: as the game's colour for it (white times it)
    const gekko::u32 dim = ppc::load_be<gekko::u32>(base + static_cast<gekko::u32>(entry.gpr[2]) - 0x1E10);
    gekko::u32 mixed = dim & 0xFFu;
    for (int shift = 8; shift < 32; shift += 8)
      mixed |= (((colour >> shift) & 0xFFu) * ((dim >> shift) & 0xFFu) / 0xFFu) << shift;
    colour = mixed;
  }
  hint_line(draw, base, text, y, x, colour);
}

// The bench's cursor (from 801915A4: r4 its row).
PPC_FUNC(fn_80197660) {
  if (ctx.lr == 0x801915A8u) {
    const int side = static_cast<gekko::s16>(ctx.gpr[3]) == 1 ? 1 : 0;
    ctx.gpr[4] = static_cast<gekko::u32>(std::max(0, static_cast<int>(ctx.gpr[4] & 0xFF) - bench_top(base, side)));
  }
  __imp__fn_80197660(ctx, base);
}

// The line-up before the match, Auto (Settings::line_up 0): before the
// match-up, the game's own screen for it (SMD 25 in the Arcade Cup, 34 in
// its match of two players, 42 in the league's run, the exhibition and the
// tournament), which it shows only when a player of a person's squad
// is suspended (fn_80192684, a squad's place with +0xC 0x40 and 0x08: its
// card game's; headed "Suspension", only that side may change, LAST its
// suspended players). Here it comes in each match a person plays (but a
// shoot-out alone), before the match-up (fn_80051CD0 below); should a way
// to the match-up not pass there, where the game asks whether to show it
// after the match-up (80054B20, 80054E1C, 80058734/44, 8015FD04/14; its
// entry setting it up: 80054C20, 80054F08) a person's side answers yes.
// Its set-up (fn_80194A40, its sides from 806185FC: +8 a side's byte, 1
// when it is done or may not change; +2*side a halfword, the frames its
// note stays up) leaves a person's side open, with the whole bench (LAST,
// r13-0x2E0, as many as on the bench: the starting eleven is free); LAST
// shows the match's substitutions (fn_801907DC from its layout's set-up,
// fn_80198AA4) as at the half time's line-up. Its cursor runs over the whole
// bench (recomp.toml: Vs4LineUpBenchCursor, as Vs4BenchCursor), its title
// is "Line Up" (titles.h) and its notes say what to do. With time limits off
// it waits until each person is done (Start: its END); the changes are put in place
// as it ends (fn_80190EC4), as the game does after a suspension.
constexpr gekko::u32 kPreLineUp = kClockText + 0xD8;  // ours: a word, 1 from the screen's set-up to the walk-on
// Ours for the free cursor (free_line_up): the picked row's bar's colour
// (RGB), and a byte a side, the picked row (0-10 a starter, from 11 the
// bench; kNoPick none).
constexpr gekko::u32 kPickColour = kClockText + 0xE0, kLineUpPick = kClockText + 0xE4;
constexpr gekko::u8 kNoPick = 0xFF;
constexpr gekko::u32 kLineUpSides = 0x806185FC, kLineUpNoteFrames = 0x78;
constexpr gekko::u32 kLineUpStarterCount = kR13 - 0x2F8, kStarters = 11;  // the starters' cursor runs over (Vs4LineUpStarters)
constexpr gekko::u32 kArcadeLineUp = 25, kVersusLineUp = 34, kLeagueLineUp = 42;
constexpr gekko::u32 kLineUpNote = 0x80263988, kLineUpNoteRoom = 0x5E;  // "UNDER SUSPENSION. ..."
constexpr gekko::u32 kSigningIn[2] = {0x80263968, 0x80263948}, kSigningInRoom = 0x1E;  // "P1 IS SIGNING IN. ..."

// (Not in RANDOM SELECTION: its squads stay unseen until the walk-on's
// superstar shows, v1.5 round 18; nor CHANGE PLAYERS on Start in its walk-on.) Nor in SCENARIO (fixed teams).
bool pre_match_line_up(const gekko::u8* base) {
  return !line_up_on_start() && !vs4_league::penalties() && !vs4_random_menu::on() && !vs4_scenario::on() && (human(base, 0) || human(base, 1));
}

bool pre_line_up_on(const gekko::u8* base) {
  const gekko::u32 screen = ppc::load_be<gekko::u32>(base + kScreen);
  return ppc::load_be<gekko::u32>(base + kPreLineUp) == 1 && (screen == kArcadeLineUp || screen == kVersusLineUp || screen == kLeagueLineUp);
}

PPC_FUNC(fn_80192684) {
  const int side = static_cast<gekko::s16>(ctx.gpr[3]);
  const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
  // A suspension (apply_suspensions): with our line-up before the match-up
  // it was there; else (CHANGE PLAYERS only after Start) it is put in place
  // now, without a screen (the game's own for it, asked for here, passes at
  // once without a card): Start in the walk-on shows it.
  const bool person = (side == 0 || side == 1) && human(base, side);
  const bool ours_before = person && ppc::load_be<gekko::u32>(base + kPreLineUp);
  if (person && !ours_before) apply_suspensions(ctx, base, side, true);
  __imp__fn_80192684(ctx, base);
  if (ours_before) ctx.gpr[3] = 0;
  if (ctx.gpr[3] || (side != 0 && side != 1) || !human(base, side) || !pre_match_line_up(base) ||
      ppc::load_be<gekko::u32>(base + kPreLineUp))  // it came before the match-up
    return;
  switch (from) {
    case 0x80054B24u: case 0x80054E20u: case 0x80054C24u: case 0x80054F0Cu:  // the Arcade Cup's
    case 0x80058738u: case 0x80058748u: case 0x8015FD08u: case 0x8015FD18u:  // the others
      ctx.gpr[3] = 1;
      break;
    default:
      break;
  }
}

// The line-up comes before the match-up (the teams, the stadium, the
// announcer): where a screen asks for the match-up (the Arcade Cup's 23 or
// 24 from 22, fn_80055168; its match of two players' 33 from the team
// choice, fn_800CB158 and fn_800CB548; the league's 41 from its chart,
// fn_8015FE98 and fn_80160AA8) the line-up comes instead, and where the
// line-up's end asks for what follows it (fn_80054918, fn_800584C8,
// fn_8015FAA0) the match-up held back comes, which then goes on to the
// stadium as without a line-up.
constexpr gekko::u32 kPreLineUpNext = kClockText + 0xDC;  // ours: a word, the match-up held back (0 none)
// The line-up's end makes its changes (fn_80190EC4 with 2: each place on
// the pitch, +0xC 0x80, marked with the place of the player who takes over
// from it, +1, from 0 to 0x41, the side's 0x21 places after the other's);
// a match-up's set-up after it (fn_8015FD44 the league's, fn_80058774 the
// match of two players') takes each squad as it was again. So the side's
// starters are kept as the line-up ends (each by his database record, info
// +8, with his place's code), and made so again after that set-up. (The
// Arcade Cup's match-up keeps them.) The same keeps a team's line-up for its
// next match (team_line_ups, below).
struct Starter {
  gekko::u32 person = 0;
  gekko::u8 code = 0;
};
using Starters = std::vector<Starter>;
std::optional<Starters> g_line_up_starters[2];

Starters side_starters(const gekko::u8* base, int side) {
  Starters starters;
  for (gekko::u32 place = 0; place < kSquadInfoCount; ++place)
    if (const gekko::u32 info = squad_info(base, side, place); info && (base[info + 0xC] & 0x80u))
      starters.push_back({ppc::load_be<gekko::u32>(base + info + 8), base[info + 0x10]});
  return starters;
}

void keep_line_up_starters(const gekko::u8* base, int side) { g_line_up_starters[side] = side_starters(base, side); }

// The side's starters made these (by the game's change, fn_80190EC4 with 2,
// as the line-up's end), each at his kept place: false (nothing changed) if
// one of them is not in the squad.
bool make_starters(ppc::Context& ctx, gekko::u8* base, int side, const Starters& starters) {
  auto kept = [&](gekko::u32 person) {
    return std::find_if(starters.begin(), starters.end(), [&](const Starter& st) { return st.person == person; });
  };
  std::vector<gekko::u32> coming, going;
  std::size_t found = 0;
  for (gekko::u32 place = 0; place < kSquadInfoCount; ++place) {
    const gekko::u32 info = squad_info(base, side, place);
    if (!info) continue;
    const bool wanted = kept(ppc::load_be<gekko::u32>(base + info + 8)) != starters.end(), on = base[info + 0xC] & 0x80u;
    found += wanted;
    if (wanted && !on) coming.push_back(place);
    if (!wanted && on) going.push_back(place);
  }
  if (found != starters.size() || coming.size() != going.size()) return false;
  if (!coming.empty()) {
    for (gekko::u32 place = 0; place < kSquadInfoCount; ++place)
      if (const gekko::u32 info = squad_info(base, side, place)) base[info + 1] = 0xFE;
    for (std::size_t k = 0; k < going.size(); ++k)
      base[squad_info(base, side, going[k]) + 1] = static_cast<gekko::u8>(kSquadInfoSide / 4 * static_cast<gekko::u32>(side) + coming[k]);
    const ::ppc::Context saved = ctx;
    ctx.gpr[3] = static_cast<gekko::u32>(side);
    ctx.gpr[4] = 2;
    ctx.lr = 0;
    fn_80190EC4(ctx, base);
    ctx = saved;
  }
  for (gekko::u32 place = 0; place < kSquadInfoCount; ++place)
    if (const gekko::u32 info = squad_info(base, side, place); info && (base[info + 0xC] & 0x80u))
      if (const auto st = kept(ppc::load_be<gekko::u32>(base + info + 8)); st != starters.end())
        std::memset(base + info + 0x10, st->code, 4);
  return true;
}

void remake_line_up_changes(ppc::Context& ctx, gekko::u8* base) {
  for (int side = 0; side < 2; ++side) {
    std::optional<Starters>& starters = g_line_up_starters[side];
    if (!starters) continue;
    if (human(base, side)) make_starters(ctx, base, side, *starters);
    starters.reset();
  }
}

PPC_FUNC(fn_8015FD44) {
  __imp__fn_8015FD44(ctx, base);
  remake_line_up_changes(ctx, base);
}
PPC_FUNC(fn_80058774) {
  __imp__fn_80058774(ctx, base);
  remake_line_up_changes(ctx, base);
}

// The match's controllers (+0x48, +0x60: 1 a person, 2 the COM) are the
// last match's until the league's match-up sets them (fn_80160EBC, from its
// set-up), after the line-up: so as the line-up is asked for, they are set
// as the match-up will set them (the next match's places), and the line-up
// comes for the right sides (none for a match of two COMs).
void set_next_match_people(gekko::u8* base) {
  bool people[2];
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
  if (!match || !vs4_league::next_match_people(base, people)) return;
  ppc::store_be<gekko::u32>(base + match + 0x48, people[0] ? 1u : 2u);
  ppc::store_be<gekko::u32>(base + match + 0x60, people[1] ? 1u : 2u);
}

struct LineUpWay {
  gekko::u32 from[3], asked[2], line_up, end_from[2];
};
constexpr LineUpWay kLineUpWays[] = {
    {{0x8005520Cu, 0x80055218u, 0}, {0x17, 0x18}, kArcadeLineUp, {0x80054A28u, 0x80054A34u}},
    {{0x800CB1C0u, 0x800CB720u, 0}, {0x21, 0x21}, kVersusLineUp, {0x80058598u, 0}},
    {{0x8015FF18u, 0x80160B5Cu, 0x80160B84u}, {0x29, 0x29}, kLeagueLineUp, {0x8015FB70u, 0}},
    {{0x80160BC0u, 0, 0}, {0x29, 0x29}, kLeagueLineUp, {0x8015FB70u, 0}},
};
// The Arcade Cup's match-up is its bracket (24, with the announcer's
// pairing). Only its first match's line-up (22 asked for from the team
// choice's 21) comes before it; after a match (22 from its end, 29, or a
// continue) the bracket comes first, and the line-up after it, where the
// game asks for it after the match-up (fn_80192684 above).
constexpr gekko::u32 kArcadeNext = 22, kArcadeTeamsChosen = 21;
gekko::u32 g_arcade_next_from = 0;  // the screen that asked for 22
PPC_FUNC(fn_80051CD0) {
  const gekko::u32 from = static_cast<gekko::u32>(ctx.lr), asked = static_cast<gekko::u32>(ctx.gpr[3]);
  const gekko::u32 next = ppc::load_be<gekko::u32>(base + kPreLineUpNext);
  if (asked == kArcadeNext) g_arcade_next_from = ppc::load_be<gekko::u32>(base + kScreen);
  for (const LineUpWay& way : kLineUpWays) {
    if (from == 0) break;
    if (way.line_up == kArcadeLineUp && g_arcade_next_from != kArcadeTeamsChosen) continue;
    const bool to_match_up = (from == way.from[0] || from == way.from[1] || from == way.from[2]) &&
                             (asked == way.asked[0] || asked == way.asked[1]);
    if (to_match_up && way.line_up == kLeagueLineUp) set_next_match_people(base);
    if (to_match_up && pre_match_line_up(base)) {
      ppc::store_be<gekko::u32>(base + kPreLineUpNext, asked);
      ctx.gpr[3] = way.line_up;
      break;
    }
    if (next && (from == way.end_from[0] || from == way.end_from[1])) {
      ctx.gpr[3] = next;
      if (way.line_up != kArcadeLineUp) ppc::store_be<gekko::u32>(base + kPreLineUpNext, 0);  // the Arcade Cup's: below
      break;
    }
  }
  __imp__fn_80051CD0(ctx, base);
}

// The line-up's end goes on to the stadium after a suspension (fn_80054918:
// fn_80076F64, fn_800E42C0, then fn_8006C7A0, which needs what the match-up
// has set up); before the match-up these are left to it, as when it goes on
// to the stadium without a line-up.
bool line_up_first(const gekko::u8* base, gekko::u32 from) {
  return from >= 0x80054918u && from < 0x80054A54u && ppc::load_be<gekko::u32>(base + kPreLineUpNext);
}
PPC_FUNC(fn_80076F64) {
  if (line_up_first(base, static_cast<gekko::u32>(ctx.lr))) return;
  __imp__fn_80076F64(ctx, base);
}
// The line-up's formation. A team's formation is one of the game's 63
// (21 shapes, 3-4-3 to 5-4-1DDH, each with the defence LINE, SWP or FREE:
// its number defence * 21 + shape), its record (r13-0x360, 0x6F bytes a
// team; the side's team at the match's +0x1D, 0x18 a side) +0x4F the shape
// and +0x50 the defence. A person's side has three tactics (+0x52 to +0x54,
// the COM's +0x55 to +0x57), a number below 63 one of them being a change
// to that formation in the match. The line-up shows the formation (CHANGE
// PLAYERS's panel, fn_80198578, from the record) but the game lets nothing
// change it there; the match takes it as it is set up, after the line-up
// (fn_800E42C0 the formation, from fn_80076588 or fn_8008F774; fn_800E73E0
// the tactics, before it). So on the line-up a side's own lever changes its
// team's record:
// left goes round its formations (the first, then each tactic's, the
// first's going to the last), right gives the first one the game's next
// (after 5-4-1DDH FREE 3-4-3 LINE). The record keeps it through the match
// and the screens after its setting up (the cup's pairing draws the first
// formation's name from the record, loaded from the match's: fn_80177590,
// fn_80177A40), and is put back as the next line-up is set up.
constexpr gekko::u32 kTeamRecords = kR13 - 0x360, kTeamRecordSize = 0x6F;
constexpr gekko::u32 kRecordShape = 0x4F, kRecordDefence = 0x50, kRecordTactics = 0x52, kTactics = 3;
constexpr gekko::u32 kShapes = 21, kFormations = 63;
constexpr gekko::u16 kLeverLeft = 0x1, kLeverRight = 0x2;  // a player's +0x10 / +0x12 (from kPressed - 8)
constexpr gekko::u32 kLineUpCursor = 0xA9000800;  // the line-up cursor's sound
constexpr gekko::u32 kMatchTakesFormation[2] = {0x800767E0, 0x8008F8F4};  // fn_80076588's, fn_8008F774's fn_800E42C0
struct FormationKeep {
  gekko::u32 record = 0;  // 0: none kept
  gekko::u8 bytes[kRecordTactics + kTactics - kRecordShape];
};
FormationKeep g_formation_keep[2];
bool g_starters_fitted[2] = {false, false};  // their places changed for a formation of ours

gekko::u32 side_record(const gekko::u8* base, int side) {
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch), records = ppc::load_be<gekko::u32>(base + kTeamRecords);
  const int team = match ? static_cast<gekko::s8>(base[match + 0x1D + 0x18u * static_cast<gekko::u32>(side)]) : -1;
  return records && team >= 0 && team < 0x80 ? records + kTeamRecordSize * static_cast<gekko::u32>(team) : 0;
}

void put_back_formations(gekko::u8* base) {
  for (FormationKeep& keep : g_formation_keep)
    if (keep.record) std::memcpy(base + keep.record + kRecordShape, keep.bytes, sizeof keep.bytes), keep.record = 0;
}

// A formation's places (fn_80083448, its tables at 80247CE8: a shape's three
// numbers at [+0x1F8 + 4 * shape], the defence's row from +0x24C, the next
// three rows from +0x3C4, the last three, by the defence, from +0x4D8): the
// place's code at row x (0 the front to 6 the back), column c (1 to 5), -2
// none. Each formation has ten places; a code is always the same spot. A
// starter's +0x10 (to +0x13, each the same) is his place's code (0 the
// goalkeeper), made from the team's database for its first formation
// (fn_8018BA7C); CHANGE PLAYERS's chart (and the walk-on's list of DF, MF,
// FW) shows each starter at his code's place in the formation. So with
// another formation the starters are given its places: the ten in their
// order from the front, and in a row from the left, the new places in the
// same order.
constexpr gekko::u32 kFormationTables = 0x80247CE8;
constexpr int kRows = 7;
int formation_place(const gekko::u8* base, gekko::u32 shape, gekko::u32 defence, int x, int c) {
  if (c < 1 || c > 5 || x < 0 || x >= kRows) return -2;
  auto word = [&](gekko::u32 a) { return ppc::load_be<gekko::u32>(base + a); };
  const gekko::u32 numbers = word(kFormationTables + 0x1F8 + 4 * shape);
  const int front = static_cast<gekko::s8>(base[numbers]), middle = static_cast<gekko::s8>(base[numbers + 1]),
            back = static_cast<gekko::s8>(base[numbers + 2]);
  const gekko::u32 cu = static_cast<gekko::u32>(c);
  if (x == 0) return static_cast<gekko::s8>(base[word(kFormationTables + 0x24C + 4u * static_cast<gekko::u32>(back)) + cu]);
  if (x <= 3) return static_cast<gekko::s8>(base[word(kFormationTables + 0x3C4 + 4u * static_cast<gekko::u32>(middle)) + 7u * static_cast<gekko::u32>(x - 1) + cu]);
  return static_cast<gekko::s8>(base[word(kFormationTables + 0x4D8 + 4u * (defence + 3u * static_cast<gekko::u32>(front))) + 7u * static_cast<gekko::u32>(x - 4) + cu]);
}

// A code's spot (row * 8 + column), from all the formations; 0xFF none.
int code_spot(const gekko::u8* base, int code) {
  for (gekko::u32 f = 0; f < kFormations; ++f)
    for (int x = 0; x < kRows; ++x)
      for (int c = 1; c <= 5; ++c)
        if (formation_place(base, f % kShapes, f / kShapes, x, c) == code) return x * 8 + c;
  return 0xFF;
}

// The side's starters given the places of the team's first formation (its
// record's), if one of them is not at one of them (or always).
void fit_starters(gekko::u8* base, int side, bool always) {
  const gekko::u32 record = side_record(base, side);
  if (!record || base[record + kRecordShape] >= kShapes || base[record + kRecordDefence] >= kFormations / kShapes) return;
  gekko::u32 shape = base[record + kRecordShape], defence = base[record + kRecordDefence];
  // A drawn side's own (two sides in one kit share the record).
  if (gekko::u8 s = 0, d = 0; vs4_random_selection::side_formation(side, &s, &d)) shape = s, defence = d;
  std::vector<std::pair<int, gekko::u32>> starters;  // (spot, info)
  std::vector<std::pair<int, int>> places;           // (spot, code)
  for (int x = 0; x < kRows; ++x)
    for (int c = 1; c <= 5; ++c)
      if (const int code = formation_place(base, shape, defence, x, c); code > 0) places.emplace_back(x * 8 + c, code);
  bool fits = true;
  for (gekko::u32 place = 0; place < kSquadInfoCount; ++place) {
    const gekko::u32 info = squad_info(base, side, place);
    if (!info || !(base[info + 0xC] & 0x80u) || base[info + 0x10] == 0) continue;
    const int code = base[info + 0x10];
    fits = fits && std::any_of(places.begin(), places.end(), [&](const auto& p) { return p.second == code; });
    // In the order of their database's places (fn_8018BA7C: the record's
    // +0x14 bits 14-19), so that the team's own formation gives each his own
    // place again; one without, by his place now.
    const gekko::u32 person = ppc::load_be<gekko::u32>(base + info + 8);
    const int own = person ? static_cast<int>((ppc::load_be<gekko::u32>(base + person + 0x14) >> 14) & 0x3F) : 0;
    const int own_spot = own > 0 ? code_spot(base, own) : 0xFF;
    starters.emplace_back((own_spot != 0xFF ? own_spot : code_spot(base, code)) * 64 + code_spot(base, code) % 64, info);
  }
  if ((fits && !always) || starters.size() != places.size()) return;
  std::stable_sort(starters.begin(), starters.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  for (std::size_t i = 0; i < starters.size(); ++i)
    std::memset(base + starters[i].second + 0x10, places[i].second, 4);
  g_starters_fitted[side] = true;
}

// Before a match takes its formations, and as a line-up is set up: a side
// whose formation is ours, or whose starters were given another's places,
// has its starters at its formation's places.
void fit_changed_sides(gekko::u8* base) {
  for (int side = 0; side < 2; ++side) {
    const gekko::u32 record = side_record(base, side);
    const bool ours = record && (g_formation_keep[0].record == record || g_formation_keep[1].record == record);
    if (!ours && !g_starters_fitted[side]) continue;
    fit_starters(base, side, false);
    g_starters_fitted[side] = ours;  // its record is put back: fitted again next time
  }
}

// The screens after the line-up (the match-ups, fn_80170928: the first
// formation's name read as it is set up) show a side's formations from its
// match's (r13-0x568, a side's: +0 to +3 the shapes of the first and of the
// tactics', +4 to +7 their defences, set from the record as the teams are
// chosen, fn_800523D8, and as the match is set up) and its tactics
// (r13-0x8C0, a side's: 0xC bytes a tactic, +4 its number, set as the match
// is set up, fn_800E73E0): so these are set as the record now is, as the
// match will set them (fn_800E6710 a tactic's formation).
constexpr gekko::u32 kSideFormations = kR13 - 0x568, kSideTactics = kR13 - 0x8C0, kTacticSize = 0xC;
void show_formations(gekko::u8* base, int side, gekko::u32 record) {
  const gekko::u32 s = static_cast<gekko::u32>(side);
  const gekko::u32 formations = ppc::load_be<gekko::u32>(base + kSideFormations + 4 * s);
  const gekko::u32 tactics = ppc::load_be<gekko::u32>(base + kSideTactics + 4 * s);
  if (!formations || !tactics) return;
  base[formations] = base[record + kRecordShape];
  base[formations + 4] = base[record + kRecordDefence];
  for (gekko::u32 t = 0; t < kTactics; ++t) {
    const gekko::u8 tactic = base[record + kRecordTactics + t];
    ppc::store_be<gekko::u32>(base + tactics + kTacticSize * t + 4, tactic);
    if (tactic < kFormations) base[formations + 1 + t] = static_cast<gekko::u8>(tactic % kShapes), base[formations + 5 + t] = static_cast<gekko::u8>(tactic / kShapes);
  }
  vs4_random_selection::side_formations(base);  // a drawn side's own (two in one kit)
}

// The match's set-up of both sides' formations and tactics from their
// records (fn_800E73E0): a drawn side's own after it (random_selection.h).
// Two drawn sides in one kit share its record (v1.5 way A): whatever asks a
// side's team (fn_800609C8, side r3: the match's set-up of the sides'
// formations, fn_800E73E0, fn_800E42C0, each side in turn; the screens and
// the match's display, each side's before its formation) finds that side's
// own formation in the record then (random_selection.h side_formation).
// The record is the kit's team's again as the squads are given up.
PPC_FUNC(fn_800609C8) {
  const int side = static_cast<gekko::s8>(ctx.gpr[3]);
  __imp__fn_800609C8(ctx, base);
  if (side < 0 || side > 1 || !vs4_random_selection::active(side)) return;
  gekko::u8 shape = 0, defence = 0;
  if (!vs4_random_selection::side_formation(side, &shape, &defence)) return;
  if (const gekko::u32 record = side_record(base, side)) base[record + kRecordShape] = shape, base[record + kRecordDefence] = defence;
}

// The match-ups read a side's first formation's name as they are set up
// (fn_80170928, from r13-0x568): a drawn side's own there too.
PPC_FUNC(fn_80170928) {
  vs4_random_selection::side_formations(base);
  __imp__fn_80170928(ctx, base);
}

PPC_FUNC(fn_800E73E0) {
  __imp__fn_800E73E0(ctx, base);
  vs4_random_selection::side_formations(base);
}

// A team's line-up kept for its next match: as a person's side's line-up
// ends, its team's formation (the record's, as the lever left it) and its
// starters (as kept above); as the team's next line-up is set up, its record
// has that formation (put back as ever as the line-up after it is set up)
// and its squad those starters, at their places. Kept while the game runs.
struct TeamLineUp {
  gekko::u8 formation[sizeof FormationKeep::bytes];
  Starters starters;
};
std::map<int, TeamLineUp> g_team_line_ups;  // by the team's number

int side_team(const gekko::u8* base, int side) {
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
  return match ? static_cast<gekko::s8>(base[match + 0x1D + 0x18u * static_cast<gekko::u32>(side)]) : -1;
}

void keep_team_line_up(const gekko::u8* base, int side) {
  const gekko::u32 record = side_record(base, side);
  // A RANDOM SELECTION's drawn squad is not its kit's team's (random_selection.h).
  if (!human(base, side) || !record || vs4_random_selection::active(side)) return;
  TeamLineUp& line_up = g_team_line_ups[side_team(base, side)];
  std::memcpy(line_up.formation, base + record + kRecordShape, sizeof line_up.formation);
  line_up.starters = side_starters(base, side);
}

void give_team_line_ups(ppc::Context& ctx, gekko::u8* base) {
  for (int side = 0; side < 2; ++side) {
    const gekko::u32 record = side_record(base, side);
    const auto kept = g_team_line_ups.find(side_team(base, side));
    if (!human(base, side) || !record || kept == g_team_line_ups.end() || vs4_random_selection::active(side)) continue;
    const TeamLineUp& line_up = kept->second;
    if (std::memcmp(base + record + kRecordShape, line_up.formation, sizeof line_up.formation) != 0) {
      FormationKeep& keep = g_formation_keep[side];
      if (keep.record || g_formation_keep[side ^ 1].record == record) continue;  // the other side's team (a mirror match)
      keep.record = record;
      std::memcpy(keep.bytes, base + record + kRecordShape, sizeof keep.bytes);
      std::memcpy(base + record + kRecordShape, line_up.formation, sizeof line_up.formation);
      show_formations(base, side, record);
    }
    const bool made = make_starters(ctx, base, side, line_up.starters);
  }
}

// A side's lever on the line-up: true if it changed the formation. One list,
// right forwards and left back through it (so right then left comes back):
// the team's own formations first (its first, then its tactics' that are
// formations, as the team had them), then the other formations in their
// order, round. The tactics stay the team's; when one of its own becomes the
// first, the team's first takes that tactic's place (so all its own stay at
// hand in the match).
bool change_formation(gekko::u8* base, int side) {
  const gekko::u32 input = kPressed - 8 + 0x14u * static_cast<gekko::u32>(side);
  const gekko::u16 lever = ppc::load_be<gekko::u16>(base + input + 0x10) | ppc::load_be<gekko::u16>(base + input + 0x12);
  if (!(lever & (kLeverLeft | kLeverRight))) return false;
  const gekko::u32 record = side_record(base, side);
  if (!record || base[record + kRecordShape] >= kShapes || base[record + kRecordDefence] >= kFormations / kShapes) return false;
  // A drawn side's own (the record may have the other side's: one kit).
  if (gekko::u8 s = 0, d = 0; vs4_random_selection::side_formation(side, &s, &d)) base[record + kRecordShape] = s, base[record + kRecordDefence] = d;
  FormationKeep& keep = g_formation_keep[side];
  if (!keep.record && g_formation_keep[side ^ 1].record != record) {
    keep.record = record;
    std::memcpy(keep.bytes, base + record + kRecordShape, sizeof keep.bytes);
  }
  const FormationKeep& team = keep.record == record ? keep : g_formation_keep[side ^ 1];  // the team as it was
  constexpr gekko::u32 kTacticsAt = kRecordTactics - kRecordShape, kDefenceAt = kRecordDefence - kRecordShape;
  const gekko::u32 team_first = team.bytes[kDefenceAt] * kShapes + team.bytes[0];
  gekko::u32 list[kFormations], n = 0;
  auto add = [&](gekko::u32 f) {
    if (f < kFormations && std::find(list, list + n, f) == list + n) list[n++] = f;
  };
  add(team_first);
  for (gekko::u32 t = 0; t < kTactics; ++t) add(team.bytes[kTacticsAt + t]);
  for (gekko::u32 f = 0; f < kFormations; ++f) add(f);
  const gekko::u32 now = base[record + kRecordDefence] * kShapes + base[record + kRecordShape];
  const gekko::u32 at = static_cast<gekko::u32>(std::find(list, list + n, now) - list) % n;
  const gekko::u32 first = list[(lever & kLeverRight) ? (at + 1) % n : (at + n - 1) % n];
  base[record + kRecordShape] = static_cast<gekko::u8>(first % kShapes);
  base[record + kRecordDefence] = static_cast<gekko::u8>(first / kShapes);
  vs4_random_selection::set_side_formation(side, base[record + kRecordShape], base[record + kRecordDefence]);
  for (gekko::u32 t = 0; t < kTactics; ++t) {
    const gekko::u8 tactic = team.bytes[kTacticsAt + t];
    base[record + kRecordTactics + t] = (tactic == first && first != team_first) ? static_cast<gekko::u8>(team_first) : tactic;
  }
  fit_starters(base, side, true);
  show_formations(base, side, record);
  return true;
}

// A side's formation changed on CHANGE PLAYERS taken by its team in the
// match: as the match's set-up does for each side (fn_800E42C0: each
// tactic that is a formation's, fn_800E683C, set to it by fn_800E6710; the
// team's places from its first formation, fn_800E2C50 with 0; then
// fn_8018AF00, fn_800E2AD8, fn_800E2664), and the set pieces' takers as the
// change's end chooses them (fn_800DEB6C with 1). The team plays its first
// formation again (a formation's tactic it was playing ends).
constexpr gekko::u32 kTeams = kR13 - 0x8C8;  // a side's team in the match
// A side short of a player (one sent off: the team's +0x75C counts them,
// fn_80073A70): its places are the game's for ten (fn_800E2C50 with 2 as
// he went); the places of two swapped are set by the swap, the formation
// is not taken anew (the game's for eleven gave one of them the
// goalkeeper's place), only the set pieces' takers.
constexpr gekko::u32 kSentOffCount = 0x75C;
bool side_short(const gekko::u8* base, int side) {
  if (side != 0 && side != 1) return false;
  const gekko::u32 team = ppc::load_be<gekko::u32>(base + kTeams + 4 * static_cast<gekko::u32>(side));
  return team && base[team + kSentOffCount] != 0;
}

void formation_now(::ppc::Context& ctx, gekko::u8* base, int side) {
  const gekko::u32 s = static_cast<gekko::u32>(side);
  const gekko::u32 team = ppc::load_be<gekko::u32>(base + kTeams + 4 * s);
  const gekko::u32 tactics = ppc::load_be<gekko::u32>(base + kSideTactics + 4 * s);
  if (!team || !tactics) return;
  const ::ppc::Context saved = ctx;
  if (side_short(base, side)) {
    ctx.gpr[3] = s;
    ctx.gpr[4] = 1;
    ctx.lr = 0;
    fn_800DEB6C(ctx, base);
    ctx = saved;
    std::fprintf(stderr, "[vs4] change players: side %d short of a player, only the takers anew\n", side);
    return;
  }
  for (gekko::u32 t = 0; t < kTactics; ++t) {
    ctx.gpr[3] = s;
    ctx.gpr[4] = t;
    ctx.lr = 0;
    fn_800E683C(ctx, base);
    if (!ctx.gpr[3]) continue;
    ctx.gpr[3] = s;
    ctx.gpr[4] = t;
    ctx.gpr[5] = ppc::load_be<gekko::u32>(base + tactics + kTacticSize * t + 4);
    ctx.lr = 0;
    fn_800E6710(ctx, base);
  }
  ctx.gpr[3] = team;
  ctx.gpr[4] = 0;
  ctx.lr = 0;
  fn_800E2C50(ctx, base);
  ctx.lr = 0;
  fn_8018AF00(ctx, base);
  ctx.gpr[3] = team;
  ctx.lr = 0;
  fn_800E2AD8(ctx, base);
  ctx.gpr[3] = team;
  ctx.lr = 0;
  fn_800E2664(ctx, base);
  ctx.gpr[3] = s;
  ctx.gpr[4] = 1;
  ctx.lr = 0;
  fn_800DEB6C(ctx, base);
  ctx = saved;
}

// Our own buttons (not the cabinet's; input: PlayerControls::switch_player,
// keeper_out): Switch player's presses counted, Keeper out held, here (the
// host's input, after the league's ports are put right), taken by the game's
// thread.
std::atomic<unsigned> g_switch_presses[2];
std::atomic<bool> g_keeper_held[2];
std::atomic<bool> g_switch_held[2];  // Switch player held (with the ball and Short pass: a one-two)
extern std::atomic<unsigned> g_through_presses[2];  // below
extern std::atomic<bool> g_through_high[2];         // below: the last press with Switch player held
// The own buttons as the game's frame takes them: latched once a frame with
// its controls (fn_8003C1CC), so a frame sees one state of them and the
// marker can keep and play them again (below).
struct OwnButtons {
  unsigned switch_presses = 0;   // taken (zeroed) by the player switch
  unsigned through_presses = 0;  // since the last frame, taken (zeroed) by the through pass
  bool through_high = false, keeper_held = false, switch_held = false;
};
OwnButtons g_own[2];
std::atomic<bool> g_extra_buttons{true};  // Settings::extra_buttons: off, they do nothing
void vs4_set_extra_buttons(gekko::u8*, bool on) { g_extra_buttons.store(on, std::memory_order_relaxed); }
void instant_replay_controls(triforce::Controls& c);  // above
void vs4_own_buttons(triforce::Controls& c) {
  replay_save_key(c);  // before the instant replay takes the players' controls
  instant_replay_controls(c);
  if (now_ms() - g_line_up_seen.load(std::memory_order_relaxed) < 100)
    for (triforce::PlayerControls& p : c.players) {
      if (p.menu_x == 0.0f && p.menu_y == 0.0f) continue;
      p.lever_x = p.menu_x;
      p.lever_y = p.menu_y;
      p.tactics_up = p.tactics_middle = p.tactics_down = false;
    }
  static bool held[2][2] = {};
  for (int i = 0; i < 2; ++i) {
    const bool on = g_extra_buttons.load(std::memory_order_relaxed);
    const bool switching = on && c.players[i].switch_player, keeper = on && c.players[i].keeper_out;
    // The menus' back (league.h), with Extra buttons off too.
    static bool back_held[2] = {};
    if (c.players[i].keeper_out && !back_held[i]) vs4_league::back_pressed();
    back_held[i] = c.players[i].keeper_out;
    if (switching && !held[i][0]) g_switch_presses[i].fetch_add(1, std::memory_order_relaxed);
    if (keeper && !held[i][1]) {  // with the ball: a through pass (high with Switch player held)
      g_through_high[i].store(switching, std::memory_order_relaxed);
      g_through_presses[i].fetch_add(1, std::memory_order_release);
    }
    g_keeper_held[i].store(keeper, std::memory_order_relaxed);
    g_switch_held[i].store(switching, std::memory_order_relaxed);
    held[i][0] = switching;
    held[i][1] = keeper;
  }
}

// The player a person controls (fn_800E30E0, each frame of a match, from
// fn_8006C9FC): a side's team (r13-0x8C8; +0 its side) takes the game's
// choice (r13-0xE38 +0x80, a word a side) as its player to control (+0x134)
// when the choice changes (+0x13C the frames since, +0x138 the one before);
// fn_8006AEA8 then gives him to the side's person (r13-0xBD8, two: +0x4 on,
// +0xA the player now). The game chooses again each frame. "Switch player"
// in play (r13-0xCE8 4): the side's player nearest the ball (r13-0xE38 +0x38,
// +0x40; a player's place +0x1320, +0x1328), not the one controlled nor the
// keeper, is controlled instead, until the ball's next touch (r13-0xED8
// +0x204 another player: passed on, won, reached) or play stops. Only while
// the side has not the ball (the last touch not one of its players).
//
// "Keeper out" is the game's own: a person holding Shoot (his pad's held
// buttons fn_800399C8: 0x80476A88, 0x44 a person, +4; Shoot 0x400) when the
// game allows it (fn_800AEF6C, for each player: the keeper's block at
// +0x108C counts the frames at +0x36, sets +0x38 past 14) sends his keeper
// out (fn_800F36BC, fn_800BB2EC). Keeper out answers that question for him
// as Shoot held, and at once rather than after the 14 frames.
constexpr gekko::u32 kMatchBall = kR13 - 0xE38, kPersons = kR13 - 0xBD8, kPitchPlayers = kR13 - 0x998, kTouches = kR13 - 0xED8;
constexpr gekko::u32 kInPlayState = 4;
struct SwitchHold {
  int target = -1;  // none
  int touch = -2;   // the ball's last touch as it began
};
SwitchHold g_switch_hold[2];  // by side
bool keeper_at(const gekko::u8* base, int slot);  // below

// Settings::player_switch: semi-automatic (0) keeps a person's player for
// a moment: in play the game's change of him (it chose again and again, at
// times every frame between two, a pass or a loose ball under way) is
// undone for kSwitchKept frames after the last one let be, unless the
// ball's last touch is another since (received, passed on, won) or the new
// one has the ball. Out of play, the game's choice at once.
std::atomic<int> g_player_switch{0};
void vs4_set_player_switch(gekko::u8*, int change) { g_player_switch.store(change, std::memory_order_relaxed); }
constexpr unsigned kSwitchKept = 30;
struct SwitchKept {
  unsigned frame = 0;  // of the last change let be
  int touch = -2;      // the ball's last touch then
};
SwitchKept g_switch_kept[2];  // by side
unsigned g_switch_frames = 0;

PPC_FUNC(fn_800E30E0) {
  gekko::u32 before[2][3] = {};
  for (int side = 0; side < 2; ++side)
    if (const gekko::u32 team = ppc::load_be<gekko::u32>(base + kTeams + 4u * static_cast<gekko::u32>(side)))
      for (int i = 0; i < 3; ++i) before[side][i] = ppc::load_be<gekko::u32>(base + team + 0x134 + 4u * static_cast<gekko::u32>(i));
  __imp__fn_800E30E0(ctx, base);
  ++g_switch_frames;
  const gekko::u32 ball = ppc::load_be<gekko::u32>(base + kMatchBall), players = ppc::load_be<gekko::u32>(base + kPitchPlayers);
  const bool in_play = ppc::load_be<gekko::u32>(base + kPlayState) == kInPlayState;
  const gekko::u32 touches = ppc::load_be<gekko::u32>(base + kTouches);
  const int touch = touches ? static_cast<gekko::s8>(base[touches + 0x204]) : -2;
  // The sides a person plays.
  bool person_side[2] = {};
  for (int person = 0; person < 2; ++person) {
    const gekko::u32 p = ppc::load_be<gekko::u32>(base + kPersons + 4u * static_cast<gekko::u32>(person));
    const int now = p && ppc::load_be<gekko::u32>(base + p + 4) ? static_cast<gekko::s8>(base[p + 0xA]) : -1;
    if (now >= 0 && now < 22) person_side[now / 11] = true;
  }
  for (int side = 0; side < 2; ++side) {
    const gekko::u32 team = ppc::load_be<gekko::u32>(base + kTeams + 4u * static_cast<gekko::u32>(side));
    if (!team) continue;
    const gekko::u32 was = before[side][0], now = ppc::load_be<gekko::u32>(base + team + 0x134);
    if (now == was) continue;
    SwitchKept& kept = g_switch_kept[side];
    if (g_player_switch.load(std::memory_order_relaxed) == 0 && person_side[side] && in_play &&
        static_cast<gekko::s32>(now) != touch &&
        g_switch_hold[side].target < 0 && static_cast<gekko::s32>(was) >= 0 && touch == kept.touch &&
        g_switch_frames - kept.frame < kSwitchKept) {
      for (int i = 0; i < 3; ++i) ppc::store_be<gekko::u32>(base + team + 0x134 + 4u * static_cast<gekko::u32>(i), before[side][i]);
      continue;
    }
    kept = {g_switch_frames, touch};
  }
  for (int person = 0; person < 2; ++person) {
    if (!std::exchange(g_own[person].switch_presses, 0u) || !in_play || !ball || !players) continue;
    const gekko::u32 p = ppc::load_be<gekko::u32>(base + kPersons + 4u * static_cast<gekko::u32>(person));
    if (!p || !ppc::load_be<gekko::u32>(base + p + 4)) continue;
    const int now = static_cast<gekko::s8>(base[p + 0xA]);
    if (now < 0 || now >= 22 || (touch >= 0 && touch / 11 == now / 11)) continue;
    const gekko::u32 controlled = ppc::load_be<gekko::u32>(base + players + 4u * static_cast<gekko::u32>(now));
    const int side = controlled ? static_cast<int>(ppc::load_be<gekko::u32>(base + controlled + 8)) : -1;
    if (side != 0 && side != 1) continue;
    const float bx = load_float(base + ball + 0x38), bz = load_float(base + ball + 0x40);
    int best = -1;
    float best_distance = 0;
    for (int slot = 11 * side; slot < 11 * side + 11; ++slot) {
      if (slot == now || keeper_at(base, slot)) continue;
      const gekko::u32 player = ppc::load_be<gekko::u32>(base + players + 4u * static_cast<gekko::u32>(slot));
      if (!player) continue;
      const float dx = load_float(base + player + 0x1320) - bx, dz = load_float(base + player + 0x1328) - bz;
      const float distance = dx * dx + dz * dz;
      if (best < 0 || distance < best_distance) best = slot, best_distance = distance;
    }
    if (best >= 0) g_switch_hold[side] = {best, touch}, g_switch_kept[side] = {g_switch_frames, touch};
  }
  for (int side = 0; side < 2; ++side) {
    SwitchHold& hold = g_switch_hold[side];
    if (hold.target < 0) continue;
    if (!in_play || !ball || touch != hold.touch) {
      hold.target = -1;
      continue;
    }
    const gekko::u32 team = ppc::load_be<gekko::u32>(base + kTeams + 4u * static_cast<gekko::u32>(side));
    if (!team || static_cast<gekko::s32>(ppc::load_be<gekko::u32>(base + team + 0x134)) == hold.target) continue;
    ppc::store_be<gekko::u32>(base + team + 0x138, ppc::load_be<gekko::u32>(base + team + 0x134));
    ppc::store_be<gekko::u32>(base + team + 0x13C, 0);
    ppc::store_be<gekko::u32>(base + team + 0x134, static_cast<gekko::u32>(hold.target));
  }
}

constexpr gekko::u32 kKeeperOutAsk = 0x800AF144, kShootHeld = 0x400, kKeeperOutFrames = 14;
PPC_FUNC(fn_800399C8) {
  const gekko::u32 person = ctx.gpr[3], mask = ctx.gpr[4], from = ctx.lr, counts = ctx.gpr[30];
  __imp__fn_800399C8(ctx, base);
  if (from != kKeeperOutAsk || mask != kShootHeld || person >= 2 || !g_own[person].keeper_held) return;
  ctx.gpr[3] = kShootHeld;
  // The game counts on from here: past 14 at once.
  if (ppc::load_be<gekko::u16>(base + counts + 0x36) < kKeeperOutFrames)
    ppc::store_be<gekko::u16>(base + counts + 0x36, kKeeperOutFrames);
}

// The action buffer (Settings::action_buffer). A person's buttons are read
// once a frame into his pad (fn_80039B50: 0x80476A88, 0x44 a person; +4
// held, +6 held before, +8 pressed this frame; the frames Short pass, Long
// pass and Shoot are held at r13-0xE30, -0xE28, -0xE20, a halfword a
// person), and a press counts for the player he controls in that frame
// only (fn_800AEF6C). The action it chooses is kept at the player (+0x1088
// a block, its +0x2C: 1 short pass, 2 long pass, 3 shot) from the press
// until his kick begins (about a third of a second), and the ball goes up to
// a quarter of a second after that (measured; at a kick-off much later): a
// press meanwhile is not taken. Just after his pass or shot the game
// leaves him the player who played it, often for half a second, sometimes
// to the ball's arrival: a press then (for a first-time pass or shot by the
// one the ball goes to) goes to that player and is lost (measured: the next
// one's own action never), and a press for a player who has not got the
// ball is taken and forgotten. So a press of Short pass, Long pass or Shoot
// - while the player controlled is about to play the ball (his kick begun
//   and the ball not gone yet; not before that, while his action is only
//   chosen: a second press then stays the game's, nothing) or has just
//   played it by that action (the ball faster than kKickSpeed from his
//   touch, kBufferKicked frames) or has played it away (the last touch his,
//   the ball over kBufferAway from him) - not while he dribbles: a dashing
//   dribble's ball is as fast and as far, and its presses go to the game;
//   not once another has touched the ball since (a wall pass back to him, a
//   ball won again: his presses go to the game),
// - or while another of his side has played the ball away and it is on its
//   way,
// is kept back from the game and given to the next of his side he controls
// once that one has the ball or is within kBufferNear of it (not to one the
// game picks for a moment on the ball's way), or back to the one who played
// it when the ball is at his feet again (he only dribbled) or his action
// ended and the ball stayed with him (kBufferStill frames: the game's own
// stop, a kick-off). It is given
// (pressed again each frame) until the game takes it, at most
// kBufferGiving frames, then held as long as it was held. A press for the
// player at the ball the game does not take (he is still taking the ball
// in) is given the same way (not a goalkeeper's: his buttons with the ball
// in his hands are his own). Dropped after kBufferFrames, when the other
// side touches the ball, or out of play.
std::atomic<bool> g_action_buffer{true};
void vs4_set_action_buffer(gekko::u8*, bool on) { g_action_buffer.store(on, std::memory_order_relaxed); }
constexpr gekko::u32 kPads = 0x80476A88, kPadSize = 0x44, kActionBlock = 0x1088, kActionChosen = 0x2C;
constexpr gekko::u32 kHeldFrames[3] = {kR13 - 0xE30, kR13 - 0xE28, kR13 - 0xE20};
constexpr gekko::u16 kActionButtons[3] = {0x200, 0x100, 0x400};  // Short pass, Long pass, Shoot
constexpr unsigned kBufferFrames = 180, kBufferHeldMax = 40, kBufferKicked = 20, kBufferGiving = 24, kBufferStill = 24, kBufferPlayed = 30;
constexpr float kBufferAway = 3.0f, kBufferNear = 6.0f, kKickSpeed = 1.0f;  // a frame; a dribble's ball under 0.7
struct ActionBuffer {
  gekko::u16 button = 0;  // none
  int from = -1;          // the player who played the ball (or is about to)
  unsigned age = 0, held = 0;
  unsigned giving = 0;    // frames given and not yet taken (0: kept back)
  unsigned taken = 0;     // frames held since the game took it (0: not yet)
  int to = -1;            // the player it is being given to
  bool released = false;
  bool away = false;      // the ball has been away from the one who played it
  gekko::u16 checking = 0;  // a press passed to the game for the player at the ball, seen to next frame
  int checking_for = -1;
  unsigned since = 0;     // g_buffer_frame when kept
};
ActionBuffer g_buffers[2];  // by person
gekko::u8 g_actions_before[22];
gekko::u8 g_kinds_before[22];  // each motion's kind last frame (kKickKind: his kick)
// The ball's last touch in play (a place) and whether it was a goalkeeper's,
// for the replay's calls: the game may move its own on for the set piece
// after (a corner), and in the replay its players are not those of the
// match (keeper_at finds no keeper then).
int g_live_touch = -1;
bool g_live_touch_keeper = false;
unsigned g_kicked_at[22], g_ended_at[22], g_played_at[22], g_buffer_frame;
constexpr int kKickKind = 3, kShotKind = 5;  // a motion's kind (+0x16 & 0x3F): a kick, a shot
constexpr unsigned kEndedKicked = 8;  // an action ended this soon after his kick: played by it
int g_touch_before = -1;
float g_ball_before[2];

void action_buffer(gekko::u8* base) {
  const gekko::u32 ball = ppc::load_be<gekko::u32>(base + kMatchBall), touches = ppc::load_be<gekko::u32>(base + kTouches);
  const gekko::u32 players = ppc::load_be<gekko::u32>(base + kPitchPlayers);
  auto player_at = [&](int slot) { return players ? ppc::load_be<gekko::u32>(base + players + 4u * static_cast<gekko::u32>(slot)) : 0u; };
  auto ball_distance2 = [&](int slot) {
    const gekko::u32 player = player_at(slot);
    if (!player || !ball) return 1e9f;
    const float dx = load_float(base + player + 0x1320) - load_float(base + ball + 0x38);
    const float dz = load_float(base + player + 0x1328) - load_float(base + ball + 0x40);
    return dx * dx + dz * dz;
  };
  auto action_of = [&](int slot) -> int {
    const gekko::u32 player = player_at(slot);
    const gekko::u32 block = player ? ppc::load_be<gekko::u32>(base + player + kActionBlock) : 0u;
    const gekko::u8 action = block ? base[block + kActionChosen] : 0;
    return action >= 1 && action <= 3 ? action : 0;
  };
  auto near_ball = [&](int slot) { return ball_distance2(slot) < kBufferNear * kBufferNear; };
  auto away_from_ball = [&](int slot) { return ball_distance2(slot) >= kBufferAway * kBufferAway; };
  const bool in_play = ppc::load_be<gekko::u32>(base + kPlayState) == kInPlayState;
  const int touch = touches ? static_cast<gekko::s8>(base[touches + 0x204]) : -2;
  ++g_buffer_frame;
  if (in_play && touch >= 0 && touch < 22) {
    g_live_touch = touch;
    g_live_touch_keeper = keeper_at(base, touch);
  }
  // Who played the ball last counts until another touches it: one who gets
  // it back (a wall pass, a ball won again) has not "just played" it, his
  // presses go to the game (kept back up to kBufferFrames before: a press
  // then did nothing for seconds).
  if (!in_play) {
    std::fill(std::begin(g_played_at), std::end(g_played_at), 0u);
    std::fill(std::begin(g_kicked_at), std::end(g_kicked_at), 0u);
    g_touch_before = -1;
  } else if (touch >= 0 && touch < 22 && touch != g_touch_before) {
    if (g_touch_before >= 0) g_played_at[g_touch_before] = g_kicked_at[g_touch_before] = g_ended_at[g_touch_before] = 0;
    g_touch_before = touch;
  }
  // His motion's kind: kKickKind, kShotKind his kick.
  auto kind_of = [&](int slot) -> int {
    const gekko::u32 player = player_at(slot);
    const gekko::u32 rec = player ? ppc::load_be<gekko::u32>(base + player + 0x10D8) : 0u;
    const gekko::u32 motion = rec ? ppc::load_be<gekko::u32>(base + rec) : 0u;
    return motion ? base[motion + 0x16] & 0x3F : -1;
  };
  // Whose chosen action has ended in his kick (begun), and who has just
  // played the ball (it flies from his touch). An action the game let go
  // without a kick (its time up: a long pass chosen as he dribbled on) is
  // no kick begun: a press after it was kept back until the ball was gone
  // (marked: a short pass, eighty frames).
  auto kicking = [](int kind) { return kind == kKickKind || kind == kShotKind; };
  for (int slot = 0; slot < 22; ++slot) {
    const int action = in_play && ball ? action_of(slot) : 0;
    const int kind = in_play && ball ? kind_of(slot) : -1;
    if (g_actions_before[slot] && !action &&
        (kicking(kind) || kicking(g_kinds_before[slot]) || (g_kicked_at[slot] && g_buffer_frame - g_kicked_at[slot] <= kEndedKicked)))
      g_ended_at[slot] = g_buffer_frame;
    g_actions_before[slot] = static_cast<gekko::u8>(action);
    g_kinds_before[slot] = static_cast<gekko::u8>(kind);
  }
  if (ball) {
    const float bx = load_float(base + ball + 0x38), bz = load_float(base + ball + 0x40);
    const float dx = bx - g_ball_before[0], dz = bz - g_ball_before[1];
    if (in_play && touch >= 0 && touch < 22 && dx * dx + dz * dz > kKickSpeed * kKickSpeed && dx * dx + dz * dz < 25.0f) {
      g_kicked_at[touch] = g_buffer_frame;
      // The ball going off by his chosen action (a pass or shot), not a
      // dribble's touch (a dashing dribble's ball is as fast).
      if (g_ended_at[touch] && g_played_at[touch] < g_ended_at[touch] && g_buffer_frame - g_ended_at[touch] <= kBufferPlayed)
        g_played_at[touch] = g_buffer_frame;
    }
    g_ball_before[0] = bx, g_ball_before[1] = bz;
  }
  // One who played the ball and has it at his feet again, nobody else having
  // touched it (he ran after his own ball, or it went nowhere): he dribbles,
  // his presses go to the game (kept back before, up to kBufferFrames: a
  // dribble's fast touches counted as just played).
  if (in_play && touch >= 0 && touch < 22 && g_played_at[touch] && !action_of(touch) &&
      g_buffer_frame - g_played_at[touch] > kBufferKicked && !away_from_ball(touch))
    g_played_at[touch] = 0;
  auto just_kicked = [&](int slot) { return g_kicked_at[slot] && g_buffer_frame - g_kicked_at[slot] <= kBufferKicked; };
  // His last action played the ball away (not long ago).
  auto played = [&](int slot) {
    return g_played_at[slot] && g_played_at[slot] >= g_ended_at[slot] && g_buffer_frame - g_played_at[slot] <= kBufferFrames;
  };
  // His kick begun (the action ended), the ball not gone yet.
  auto kick_begun = [&](int slot) {
    return g_ended_at[slot] && g_buffer_frame - g_ended_at[slot] < kBufferStill && g_kicked_at[slot] < g_ended_at[slot];
  };
  for (int person = 0; person < 2; ++person) {
    ActionBuffer& b = g_buffers[person];
    const gekko::u32 p = ppc::load_be<gekko::u32>(base + kPersons + 4u * static_cast<gekko::u32>(person));
    // A person's pad: +4 1 a person's, 2 the COM's (fn_8015E154), 0 none.
    const int now = p && ppc::load_be<gekko::u32>(base + p + 4) == 1 ? static_cast<gekko::s8>(base[p + 0xA]) : -1;
    if (!g_action_buffer.load(std::memory_order_relaxed) || !in_play || !ball || !players || now < 0 || now >= 22) {
      b = {};
      continue;
    }
    const gekko::u32 pad = kPads + kPadSize * static_cast<gekko::u32>(person);
    gekko::u16 held = ppc::load_be<gekko::u16>(base + pad + 4), pressed = ppc::load_be<gekko::u16>(base + pad + 8);
    auto set_held_frames = [&](int i, unsigned frames) {
      ppc::store_be<gekko::u16>(base + kHeldFrames[i] + 2u * static_cast<gekko::u32>(person), static_cast<gekko::u16>(frames));
    };
    auto index_of = [](gekko::u16 button) { return button == kActionButtons[0] ? 0 : button == kActionButtons[1] ? 1 : 2; };
    // A press passed to the game last frame for the player at the ball, not taken?
    if (!b.button && b.checking) {
      const gekko::u16 button = b.checking;
      const int slot = b.checking_for;
      b.checking = 0;
      if (slot == now && touch == now && !action_of(now) && near_ball(now)) {
        b = {button, now, 0, 1, 1, 0, now, true, true};
        held |= button;
        pressed |= button;
        set_held_frames(index_of(button), 1);
        ppc::store_be<gekko::u16>(base + pad + 4, held);
        ppc::store_be<gekko::u16>(base + pad + 8, pressed);
        continue;
      }
    }
    if (b.button) {
      const int i = index_of(b.button);
      ++b.age;
      if (b.from >= 0 && away_from_ball(b.from)) b.away = true;
      if (b.taken) {  // taken: held for as long as it was
        if (now == b.to && b.taken++ < b.held) {
          held |= b.button;
          set_held_frames(i, b.taken);
        } else {
          b = {};
        }
      } else if (b.giving) {  // given and not yet taken: pressed again
        if (now != b.to || (touch >= 0 && touch / 11 != b.to / 11)) {
          b = {};
        } else if (action_of(now)) {
          b.taken = 2;
          if (b.taken <= b.held) {
            held |= b.button;
            set_held_frames(i, b.taken);
          }
        } else if (++b.giving > kBufferGiving) {
          b = {};
        } else {
          held |= b.button;
          pressed |= b.button;
          set_held_frames(i, 1);
        }
      } else if (b.age > kBufferFrames || (touch >= 0 && touch / 11 != b.from / 11)) {
        b = {};
      } else if ((now != b.from && now / 11 == b.from / 11 && (touch == now || (near_ball(now) && (b.away || just_kicked(b.from))))) ||
                 (now == b.from && b.away && !action_of(now) && !away_from_ball(now)) ||  // or his own again (a dribble)
                 // or he has the ball at his feet, no action of his under way
                 // and none that played it: he dribbles (a dashing dribble's
                 // touch is as fast as a kick: kept up to kBufferFrames before,
                 // every press then lost)
                 (now == b.from && touch == now && !action_of(now) && !kick_begun(now) && !played(now) && !away_from_ball(now)) ||
                 (now == b.from && touch == now && !b.away && !action_of(now) && g_ended_at[now] && g_ended_at[now] + kBufferStill >= b.since &&
                  g_kicked_at[now] < g_ended_at[now] && g_buffer_frame - g_ended_at[now] >= kBufferStill)) {  // or his action ended without the ball going
        b.giving = 1;
        b.to = now;
        held |= b.button;
        pressed |= b.button;
        set_held_frames(i, 1);
      } else {  // not yet: kept back
        if (!b.released && (held & b.button)) b.held = std::min(b.held + 1, kBufferHeldMax);
        else b.released = true;
        held &= static_cast<gekko::u16>(~b.button);
        pressed &= static_cast<gekko::u16>(~b.button);
        set_held_frames(i, 0);
      }
      ppc::store_be<gekko::u16>(base + pad + 4, held);
      ppc::store_be<gekko::u16>(base + pad + 8, pressed);
      continue;
    }
    const gekko::u16 action = pressed & (kActionButtons[0] | kActionButtons[1] | kActionButtons[2]);
    if (!action) continue;
    const gekko::u16 button = (action & kActionButtons[2]) ? kActionButtons[2] : (action & kActionButtons[1]) ? kActionButtons[1] : kActionButtons[0];
    // A new press for the player whose kick has begun, who has just played
    // the ball or has played it away, or while one of his side has?
    int from = -1;
    bool away = false;
    if (touch == now && (kick_begun(now) || (played(now) && (just_kicked(now) || away_from_ball(now))))) {
      from = now;
      away = away_from_ball(now);
    } else if (touch >= 0 && touch != now && touch / 11 == now / 11 && played(touch) && (just_kicked(touch) || away_from_ball(touch)) && !action_of(touch)) {
      from = touch;
      away = true;
    }
    if (from < 0) {
      // The player at the ball: taken? (Not while his action is chosen and
      // his kick not begun: the game's own way, a second press then is
      // nothing, not a pass by the next one.)
      if (touch == now && !action_of(now) && !keeper_at(base, now)) b.checking = button, b.checking_for = now;
      continue;
    }
    b = {button, from, 0, 1, 0, 0, -1, false, away};
    b.since = g_buffer_frame;
    ppc::store_be<gekko::u16>(base + pad + 4, static_cast<gekko::u16>(held & ~button));
    ppc::store_be<gekko::u16>(base + pad + 8, static_cast<gekko::u16>(pressed & ~button));
    set_held_frames(index_of(button), 0);
  }
}


// A player's run (the game's AI): each frame the side's AI (fn_800C82DC and
// what it calls) gives its players orders, fn_800B61AC (r3 the player, r4 a
// point x, -, z, r5 the order's kind, r6 and r7 its own): the point goes to
// +0x12A4 (x, y, z) and +0x1295 is set; fn_800B6598 takes it as his target
// (+0x1298); his motion runs there, at the game's running pace (about 0.12
// a frame, the AI's fastest; the dash with the ball is no faster). While
// g_run[slot].on each order for him is turned to that point (its kind the
// AI's), and his target put there after the side's AI and each time he takes
// a new one. And he sprints: a player moves with his animation (fn_800B1AFC),
// whose rate (+0x10C) the game sets at each animation's start (fn_800B2094);
// while he runs ours it is kSprintRate times the game's, his legs and his
// pace as much faster (1.25: about 0.15 a frame; 1.45 looked hurried,
// marked), and once his run ends the game's again (unless an animation of
// its own has set another meanwhile).
constexpr float kSprintRate = 1.25f;
struct Run {
  bool on = false;
  float x = 0, z = 0;
  bool sprinting = false;  // his rate is ours
  float game_rate = 1;     // ... the game's own
  bool arrow = false;      // the arrow over his head: a run asked for (Y held, a one-two)
  bool offside_stop = false;  // a run before the pass: it ends a little past the offside line
};
void sprint(gekko::u8* base, gekko::u32 player, Run& r) {
  const float rate = load_float(base + player + 0x10C);
  if (!r.sprinting || rate != r.game_rate * kSprintRate) r.game_rate = rate;  // a new animation's
  store_float(base + player + 0x10C, r.game_rate * kSprintRate);
  r.sprinting = true;
}
void end_sprint(gekko::u8* base, gekko::u32 player, Run& r) {
  if (load_float(base + player + 0x10C) == r.game_rate * kSprintRate) store_float(base + player + 0x10C, r.game_rate);
  r.sprinting = false;
}
Run g_run[22];
void put_run(gekko::u8* base, gekko::u32 player, const Run& r) {
  store_float(base + player + 0x1298, r.x);
  store_float(base + player + 0x12A0, r.z);
  store_float(base + player + 0x12A4, r.x);
  store_float(base + player + 0x12AC, r.z);
}
gekko::u32 player_of(const gekko::u8* base, int slot) {
  const gekko::u32 players = ppc::load_be<gekko::u32>(base + kPitchPlayers);
  return players && slot >= 0 && slot < 22 ? ppc::load_be<gekko::u32>(base + players + 4u * static_cast<gekko::u32>(slot)) : 0u;
}
int slot_of(const gekko::u8* base, gekko::u32 player) {
  for (int s = 0; player && s < 22; ++s)
    if (player_of(base, s) == player) return s;
  return -1;
}
void stop_runs() {
  for (Run& r : g_run) r.on = false;
}

// The way to the other side's goal for `side` (along the pitch's long way,
// from keeper to keeper): false if the keepers are not found.
bool attack_way(gekko::u8* base, int side, float& fx, float& fz) {
  int own = -1, their = -1;
  for (int slot = 0; slot < 22; ++slot)
    if (keeper_at(base, slot)) (slot / 11 == side ? own : their) = slot;
  const gekko::u32 a = player_of(base, own), b = player_of(base, their);
  if (!a || !b) return false;
  const float kx = load_float(base + a + 0x1320), kz = load_float(base + a + 0x1328);
  const float ox = load_float(base + b + 0x1320), oz = load_float(base + b + 0x1328);
  fx = fz = 0;
  if (std::fabs(ox - kx) > std::fabs(oz - kz)) fx = ox > kx ? 1.0f : -1.0f;
  else fz = oz > kz ? 1.0f : -1.0f;
  return true;
}

// Not out of play: a point within the pitch (105 by 68, its middle at 0, 0;
// kThroughInside from the lines; fx/fz the long way).
constexpr float kThroughInside = 4.0f;
void inside_pitch(float fx, float& x, float& z) {
  const float long_half = 52.5f - kThroughInside, wide_half = 34.0f - kThroughInside;
  x = std::clamp(x, fx != 0 ? -long_half : -wide_half, fx != 0 ? long_half : wide_half);
  z = std::clamp(z, fx != 0 ? -wide_half : -long_half, fx != 0 ? wide_half : long_half);
}

// A run forward for slot: kRunAhead towards the other side's goal, not
// nearer its line than kRunLineGap.
constexpr float kRunAhead = 22.0f, kRunLineGap = 10.0f;
bool start_run_forward(gekko::u8* base, int slot) {
  const gekko::u32 player = player_of(base, slot);
  float fx, fz;
  if (!player || !attack_way(base, slot / 11, fx, fz)) return false;
  float x = load_float(base + player + 0x1320) + fx * kRunAhead, z = load_float(base + player + 0x1328) + fz * kRunAhead;
  inside_pitch(fx, x, z);
  const float line = 52.5f - kRunLineGap;
  if (fx != 0) x = std::clamp(x, -line, line);
  else z = std::clamp(z, -line, line);
  g_run[slot] = {true, x, z};
  return true;
}

// Through pass (Extra buttons: Y / Triangle with the ball). VS4 has none: a
// pass goes to the teammate's feet. A press of Y while the player controlled
// has the ball (not a goalkeeper's in his hands) chooses the teammate it is
// for (the nearest the way the player faces, within kRunCone); held
// (kThroughHold frames on) that one runs forward (g_run) until it is let go
// (at most kThroughHoldMax). Let go, the press is given to the game as a
// Short pass press (pressed again each frame until it takes it, at most
// kBufferGiving frames). When that pass is played the ball is sent into the
// run of the one it goes to instead: the game's kick (fn_80014F14 from the
// kicker's motion at 80068EFC: r3 the ball, r5 its rise and r6 its way, a
// halfword of a turn, 0 along +z, 0x4000 along +x, f1 its pace a frame;
// the same 14 frames before from 800C3DA4 for the players' foresight of the
// ball, fn_80014EC8 with r7 the kicker) is turned to a point ahead of him:
// the teammate nearest the pass's way (within kThroughCone; the runner
// within kRunCone), led along his run if he runs on (to where he and the
// ball arrive together, the ball faster than he runs), else towards the
// other side's goal (kThroughLeadStanding); the pace by the way (through_aim).
// High through pass (Switch player held as Y is pressed: L1 + Y): the same,
// given as a Long pass press; the game's lofted kick (rise 25 degrees) is
// turned so, its pace and the meeting point by its flight (through_aim).
//
// One-two (Extra buttons: Switch player held and Short pass, with the ball):
// the pass is the game's; once the ball is off, its passer runs forward
// (g_run), and the next pass of the one who gets it (short or long, within
// kOneTwoFrames), if it goes his way (within kRunCone), goes into his run
// as a through pass; any other is the game's. Dropped when the other
// side touches the ball, play stops, or the passer gets it.
std::atomic<unsigned> g_through_presses[2];
std::atomic<bool> g_through_high[2];
struct Meeting {  // see through_aim
  int slot = -1;
  float x = 0, z = 0;
  bool chase = false;
  unsigned frames = 0;
};
struct Chase {  // a through pass's runner after the kick, to the meeting point
  int slot = -1, kicker = -1;
  unsigned frames = 0, limit = 0;
  gekko::u32 ball = 0;  // the kick's ball (fn_80014F14 r3): +0x18 its path's point now (x, y, z)
};
constexpr float kChaseHandOver = 4.0f;  // the ball this near him: his to take (the game's)
Chase g_chase[2];
constexpr unsigned kChaseExtra = 40;  // frames after the ball's
struct ThroughPass {
  int slot = -1;      // the kicker, his pass a through pass
  unsigned age = 0;
  unsigned giving = 0;  // frames the Short pass press was given (0: not)
  bool taken = false;   // the game took it (his action a short pass)
  bool foreseen = false, aimed = false;  // the foresight's aim (the kick takes it)
  gekko::u32 way = 0;
  double pace = 0;
  Meeting meeting;      // ... and its point
  bool holding = false;  // Y still held, the pass not given yet
  unsigned hold = 0;     // frames held
  int runner = -1;       // the teammate it is for (-1: the pass's way chooses)
  bool ran = false;      // held: he ran, the pass is his whatever its way
  bool high = false;     // Switch player held with the press: a high one (the game's long pass)
};
ThroughPass g_through[2];
constexpr unsigned kYWait = 90;  // frames a Y press waits for the ball coming to him
constexpr float kYLooseNear = 25.0f;  // a free ball he runs to: at most this far from him
constexpr float kYLooseFree = 8.0f;   // ... and at least this far from its last touch (Y on
                                      // defence brings the keeper out: not with the other's ball)
unsigned g_y_wait[2];  // by person
int g_y_from[2] = {-1, -1};  // ... the ball's last touch as it was pressed
struct OneTwo {
  int passer = -1;     // none
  int receiver = -1;   // the one who got the ball (-1: not yet)
  unsigned age = 0;
  bool chosen = false; // the game took his Short pass (his action chosen)
  bool off = false;    // the ball has left the passer
  bool taken = false;  // the receiver's pass is under way (his action chosen)
  bool foreseen = false, aimed = false;
  gekko::u32 way = 0;
  double pace = 0;
};
OneTwo g_one_two[2];
float g_place_before[22][2], g_pace[22][2];  // each player's place and pace (a frame, smoothed)
constexpr float kThroughCone = 0.80f;  // cos of 37 degrees
constexpr float kRunCone = 0.50f;      // cos of 60 degrees
constexpr float kThroughLeadMin = 4.0f, kThroughLeadRunMax = 18.0f, kThroughLeadStanding = 3.5f, kThroughLeadByWay = 0.6f;
constexpr float kRunnerSprintPace = 0.15f;  // a frame, sprinting (kSprintRate)
constexpr double kBallFlatFrames = 10.0, kBallRollOut = 0.013, kThroughPaceOverRun = 0.04, kMeetBallPace = 0.13;
constexpr double kMeetRunnerPace = 0.09;  // a runner's ball at the meeting point (through_aim)
constexpr double kThroughPaceBase = 0.08, kThroughPacePerUnit = 0.007, kThroughPaceMin = 0.13;  // a frame; by the way (units)
constexpr double kThroughPaceMax = 0.38;  // (0.5 was too hard: for a near one)
constexpr double kThroughPaceLongMax = 0.62, kThroughLongFrom = 20.0, kThroughLongTo = 45.0;  // see through_aim
constexpr double kNeverFrames = 999.0;
constexpr double kChaseFramesMax = 240.0;  // a meeting's frames at most (the chase's limit)
constexpr unsigned kThroughHold = 15, kThroughHoldMax = 180, kOneTwoFrames = 300;

int action_chosen(gekko::u8* base, int slot) {
  const gekko::u32 player = player_of(base, slot);
  const gekko::u32 block = player ? ppc::load_be<gekko::u32>(base + player + kActionBlock) : 0u;
  const gekko::u8 action = block ? base[block + kActionChosen] : 0;
  return action >= 1 && action <= 3 ? action : 0;
}

// The teammate of kicker nearest the way he faces (+0x12B8, a halfword of a
// turn as a kick's way: measured, it follows his run within a few degrees;
// +0x14 is not his way), within kRunCone: -1 if none.
constexpr gekko::u32 kFacing = 0x12B8;
// A player's place as he moves (+0x1C, +0x24: measured, smooth, a sprint
// about 0.17 a frame); +0x1320, +0x1328 is his stride's next point (it
// stands, then jumps up to 2 ahead): his pace from it was anything from 0
// to 0.36, a runner often taken for standing (the ball into his back).
constexpr gekko::u32 kPlaceX = 0x1C, kPlaceZ = 0x24;
int facing_teammate(gekko::u8* base, int kicker) {
  const gekko::u32 player = player_of(base, kicker);
  if (!player) return -1;
  constexpr double kTurn = 6.283185307179586 / 65536.0;
  const gekko::u16 face = ppc::load_be<gekko::u16>(base + player + kFacing);
  const float ux = static_cast<float>(std::sin(face * kTurn)), uz = static_cast<float>(std::cos(face * kTurn));
  const float px = load_float(base + player + kPlaceX), pz = load_float(base + player + kPlaceZ);
  int best = -1;
  float best_score = -1e9f;
  for (int slot = kicker / 11 * 11; slot < kicker / 11 * 11 + 11; ++slot) {
    const gekko::u32 q = player_of(base, slot);
    if (slot == kicker || !q || keeper_at(base, slot)) continue;
    const float dx = load_float(base + q + kPlaceX) - px, dz = load_float(base + q + kPlaceZ) - pz, d = std::sqrt(dx * dx + dz * dz);
    if (d < 5.0f || d > 45.0f) continue;
    const float c = (dx * ux + dz * uz) / d;
    if (c < kRunCone) continue;
    const float score = c * 60.0f - 0.5f * d;  // the way first (the one aimed at), then nearer
    if (score > best_score) best_score = score, best = slot;
  }
  return best;
}

// The way and pace for a through pass by kicker (way: a halfword of a
// turn), from the game's own; false: no teammate that way, the game's pass.
// prefer: the teammate it is for, if he is within kRunCone of the way (any
// way if force: a run of his own asked for). only: for him or none (the
// game's pass then).
constexpr unsigned kForesightFrames = 14;  // the players' foresight of a kick (800C3DA4) before it
// The last aim's teammate and the point he meets the ball (chase: he runs
// on to it, sprinting, after the kick: the game's AI let him trot, about
// 0.08 a frame, and the ball ran on ahead of him), and the ball's frames.
Meeting g_meeting;
// A high one (high: the game's long pass kick, its rise 25 degrees,
// kHighRise; the game's were 23 to 43, pace 0.18 to 0.33 a frame). It sails
// down kHighLandShort before the point he meets it, into his run.
// Measured: the ball falls 0.0026 a frame each frame, and in the air it
// keeps about 0.85 to 0.9 of the way a thrown ball would go (8 to 24 units
// in 50 to 117 frames); so the pace for a way q is sqrt(q / kHighReach)
// (within the game's: much faster it flew far too high), its frames in the
// air pace * 2 sin(rise) / 0.0026.
constexpr gekko::u32 kHighRise = 0x1200;  // a halfword of a turn: 25 degrees
constexpr double kBallFall = 0.0026, kHighRiseSin = 0.427, kHighRiseCos = 0.904, kHighAirKept = 0.9;
constexpr double kHighReach = 2.0 * kHighRiseSin * kHighRiseCos * kHighAirKept / kBallFall;  // units a pace squared
constexpr double kHighPaceMin = 0.15, kHighPaceMax = 0.36;
constexpr float kHighLeadRunMax = 30.0f, kHighLeadStanding = 6.0f;
constexpr double kHighLandShort = 3.0;
bool through_aim(gekko::u8* base, int kicker, gekko::u32& way, double& pace, int prefer = -1, bool force = false, bool only = false,
                 unsigned ahead = 0, bool high = false) {
  const gekko::u32 kp = player_of(base, kicker);
  if (!kp) return false;
  auto place = [&](int slot, float& x, float& z) {
    const gekko::u32 player = player_of(base, slot);
    if (!player) return false;
    x = load_float(base + player + kPlaceX), z = load_float(base + player + kPlaceZ);
    return true;
  };
  const float px = load_float(base + kp + kPlaceX), pz = load_float(base + kp + kPlaceZ);
  constexpr double kTurn = 6.283185307179586 / 65536.0;
  const float ux = static_cast<float>(std::sin((way & 0xFFFF) * kTurn)), uz = static_cast<float>(std::cos((way & 0xFFFF) * kTurn));
  const int side = kicker / 11;
  int best = -1;
  float best_cos = kThroughCone, best_d = 0, rx = 0, rz = 0;
  for (int slot = 0; slot < 22; ++slot) {
    float x, z;
    if (slot == kicker || slot / 11 != side || keeper_at(base, slot) || !place(slot, x, z)) continue;
    const float dx = x - px, dz = z - pz, d = std::sqrt(dx * dx + dz * dz);
    if (d < 4.0f || d > 45.0f) continue;
    const float c = (dx * ux + dz * uz) / d;
    if (slot == prefer && (force || c > kRunCone)) {
      best = slot, best_d = d, rx = x, rz = z;
      break;
    }
    if (c > best_cos) best_cos = c, best = slot, best_d = d, rx = x, rz = z;
  }
  float fx, fz;
  if (best < 0 || (only && best != prefer) || !attack_way(base, side, fx, fz)) return false;
  const float vx = g_pace[best][0], vz = g_pace[best][1], v = std::sqrt(vx * vx + vz * vz);
  // The ball's frames to a point q away at pace p a frame (measured, passes
  // of 0.2 to 0.4: about its pace for 10 frames, then 1.3% less a frame;
  // so it rolls about 87 times its pace at most).
  // A point it does not reach (or only as it dies): kNeverFrames (this was
  // 30, and a long one, 30 units and more at 0.38, was taken for quick: the
  // ball died short, the runner past it, the ball into his back).
  const auto frames_to = [](double q, double p) {
    const double flat = kBallFlatFrames * p;
    if (q <= flat) return q / p;
    const double left = 1.0 - kBallRollOut * (q - flat) / p;
    return left > 0.1 ? kBallFlatFrames + std::log(left) / std::log(1.0 - kBallRollOut) : kNeverFrames;
  };
  // The pace at most: kThroughPaceMax up to kThroughLongFrom units (a near
  // one harder was too hard), then more for the longer way (to
  // kThroughPaceLongMax at kThroughLongTo), so that it still gets there.
  const auto pace_max = [](double q) {
    const double t = std::clamp((q - kThroughLongFrom) / (kThroughLongTo - kThroughLongFrom), 0.0, 1.0);
    return kThroughPaceMax + t * (kThroughPaceLongMax - kThroughPaceMax);
  };
  // The pace: the game's raised for the longer way, but no more than the
  // way asks for (a near teammate's ball at the game's pace, 0.3 to 0.4,
  // ran far past the point, often out of play), and faster than he runs
  // its way (a slower ball he overtook: it came into his back).
  const double game_pace = pace;
  const auto pace_for = [&](double q, double along) {
    const double by_way = std::clamp(kThroughPaceBase + kThroughPacePerUnit * q, kThroughPaceMin, pace_max(q));
    const double p = std::max(std::min(game_pace * std::sqrt(q / best_d) * 0.95, by_way), along + kThroughPaceOverRun);
    return std::clamp(p, kThroughPaceMin, pace_max(q));
  };
  // For one who runs on: still `arrive` a frame as it meets him (a little
  // slower than his sprint: into his stride; faster, 0.18, it ran on away
  // from him, too hard and too deep; at kMeetBallPace, 0.13, a long one
  // still rolled about 10 units past the point, to the keeper: marked, so
  // kMeetRunnerPace for a runner).
  const auto meeting_pace = [&](double q, double along, double arrive = kMeetBallPace) {
    const double p = (q + arrive / kBallRollOut) / (kBallFlatFrames + 1.0 / kBallRollOut);
    return std::clamp(std::max(p, along + kThroughPaceOverRun), kThroughPaceMin, pace_max(q));
  };
  const auto high_pace = [](double q) { return std::clamp(std::sqrt(q / kHighReach), kHighPaceMin, kHighPaceMax); };
  const auto air_frames = [](double p) { return 2.0 * p * kHighRiseSin / kBallFall; };
  float tx, tz, q = 0;
  const auto aim_at = [&](float x, float z) {
    tx = x, tz = z;
    inside_pitch(fx, tx, tz);
    q = std::sqrt((tx - px) * (tx - px) + (tz - pz) * (tz - pz));
  };
  if (v > 0.04f && vx * fx + vz * fz > -0.2f * v) {  // he runs on (not back): where he meets the ball
    float lx = vx / v, lz = vz / v;
    if (g_run[best].on) {  // sent running: to his point
      const float gx = g_run[best].x - rx, gz = g_run[best].z - rz, g = std::sqrt(gx * gx + gz * gz);
      if (g > 1.0f) lx = gx / g, lz = gz / g;
    }
    const float run = std::max(v, kRunnerSprintPace);  // he sprints on to the point (the chase)
    // The lead at most kThroughLeadByWay of the way to him (a near one's
    // ball went as deep as a far one's, 18 units, into the corner: marked).
    // One sent on a run (a one-two, Y held) may be led on to its end, near
    // or not: he sprints there anyway (v1.4 round 29, marked: a one-two's
    // runner 5.4 away was led 4 units, the ball 7.5 at 0.17, he long past
    // it as it died).
    const float lead_cap = high ? kHighLeadRunMax : kThroughLeadRunMax;
    float lead_max = std::clamp(kThroughLeadByWay * best_d, kThroughLeadMin, lead_cap);
    if (g_run[best].on)
      lead_max = std::max(lead_max, std::min(std::hypot(g_run[best].x - rx, g_run[best].z - rz), lead_cap));
    // He runs on while the kick comes (ahead frames) and the ball rolls:
    // the point where both arrive, found again a few times.
    float lead = kThroughLeadMin;
    for (int k = 0; k < 6; ++k) {
      aim_at(rx + lx * lead, rz + lz * lead);
      if (q < 4.0f) break;
      if (high) {
        pace = high_pace(q - kHighLandShort);
        lead = std::clamp(static_cast<float>(run * (ahead + air_frames(pace))), kThroughLeadMin, lead_max);
        continue;
      }
      const double along = run * ((tx - px) * lx + (tz - pz) * lz) / q;
      pace = meeting_pace(q, along, kMeetRunnerPace);
      lead = std::clamp(static_cast<float>(run * (ahead + frames_to(q, pace))), kThroughLeadMin, lead_max);
    }
    // (Not raised to catch up with him when the lead is held at lead_max
    // (v1.4 round 27): a near runner's ball was then far too hard, out of
    // play. The pace stays the way's: by the distance to him and his lead,
    // still kMeetRunnerPace as it reaches the point; he waits there for it.)
    g_meeting = {best, tx, tz, true, static_cast<unsigned>(high ? air_frames(pace) : std::min(frames_to(q, pace), kChaseFramesMax))};
  } else {  // he stands: into his stride, towards their goal, a little the pass's way
    float lx = fx * 0.8f + ux * 0.2f, lz = fz * 0.8f + uz * 0.2f;
    const float l = std::sqrt(lx * lx + lz * lz);
    lx /= l, lz /= l;
    const float ahead_of_him = high ? kHighLeadStanding : kThroughLeadStanding;
    aim_at(rx + lx * ahead_of_him, rz + lz * ahead_of_him);
    // (At least the pace that still reaches him at kMeetBallPace: by the
    // way alone a short one was too slow, 0.136 for 8 units, about 87
    // frames - it starved on its way, marked in play.)
    pace = high ? high_pace(q - kHighLandShort) : std::max(pace_for(q, 0.0), meeting_pace(q, 0.0));
    g_meeting = {best, tx, tz, false, 0};
  }
  if (q < 4.0f) return false;
  way = static_cast<gekko::u32>(std::lround(std::atan2(tx - px, tz - pz) / kTurn)) & 0xFFFFu;
  return true;
}

// A pass or shot chosen too early (v1.4): the game gives a chosen action
// (+0x2C of the action block 1-3) a count of frames (+0x2E, counted up to
// +0x30; fn_800AEF6C, 800AF7C4); at its end the action is cleared unless
// the kick has begun (+0x2D). For one who has not got the ball yet (a pass
// still coming to him, his dribble's ball a step ahead) it ran out: the
// press was lost (marked in play: 10 to 28 frames, the ball arrived a
// moment later, and he only took it in). (Keeping the count back instead
// kept the kick back too: it begins at the count's end.) Now, for a
// person's player, a press run out so is pressed again for him (the game
// chooses anew, its count from then), as long as the ball is his side's
// and near (kRetryNear), at most kRetryFrames after the first press: he
// plays it once he has it. Held as long as it was (a long pass, a shot).
constexpr unsigned kRetryFrames = 90;
constexpr float kRetryNear = 20.0f;
struct PassRetry {
  int slot = -1;          // the player whose action it is
  gekko::u8 action = 0;   // 1-3, as chosen
  gekko::s16 count = 0, limit = 0;
  bool begun = false;     // his kick begun (+0x2D)
  unsigned since = 0;     // frames since the first press of it
  unsigned held = 0;      // frames its button was held
  unsigned holding = 0;   // pressed again: frames to hold it on
  bool again = false;     // pressed again, not chosen yet
};
PassRetry g_pass_retry[2];  // by person
void pass_retry(gekko::u8* base) {
  const gekko::u32 touches = ppc::load_be<gekko::u32>(base + kTouches), ball = ppc::load_be<gekko::u32>(base + kMatchBall);
  const int touch = touches ? static_cast<gekko::s8>(base[touches + 0x204]) : -2;
  const bool in_play = ppc::load_be<gekko::u32>(base + kPlayState) == kInPlayState;
  for (int person = 0; person < 2; ++person) {
    PassRetry& r = g_pass_retry[person];
    const gekko::u32 p = ppc::load_be<gekko::u32>(base + kPersons + 4u * static_cast<gekko::u32>(person));
    const int now = p && ppc::load_be<gekko::u32>(base + p + 4) == 1 ? static_cast<gekko::s8>(base[p + 0xA]) : -1;
    const gekko::u32 player = now >= 0 && now < 22 ? player_of(base, now) : 0u;
    const gekko::u32 block = player ? ppc::load_be<gekko::u32>(base + player + kActionBlock) : 0u;
    // A goalkeeper's too while a teammate's ball comes to him (v1.4 round
    // 30, marked: a back pass rolling to him, Short pass pressed early, run
    // out 15 frames before it came; he took it in at his feet). Not once he
    // has it: his buttons with the ball in his hands are his own.
    if (!in_play || !ball || !block || !g_action_buffer.load(std::memory_order_relaxed) || (keeper_at(base, now) && touch == now)) {
      r = {};
      continue;
    }
    const gekko::u8 action = base[block + kActionChosen];
    const gekko::u32 pad = kPads + kPadSize * static_cast<gekko::u32>(person);
    if (r.slot >= 0) ++r.since;
    if (action >= 1 && action <= 3) {
      const gekko::u16 button = kActionButtons[action - 1];
      const bool same = r.slot == now && r.action == action;
      if (!same) {  // a new one (the first press, or pressed again)
        if (!(r.again && r.slot == now)) r.since = 0, r.held = 0;
        r.slot = now, r.action = action, r.again = false;
      }
      if (r.holding) {  // pressed again: held on
        --r.holding;
        ppc::store_be<gekko::u16>(base + pad + 4, ppc::load_be<gekko::u16>(base + pad + 4) | button);
        ppc::store_be<gekko::u16>(base + kHeldFrames[action - 1] + 2u * static_cast<gekko::u32>(person), static_cast<gekko::u16>(r.held - r.holding));
      } else if (ppc::load_be<gekko::u16>(base + pad + 4) & button) {
        ++r.held;
      }
      gekko::s16 count = static_cast<gekko::s16>(ppc::load_be<gekko::u16>(base + block + 0x2E));
      const gekko::s16 limit = static_cast<gekko::s16>(ppc::load_be<gekko::u16>(base + block + 0x30));
      // His dribble's touch starts the count again (from 5, 1.4 round 28:
      // a long pass held on, touches every 32 frames, its end 37-40: never
      // played, marked): on from where it was, not for a new press.
      const bool pressed = (ppc::load_be<gekko::u16>(base + pad + 8) & button) != 0;
      if (same && !pressed && !r.begun && count < r.count && r.count < limit && touch == now) {
        count = static_cast<gekko::s16>(r.count + 1);
        ppc::store_be<gekko::u16>(base + block + 0x2E, static_cast<gekko::u16>(count));
      }
      r.count = count;
      r.limit = limit;
      r.begun = base[block + 0x2D] != 0;
      continue;
    }
    // No action now: did his run out (the count at its end, no kick begun)?
    const bool ran_out = r.slot == now && r.action && !r.begun && r.count + 1 >= r.limit;
    const gekko::u8 was = r.action;
    r.action = 0;
    if (!ran_out) {
      if (!r.again && (r.slot != now || r.since > kRetryFrames)) r = {};
      continue;
    }
    const float dx = load_float(base + player + 0x1320) - load_float(base + ball + 0x38);
    const float dz = load_float(base + player + 0x1328) - load_float(base + ball + 0x40);
    const bool his_ball = touch >= 0 && touch / 11 == now / 11 && dx * dx + dz * dz < kRetryNear * kRetryNear;
    if (!his_ball || r.since > kRetryFrames) {
      r = {};
      continue;
    }
    const int i = was - 1;
    const gekko::u16 button = kActionButtons[i];
    ppc::store_be<gekko::u16>(base + pad + 4, ppc::load_be<gekko::u16>(base + pad + 4) | button);
    ppc::store_be<gekko::u16>(base + pad + 8, ppc::load_be<gekko::u16>(base + pad + 8) | button);
    ppc::store_be<gekko::u16>(base + kHeldFrames[i] + 2u * static_cast<gekko::u32>(person), 1);
    r.holding = r.held > 1 ? std::min(r.held, kBufferHeldMax) - 1 : 0;
    r.again = true;  // (chosen anew: the next frame's)
  }
}

constexpr float kSetPieceReach = 3.0f;  // a set piece's taker: at most this far from the ball
void through_pass_press(gekko::u8* base) {
  const gekko::u32 players = ppc::load_be<gekko::u32>(base + kPitchPlayers), touches = ppc::load_be<gekko::u32>(base + kTouches);
  const bool in_play = ppc::load_be<gekko::u32>(base + kPlayState) == kInPlayState && players && touches;
  for (int slot = 0; slot < 22; ++slot) {
    const gekko::u32 player = in_play ? player_of(base, slot) : 0u;
    if (!player) {
      g_pace[slot][0] = g_pace[slot][1] = 0.0f;
      g_place_before[slot][0] = g_place_before[slot][1] = 1e9f;
      continue;
    }
    const float x = load_float(base + player + kPlaceX), z = load_float(base + player + kPlaceZ);
    if (g_place_before[slot][0] < 1e8f && std::fabs(x - g_place_before[slot][0]) < 2.0f && std::fabs(z - g_place_before[slot][1]) < 2.0f) {
      g_pace[slot][0] = g_pace[slot][0] * 0.75f + (x - g_place_before[slot][0]) * 0.25f;
      g_pace[slot][1] = g_pace[slot][1] * 0.75f + (z - g_place_before[slot][1]) * 0.25f;
    }
    g_place_before[slot][0] = x, g_place_before[slot][1] = z;
  }
  if (!in_play) stop_runs();
  const int touch = touches ? static_cast<gekko::s8>(base[touches + 0x204]) : -2;
  const gekko::u32 ball = ppc::load_be<gekko::u32>(base + kMatchBall);
  auto ball_distance = [&](int slot) {
    const gekko::u32 player = player_of(base, slot);
    if (!player || !ball) return 1e9f;
    const float dx = load_float(base + player + 0x1320) - load_float(base + ball + 0x38);
    const float dz = load_float(base + player + 0x1328) - load_float(base + ball + 0x40);
    return std::sqrt(dx * dx + dz * dz);
  };
  for (int person = 0; person < 2; ++person) {
    ThroughPass& t = g_through[person];
    OneTwo& o = g_one_two[person];
    const auto ball_near = [&](const Chase& c) {
      const gekko::u32 rp = player_of(base, c.slot);
      const gekko::u32 at = c.ball >= 0x80000000u && c.ball < 0x81800000u ? ppc::load_be<gekko::u32>(base + c.ball + 0x18) : 0;
      if (!rp || at < 0x80000000u || at >= 0x81800000u) return false;
      return std::hypot(load_float(base + rp + kPlaceX) - load_float(base + at), load_float(base + rp + kPlaceZ) - load_float(base + at + 8)) <
             kChaseHandOver;
    };
    if (Chase& c = g_chase[person]; c.slot >= 0 && (!in_play || ++c.frames > c.limit || (touch >= 0 && touch != c.kicker) || ball_near(c))) {
      g_run[c.slot].on = false;
      c = {};
    }
    bool pressed = std::exchange(g_own[person].through_presses, 0u) != 0;
    const gekko::u32 p = ppc::load_be<gekko::u32>(base + kPersons + 4u * static_cast<gekko::u32>(person));
    const int now = p && ppc::load_be<gekko::u32>(base + p + 4) == 1 ? static_cast<gekko::s8>(base[p + 0xA]) : -1;
    auto end_through = [&] {
      if (t.runner >= 0 && (o.passer != t.runner)) g_run[t.runner].on = false;
      t = {};
    };
    auto end_one_two = [&] {
      if (o.passer >= 0) g_run[o.passer].on = false;
      o = {};
    };
    // Y as the game's Short pass (with Switch player held: Long pass).
    const auto y_as_pass = [&] {
      const gekko::u32 pad = kPads + kPadSize * static_cast<gekko::u32>(person);
      const bool high = g_own[person].through_high;
      const gekko::u16 button = kActionButtons[high ? 1 : 0];
      ppc::store_be<gekko::u16>(base + pad + 4, ppc::load_be<gekko::u16>(base + pad + 4) | button);
      ppc::store_be<gekko::u16>(base + pad + 8, ppc::load_be<gekko::u16>(base + pad + 8) | button);
      ppc::store_be<gekko::u16>(base + kHeldFrames[high ? 1 : 0] + 2u * static_cast<gekko::u32>(person), 1);
    };
    // A set piece of his (a throw-in, goal kick, corner or free kick: his
    // player at the ball): no through pass either, Y is the game's pass
    // too. (Before, Y did nothing: at a goal kick it waited for Short pass.)
    if (const gekko::u32 state = ppc::load_be<gekko::u32>(base + kPlayState);
        pressed && state >= kThrowIn && state <= kFreeKick && now >= 0 && now < 22 &&
        g_extra_buttons.load(std::memory_order_relaxed) && ball_distance(now) < kSetPieceReach)
      y_as_pass();
    if (!in_play || now < 0 || now >= 22 || !g_extra_buttons.load(std::memory_order_relaxed)) {
      end_through();
      end_one_two();
      continue;
    }
    const gekko::u32 pad = kPads + kPadSize * static_cast<gekko::u32>(person);
    // A one-two begins: Switch player held, Short pass pressed, his ball.
    if (o.passer < 0 && g_own[person].switch_held &&
        (ppc::load_be<gekko::u16>(base + pad + 8) & kActionButtons[0]) && touch == now && !keeper_at(base, now)) {
      o = {now};
    }
    if (o.passer >= 0) {
      ++o.age;
      if ((touch >= 0 && touch / 11 != o.passer / 11) || o.age > kOneTwoFrames) {
        end_one_two();
      } else if (!o.off) {
        // The ball off his foot (his pass played): he runs.
        if (action_chosen(base, o.passer) == 1) o.chosen = true;
        if (o.chosen && touch == o.passer && ball_distance(o.passer) > 3.0f && !action_chosen(base, o.passer)) {
          o.off = true;
          if (start_run_forward(base, o.passer)) g_run[o.passer].arrow = g_run[o.passer].offside_stop = true;
        } else if (o.age > 90 || (touch >= 0 && touch != o.passer)) {
          end_one_two();  // no pass of his
        }
      } else if (touch == o.passer && o.receiver >= 0) {
        end_one_two();  // he has it again
      } else if (touch >= 0 && touch != o.passer && o.receiver < 0) {
        if (keeper_at(base, touch)) end_one_two();  // back to his keeper: no one-two
        else o.receiver = touch;
      } else if (o.receiver >= 0 && touch == o.receiver && !o.taken) {
        const int a = action_chosen(base, o.receiver);
        if (a == 1 || a == 2) o.taken = true;
      }
    }
    // His goalkeeper with the ball (in his hands or at his feet): no through
    // pass, Y is the game's Short pass (with Switch player held: Long pass),
    // his throw or kick. (Before, Y did nothing there.)
    // Y pressed while a teammate's ball is on its way to him (not his yet),
    // or while a free ball (away from whoever touched it last, the other
    // side's too: a clearance, a ball rolling out) is near and he runs to
    // it: kept kYWait frames, his through pass once he has it (it was lost:
    // he only took the ball in, turned and lost it; to a free ball it did
    // nothing until he had it and pressed again). Dropped when another
    // touches the ball, or the one who touched it last has it again.
    unsigned& y_wait = g_y_wait[person];
    int& y_from = g_y_from[person];
    const bool coming = touch >= 0 && touch / 11 == now / 11;
    if (pressed && touch != now && touch >= 0 && t.slot < 0 &&
        (coming ? ball_distance(touch) > 3.0f : ball_distance(touch) > kYLooseFree && ball_distance(now) < kYLooseNear)) {
      y_wait = kYWait;
      y_from = touch;
    } else if (y_wait && (--y_wait == 0 || (touch >= 0 && touch != y_from && touch != now) ||
                          (touch == y_from && !coming && ball_distance(touch) < 3.0f) || t.slot >= 0)) {
      y_wait = 0;
    }
    if (y_wait && touch == now && !action_chosen(base, now)) {
      pressed = true;
      y_wait = 0;
    }
    if (pressed && touch == now && keeper_at(base, now) && t.slot < 0) y_as_pass();
    if (pressed && touch == now && !keeper_at(base, now) && !action_chosen(base, now) && t.slot < 0) {
      t = {};
      t.slot = now;
      t.high = g_own[person].through_high;
      t.holding = true;
      t.runner = facing_teammate(base, now);
    }
    if (t.slot < 0) continue;
    ++t.age;
    if (t.holding) {
      if (touch != t.slot || now != t.slot) {
        end_through();  // the ball lost or passed on meanwhile
        continue;
      }
      ++t.hold;
      if (t.hold == kThroughHold) {
        // the one aimed at now (the lever may have turned him since the press)
        if (const int aimed = facing_teammate(base, now); aimed >= 0) t.runner = aimed;
        if (t.runner >= 0) t.ran = start_run_forward(base, t.runner);
        if (t.ran) g_run[t.runner].arrow = g_run[t.runner].offside_stop = true;
      }
      if (!g_own[person].keeper_held || t.hold > kThroughHoldMax) {
        t.holding = false;
        t.giving = 1;
        t.age = 0;
      }
      continue;
    }
    if (t.giving) {
      const int action = action_chosen(base, now);
      // Short pass given (a high one: Long pass).
      const int kind = t.high ? 2 : 1;
      if (now != t.slot || touch != t.slot || (action && action != kind) || t.giving > kBufferGiving) {
        end_through();
        continue;
      }
      if (action == kind) {
        t.giving = 0;
        t.taken = true;
      } else {
        ++t.giving;
        const gekko::u16 button = kActionButtons[kind - 1];
        ppc::store_be<gekko::u16>(base + pad + 4, ppc::load_be<gekko::u16>(base + pad + 4) | button);
        ppc::store_be<gekko::u16>(base + pad + 8, ppc::load_be<gekko::u16>(base + pad + 8) | button);
        ppc::store_be<gekko::u16>(base + kHeldFrames[kind - 1] + 2u * static_cast<gekko::u32>(person), 1);
      }
    }
    // Played (the kick clears it), another touched the ball, or too long.
    if (t.age > 120 || (touch >= 0 && touch != t.slot)) end_through();
  }
}

// Turned away since (marked: Y held with the lever right, the runner
// chosen; let go, the lever up and right, the kick some eighty frames later
// - he had turned, the pass still went to the runner behind his back): if
// the kicker faces outside kRunCone of his runner now and another teammate
// is that way, the pass is that one's; the run ends.
void through_reaim(gekko::u8* base, int kicker, ThroughPass& t) {
  if (t.runner < 0) return;
  const gekko::u32 player = player_of(base, kicker), runner = player_of(base, t.runner);
  if (!player || !runner) return;
  constexpr double kTurn = 6.283185307179586 / 65536.0;
  const gekko::u16 face = ppc::load_be<gekko::u16>(base + player + kFacing);
  const float ux = static_cast<float>(std::sin(face * kTurn)), uz = static_cast<float>(std::cos(face * kTurn));
  const float dx = load_float(base + runner + kPlaceX) - load_float(base + player + kPlaceX);
  const float dz = load_float(base + runner + kPlaceZ) - load_float(base + player + kPlaceZ);
  const float d = std::sqrt(dx * dx + dz * dz);
  if (d > 0.1f && (dx * ux + dz * uz) / d >= kRunCone) return;  // still his way
  const int now = facing_teammate(base, kicker);
  if (now < 0 || now == t.runner) return;
  std::fprintf(stderr, "[through] slot %d turned away from %d: the pass is %d's\n", kicker, t.runner, now);
  g_run[t.runner].on = false;
  t.runner = now;
  t.ran = false;
}

// A through pass's kick, and its foresight before (see through_pass_press).
PPC_FUNC(fn_80014F14) {
  if (ctx.lr == 0x80068EFCu && ppc::load_be<gekko::u32>(base + kPlayState) == kInPlayState) {
    const gekko::u32 touches = ppc::load_be<gekko::u32>(base + kTouches);
    const int kicker = touches ? static_cast<gekko::s8>(base[touches + 0x204]) : -2;
    for (int person = 0; person < 2; ++person) {
      ThroughPass& t = g_through[person];
      if (!t.taken || t.slot != kicker) continue;
      if (!t.foreseen) through_reaim(base, kicker, t);
      gekko::u32 way = ctx.gpr[6];
      double pace = ctx.fpr[1].d0();
      // As foreseen (the players run for that ball), else aimed now.
      const bool aimed = t.foreseen ? t.aimed : through_aim(base, kicker, way, pace, t.runner, t.ran, false, 0, t.high);
      if (aimed) {
        if (t.foreseen) way = t.way, pace = t.pace;
        else t.meeting = g_meeting;
        ctx.gpr[6] = way, ctx.fpr[1].set0(pace);
        ctx.fpr[2].set0(0.0), ctx.fpr[3].set0(0.0);  // no swerve (the kicker's, for the game's way)
        if (t.high) ctx.gpr[5] = kHighRise;
      }
      if (t.runner >= 0) g_run[t.runner].on = false;  // the ball is his to run for
      // ... on to the meeting point, sprinting, until someone has the ball
      if (aimed && t.meeting.chase && t.meeting.slot >= 0) {
        g_run[t.meeting.slot] = {true, t.meeting.x, t.meeting.z};
        // (His arrow only if he ran for it, Y held: a pass tapped sends
        // him after the ball without one.)
        g_run[t.meeting.slot].arrow = t.ran && t.meeting.slot == t.runner;
        g_chase[person] = {t.meeting.slot, kicker, 0, t.meeting.frames + kChaseExtra, static_cast<gekko::u32>(ctx.gpr[3])};
      }
      t = {};
    }
    for (OneTwo& o : g_one_two) {
      if (!o.taken || o.receiver != kicker) continue;
      gekko::u32 way = ctx.gpr[6];
      double pace = ctx.fpr[1].d0();
      if (o.foreseen ? o.aimed : through_aim(base, kicker, way, pace, o.passer, false, true)) {
        if (o.foreseen) way = o.way, pace = o.pace;
        ctx.gpr[6] = way, ctx.fpr[1].set0(pace), ctx.fpr[2].set0(0.0), ctx.fpr[3].set0(0.0);
      }
      if (o.passer >= 0) g_run[o.passer].on = false;
      o = {};
    }
  }
  __imp__fn_80014F14(ctx, base);
}
PPC_FUNC(fn_80014EC8) {
  if (ctx.lr == 0x800C3DA4u) {
    const int kicker = static_cast<gekko::s8>(ctx.gpr[7] & 0xFF);
    for (ThroughPass& t : g_through) {
      if (!t.taken || t.slot != kicker) continue;
      through_reaim(base, kicker, t);
      gekko::u32 way = ctx.gpr[6];
      double pace = ctx.fpr[1].d0();
      t.foreseen = true;
      t.aimed = through_aim(base, kicker, way, pace, t.runner, t.ran, false, kForesightFrames, t.high);
      if (t.aimed)
        std::fprintf(stderr, "[through] slot %d to %d: pace %.3f, %s in %u frames\n", kicker, g_meeting.slot, pace,
                     g_meeting.chase ? "he runs on, meets it" : "he stands", g_meeting.frames);
      if (t.aimed) t.way = way, t.pace = pace, t.meeting = g_meeting, ctx.gpr[6] = way, ctx.fpr[1].set0(pace), ctx.fpr[2].set0(0.0), ctx.fpr[3].set0(0.0);
      if (t.aimed && t.high) ctx.gpr[5] = kHighRise;  // (its rise as the kick's, r5)
    }
    for (OneTwo& o : g_one_two) {
      if (!o.taken || o.receiver != kicker) continue;
      gekko::u32 way = ctx.gpr[6];
      double pace = ctx.fpr[1].d0();
      o.foreseen = true;
      o.aimed = through_aim(base, kicker, way, pace, o.passer, false, true, kForesightFrames);
      if (o.aimed) o.way = way, o.pace = pace, ctx.gpr[6] = way, ctx.fpr[1].set0(pace), ctx.fpr[2].set0(0.0), ctx.fpr[3].set0(0.0);
    }
  }
  __imp__fn_80014EC8(ctx, base);
}


// The AI's orders (see Run): for a player who runs ours, its point ours,
// and its kind (r5, kept at +0x12C1, which the motion's choice reads) one
// the AI gives for a run: with the kind it had (0x22, or a waiting one
// such as 0x1B / 0x2D) he often only jogged (marked twice: 1.75 a stride,
// about 0.1 a frame), with 0x1F the game's running motion nearly always
// (measured, forced runs: 1694 of 1719 frames).
constexpr gekko::u8 kRunOrder = 0x1F;
PPC_FUNC(fn_800B61AC) {
  const gekko::u32 v = static_cast<gekko::u32>(ctx.gpr[4]);
  const int slot = v ? slot_of(base, static_cast<gekko::u32>(ctx.gpr[3])) : -1;
  if (slot >= 0 && g_run[slot].on) {
    ctx.gpr[5] = kRunOrder;  // a run's order (his gait a run, not a jog)
    gekko::u8 saved[12];
    std::memcpy(saved, base + v, 12);
    store_float(base + v, g_run[slot].x);
    store_float(base + v + 8, g_run[slot].z);
    __imp__fn_800B61AC(ctx, base);
    std::memcpy(base + v, saved, 12);
    return;
  }
  __imp__fn_800B61AC(ctx, base);
}
// A runner's arrow over his head (recomp.toml: fn_80033E74's own for a
// player not controlled, r24 the player).
bool runs_ours(const gekko::u8* base, gekko::u32 player) {
  const int s = slot_of(base, player);
  return s >= 0 && g_run[s].on && g_run[s].arrow;
}
PPC_HOOK(Vs4RunnerArrowShown) {
  if (runs_ours(base, static_cast<gekko::u32>(ctx.gpr[24]))) ctx.gpr[0] = 1;
}
PPC_HOOK(Vs4RunnerArrowTeam) {
  if (runs_ours(base, static_cast<gekko::u32>(ctx.gpr[24]))) ctx.gpr[0] = 0;
}
bool g_arrow_as_controlled = false;  // game thread only
PPC_HOOK(Vs4RunnerArrowDraw) {
  bool ours = runs_ours(base, static_cast<gekko::u32>(ctx.gpr[24]));
  if (ctx.gpr[23] == 0 && ours) {
    ctx.gpr[23] = 1;
    g_arrow_as_controlled = true;
  }
}
PPC_HOOK(Vs4RunnerArrowDone) {
  if (g_arrow_as_controlled) {
    ctx.gpr[23] = 0;
    g_arrow_as_controlled = false;
  }
}
// How far slot is past the offside line, along the way to the other
// side's goal: the line is their last but one player's, or the ball's, or
// the halfway line's, whichever is nearest their goal (0 or less: onside).
float past_offside_line(gekko::u8* base, int slot) {
  const gekko::u32 player = player_of(base, slot), ball = ppc::load_be<gekko::u32>(base + kMatchBall);
  float fx, fz;
  if (!player || !ball || !attack_way(base, slot / 11, fx, fz)) return 0.0f;
  const auto ahead = [&](gekko::u32 p) { return load_float(base + p + kPlaceX) * fx + load_float(base + p + kPlaceZ) * fz; };
  float last = -1e9f, last_but_one = -1e9f;
  for (int s = slot < 11 ? 11 : 0, end = s + 11; s < end; ++s) {
    const gekko::u32 q = player_of(base, s);
    if (!q) continue;
    const float a = ahead(q);
    if (a > last) last_but_one = last, last = a;
    else if (a > last_but_one) last_but_one = a;
  }
  const float ball_ahead = load_float(base + ball + 0x38) * fx + load_float(base + ball + 0x40) * fz;
  return ahead(player) - std::max({last_but_one, ball_ahead, 0.0f});
}
// A run asked for before the pass (Y held, a one-two's passer) ends this
// far past the offside line (a step or two): the player sees that running
// on is no use, and the game's AI has him again. With Offside off he runs
// on.
constexpr float kOffsideRunPast = 2.0f;

PPC_FUNC(fn_800C82DC) {
  __imp__fn_800C82DC(ctx, base);
  const bool offside = g_offside.load(std::memory_order_relaxed) && ppc::load_be<gekko::u32>(base + kPlayState) == kInPlayState;
  for (int s = 0; s < 22; ++s) {
    const gekko::u32 pl = player_of(base, s);
    if (offside && g_run[s].on && g_run[s].offside_stop && past_offside_line(base, s) > kOffsideRunPast) {
      g_run[s].on = false;
      std::fprintf(stderr, "[run] slot %d: offside, his run ends\n", s);
    }
    if (pl && !g_run[s].on && g_run[s].sprinting) end_sprint(base, pl, g_run[s]);
    if (g_run[s].on)
      if (pl) {
        base[pl + 0x12C1] = kRunOrder;  // (also when the AI gives him no new order)
        put_run(base, pl, g_run[s]);
        sprint(base, pl, g_run[s]);
      }
  }
}
PPC_FUNC(fn_800B6598) {
  const gekko::u32 player = static_cast<gekko::u32>(ctx.gpr[3]);
  __imp__fn_800B6598(ctx, base);
  const int s = slot_of(base, player);
  if (s >= 0 && g_run[s].on) put_run(base, player, g_run[s]);
}

// A newer press wins (marked twice: a Long pass pressed as he dribbled
// stayed chosen for seconds, the game choosing it anew at each touch of his
// dribble and not kicking, he twitched; a Short pass, and an L1 + Y, pressed
// meanwhile did nothing: the game takes no press while an action is chosen,
// nor does the through pass). For a person's player (not a goalkeeper) with
// an action chosen and his kick not begun (his motion no kick), a press of
// another of Short pass, Long pass and Shoot, or of Y, lets the chosen one go
// as its time running out does (+0x2C, its count +0x2E and end +0x30 0): the
// game, or the through pass, takes the new press in the same frame.
void newer_press(gekko::u8* base) {
  if (!g_action_buffer.load(std::memory_order_relaxed) || ppc::load_be<gekko::u32>(base + kPlayState) != kInPlayState) return;
  for (int person = 0; person < 2; ++person) {
    const gekko::u32 p = ppc::load_be<gekko::u32>(base + kPersons + 4u * static_cast<gekko::u32>(person));
    const int now = p && ppc::load_be<gekko::u32>(base + p + 4) == 1 ? static_cast<gekko::s8>(base[p + 0xA]) : -1;
    const gekko::u32 player = now >= 0 && now < 22 ? player_of(base, now) : 0u;
    const gekko::u32 block = player ? ppc::load_be<gekko::u32>(base + player + kActionBlock) : 0u;
    if (!block || keeper_at(base, now)) continue;
    const gekko::u8 action = base[block + kActionChosen];
    if (action < 1 || action > 3) continue;
    const gekko::u32 rec = ppc::load_be<gekko::u32>(base + player + 0x10D8);
    const gekko::u32 motion = rec ? ppc::load_be<gekko::u32>(base + rec) : 0u;
    const int kind = motion ? base[motion + 0x16] & 0x3F : -1;
    if (kind == kKickKind || kind == kShotKind) continue;
    const gekko::u32 pad = kPads + kPadSize * static_cast<gekko::u32>(person);
    const gekko::u16 pressed = ppc::load_be<gekko::u16>(base + pad + 8);
    gekko::u16 others = 0;
    for (int i = 0; i < 3; ++i)
      if (i != action - 1) others |= kActionButtons[i];
    const bool y = g_extra_buttons.load(std::memory_order_relaxed) && g_own[person].through_presses != 0;
    if (!(pressed & others) && !y) continue;
    base[block + kActionChosen] = 0;
    ppc::store_be<gekko::u16>(base + block + 0x2E, 0);
    ppc::store_be<gekko::u16>(base + block + 0x30, 0);
  }
}

// A ball won by a tackle with the button still pressed again and again
// (v1.4 round 29: a pad's turbo; without the ball Long pass is the slide,
// Short pass the tackle): each press chose the action anew (+0x2C, its
// count from 5 again), so as he had the ball the game played the one still
// chosen, a short long pass, unasked. Now, as a person's player wins the
// ball from the other side, an action chosen before (not begun) is let go
// as the game lets one go (fn_800AEF6C, 800AF870), and the buttons pressed
// up to kWonPressed frames before give nothing until let go kWonUp frames
// (a press then is meant), at most kWonGuardMax frames.
constexpr unsigned kWonPressed = 30, kWonUp = 8, kWonGuardMax = 45;
struct WonGuard {
  gekko::u16 buttons = 0;  // held back
  unsigned frames = 0, up[3] = {};
};
WonGuard g_won_guard[2];  // by person
unsigned g_won_frame = 0, g_won_pressed_at[2][3];
int g_won_touch_before = -2;
void won_ball_guard(gekko::u8* base) {
  const gekko::u32 touches = ppc::load_be<gekko::u32>(base + kTouches);
  const bool in_play = ppc::load_be<gekko::u32>(base + kPlayState) == kInPlayState && ppc::load_be<gekko::u32>(base + kMatchBall);
  const int touch = in_play && touches ? static_cast<gekko::s8>(base[touches + 0x204]) : -2;
  const int before = std::exchange(g_won_touch_before, touch);
  ++g_won_frame;
  for (int person = 0; person < 2; ++person) {
    WonGuard& g = g_won_guard[person];
    const gekko::u32 p = ppc::load_be<gekko::u32>(base + kPersons + 4u * static_cast<gekko::u32>(person));
    const int now = p && ppc::load_be<gekko::u32>(base + p + 4) == 1 ? static_cast<gekko::s8>(base[p + 0xA]) : -1;
    const gekko::u32 player = in_play && now >= 0 && now < 22 ? player_of(base, now) : 0u;
    const gekko::u32 block = player ? ppc::load_be<gekko::u32>(base + player + kActionBlock) : 0u;
    // (The other side at the ball again, a tackle's duel: his presses are
    // the game's at once.)
    if (!block || keeper_at(base, now) || (touch >= 0 && touch < 22 && touch / 11 != now / 11)) {
      g = {};
      if (!block) continue;
    }
    const gekko::u32 pad = kPads + kPadSize * static_cast<gekko::u32>(person);
    gekko::u16 held = ppc::load_be<gekko::u16>(base + pad + 4), pressed = ppc::load_be<gekko::u16>(base + pad + 8);
    for (int i = 0; i < 3; ++i)
      if (pressed & kActionButtons[i]) g_won_pressed_at[person][i] = g_won_frame;
    if (keeper_at(base, now)) continue;
    if (touch == now && before != touch && before >= 0 && before < 22 && before / 11 != now / 11) {
      gekko::u16 recent = 0;
      for (int i = 0; i < 3; ++i)
        if (g_won_pressed_at[person][i] && g_won_frame - g_won_pressed_at[person][i] <= kWonPressed) recent |= kActionButtons[i];
      const gekko::u8 action = base[block + kActionChosen];
      if (action >= 1 && action <= 3 && (recent & kActionButtons[action - 1]) && !base[block + 0x2D]) {
        base[block + kActionChosen] = 0;
        base[block + 0x2D] = 0;
        base[block + 0x34] = 0;
        ppc::store_be<gekko::u16>(base + block + 0x2E, 0);
        ppc::store_be<gekko::u16>(base + block + 0x30, 0);
        g_pass_retry[person] = {};
        std::fprintf(stderr, "[vs4] ball won by slot %d: his action %u (chosen before) let go\n", now, action);
      }
      if (recent) g = {recent, 0, {}};
    }
    if (!g.buttons) continue;
    ++g.frames;
    for (int i = 0; i < 3; ++i) {
      const gekko::u16 b = kActionButtons[i];
      if (!(g.buttons & b)) continue;
      g.up[i] = (held & b) ? 0 : g.up[i] + 1;
      if (g.up[i] >= kWonUp || g.frames > kWonGuardMax) {
        g.buttons &= static_cast<gekko::u16>(~b);
        continue;
      }
      held &= static_cast<gekko::u16>(~b);
      pressed &= static_cast<gekko::u16>(~b);
      ppc::store_be<gekko::u16>(base + kHeldFrames[i] + 2u * static_cast<gekko::u32>(person), 0);
    }
    ppc::store_be<gekko::u16>(base + pad + 4, held);
    ppc::store_be<gekko::u16>(base + pad + 8, pressed);
  }
}

PPC_FUNC(fn_80039B50) {
  __imp__fn_80039B50(ctx, base);
  won_ball_guard(base);
  newer_press(base);
  through_pass_press(base);
  action_buffer(base);
  pass_retry(base);
}


PPC_FUNC(fn_800E42C0) {
  if (line_up_first(base, static_cast<gekko::u32>(ctx.lr))) return;
  const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
  const bool match = from == kMatchTakesFormation[0] || from == kMatchTakesFormation[1];
  if (match) fit_changed_sides(base);
  __imp__fn_800E42C0(ctx, base);
  vs4_random_selection::side_formations(base);  // a drawn side's own (two in one kit)
}
// (fn_8006C7A0: below, with the kick-off's places.)

void put_line_up_text(gekko::u8* base, gekko::u32 at, gekko::u32 room, const char* text) {
  std::memset(base + at, 0, room);
  std::memcpy(base + at, text, std::min<std::size_t>(std::strlen(text), room - 1));
}

PPC_FUNC(fn_80194A40) {
  put_back_formations(base);
  const bool ours = pre_match_line_up(base);
  if (ours && g_squads.load(std::memory_order_relaxed) == 1) complete_squads(base);
  if (ours) give_team_line_ups(ctx, base);
  if (ours)
    for (int side = 0; side < 2; ++side)
      if (human(base, side)) apply_suspensions(ctx, base, side, true);
  __imp__fn_80194A40(ctx, base);
  fit_changed_sides(base);
  if (!ours) return;
  ppc::store_be<gekko::u32>(base + kPreLineUp, 1);
  ppc::store_be<gekko::u32>(base + kBenchTop, 0);
  for (int side = 0; side < 2; ++side) {
    if (!human(base, side)) continue;
    const gekko::u32 s = static_cast<gekko::u32>(side);
    base[kLineUpSides + 8 + s] = 0;
    base[kLineUpStarterCount + s] = static_cast<gekko::u8>(kStarters);
    ppc::store_be<gekko::u16>(base + kLineUpSides + 2 * s, kLineUpNoteFrames);
    base[kSubsLeft + s] = static_cast<gekko::u8>(std::clamp(bench_rows(base, side), 1, 99));
    base[kLineUpPick + s] = kNoPick;
  }
  put_line_up_text(base, kLineUpNote, kLineUpNoteRoom,
                   "LINE UP.\nENTER A PLAYER, THEN ANOTHER: SWAPPED.\nLEFT/RIGHT: FORMATION.\nPRESS START WHEN READY.\n");
  put_line_up_text(base, kSigningIn[0], kSigningInRoom, "P1 IS CHOOSING. PLEASE WAIT.");
  put_line_up_text(base, kSigningIn[1], kSigningInRoom, "P2 IS CHOOSING. PLEASE WAIT.");
}

// The line-up's cursor, free (before the match only): the game's runs over
// the starters (its state 3, r13-0x2F4 a byte a side; the cursor r13-0x2F0)
// and, once ENTER has picked one, over the bench only (state 4, r13-0x2EC),
// where ENTER pairs the two (a substitution made as the screen ends). Here
// one list, the eleven and then the bench: the lever up and down runs over
// all of it (round), ENTER picks the cursor's player and ENTER on another
// swaps the two at once (ENTER on the same one, or CANCEL, lets go):
// - two starters: their places (+0x10 to +0x13, the place's code);
// - a starter and one of the bench: the game's substitution (fn_80190C60,
//   with 1: not counted as a match's), the newcomer at the other's place;
// - two of the bench: their order on the bench.
// Each also swaps the two in the screen's order of the side's players
// (r31 + 0xD0 of fn_80193EAC: a halfword a player, the place in the squads'
// infos), so that the rows stay where they are, each with the player now
// in it. The game's state and cursors are set for its drawing: the cursor
// on the starters state 3, on the bench state 4 (the starters' cursor then
// the picked starter, else none: kNoRow). The picked player's row has a bar
// of its own (fn_80190FE4 below). END (Start) is the game's.
constexpr gekko::u32 kLineUpState = kR13 - 0x2F4, kStarterCursor = kR13 - 0x2F0;
constexpr gekko::u32 kLineUpOrder = 0x80618560, kLineUpOrderSide = 0x42, kOrderPlaces = 0x21;
constexpr gekko::u8 kChoosingStarter = 3, kChoosingBench = 4;
constexpr gekko::u16 kNoRow = 0x7F;
constexpr gekko::u16 kLeverDown = 0x4, kLeverUp = 0x8;     // a player's +0x10 / +0x12 (from kPressed - 8)
constexpr gekko::u16 kEnter = kShortPass | kLongPass | kShoot, kCancel = 0x40;
constexpr gekko::u32 kPickSound = 0xA9000700, kLetGoSound = 0xA9000A00;

// The order's slot of the side's row (starters with +0xC 0x80, the bench
// with 0x40, as the game counts them), -1 if none.
int order_slot(const gekko::u8* base, int side, int row) {
  const bool bench = row >= static_cast<int>(kStarters);
  const int wanted = bench ? row - static_cast<int>(kStarters) : row;
  const gekko::u32 order = kLineUpOrder + kLineUpOrderSide * static_cast<gekko::u32>(side);
  int n = 0;
  for (gekko::u32 k = 0; k < kOrderPlaces; ++k) {
    const int place = static_cast<gekko::s16>(ppc::load_be<gekko::u16>(base + order + 2 * k));
    const gekko::u32 info = place >= 0 && place < 2 * static_cast<int>(kOrderPlaces)
                                ? ppc::load_be<gekko::u32>(base + kSquadInfos + 4u * static_cast<gekko::u32>(place))
                                : 0;
    if (info && (base[info + 0xC] & (bench ? 0x40u : 0x80u)) && n++ == wanted) return static_cast<int>(k);
  }
  return -1;
}

void play_sound(::ppc::Context& ctx, gekko::u8* base, gekko::u32 sound) {
  const ::ppc::Context saved = ctx;
  ctx.gpr[3] = sound;
  ctx.lr = 0;
  fn_8008EFBC(ctx, base);
  ctx = saved;
}

// The two rows' players swapped (see above): false if not possible.
bool swap_rows(::ppc::Context& ctx, gekko::u8* base, int side, int a, int b) {
  const int sa = order_slot(base, side, a), sb = order_slot(base, side, b);
  if (sa < 0 || sb < 0 || sa == sb) return false;
  const gekko::u32 order = kLineUpOrder + kLineUpOrderSide * static_cast<gekko::u32>(side);
  const gekko::u16 pa = ppc::load_be<gekko::u16>(base + order + 2u * static_cast<gekko::u32>(sa));
  const gekko::u16 pb = ppc::load_be<gekko::u16>(base + order + 2u * static_cast<gekko::u32>(sb));
  const gekko::u32 ia = ppc::load_be<gekko::u32>(base + kSquadInfos + 4u * pa);
  const gekko::u32 ib = ppc::load_be<gekko::u32>(base + kSquadInfos + 4u * pb);
  const bool a_on = a < static_cast<int>(kStarters), b_on = b < static_cast<int>(kStarters);
  if (a_on && b_on) {
    gekko::u8 code[4];
    std::memcpy(code, base + ia + 0x10, 4);
    std::memmove(base + ia + 0x10, base + ib + 0x10, 4);
    std::memcpy(base + ib + 0x10, code, 4);
  } else if (a_on != b_on) {
    const gekko::u16 going = a_on ? pa : pb, coming = a_on ? pb : pa;
    const gekko::u32 info = a_on ? ia : ib;
    base[info + 1] = static_cast<gekko::u8>(coming);
    const ::ppc::Context saved = ctx;
    ctx.gpr[3] = static_cast<gekko::u32>(side);
    ctx.gpr[4] = going;
    ctx.gpr[5] = 1;
    ctx.lr = 0;
    fn_80190C60(ctx, base);
    ctx = saved;
  }
  ppc::store_be<gekko::u16>(base + order + 2u * static_cast<gekko::u32>(sa), pb);
  ppc::store_be<gekko::u16>(base + order + 2u * static_cast<gekko::u32>(sb), pa);
  return true;
}

void free_line_up(::ppc::Context& ctx, gekko::u8* base, int side) {
  const gekko::u32 s = static_cast<gekko::u32>(side);
  const gekko::u32 input = kPressed - 8 + 0x14u * s;
  const gekko::u8 state = base[kLineUpState + s];
  if (state != kChoosingStarter && state != kChoosingBench) return;
  const int rows = static_cast<int>(kStarters) + bench_rows(base, side);
  int pick = base[kLineUpPick + s] == kNoPick ? -1 : base[kLineUpPick + s];
  if (pick >= rows) pick = -1;
  int cursor = state == kChoosingStarter
                   ? static_cast<gekko::s16>(ppc::load_be<gekko::u16>(base + kStarterCursor + 2 * s))
                   : static_cast<int>(kStarters) + static_cast<gekko::s16>(ppc::load_be<gekko::u16>(base + kBenchCursor + 2 * s));
  cursor = std::clamp(cursor, 0, rows - 1);
  // The buttons: taken from the game's view (but END and the lever's left and right).
  const gekko::u16 pressed = ppc::load_be<gekko::u16>(base + input + 8);
  const gekko::u16 lever = ppc::load_be<gekko::u16>(base + input + 0x10) | ppc::load_be<gekko::u16>(base + input + 0x12);
  ppc::store_be<gekko::u16>(base + input + 8, static_cast<gekko::u16>(pressed & ~(kEnter | kCancel)));
  for (gekko::u32 at : {input + 0x10, input + 0x12})
    ppc::store_be<gekko::u16>(base + at, static_cast<gekko::u16>(ppc::load_be<gekko::u16>(base + at) & ~(kLeverDown | kLeverUp)));
  if (lever & (kLeverDown | kLeverUp)) {
    cursor = (cursor + ((lever & kLeverDown) ? 1 : rows - 1)) % rows;
    play_sound(ctx, base, kLineUpCursor);
  }
  if (pressed & kEnter) {
    if (pick < 0) {
      pick = cursor;
      play_sound(ctx, base, kPickSound);
    } else if (pick == cursor) {
      pick = -1;
      play_sound(ctx, base, kLetGoSound);
    } else {
      play_sound(ctx, base, swap_rows(ctx, base, side, pick, cursor) ? kPickSound : kLetGoSound);
      pick = -1;
    }
  } else if ((pressed & kCancel) && pick >= 0) {
    pick = -1;
    play_sound(ctx, base, kLetGoSound);
  }
  base[kLineUpPick + s] = pick < 0 ? kNoPick : static_cast<gekko::u8>(pick);
  // The game's state and cursors for its drawing.
  if (cursor < static_cast<int>(kStarters)) {
    base[kLineUpState + s] = kChoosingStarter;
    ppc::store_be<gekko::u16>(base + kStarterCursor + 2 * s, static_cast<gekko::u16>(cursor));
  } else {
    base[kLineUpState + s] = kChoosingBench;
    ppc::store_be<gekko::u16>(base + kBenchCursor + 2 * s, static_cast<gekko::u16>(cursor - static_cast<int>(kStarters)));
    ppc::store_be<gekko::u16>(base + kStarterCursor + 2 * s,
                              pick >= 0 && pick < static_cast<int>(kStarters) ? static_cast<gekko::u16>(pick) : kNoRow);
  }
}

// In the match's CHANGE PLAYERS (fn_80192A3C, the same state and cursors as
// the line-up: state 3 the starters, 4 the bench) the cursor is free as on
// the line-up: it runs over the starters and the bench, ENTER picks a
// player (his row's bar) and ENTER on another one does what the two can:
// - two starters swap their places (their places' codes +0x10 to +0x13,
//   their rows, and each one's place in play, +0x12E8 as fn_8018B2A0 sets
//   it; the team takes its formation again as the change ends:
//   formation_now), a sent-off one too (his gap moves);
// - a starter and one of the bench are paired by the game: its state 4 with
//   the starters' cursor on him and the bench's on the other, and its ENTER
//   (the pairs are its own: counted, undone, shown; kSubsLeft a side's
//   count). Not a sent-off starter, one paired already or one of the bench
//   who may not come on (paired, +0xC 0x08 0x10 0x20).
// ENTER on him again or CANCEL lets go; ENTER on a paired starter is the
// game's (it lets the pair go and would turn to the bench: back to him).
// The game moves its cursor each frame off a player who may not be chosen
// (0x08 suspended, 0x10 sent off, 0x20 gone off; of the bench a paired
// one), so the cursor is ours (g_match_cursor, a row: the starters', then
// the bench's), the game's state and cursors set from it after the game's
// frame for the drawing (match_change_cursor_after).
// A starter sent off (the card's count +2 of his info reaching 2, his +0xC
// 0x10 set by fn_80073A70 from it) may not leave for one of the bench. The
// card of the foul this change stops for (the ball's +0x166, 1 yellow, 2
// red, for the player +0x162) the game counts after the change: it is
// counted for the screen as the change is asked for (count_card_early).
bool sent_off(const gekko::u8* base, gekko::u32 info) {
  return (base[info + 0xC] & 0x10u) || static_cast<gekko::s8>(base[info + 2]) >= 2;
}

gekko::u32 row_info(const gekko::u8* base, int side, int row) {
  const int slot = order_slot(base, side, row);
  if (slot < 0) return 0;
  const gekko::u32 order = kLineUpOrder + kLineUpOrderSide * static_cast<gekko::u32>(side);
  const gekko::u16 place = ppc::load_be<gekko::u16>(base + order + 2u * static_cast<gekko::u32>(slot));
  return ppc::load_be<gekko::u32>(base + kSquadInfos + 4u * place);
}

bool paired(const gekko::u8* base, gekko::u32 info) { return static_cast<gekko::s8>(base[info + 1]) != -2; }
bool may_come_on(const gekko::u8* base, gekko::u32 info) {
  return info && !paired(base, info) && !(base[info + 0xC] & 0x38u);
}

bool swap_match_starters(gekko::u8* base, int side, int a, int b) {
  const int sa = order_slot(base, side, a), sb = order_slot(base, side, b);
  if (sa < 0 || sb < 0 || sa == sb) return false;
  const gekko::u32 ia = row_info(base, side, a), ib = row_info(base, side, b);
  if (!ia || !ib) return false;
  gekko::u8 code[4];
  std::memcpy(code, base + ia + 0x10, 4);
  std::memmove(base + ia + 0x10, base + ib + 0x10, 4);
  std::memcpy(base + ib + 0x10, code, 4);
  const gekko::u32 order = kLineUpOrder + kLineUpOrderSide * static_cast<gekko::u32>(side);
  const gekko::u16 pa = ppc::load_be<gekko::u16>(base + order + 2u * static_cast<gekko::u32>(sa));
  ppc::store_be<gekko::u16>(base + order + 2u * static_cast<gekko::u32>(sa), ppc::load_be<gekko::u16>(base + order + 2u * static_cast<gekko::u32>(sb)));
  ppc::store_be<gekko::u16>(base + order + 2u * static_cast<gekko::u32>(sb), pa);
  const gekko::u32 players = ppc::load_be<gekko::u32>(base + kPitchPlayers);
  for (gekko::u32 info : {ia, ib}) {
    const int slot = static_cast<gekko::s8>(base[info]);
    const gekko::u32 player = players && slot >= 0 && slot < 22 ? ppc::load_be<gekko::u32>(base + players + 4u * static_cast<gekko::u32>(slot)) : 0;
    if (player && ppc::load_be<gekko::u32>(base + player + 0x1630) == info)
      ppc::store_be<gekko::u32>(base + player + 0x12E8, static_cast<gekko::u32>(static_cast<gekko::s32>(static_cast<gekko::s8>(base[info + 0x10]))));
  }
  g_formation_changed[side] = true;
  std::fprintf(stderr, "[vs4] change players: side %d starters %d and %d swap places\n", side, a, b);
  return true;
}

extern const gekko::u32 kRefuseSound = 0xA9000600;
int g_match_cursor[2] = {-1, -1};  // ours, a row (-1: from the game's)
enum class ToGame { kNo, kPair, kLetPairGo };
ToGame g_to_game[2] = {ToGame::kNo, ToGame::kNo};
bool g_cursor_ours[2] = {false, false};  // this frame

void match_change_cursor(::ppc::Context& ctx, gekko::u8* base, int side) {
  const gekko::u32 s = static_cast<gekko::u32>(side);
  g_cursor_ours[side] = false;
  g_to_game[side] = ToGame::kNo;
  const gekko::u8 state = base[kLineUpState + s];
  if (state != kChoosingStarter && state != kChoosingBench) return;
  int starters = 0;
  while (starters < static_cast<int>(kStarters) && order_slot(base, side, starters) >= 0) ++starters;
  if (starters != static_cast<int>(kStarters)) return;
  const int rows = static_cast<int>(kStarters) + bench_rows(base, side);
  const gekko::u32 input = kPressed - 8 + 0x14u * s;
  const gekko::u16 pressed = ppc::load_be<gekko::u16>(base + input + 8);
  const gekko::u16 lever = ppc::load_be<gekko::u16>(base + input + 0x10) | ppc::load_be<gekko::u16>(base + input + 0x12);
  int pick = base[kLineUpPick + s] == kNoPick ? -1 : base[kLineUpPick + s];
  if (pick >= rows) pick = -1;
  int cursor = g_match_cursor[side];
  if (cursor < 0 || cursor >= rows)
    cursor = state == kChoosingStarter
                 ? static_cast<gekko::s16>(ppc::load_be<gekko::u16>(base + kStarterCursor + 2 * s))
                 : static_cast<int>(kStarters) + static_cast<gekko::s16>(ppc::load_be<gekko::u16>(base + kBenchCursor + 2 * s));
  cursor = std::clamp(cursor, 0, rows - 1);
  // The buttons: taken from the game's view (but END, the lever's left and
  // right, and an ENTER handed on).
  ppc::store_be<gekko::u16>(base + input + 8, static_cast<gekko::u16>(pressed & ~(kEnter | kCancel)));
  for (gekko::u32 at : {input + 0x10, input + 0x12})
    ppc::store_be<gekko::u16>(base + at, static_cast<gekko::u16>(ppc::load_be<gekko::u16>(base + at) & ~(kLeverDown | kLeverUp)));
  const auto on = [](int row) { return row < static_cast<int>(kStarters); };
  // A sent-off starter picked: only another starter (the bench is not his).
  const gekko::u32 picked = pick >= 0 ? row_info(base, side, pick) : 0;
  const int span = picked && on(pick) && sent_off(base, picked) ? static_cast<int>(kStarters) : rows;
  if (lever & (kLeverDown | kLeverUp)) {
    if (cursor >= span) cursor = span - 1;
    cursor = (cursor + ((lever & kLeverDown) ? 1 : span - 1)) % span;
    play_sound(ctx, base, kLineUpCursor);
  }
  int pair_starter = -1, pair_bench = -1;
  if (pressed & kEnter) {
    const gekko::u32 info = row_info(base, side, cursor);
    if (!info) {
      play_sound(ctx, base, kRefuseSound);
    } else if (pick < 0) {
      if (on(cursor) && paired(base, info)) {
        g_to_game[side] = ToGame::kLetPairGo;
      } else if (!on(cursor) && !may_come_on(base, info)) {
        play_sound(ctx, base, kRefuseSound);
      } else {
        pick = cursor;
        play_sound(ctx, base, kPickSound);
      }
    } else if (pick == cursor) {
      pick = -1;
      play_sound(ctx, base, kLetGoSound);
    } else if (on(pick) && on(cursor)) {
      play_sound(ctx, base, swap_match_starters(base, side, pick, cursor) ? kPickSound : kLetGoSound);
      pick = -1;
    } else if (!on(pick) && !on(cursor)) {  // another of the bench
      if (may_come_on(base, info)) {
        pick = cursor;
        play_sound(ctx, base, kPickSound);
      } else {
        play_sound(ctx, base, kRefuseSound);
      }
    } else {
      pair_starter = on(cursor) ? cursor : pick;
      pair_bench = on(cursor) ? pick : cursor;
      const gekko::u32 starter = row_info(base, side, pair_starter), bench = row_info(base, side, pair_bench);
      if (starter && !sent_off(base, starter) && !paired(base, starter) && may_come_on(base, bench) && base[kSubsLeft + s] > 0) {
        g_to_game[side] = ToGame::kPair;
      } else {
        play_sound(ctx, base, kRefuseSound);
      }
      pick = -1;
    }
  } else if ((pressed & kCancel) && pick >= 0) {
    pick = -1;
    play_sound(ctx, base, kLetGoSound);
  }
  base[kLineUpPick + s] = pick < 0 ? kNoPick : static_cast<gekko::u8>(pick);
  g_match_cursor[side] = cursor;
  g_cursor_ours[side] = true;
  if (g_to_game[side] == ToGame::kPair) {  // the game's ENTER on its bench, its starter chosen
    base[kLineUpState + s] = kChoosingBench;
    ppc::store_be<gekko::u16>(base + kStarterCursor + 2 * s, static_cast<gekko::u16>(pair_starter));
    ppc::store_be<gekko::u16>(base + kBenchCursor + 2 * s, static_cast<gekko::u16>(pair_bench - static_cast<int>(kStarters)));
    g_match_cursor[side] = pair_starter;
  } else if (g_to_game[side] == ToGame::kLetPairGo) {  // the game's ENTER on its starter
    base[kLineUpState + s] = kChoosingStarter;
    ppc::store_be<gekko::u16>(base + kStarterCursor + 2 * s, static_cast<gekko::u16>(cursor));
  }
  if (g_to_game[side] != ToGame::kNo)
    ppc::store_be<gekko::u16>(base + input + 8, static_cast<gekko::u16>(ppc::load_be<gekko::u16>(base + input + 8) | (pressed & kEnter)));
}

// After the game's frame: its state and cursors from ours, for the drawing
// (the starters' cursor kNoRow while ours is on the bench with no starter
// picked: no bar, fn_80197710).
void match_change_cursor_after(gekko::u8* base, int side) {
  if (!g_cursor_ours[side]) return;
  g_cursor_ours[side] = false;
  const gekko::u32 s = static_cast<gekko::u32>(side);
  const gekko::u8 state = base[kLineUpState + s];
  if (state != kChoosingStarter && state != kChoosingBench) {
    g_match_cursor[side] = -1;
    return;
  }
  const int cursor = g_match_cursor[side];
  if (cursor < 0) return;
  const int pick = base[kLineUpPick + s] == kNoPick ? -1 : base[kLineUpPick + s];
  if (g_to_game[side] == ToGame::kPair && state == kChoosingBench)  // not taken: back on the bench's player
    std::fprintf(stderr, "[vs4] change players: side %d pair not taken\n", side);
  if (cursor < static_cast<int>(kStarters)) {
    base[kLineUpState + s] = kChoosingStarter;
    ppc::store_be<gekko::u16>(base + kStarterCursor + 2 * s, static_cast<gekko::u16>(cursor));
  } else {
    base[kLineUpState + s] = kChoosingBench;
    ppc::store_be<gekko::u16>(base + kBenchCursor + 2 * s, static_cast<gekko::u16>(cursor - static_cast<int>(kStarters)));
    ppc::store_be<gekko::u16>(base + kStarterCursor + 2 * s,
                              pick >= 0 && pick < static_cast<int>(kStarters) ? static_cast<gekko::u16>(pick) : kNoRow);
  }
  g_to_game[side] = ToGame::kNo;
}

// The card of the foul a change stops for, counted for the change's screen
// as it is asked for (the change's screen shows it, and the game's ENTER
// and ours see it): its count +2 of the fouler's info (the player in the
// pitch's slot +0x162 of the ball), taken back as the game counts it
// (fn_80073A70, after the change) for the same info even if he went off
// for one of the bench (the card of one who stays: the newcomer's
// otherwise, the slot his now).
// With the game's card tallies on (r13-0x5B8C +0x31C5: its +4 red cards,
// +5 yellow ones, which the screen shows as the card by his name; a second
// yellow a red), they are counted too as fn_80073A70 does (the screen had
// no card by the one sent off: marked).
struct EarlyCard {
  gekko::u32 info = 0;
  int card = 0;
  bool sent_off = false;  // ... and his sent-off bit (+0xC 0x10) set for the screen
  gekko::u8 reds = 0, yellows = 0;  // his +4 and +5 before
};
EarlyCard g_early_card;

void count_card_early(gekko::u8* base) {
  g_early_card = {};
  const gekko::u32 ball = ppc::load_be<gekko::u32>(base + kMatchBall);
  const gekko::u32 players = ppc::load_be<gekko::u32>(base + kPitchPlayers);
  if (!ball || !players) return;
  const int card = static_cast<gekko::s8>(base[ball + 0x166]), slot = static_cast<gekko::s8>(base[ball + 0x162]);
  if (card <= 0 || card > 2 || slot < 0 || slot >= 22) return;
  const gekko::u32 player = ppc::load_be<gekko::u32>(base + players + 4u * static_cast<gekko::u32>(slot));
  const gekko::u32 info = player ? ppc::load_be<gekko::u32>(base + player + 0x1630) : 0;
  if (info < 0x80000000u || info >= 0x81800000u) return;
  base[info + 2] = static_cast<gekko::u8>(base[info + 2] + card);
  const bool sent = static_cast<gekko::s8>(base[info + 2]) >= 2 && !(base[info + 0xC] & 0x10u);
  if (sent) base[info + 0xC] = static_cast<gekko::u8>(base[info + 0xC] | 0x10u);
  g_early_card = {info, card, sent, base[info + 4], base[info + 5]};
  const gekko::u32 tallies = ppc::load_be<gekko::u32>(base + kR13 - 0x5B8C);
  if (tallies >= 0x80000000u && tallies < 0x81800000u && base[tallies + 0x31C5]) {
    if (card == 2) {
      ++base[info + 4];
    } else {
      ++base[info + 5];
      if (static_cast<gekko::s8>(base[info + 2]) >= 2) {
        base[info + 5] = static_cast<gekko::u8>(std::max(base[info + 5] - 2, 0));
        ++base[info + 4];
      }
    }
  }
  std::fprintf(stderr, "[vs4] change players: the foul's card (%d) counted for the screen, slot %d\n", card, slot);
}

// SUSPENSIONS: a person's team's player sent off is suspended for the
// team's next matches, 2 after a red card, 1 after a second yellow (yellow
// cards don't add up); the COM's teams' never. Kept in our spare memory
// (kSuspensions, so in save states): entries of 8 bytes, +0 the player
// (suspension_key; 0 a free entry), +4 the team's number,
// +5 the matches left. Forgotten on the main menu and the title (a new
// competition). Before a match the team plays its suspended players get the
// card game's bit (+0xC 0x08: the bench can't bring them on, the line-up
// lists them LAST), and a starter among them gives his place to the first
// of the bench who may come on (made as the line-up's end makes it,
// make_starters), the one of his position first; then our line-up before the
// match-up shows it (CHANGE PLAYERS only after Start: put in place after
// the match-up, fn_80192684). As the teams walk on the bit is put again (the
// match-up's set-up makes the squads anew) and the match counts as served.
// Not in a shoot-out alone, nor in the title's demo.
constexpr gekko::u32 kSuspensions = vs4_menus::kSuspensions, kSuspensionCount = 24, kSuspensionSize = 8;
// After them a word: the entries served in this match (a bit each), given
// back if it is quit and not counted (unserve_suspensions).
constexpr gekko::u32 kSuspensionsServed = kSuspensions + kSuspensionCount * kSuspensionSize;
constexpr gekko::u32 kMainMenuMode = 7, kTitleDemoMode = 2;
constexpr gekko::u8 kSuspendedBit = 0x08;

bool suspensions_apply(const gekko::u8* base) {
  return ppc::load_be<gekko::u32>(base + kMode) != kTitleDemoMode && !vs4_league::penalties();
}

// A player of the match (his record, in the match's copy of his side's
// squad, kMatchSquads) as kept: his record's place in the squad, plus 1 (the
// same for his team on either side, and in each match); 0 none.
gekko::u32 suspension_key(gekko::u32 record) {
  if (record < kMatchSquads || record >= kMatchSquads + 2 * kSquadSize) return 0;
  return (record - kMatchSquads) % kSquadSize + 1;
}

int matches_suspended(const gekko::u8* base, int team, gekko::u32 record) {
  const gekko::u32 key = suspension_key(record);
  for (gekko::u32 k = 0; k < kSuspensionCount; ++k) {
    const gekko::u32 at = kSuspensions + kSuspensionSize * k;
    if (key && ppc::load_be<gekko::u32>(base + at) == key && static_cast<gekko::s8>(base[at + 4]) == team) return base[at + 5];
  }
  return 0;
}

void suspend(gekko::u8* base, int team, gekko::u32 record, int matches) {
  const gekko::u32 key = suspension_key(record);
  if (!key) return;
  gekko::u32 free = 0;
  for (gekko::u32 k = 0; k < kSuspensionCount; ++k) {
    const gekko::u32 at = kSuspensions + kSuspensionSize * k;
    if (ppc::load_be<gekko::u32>(base + at) == key && static_cast<gekko::s8>(base[at + 4]) == team) {
      base[at + 5] = static_cast<gekko::u8>(std::max<int>(base[at + 5], matches));
      return;
    }
    if (!free && (!ppc::load_be<gekko::u32>(base + at) || !base[at + 5])) free = at;
  }
  if (!free) return;
  ppc::store_be<gekko::u32>(base + free, key);
  base[free + 4] = static_cast<gekko::u8>(team);
  base[free + 5] = static_cast<gekko::u8>(matches);
}

// The card the game counts now (fn_80073A70: the ball's +0x166 for the
// player in the pitch's slot +0x162), and whether he was sent off before.
struct CardWatch {
  gekko::u32 info = 0;
  int card = 0;
  bool was_off = false;
};
CardWatch watch_card(const gekko::u8* base) {
  const gekko::u32 ball = ppc::load_be<gekko::u32>(base + kMatchBall);
  const gekko::u32 players = ppc::load_be<gekko::u32>(base + kPitchPlayers);
  if (!ball || !players) return {};
  const int card = static_cast<gekko::s8>(base[ball + 0x166]), slot = static_cast<gekko::s8>(base[ball + 0x162]);
  if (card <= 0 || card > 2 || slot < 0 || slot >= 22) return {};
  const gekko::u32 player = ppc::load_be<gekko::u32>(base + players + 4u * static_cast<gekko::u32>(slot));
  const gekko::u32 info = player ? ppc::load_be<gekko::u32>(base + player + 0x1630) : 0;
  if (info < 0x80000000u || info >= 0x81800000u) return {};
  return {info, card, sent_off(base, info)};
}

void suspend_if_sent_off(gekko::u8* base, const CardWatch& watch) {
  if (!watch.info || watch.was_off || !sent_off(base, watch.info) || !suspensions_apply(base)) return;
  for (int side = 0; side < 2; ++side)
    for (gekko::u32 place = 0; place < kSquadInfoCount; ++place) {
      if (squad_info(base, side, place) != watch.info) continue;
      if (!human(base, side)) return;
      const gekko::u32 record = ppc::load_be<gekko::u32>(base + watch.info + 8);
      const int matches = watch.card == 2 ? 2 : 1;
      if (!record) return;
      suspend(base, side_team(base, side), record, matches);
      std::fprintf(stderr, "[vs4] suspended: %.12s (team %d) for %d match%s (%s)\n", reinterpret_cast<const char*>(base + record),
                   side_team(base, side), matches, matches == 1 ? "" : "es", watch.card == 2 ? "red card" : "second yellow");
      return;
    }
}

// A side's suspended players get the bit: true if one of them is on the pitch.
bool mark_suspended(gekko::u8* base, int side) {
  const int team = side_team(base, side);
  bool on_pitch = false;
  for (gekko::u32 place = 0; place < kSquadInfoCount; ++place) {
    const gekko::u32 info = squad_info(base, side, place);
    if (!info || !matches_suspended(base, team, ppc::load_be<gekko::u32>(base + info + 8))) continue;
    base[info + 0xC] |= kSuspendedBit;
    on_pitch |= (base[info + 0xC] & 0x80u) != 0;
  }
  return on_pitch;
}

// True if a starter gave his place.
bool apply_suspensions(ppc::Context& ctx, gekko::u8* base, int side, bool to_bench) {
  if (!suspensions_apply(base) || !human(base, side) || !mark_suspended(base, side) || !to_bench) return false;
  const int team = side_team(base, side);
  Starters starters = side_starters(base, side);
  std::vector<gekko::u32> taken;
  // The one of the bench: of the same position (the record's +0x14, low
  // bits: 0 a goalkeeper), else for one in the field one in the field
  // (a goalkeeper in his place took the team's goalkeeper off too).
  auto position = [&](gekko::u32 record) { return ppc::load_be<gekko::u32>(base + record + 0x14) & 3u; };
  for (Starter& starter : starters) {
    if (!matches_suspended(base, team, starter.person)) continue;
    const gekko::u32 wanted = position(starter.person);
    gekko::u32 best = 0;
    int best_rank = 3;
    for (gekko::u32 place = 0; place < kSquadInfoCount; ++place) {
      const gekko::u32 info = squad_info(base, side, place);
      if (!info || (base[info + 0xC] & 0xF8u) != 0x40u) continue;  // on the bench, and may come on
      const gekko::u32 record = ppc::load_be<gekko::u32>(base + info + 8);
      if (!record || std::find(taken.begin(), taken.end(), record) != taken.end()) continue;
      const gekko::u32 his = position(record);
      const int rank = his == wanted ? 0 : (wanted != 0 && his != 0) ? 1 : 2;
      if (rank < best_rank) best = record, best_rank = rank;
    }
    if (!best) continue;
    taken.push_back(best);
    starter.person = best;
  }
  const bool made = make_starters(ctx, base, side, starters);
  std::fprintf(stderr, "[vs4] suspensions: side %d's suspended starters to the bench (%s)\n", side, made ? "done" : "failed");
  return made;
}

// Each frame (lineup_frame): forgotten on the main menu and the title.
void suspensions_frame(gekko::u8* base) {
  const gekko::u32 mode = ppc::load_be<gekko::u32>(base + kMode);
  if (mode != kMainMenuMode && mode > kTitleDemoMode) return;
  for (gekko::u32 k = 0; k < kSuspensionCount; ++k)
    if (ppc::load_be<gekko::u32>(base + kSuspensions + kSuspensionSize * k)) {
      std::memset(base + kSuspensions, 0, kSuspensionCount * kSuspensionSize + 4);
      return;
    }
}

// As the teams walk on (once a match): the bit again, and the match served.
void serve_suspensions(gekko::u8* base) {
  if (!suspensions_apply(base)) return;
  const int teams[2] = {side_team(base, 0), side_team(base, 1)};
  gekko::u32 served = 0;
  for (int side = 0; side < 2; ++side)
    if (human(base, side) && mark_suspended(base, side))
      std::fprintf(stderr, "[vs4] suspensions: a suspended player of side %d on the pitch\n", side);
  for (gekko::u32 k = 0; k < kSuspensionCount; ++k) {
    const gekko::u32 at = kSuspensions + kSuspensionSize * k;
    const int team = static_cast<gekko::s8>(base[at + 4]);
    if (!ppc::load_be<gekko::u32>(base + at) || !base[at + 5] || (team != teams[0] && team != teams[1])) continue;
    --base[at + 5];
    served |= 1u << k;
    std::fprintf(stderr, "[vs4] suspension served: team %d's player %X, %d left\n", team, ppc::load_be<gekko::u32>(base + at) - 1, base[at + 5]);
  }
  ppc::store_be<gekko::u32>(base + kSuspensionsServed, served);
}

// A match quit and not counted (quit_frame): its suspensions not served.
void unserve_suspensions(gekko::u8* base) {
  const gekko::u32 served = ppc::load_be<gekko::u32>(base + kSuspensionsServed);
  for (gekko::u32 k = 0; k < kSuspensionCount; ++k)
    if (served & (1u << k)) ++base[kSuspensions + kSuspensionSize * k + 5];
  ppc::store_be<gekko::u32>(base + kSuspensionsServed, 0);
  if (served) std::fprintf(stderr, "[vs4] suspensions: the quit match's not served\n");
}


PPC_FUNC(fn_80073A70) {
  const EarlyCard early = g_early_card;
  g_early_card = {};
  gekko::u32 player = 0, now = 0;
  if (early.info) {
    base[early.info + 2] = static_cast<gekko::u8>(base[early.info + 2] - early.card);
    base[early.info + 4] = early.reds, base[early.info + 5] = early.yellows;
    if (early.sent_off) base[early.info + 0xC] = static_cast<gekko::u8>(base[early.info + 0xC] & ~0x10u);
    const gekko::u32 ball = ppc::load_be<gekko::u32>(base + kMatchBall);
    const gekko::u32 players = ppc::load_be<gekko::u32>(base + kPitchPlayers);
    const int slot = ball ? static_cast<gekko::s8>(base[ball + 0x162]) : -1;
    player = players && slot >= 0 && slot < 22 ? ppc::load_be<gekko::u32>(base + players + 4u * static_cast<gekko::u32>(slot)) : 0;
    now = player ? ppc::load_be<gekko::u32>(base + player + 0x1630) : 0;
    if (player && now != early.info && early.card == 1 && static_cast<gekko::s8>(base[early.info + 2]) + early.card < 2) {
      ppc::store_be<gekko::u32>(base + player + 0x1630, early.info);  // his card, not the newcomer's
      std::fprintf(stderr, "[vs4] change players: the card for the one gone off\n");
    } else {
      player = 0;
    }
  }
  const CardWatch watch = watch_card(base);
  __imp__fn_80073A70(ctx, base);
  suspend_if_sent_off(base, watch);
  if (player) ppc::store_be<gekko::u32>(base + player + 0x1630, now);
}

// The line-up's frame (fn_80193EAC): a side's lever left or right changes
// its formation (above) while the side may choose (kLineUpSides + 8 + side
// 0, its note's frames, + 2 * side, 0), with the cursor's sound; its cursor
// is free (above).
PPC_FUNC(fn_80193EAC) {
  if (pre_line_up_on(base))
    for (int side = 0; side < 2; ++side) {
      const gekko::u32 s = static_cast<gekko::u32>(side);
      if (!human(base, side) || base[kLineUpSides + 8 + s] || ppc::load_be<gekko::u16>(base + kLineUpSides + 2 * s)) continue;
      free_line_up(ctx, base, side);
      if (change_formation(base, side)) play_sound(ctx, base, kLineUpCursor);
    }
  __imp__fn_80193EAC(ctx, base);
}

// The starters' cursor bar (fn_80197710 from 80191574, r4 its row): none
// while the free cursor is on the bench and no starter is picked (kNoRow).
PPC_FUNC(fn_80197710) {
  if (ctx.lr == 0x80191578u) {  // the line-up's, the match's CHANGE PLAYERS (match_change_cursor_after)
    const int side = static_cast<gekko::s16>(ctx.gpr[3]) == 1 ? 1 : 0;
    if (ppc::load_be<gekko::u16>(base + kStarterCursor + 2u * static_cast<gekko::u32>(side)) == kNoRow) return;
  }
  __imp__fn_80197710(ctx, base);
}

void line_up_pick_bar(::ppc::Context& ctx, gekko::u8* base, const ::ppc::Context& entry, int side) {
  const gekko::u32 s = static_cast<gekko::u32>(side);
  const bool in_match = !pre_line_up_on(base) && ppc::load_be<gekko::u32>(base + kMatch) &&
                        !base[kChangeSides + 8 + s];
  if ((!pre_line_up_on(base) && !in_match) || !human(base, side) || (!in_match && base[kLineUpSides + 8 + s]) ||
      base[kLineUpPick + s] == kNoPick)
    return;
  const int pick = base[kLineUpPick + s];
  int row = pick;
  if (pick >= static_cast<int>(kStarters)) {
    row = pick - static_cast<int>(kStarters) - bench_top(base, side);
    if (row < 0 || row >= static_cast<int>(kBenchRows)) return;
  }
  ppc::store_be<gekko::u32>(base + kPickColour, kPickBar);
  const ::ppc::Context saved = ctx;
  ctx = entry;
  ctx.gpr[3] = s;
  ctx.gpr[4] = static_cast<gekko::u32>(row);
  ctx.gpr[5] = kPickColour;
  ctx.gpr[6] = 0;
  ctx.lr = 0;
  if (pick < static_cast<int>(kStarters)) __imp__fn_80197710(ctx, base);
  else __imp__fn_80197660(ctx, base);
  ctx = saved;
}


// The bench's cursor on the line-up screen (fn_80193EAC, r24 its halfword):
// "sth r8, 0(r24)" (80194114, r12 raw) and "sth r12, 0(r24)" (801941F0, r17
// raw: the next one when that player may not come on).
PPC_HOOK(Vs4LineUpBenchCursor) {
  ctx.gpr[8] = bench_cursor(base, static_cast<gekko::u32>(ctx.gpr[24]), static_cast<gekko::u32>(ctx.gpr[12]));
}
PPC_HOOK(Vs4LineUpBenchCursorNext) {
  ctx.gpr[12] = bench_cursor(base, static_cast<gekko::u32>(ctx.gpr[24]), static_cast<gekko::u32>(ctx.gpr[17]));
}

// Its starters (recomp.toml): the game's line-up (a suspension's) lets a
// side choose among its suspended players only (none here: no cursor, and
// ENTER took the first side's first place, the other side's change landing
// in the first side's squad). Before the match-up the cursor (r26 its
// halfword; r4 the count it runs over) runs over the eleven on the pitch, as
// at half time (fn_80192A3C), and ENTER takes the cursor's starter: in the
// side's order (r31 + 0xD0, a halfword a place from r23, side * 0x21) the
// cursor's place on the pitch (+0xC 0x80), as r11 as it is picked, as r0
// as it is paired with the bench's player and as r10 as a pairing is
// cancelled (the game looks again each time). Its count (r13-0x2F8, a byte
// a side) is set to eleven as the screen is set up (fn_80194A40 above).
// Its rows (fn_80190FE4, from the screen's drawing fn_80193B1C with r4 1):
// as a suspension's, a starter who is not suspended is drawn dim (all of
// them here: the side looked greyed out) and the cursor's row is found among
// the suspended players only (none: no cursor seen). Drawn as the half
// time's change of players (2), the starters are bright and the cursor's
// row the cursor's starter, as the cursor here runs (above).
constexpr gekko::u32 kRowsAsChange = 2;
PPC_HOOK(Vs4LineUpRows) {
  if (pre_line_up_on(base)) ctx.gpr[4] = kRowsAsChange;
}
// Its chart (fn_801981C8 from the screen's drawing, r8 3: each starter at
// his database's place) shows each at his +0x10's place (r8 1, the same
// spot on the screen), as the formation changed there gives (fit_starters).
constexpr gekko::u32 kChartByPlace = 1;
PPC_HOOK(Vs4LineUpChart) {
  if (pre_line_up_on(base)) ctx.gpr[8] = kChartByPlace;
}
PPC_HOOK(Vs4LineUpStarters) {
  if (pre_line_up_on(base)) ctx.gpr[4] = kStarters;
}
// The cursor's starter: its index in the order (r31 + 0xD0), -1 if none.
int line_up_starter(const gekko::u8* base, const ::ppc::Context& ctx) {
  const int first = static_cast<gekko::s16>(ctx.gpr[23]);
  const int cursor = static_cast<gekko::s16>(ppc::load_be<gekko::u16>(base + static_cast<gekko::u32>(ctx.gpr[26])));
  const gekko::u32 order = static_cast<gekko::u32>(ctx.gpr[31]) + 0xD0;
  int n = 0;
  for (int k = first; k < first + 0x20; ++k) {
    const int place = static_cast<gekko::s16>(ppc::load_be<gekko::u16>(base + order + 2u * static_cast<gekko::u32>(k)));
    const gekko::u32 info = place >= 0 && place < 2 * 0x21 ? ppc::load_be<gekko::u32>(base + kSquadInfos + 4u * static_cast<gekko::u32>(place)) : 0;
    if (info && (base[info + 0xC] & 0x80u) && n++ == cursor) return k;
  }
  return -1;
}
PPC_HOOK(Vs4LineUpStarterPicked) {
  if (!pre_line_up_on(base)) return;
  if (const int k = line_up_starter(base, ctx); k >= 0) ctx.gpr[11] = static_cast<gekko::u32>(k);
}
PPC_HOOK(Vs4LineUpStarterPaired) {
  if (!pre_line_up_on(base)) return;
  if (const int k = line_up_starter(base, ctx); k >= 0) ctx.gpr[0] = static_cast<gekko::u32>(k);
}
PPC_HOOK(Vs4LineUpStarterCancelled) {
  if (!pre_line_up_on(base)) return;
  if (const int k = line_up_starter(base, ctx); k >= 0) ctx.gpr[10] = static_cast<gekko::u32>(k);
}

bool walk_on(const gekko::u8* base) {
  const gekko::u32 state = ppc::load_be<gekko::u32>(base + kPlayState);
  return ppc::load_be<gekko::u32>(base + kMatch) && (state == kCircleState || state == kVersusState);
}

// A person's player sent off at a foul (red, or a second yellow: the ball's
// +0x166 for the player in the pitch's slot +0x162, not counted yet): before
// its free kick or penalty CHANGE PLAYERS comes for his side, as if he had
// asked for it (the wish's path in lineup_frame, the same frame: it counts
// the card for the screen, count_card_early, so he is shown sent off).

// The side whose person's player this foul sends off, or -1.
int red_card_side(const gekko::u8* base) {
  const gekko::u32 ball = ppc::load_be<gekko::u32>(base + kMatchBall);
  const gekko::u32 players = ppc::load_be<gekko::u32>(base + kPitchPlayers);
  if (!ball || !players) return -1;
  const int card = static_cast<gekko::s8>(base[ball + 0x166]), slot = static_cast<gekko::s8>(base[ball + 0x162]);
  if (card <= 0 || card > 2 || slot < 0 || slot >= 22) return -1;
  const gekko::u32 player = ppc::load_be<gekko::u32>(base + players + 4u * static_cast<gekko::u32>(slot));
  const gekko::u32 info = player ? ppc::load_be<gekko::u32>(base + player + 0x1630) : 0;
  if (info < 0x80000000u || info >= 0x81800000u || sent_off(base, info)) return -1;
  if (static_cast<gekko::s8>(base[info + 2]) + card < 2) return -1;  // a first yellow
  const gekko::u32 side = ppc::load_be<gekko::u32>(base + player + 8);
  return side < 2 && human(base, static_cast<int>(side)) ? static_cast<int>(side) : -1;
}

// Before the wish's (lineup_frame): a sent-off player's person's wish.
void red_card_frame(gekko::u8* base, gekko::u32 state, gekko::u32 request) {
  if ((request != kFreeKick && request != kPenaltyKick) || ppc::load_be<gekko::u32>(base + kInPlay) != 0 || !in_play(state) ||
      vs4_league::penalties() || vs4_instant_replay_on())
    return;
  const int side = red_card_side(base);
  if (side < 0) return;
  ppc::store_be<gekko::u32>(base + kInPlay, static_cast<gekko::u32>(side) + 1);
  std::fprintf(stderr, "[vs4] red card for player %d's side: CHANGE PLAYERS before the %s\n", side + 1,
               request == kFreeKick ? "free kick" : "penalty");
}

void lineup_frame(gekko::u8* base) {
  suspensions_frame(base);
  const gekko::u32 state = ppc::load_be<gekko::u32>(base + kPlayState);
  const gekko::u32 request = ppc::load_be<gekko::u32>(base + kPlayRequest);
  red_card_frame(base, state, request);
  gekko::u32 lineup = ppc::load_be<gekko::u32>(base + kLineup);
  if (state == kNoPlayState || !ppc::load_be<gekko::u32>(base + kMatch)) {
    lineup = kLineupNone;
    base[kSquadsDone] = 0;
    if (!pre_line_up_on(base)) ppc::store_be<gekko::u32>(base + kBenchTop, 0);
  } else if (walk_on(base) && !base[kSquadsDone]) {
    if (g_squads.load(std::memory_order_relaxed) == 1) complete_squads(base);
    serve_suspensions(base);
    base[kSquadsDone] = 1;
  }
  if (walk_on(base)) {
    ppc::store_be<gekko::u32>(base + kPreLineUp, 0);
    ppc::store_be<gekko::u32>(base + kPreLineUpNext, 0);
    g_line_up_starters[0].reset(), g_line_up_starters[1].reset();
  }
  if (lineup == kLineupNone && walk_on(base) && !vs4_league::penalties() && line_up_on_start() && !vs4_random_menu::on() && !vs4_scenario::on()) {
    for (int player = 0; player < 2; ++player)
      if (human(base, player) && (pressed(base, player) & kStart)) {
        lineup = static_cast<gekko::u32>(player) + 1;
        break;
      }
  }
  if ((lineup == 1 || lineup == 2) && state != kKickOffState && request == kKickOffState) {
    ppc::store_be<gekko::u16>(base + kSwitchPerson, static_cast<gekko::u16>(lineup - 1));
    ppc::store_be<gekko::u32>(base + kPlayRequest, kMemberChange);
    lineup = kLineupOn;
  } else if (lineup == kLineupOn && state == kMemberChange && request == kLatterHalfStart) {
    ppc::store_be<gekko::u32>(base + kPlayRequest, kKickOffState);
    lineup = kLineupKickOff;
  } else if ((lineup == 1 || lineup == 2) && !walk_on(base)) {
    lineup = kLineupNone;
  }
  ppc::store_be<gekko::u32>(base + kLineup, lineup);

  // During the match.
  gekko::u32 wish = ppc::load_be<gekko::u32>(base + kInPlay);
  const gekko::u32 resume = ppc::load_be<gekko::u32>(base + kInPlayResume);
  if (state == kNoPlayState || !ppc::load_be<gekko::u32>(base + kMatch)) {
    wish = 0;
    std::memset(base + kSubsUsed, 0, 5);  // a new match
    ppc::store_be<gekko::u32>(base + kExtraTime, 0);
  }
  else if ((wish == 0 || wish == 1 || wish == 2) && in_play(state)) {
    // (Start in a match opens the options menu: its CHANGE PLAYERS comes as
    // g_menu_change, the player's number + 1.)
    const int menu_change = g_menu_change.exchange(0, std::memory_order_relaxed);
    for (int player = 0; player < 2; ++player)
      if (human(base, player) && ((pressed(base, player) & kStart) || menu_change == player + 1)) {
        wish = wish == 0 ? static_cast<gekko::u32>(player) + 1 : 0;
        break;
      }
  }
  if ((wish == 1 || wish == 2) && !in_play(state)) wish = 0;  // half time, the end: its own
  if ((wish == 1 || wish == 2) &&
      ((request >= kThrowIn && request <= kPenaltyKick) ||
       (request == kKickOffState && (state == kGoalState || state == kReplayState)))) {
    ppc::store_be<gekko::u32>(base + kInPlayResume, request);
    if (request == kFreeKick || request == kPenaltyKick) count_card_early(base);
    ppc::store_be<gekko::u16>(base + kSwitchPerson, static_cast<gekko::u16>(wish - 1));
    ppc::store_be<gekko::u32>(base + kPlayRequest, kMemberChange);
    wish = kInPlayOn;
  } else if (wish == kInPlayOn && state == kMemberChange && request == kLatterHalfStart) {
    wish = kInPlayScene;  // the substitutes' walk-on first (it asks for the stoppage's state)
  } else if (wish == kInPlayResuming && state == resume) {
    wish = 0;
  }
  ppc::store_be<gekko::u32>(base + kInPlay, wish);
}

// The match's upper display (fn_8016F9A0: score, clock): below the clock,
// while a person's change of players waits for the next stoppage.
PPC_FUNC(fn_8016F9A0) {
  if (!hud_hidden(kHudScoreboard)) __imp__fn_8016F9A0(ctx, base);
  const gekko::u32 wish = ppc::load_be<gekko::u32>(base + kInPlay);
  if (wish == 1 || wish == 2) {
    char text[48];
    std::snprintf(text, sizeof text, "CHANGE PLAYERS AT THE NEXT STOPPAGE (%d LEFT)", substitutions_left(base, static_cast<int>(wish) - 1));
    hint_line(ctx, base, text, 64.0);
  }
}

// The marker (1.4, test builds only: VS4E_MARKER): a black box of a match's last
// kMarkFrames frames - each frame's controls as the game read them
// (fn_8003C1CC: its buffers at kInputArea), the own buttons latched with
// them (OwnButtons) and a line of what the game was doing (as the frame
// began) - with a snapshot of the whole state every kSnapshotEvery frames
// in play (save_states.h). vs4_mark (F8, or the right stick pressed) has
// them written to a folder: state.bin (a save state for --load-state, see
// kMarkBefore), input.bin (the frames) and
// log.txt (their lines). VS4E_MARK_REPLAY=<folder> with --load-state
// <folder>/state.bin plays the frames' controls again from the state and
// prints its own lines ([mark], every second and from the first that
// differs from the recorded one).
#ifdef VS4E_MARKER
constexpr bool kMarker = true;
#else
constexpr bool kMarker = false;  // (not built: test builds only, VS4E_MARKER)
#endif
constexpr gekko::u32 kInputArea = 0x8047D220, kInputSize = 0x1A0;
// A replay from a state is the same as the match for some seconds (the
// guest's threads are not timed exactly the same; measured 10 s and 11 s),
// so the state written is one kMarkBefore to kMarkBefore + kSnapshotEvery
// frames before the mark (the player marks a moment just after it).
constexpr unsigned kMarkFrames = 1800, kSnapshotEvery = 300, kMarkBefore = 300, kMarkLine = 400;
struct MarkFrame {
  unsigned long long frame = 0;
  gekko::u8 input[kInputSize];
  OwnButtons own[2];
  char line[kMarkLine];
};
constexpr char kMarkMagic[8] = {'V', 'S', '4', 'M', 'A', 'R', 'K', '3'};  // 3: longer lines (the runs)
std::vector<MarkFrame> g_mark_ring;  // kMarkFrames, g_mark_next the next to write
std::size_t g_mark_next = 0, g_mark_count = 0;
unsigned long long g_mark_frame = 0;  // the frames whose controls were read
unsigned long long g_mark_snap_at = 0;
bool g_mark_in_match = false;
std::atomic<bool> g_mark_wanted{false};
std::mutex g_mark_mutex;  // guards g_mark_dir
std::string g_mark_dir;
struct MarkReplay {
  std::vector<MarkFrame> frames;
  std::vector<gekko::u8> gameplay;  // host.bin
  unsigned long long tag = 0;  // the state's frame
  int loads = 0;               // save_states::loads() when it was seen
  bool on = false, differs = false;
  std::size_t at = 0;
};
MarkReplay g_mark_replay;

// The gameplay's own state (the host's, outside guest memory: the player
// switch, the action buffer, the through pass, the runs), with each
// snapshot: a replay from a mark's state starts with it too (host.bin).
template <class F>
void gameplay_state(F&& io) {
  io(g_own);
  io(g_switch_hold);
  io(g_switch_kept);
  io(g_switch_frames);
  io(g_buffers);
  io(g_actions_before);
  io(g_live_touch);
  io(g_live_touch_keeper);
  io(g_kicked_at);
  io(g_ended_at);
  io(g_kinds_before);
  io(g_played_at);
  io(g_buffer_frame);
  io(g_touch_before);
  io(g_ball_before);
  io(g_run);
  io(g_chase);
  io(g_through);
  io(g_one_two);
  io(g_place_before);
  io(g_pace);
  io(g_meeting);
  io(g_arrow_as_controlled);
  io(g_y_wait);
  io(g_y_from);
  io(g_pass_retry);
}
std::vector<gekko::u8> gameplay_take() {
  std::vector<gekko::u8> out;
  gameplay_state([&](auto& v) {
    static_assert(std::is_trivially_copyable_v<std::remove_reference_t<decltype(v)>>);
    const auto* p = reinterpret_cast<const gekko::u8*>(&v);
    out.insert(out.end(), p, p + sizeof v);
  });
  return out;
}
bool gameplay_put(const std::vector<gekko::u8>& in) {
  std::size_t size = 0;
  gameplay_state([&](auto& v) { size += sizeof v; });
  if (in.size() != size) return false;
  std::size_t at = 0;
  gameplay_state([&](auto& v) {
    std::memcpy(&v, in.data() + at, sizeof v);
    at += sizeof v;
  });
  return true;
}
std::vector<std::pair<unsigned long long, std::vector<gekko::u8>>> g_mark_gameplay;  // by snapshot tag

void mark_line(gekko::u8* base, char* out) {
  const gekko::u32 state = ppc::load_be<gekko::u32>(base + kPlayState);
  const gekko::u32 ball = ppc::load_be<gekko::u32>(base + kMatchBall), touches = ppc::load_be<gekko::u32>(base + kTouches);
  const gekko::u32 players = ppc::load_be<gekko::u32>(base + kPitchPlayers);
  const int touch = touches ? static_cast<gekko::s8>(base[touches + 0x204]) : -2;
  char clock[17] = {};
  for (int i = 0; i < 16; ++i) {
    const char c = static_cast<char>(base[kClockText + static_cast<gekko::u32>(i)]);
    if (!c) break;
    clock[i] = c >= 0x20 && c < 0x7F ? c : '.';
  }
  int n = std::snprintf(out, kMarkLine, "st%u [%s] ball %.1f %.1f %.1f t%d", state, clock, ball ? load_float(base + ball + 0x38) : 0.0f,
                        ball ? load_float(base + ball + 0x3C) : 0.0f, ball ? load_float(base + ball + 0x40) : 0.0f, touch);
  for (int person = 0; person < 2 && n > 0 && n < static_cast<int>(kMarkLine); ++person) {
    const gekko::u32 p = ppc::load_be<gekko::u32>(base + kPersons + 4u * static_cast<gekko::u32>(person));
    const int now = p ? static_cast<gekko::s8>(base[p + 0xA]) : -1;
    const gekko::u32 player = players && now >= 0 && now < 22 ? ppc::load_be<gekko::u32>(base + players + 4u * static_cast<gekko::u32>(now)) : 0u;
    const gekko::u32 block = player ? ppc::load_be<gekko::u32>(base + player + kActionBlock) : 0u;
    const gekko::u32 pad = kPads + kPadSize * static_cast<gekko::u32>(person);
    const ActionBuffer& b = g_buffers[person];
    const OwnButtons& own = g_own[person];
    const ThroughPass& th = g_through[person];
    const float d = player && ball ? std::hypot(load_float(base + player + 0x1320) - load_float(base + ball + 0x38),
                                                load_float(base + player + 0x1328) - load_float(base + ball + 0x40)) : -1.0f;
    n += std::snprintf(out + n, kMarkLine - static_cast<std::size_t>(n),
                       " | P%d c%d d%.1f h%04X p%04X a%u/%u/%u buf%X:%d>%d g%u o%u%u%u%u%u th%d:%u%s%u%s", person + 1, now, d,
                       ppc::load_be<gekko::u16>(base + pad + 4), ppc::load_be<gekko::u16>(base + pad + 8), block ? base[block + kActionChosen] : 0u,
                       block ? ppc::load_be<gekko::u16>(base + block + 0x2E) : 0u, block ? ppc::load_be<gekko::u16>(base + block + 0x30) : 0u,
                       b.button, b.from, b.to, b.giving, own.switch_presses ? 1u : 0u, own.through_presses ? 1u : 0u, own.through_high ? 1u : 0u,
                       own.keeper_held ? 1u : 0u, own.switch_held ? 1u : 0u, th.slot, th.hold, th.holding ? "h" : "", th.giving, th.taken ? "t" : "");
  }
  // Our runs (g_run): the slot, r on / s sprinting / a arrow / o ends past
  // the offside line, his animation's rate, his place and his run's point.
  for (int s = 0; s < 22 && n > 0 && n < static_cast<int>(kMarkLine); ++s) {
    const Run& r = g_run[s];
    if (!r.on && !r.sprinting) continue;
    const gekko::u32 pl = player_of(base, s);
    n += std::snprintf(out + n, kMarkLine - static_cast<std::size_t>(n), " | run%d %s%s%s%s x%.2f at %.1f %.1f to %.1f %.1f", s, r.on ? "r" : "",
                       r.sprinting ? "s" : "", r.arrow ? "a" : "", r.offside_stop ? "o" : "", pl ? load_float(base + pl + 0x10C) : 0.0f,
                       pl ? load_float(base + pl + 0x1320) : 0.0f, pl ? load_float(base + pl + 0x1328) : 0.0f, r.x, r.z);
  }
}

// After the game read its controls (fn_8003C1CC, its main loop's frame).
void marker_controls(gekko::u8* base) {
  ++g_mark_frame;
  MarkReplay& r = g_mark_replay;
  const MarkFrame* replayed = nullptr;
  if (r.on) {
    while (r.at < r.frames.size() && r.frames[r.at].frame < g_mark_frame) ++r.at;
    if (r.at < r.frames.size() && r.frames[r.at].frame == g_mark_frame) {
      replayed = &r.frames[r.at];
      std::memcpy(base + kInputArea, replayed->input, kInputSize);
      for (int i = 0; i < 2; ++i) g_own[i] = replayed->own[i];
    } else {
      r.on = false;
      std::fprintf(stderr, "[mark] replay ended at frame %llu%s\n", g_mark_frame, r.differs ? "" : " (all lines as recorded)");
    }
  }
  if (!replayed) {
    for (int i = 0; i < 2; ++i) {
      static unsigned through_seen[2];
      const unsigned through = g_through_presses[i].load(std::memory_order_acquire);
      OwnButtons& o = g_own[i];
      o.switch_presses += g_switch_presses[i].exchange(0, std::memory_order_relaxed);
      o.through_presses += through - through_seen[i];
      through_seen[i] = through;
      o.through_high = g_through_high[i].load(std::memory_order_relaxed);
      o.keeper_held = g_keeper_held[i].load(std::memory_order_relaxed);
      o.switch_held = g_switch_held[i].load(std::memory_order_relaxed);
    }
  }
  if (!kMarker) return;
  if (g_mark_ring.empty()) g_mark_ring.resize(kMarkFrames);
  MarkFrame& f = g_mark_ring[g_mark_next];
  g_mark_next = (g_mark_next + 1) % kMarkFrames;
  g_mark_count = std::min<std::size_t>(g_mark_count + 1, kMarkFrames);
  f.frame = g_mark_frame;
  std::memcpy(f.input, base + kInputArea, kInputSize);
  f.own[0] = g_own[0];
  f.own[1] = g_own[1];
  mark_line(base, f.line);
  if (replayed) {
    const bool differs = std::strcmp(f.line, replayed->line) != 0;
    if (differs && !r.differs) std::fprintf(stderr, "[mark] f%llu differs, recorded: %s\n", g_mark_frame, replayed->line);
    r.differs |= differs;
    if (differs || g_mark_frame % 60 == 0) std::fprintf(stderr, "[mark] f%llu %s\n", g_mark_frame, f.line);
  }
}

PPC_FUNC(fn_8003C1CC) {
  __imp__fn_8003C1CC(ctx, base);
  marker_controls(base);
}

void mark_write() {
  std::string dir;
  {
    std::lock_guard lock(g_mark_mutex);
    dir = g_mark_dir;
  }
  auto frames = std::make_shared<std::vector<MarkFrame>>();
  frames->reserve(g_mark_count);
  for (std::size_t i = 0; i < g_mark_count; ++i)
    frames->push_back(g_mark_ring[(g_mark_next + kMarkFrames - g_mark_count + i) % kMarkFrames]);
  auto state = std::make_shared<std::vector<gekko::u8>>();
  unsigned long long tag = 0;
  if (frames->empty() || !save_states::copy_snapshot(g_mark_frame > kMarkBefore + kSnapshotEvery ? g_mark_frame - kMarkBefore - kSnapshotEvery : 0, state.get(), &tag)) state->clear();
  auto gameplay = std::make_shared<std::vector<gekko::u8>>();
  for (const auto& [at, blob] : g_mark_gameplay)
    if (at == tag) *gameplay = blob;
  std::fprintf(stderr, "[mark] frame %llu: %zu frames, state of frame %llu\n", g_mark_frame, frames->size(), state->empty() ? 0ull : tag);
  std::thread([dir, frames, state, tag, gameplay] {
    std::error_code ec;
    const std::filesystem::path folder = os::utf8_path(dir);
    std::filesystem::create_directories(folder, ec);
    if (!gameplay->empty()) std::ofstream(folder / "host.bin", std::ios::binary).write(reinterpret_cast<const char*>(gameplay->data()), static_cast<std::streamsize>(gameplay->size()));
    if (!state->empty()) std::ofstream(folder / "state.bin", std::ios::binary).write(reinterpret_cast<const char*>(state->data()), static_cast<std::streamsize>(state->size()));
    {
      std::ofstream out(folder / "input.bin", std::ios::binary);
      const unsigned long long count = frames->size();
      out.write(kMarkMagic, sizeof kMarkMagic);
      out.write(reinterpret_cast<const char*>(&tag), sizeof tag);
      out.write(reinterpret_cast<const char*>(&count), sizeof count);
      out.write(reinterpret_cast<const char*>(frames->data()), static_cast<std::streamsize>(count * sizeof(MarkFrame)));
    }
    std::ofstream log(folder / "log.txt");
    log << "# frame: state [clock] ball x y z, last touch | per player: c controlled, d his distance to the ball, h held, p pressed,\n"
           "# a action/+2E/+30, buf button:from>to, g giving, o own buttons (switch press, Y press, Y high, keeper held, switch held),\n"
           "# th through pass: kicker:frames held (h holding) frames given (t taken)\n"
           "# run<slot> our run: r on, s sprinting, a arrow, o ends past the offside line; x his animation's rate, at his place, to its point\n";
    if (!state->empty()) log << "# state.bin is frame " << tag << "\n";
    for (const MarkFrame& f : *frames) log << "f" << f.frame << " " << f.line << "\n";
    std::fprintf(stderr, "[mark] written to %s\n", dir.c_str());
  }).detach();
}

// At the top of the game's frame, after save_states::frame_point().
void marker_frame(gekko::u8* base) {
  if (!kMarker) return;
  if (save_states::snapshot_taken()) {
    save_states::tag_snapshot(g_mark_frame);
    if (g_mark_gameplay.size() > save_states::kSnapshots) g_mark_gameplay.erase(g_mark_gameplay.begin());
    g_mark_gameplay.emplace_back(g_mark_frame, gameplay_take());
  }
  MarkReplay& r = g_mark_replay;
  if (static bool read = false; !read) {
    read = true;
    if (const char* dir = std::getenv("VS4E_MARK_REPLAY")) {
      std::ifstream in(os::utf8_path(std::string(dir)) / "input.bin", std::ios::binary);
      char magic[8] = {};
      unsigned long long count = 0;
      in.read(magic, sizeof magic);
      in.read(reinterpret_cast<char*>(&r.tag), sizeof r.tag);
      in.read(reinterpret_cast<char*>(&count), sizeof count);
      if (in && std::memcmp(magic, kMarkMagic, sizeof magic) == 0 && count <= kMarkFrames) {
        r.frames.resize(count);
        in.read(reinterpret_cast<char*>(r.frames.data()), static_cast<std::streamsize>(count * sizeof(MarkFrame)));
      }
      if (!in) r.frames.clear();
      std::ifstream host(os::utf8_path(std::string(dir)) / "host.bin", std::ios::binary);
      r.gameplay.assign(std::istreambuf_iterator<char>(host), std::istreambuf_iterator<char>());
      std::fprintf(stderr, "[mark] replay: %zu frames from frame %llu\n", r.frames.size(), r.tag);
    }
  }
  if (!r.frames.empty() && save_states::loads() > r.loads) {
    r.loads = save_states::loads();
    g_mark_frame = r.tag;
    if (!r.gameplay.empty() && !gameplay_put(r.gameplay)) std::fprintf(stderr, "[mark] host.bin of another build: not put back\n");
    r.on = true;
    r.differs = false;
    r.at = 0;
  }
  const bool match = ppc::load_be<gekko::u32>(base + kMatch) && ppc::load_be<gekko::u32>(base + kMode) != 2;
  if (!match) {
    if (g_mark_in_match) {
      save_states::drop_snapshots();
      g_mark_gameplay.clear();
    }
    g_mark_in_match = false;
  } else if (in_play(ppc::load_be<gekko::u32>(base + kPlayState))) {
    // The first soon after the match begins, then every kSnapshotEvery.
    if (!g_mark_in_match) {
      g_mark_snap_at = g_mark_frame + 60 - kSnapshotEvery;
      save_states::prepare_snapshots();
    }
    g_mark_in_match = true;
    if (!r.on && g_mark_frame - g_mark_snap_at >= kSnapshotEvery && !save_states::busy() && !save_states::snapshotting()) {
      save_states::request_snapshot();
      g_mark_snap_at = g_mark_frame;
    }
  }
  if (g_mark_wanted.exchange(false)) mark_write();
}

void vs4_mark(const std::string& dir) {
  {
    std::lock_guard lock(g_mark_mutex);
    g_mark_dir = dir;
  }
  g_mark_wanted = true;
}

// The options menu of a match (Game::match_options, the host's threads).
app::Game::MatchOptions vs4_match_options(const gekko::u8* base) {
  app::Game::MatchOptions o;
  const gekko::u32 state = ppc::load_be<gekko::u32>(base + kPlayState);
  // (Not the title's demo.)
  if (!ppc::load_be<gekko::u32>(base + kMatch) || !in_play(state) || ppc::load_be<gekko::u32>(base + kMode) == 2) return o;
  o.in_match = true;
  o.person[0] = human(base, 0);
  o.person[1] = human(base, 1);
  const gekko::u32 wish = ppc::load_be<gekko::u32>(base + kInPlay);
  o.change_players = (o.person[0] || o.person[1]) && (wish == 0 || wish == 1 || wish == 2) && !vs4_league::penalties();
  o.change_wished = wish == 1 || wish == 2;
  o.replaying = vs4_instant_replay_on();
  o.instant_replay = !o.replaying && instant_replay_allowed(base);
  return o;
}
void vs4_change_players(int player) { g_menu_change.store(player + 1, std::memory_order_relaxed); }

// The change's end (fn_80072E20): its substitutions counted; the match's
// display made again before a set piece (a kick-off makes it itself), and
// the crowd's scene put back. The crowd's keeper (fn_8010B228, each frame of
// a match) chooses what the crowd sings and shouts by its scene (a word at
// 805E3F80: 3 the ball in play); the change sets it quiet (0x18), and only
// the next kick of the ball changed it again: the set piece was silent for
// as long as it was held. Its scene as the change began is kept for it.
constexpr gekko::u32 kCrowdScene = 0x805E3F80, kCrowdSceneKept = kClockText + 0xCC;
PPC_FUNC(fn_80072E20) {
  count_substitutions(base);
  __imp__fn_80072E20(ctx, base);
  if (ppc::load_be<gekko::u32>(base + kInPlay) == kInPlayResuming && ppc::load_be<gekko::u32>(base + kInPlayResume) != kKickOffState) {
    const ::ppc::Context saved = ctx;
    ctx.lr = 0;
    fn_8016F6A4(ctx, base);
    ppc::store_be<gekko::u32>(base + kCrowdScene, ppc::load_be<gekko::u32>(base + kCrowdSceneKept));
    ctx = saved;
  }
}

// The substitutes' walk-on after a change at a stoppage: the game's, of the
// second half's start (state 17, PMD_LatterHalfStart: entry fn_800711B4,
// update fn_80070FC0, end fn_80070F58), shows each side of a person that
// brought on players (the change's pairs: 3 words per side at 80618490, 8
// apart, -2 none; sides 0x28 apart) at the touchline, the official beside
// them and the pairs listed below, three seconds a side (Start or a pass
// ends it). It also refreshes the players' stamina, places them for the
// kick-off (fn_8006C7A0), gives the referee the ball (the update) and, at
// its end, turns the half (the flags' 0x20000, the sides' ends), and shows
// the "Half time" title and the game statistics: none of that here, the
// stoppage's set piece (or the kick-off after a goal) comes after it.
// Without a person's substitution it ends at once.
constexpr gekko::u32 kPairs = 0x80618490, kPlayers = kR13 - 0x998, kKickOffCamera = 0x8061836C;
bool g_scene_entry = false;

// The pairs none, as the half time's entry (fn_800717D8) has them.
void clear_pairs(gekko::u8* base) {
  for (gekko::u32 side = 0; side < 2; ++side)
    for (gekko::u32 k = 0; k < 6; ++k) ppc::store_be<gekko::u32>(base + kPairs + 0x28 * side + 4 * k, 0xFFFFFFFEu);
}

int pairs(const gekko::u8* base, int side) {
  int n = 0;
  for (gekko::u32 k = 0; k < 3; ++k)
    n += static_cast<gekko::s32>(ppc::load_be<gekko::u32>(base + kPairs + 0x28u * static_cast<gekko::u32>(side) + 8 * k)) != -2;
  return n;
}
bool scene_shown(const gekko::u8* base, int side) {
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
  return pairs(base, side) > 0 && ppc::load_be<gekko::u32>(base + match + (side == 0 ? 0x48u : 0x60u)) == 1;
}

PPC_FUNC(fn_800711B4) {
  if (ppc::load_be<gekko::u32>(base + kInPlay) != kInPlayScene) {
    __imp__fn_800711B4(ctx, base);
    return;
  }
  // The stamina it refreshes kept (each player's +0x2C and +0x34).
  gekko::u32 stamina[22][2];
  const gekko::u32 players = ppc::load_be<gekko::u32>(base + kPlayers);
  auto stats = [&](int i) { return ppc::load_be<gekko::u32>(base + ppc::load_be<gekko::u32>(base + players + 4u * static_cast<gekko::u32>(i)) + 0x162C); };
  for (int i = 0; i < 22; ++i)
    for (int k = 0; k < 2; ++k) stamina[i][k] = ppc::load_be<gekko::u32>(base + stats(i) + 0x2C + 8u * static_cast<gekko::u32>(k));
  g_scene_entry = true;
  __imp__fn_800711B4(ctx, base);
  g_scene_entry = false;
  {  // the half time's game statistics (panel 8, fn_80176820) away; its layout is let go at the end (fn_801756D4)
    const ::ppc::Context saved = ctx;
    ctx.lr = 0;
    ctx.gpr[3] = 8;
    fn_8011BF84(ctx, base);
    ctx = saved;
  }
  for (int i = 0; i < 22; ++i)
    for (int k = 0; k < 2; ++k) ppc::store_be<gekko::u32>(base + stats(i) + 0x2C + 8u * static_cast<gekko::u32>(k), stamina[i][k]);
  if (!scene_shown(base, 0) && !scene_shown(base, 1)) ppc::store_be<gekko::u32>(base + kPlayTimer, 0);
}
// The kick-off's places: not for the walk-on after a change, nor at the
// end of a line-up before the match-up (line_up_first).
PPC_FUNC(fn_8006C7A0) {
  if (g_scene_entry) return;
  if (line_up_first(base, static_cast<gekko::u32>(ctx.lr))) {
    ppc::store_be<gekko::u32>(base + kPreLineUpNext, 0);
    return;
  }
  __imp__fn_8006C7A0(ctx, base);
}
// The half time's title (panel 5, started by fn_80175B58): not over the
// walk-on after a change.
PPC_FUNC(fn_8011BB54) {
  if (g_scene_entry && static_cast<gekko::u32>(ctx.lr) == 0x80175BCCu) return;
  __imp__fn_8011BB54(ctx, base);
}
// The statistics' figures and their panel's motion, each frame (from the
// half time's display, fn_8017571C): not in the walk-on after a change.
PPC_FUNC(fn_80176788) {
  if (static_cast<gekko::u32>(ctx.lr) == 0x80175738u && ppc::load_be<gekko::u32>(base + kInPlay) == kInPlayScene) return;
  __imp__fn_80176788(ctx, base);
}

PPC_FUNC(fn_80070FC0) {
  if (ppc::load_be<gekko::u32>(base + kInPlay) != kInPlayScene) {
    __imp__fn_80070FC0(ctx, base);
    return;
  }
  const ::ppc::Context saved = ctx;
  ctx.lr = 0;
  // Both sides': the second's at half the time.
  if (pairs(base, 0) > 0 && pairs(base, 1) > 0 && static_cast<gekko::s32>(ppc::load_be<gekko::u32>(base + kPlayTimer)) == 0xB4) {
    ctx.gpr[3] = 1;
    fn_80129880(ctx, base);
    ctx.gpr[3] = static_cast<gekko::u32>(static_cast<gekko::s16>((ctx.gpr[3] & 0xFF) + 4));
    ctx.gpr[4] = static_cast<gekko::u32>(pairs(base, 1) + 2);
    fn_801202FC(ctx, base);
  }
  fn_80077288(ctx, base);
  if (static_cast<gekko::s8>(ctx.gpr[3] & 0xFF) != 0) ppc::store_be<gekko::u32>(base + kPlayTimer, 0);
  if (static_cast<gekko::s32>(ppc::load_be<gekko::u32>(base + kPlayTimer)) <= 0) {
    fn_8008E0F4(ctx, base);
    ppc::store_be<gekko::u32>(base + kPlayRequest, ppc::load_be<gekko::u32>(base + kInPlayResume));
    ppc::store_be<gekko::u32>(base + kInPlay, kInPlayResuming);
  }
  ctx = saved;
}

PPC_FUNC(fn_80070F58) {
  if (ppc::load_be<gekko::u32>(base + kInPlay) != kInPlayResuming) {
    __imp__fn_80070F58(ctx, base);
    return;
  }
  ppc::store_be<gekko::u32>(base + kKickOffCamera, 0);
  const ::ppc::Context saved = ctx;
  ctx.lr = 0;
  fn_801756D4(ctx, base);
  if (ppc::load_be<gekko::u32>(base + kInPlayResume) != kKickOffState) {
    fn_8016F6A4(ctx, base);
    ppc::store_be<gekko::u32>(base + kCrowdScene, ppc::load_be<gekko::u32>(base + kCrowdSceneKept));
  }
  ctx = saved;
}

// A line in the lettering of the line-ups' names (fn_80167510: font 8, its
// spacing and size), white (or `colour`, RGBA), centred at x (320: the
// screen's middle), y.
void hint_line(::ppc::Context& ctx, gekko::u8* base, const char* text, double y, double x, gekko::u32 colour) {
  std::memset(base + kLineupHint, 0, 0x30);
  std::memcpy(base + kLineupHint, text, std::min<std::size_t>(std::strlen(text), 0x2F));
  ppc::store_be<gekko::u32>(base + kCaptionColour, colour);
  const ::ppc::Context saved = ctx;
  const gekko::u32 r2 = static_cast<gekko::u32>(saved.gpr[2]);
  auto call = [&](void (*fn)(::ppc::Context&, gekko::u8*)) {
    ctx.lr = 0;
    fn(ctx, base);
  };
  call(fn_8008A8C0);
  ctx.gpr[3] = 8;
  call(fn_8008A878);
  ctx.gpr[3] = kCaptionColour;
  call(fn_8008A84C);
  ctx.fpr[1].fill(load_float(base + r2 - 0x2B34));
  call(fn_8008A7F8);
  ctx.fpr[1].fill(load_float(base + r2 - 0x2B30));
  ctx.fpr[2].fill(load_float(base + r2 - 0x2BDC));
  call(fn_8008A718);
  ctx.gpr[3] = 0x80000000u;
  call(fn_8008A7D0);
  call(fn_8008A784);
  ctx.gpr[3] = 1;
  call(fn_8008A7C0);
  ctx.fpr[1].fill(x);
  ctx.fpr[2].fill(y);
  call(fn_8008A688);
  ctx.gpr[3] = kLineupHint;
  call(fn_800882F8);
  ctx = saved;
}

// RANDOM SELECTION's superstars (v1.5). The star of a drawn side: of its
// ten field starters the best by the overall at his place (never the
// keeper); one with his own face among the best three is taken first
// (kOriginalFaces, the names as the records have them).
// In the walk-on's circle each drawn side's list (fn_80174304: eleven rows,
// each name by fn_80167510 from 80174584, r3 the record) shows its star as
// "???". At the first kick-off after it, before the whistle, each star is
// shown in the goal's close-up (the camera's kind 9, fn_80023770; its
// player the match's +0x8C, an index into the 22 on the pitch at r13-0x998,
// 0-10 the first side, each his squad place at +0x1630), the first side's
// first, the kick-off's timer (r13-0xCD4) held meanwhile. Over it, where
// the match's lower display is (left out, as after a goal), big SUPERSTAR,
// his name - "???" first, then written over letter by letter - and his
// position and overall. A person's pass or shot shows the name at once;
// another goes on to the next.
constexpr gekko::u32 kStarNameFrom = 0x80174588u;
constexpr gekko::u32 kStateTimer = kR13 - 0xCD4, kScorer = 0x8C, kPlayerPlace = 0x1630;
constexpr gekko::u32 kMatchBlock = kR13 - 0xE38, kTheBall = kR13 - 0xED8;
// "???" a third of a second, then the whole name within kStarSpell (its
// letters' pace from its length): written before the close-up's camera
// can come round to his back, its name on the shirt (v1.5 round 16).
// Held a second longer since round 18 (160 -> 220 frames); round 18's
// second look: "???" half a second, the name within another half.
constexpr int kStarHidden = 30, kStarSpell = 30, kStarHold = 220, kStarAfterSkip = 50;  // frames
// Of `letters`, those shown `f` frames into the close-up.
int star_letters(int f, int letters) {
  if (f < kStarHidden) return 0;
  return std::min(letters, (f - kStarHidden) * letters / kStarSpell + 1);
}
// The user's list (Spielerliste_Originalgesichter.txt, v1.5 round 20): team
// and place in the game's table of players (0x80683F60, 33 records of 0x4C
// a team). A drawn record is known by its name as the table has it now (the
// game's or Edited data's, whichever the draw took).
constexpr std::pair<int, int> kOriginalFaces[] = {
    {1, 0},  {1, 8},  {1, 9},   // Buffon, Totti, Vieri
    {2, 4},  {2, 10},           // Roberto Carlos, Adriano
    {4, 11},                    // Kahn
    {5, 9},  {5, 10},           // Rooney, Owen
    {7, 5},  {7, 8},  {7, 9},   // Vieira, Zidane, Henry
    {10, 7},                    // Figo
    {13, 9},                    // Larsson
    {26, 7},                    // Recoba
};
constexpr gekko::u32 kPlayerTableAt = 0x80683F60, kTableRecord = 0x4C, kTableTeam = 33 * kTableRecord;
struct Star {
  gekko::u32 record = 0, info = 0;
  bool revealed = false;  // shown in his close-up: his name in the lists from then on
};
Star g_stars[2];
gekko::u32 g_stars_frame = 0;  // the walk-on's frame they were last looked at
bool g_show_pending = false;   // chosen in a walk-on, not shown yet
// The walk-on's circle (below) in RANDOM SELECTION: -1 not ours, 0 the
// first team shown, 1 its star's close-up shown (the second team's turn),
// 2 both shown.
int g_circle_stage = -1;
gekko::u32 g_circle_calls[2] = {};  // held back: "versus" and the second team's name
struct Show {
  int side = -1;  // the star shown, -1 none
  gekko::u32 start = 0, timer = 0, revealed_at = 0;
  bool revealed = false;
  bool single = false;  // this star alone (the walk-on's), else the next after him
  gekko::u32 state = 3; // the match's state it runs in (the kick-off's, or a walk-on's)
};
// In a walk-on the camera (r13-0xEC8: 0x8046B354, to the next data the game
// knows, 0x8046C050) runs a script (its kind 7, fn_801202FC: +0x11B the
// set, +0x11C the shot) over the teams' turns: kept as it was before a
// close-up and put back after it, the script goes on where it was. At the
// kick-off its own (kind 2, fn_80074280's) after.
constexpr gekko::u32 kStarCamera = 0x8046B354u, kStarCameraSize = 0x8046C050u - kStarCamera;
std::vector<gekko::u8> g_camera_kept;
constexpr float kStarCameraSpot[3] = {1.37f, 1.0f, 3.8f}, kStarChest = 1.2f;
// Never a still picture (round 18's second look, the user's): over the
// show the camera goes slowly round him (kStarSweep, one way for the first
// star, the other for the second), comes a little closer and higher, from
// about the close-up's own spot (kStarCameraSpot) on; frame by frame, his
// place as it is (it follows his celebration). Its view's height (+0x60, in
// degrees) held at the close-up's first (the game's would zoom in to 13).
constexpr float kStarSweep = 0.75f, kStarFar = 4.3f, kStarNear = 3.7f, kStarHigher = 0.4f, kStarView = 19.2f, kStarSwing = 0.6f;
extern bool g_intro;  // below: SCENARIOS' opening
// SCENARIOS' opening: its camera's path round the player shown, chosen as
// he is shown (intro_camera_path): from his facing turned by g_intro_turn,
// going round g_intro_way.
float g_intro_turn = 0.0f;
int g_intro_way = 1;
// The camera's place at `frame` of a close-up (from him: x, height, z).
void star_camera_offset(const gekko::u8* base, gekko::u32 player, int frame, int way, float out[3]) {
  const float run = static_cast<float>(frame) / static_cast<float>(kStarHidden + kStarSpell + kStarHold), t = std::min(1.3f, run);
  // After the first sweep (a long celebration, round 18) on round him and
  // back, as fast where it turns into it: never still.
  const float sweep = run <= 1.0f ? run : 1.0f + kStarSwing * std::sin((run - 1.0f) / kStarSwing);
  // (SCENARIOS' opening: he is not turned - in a set piece's state, its
  // update left out, his figure would stretch: in front of him as he faces,
  // his heading +0x14, 0x10000 a turn, 0 facing +z.)
  const float facing = g_intro ? static_cast<float>(ppc::load_be<gekko::u16>(base + player + 0x14)) * 6.2831853f / 65536.0f + g_intro_turn
                               : std::atan2(kStarCameraSpot[0], kStarCameraSpot[2]);
  if (g_intro) way = g_intro_way;
  const float angle = facing + static_cast<float>(way) * kStarSweep * sweep;
  const float distance = kStarFar + (kStarNear - kStarFar) * t;
  out[0] = distance * std::sin(angle), out[1] = kStarCameraSpot[1] + kStarHigher * t, out[2] = distance * std::cos(angle);
}
void star_camera_spot(gekko::u8* base, gekko::u32 player, int frame = 0, int way = 1) {
  const float x = load_float(base + player + 0x1C), z = load_float(base + player + 0x24);
  float spot[3];
  star_camera_offset(base, player, frame, way, spot);
  // The camera's each frame (fn_800207F0) takes its eye, +4, from +0x154 to
  // +0x174 (+0x10 a copy) and its look, +0x1C, from +0x160 to +0x180, and
  // its view from how far: all of them ours (before it and after it).
  for (gekko::u32 eye : {4u, 0x10u, 0x154u, 0x174u}) {
    store_float(base + kStarCamera + eye, x + spot[0]);
    store_float(base + kStarCamera + eye + 4, spot[1]);
    store_float(base + kStarCamera + eye + 8, z + spot[2]);
  }
  for (gekko::u32 look : {0x1Cu, 0x160u, 0x180u}) {
    store_float(base + kStarCamera + look, x);
    store_float(base + kStarCamera + look + 4, kStarChest);
    store_float(base + kStarCamera + look + 8, z);
  }
  store_float(base + kStarCamera + 0x60, kStarView);
}
Show g_show;

// The star's celebration in his close-up: one of the game's own goal
// celebrations (its scripts at 0x80421270, 0x10 bytes a step: who, the
// motion, the step's kind; the scorer's alone, those standing - no dive,
// slide or lying down, the close-up's camera is at his chest). Its motions
// are asked for as the game's scripts ask (fn_800B25F8: player, motion,
// 0x40000000, 1, 1.0, 1.0; started by fn_800B256C the next frame), the
// first after kCelebrateAt frames, each next once the one before has played
// to its end (its frame +0x100 at its length +0x108, the scripts' step kind
// 0x0B: round 18, a dance was cut short by the next step and the show's
// end); the show waits for the last (celebration_over), up to about 13 s
// (2603: 735 frames). Its steps as the scripts have them, repeats too. Until
// it starts he faces the camera (the goal's close-up, the camera's kind 9,
// stands at +1.37/+3.8 of him in x/z whatever his heading, +0x14 and its
// copy +0x142, 0 facing +z: atan2 of it 0x0E10); the kick-off's own
// turning him is undone. As the show ends each star is put back as he was
// (his place, heading, motion), for the kick-off.
constexpr int kCelebrationSteps = 5;
constexpr gekko::u16 kCelebrations[][kCelebrationSteps] = {
    {2358},       {2357},       {2343}, {2604, 2607, 2607, 2607, 2607}, {2608},
    {2603},       {2614},       {2605, 2602, 2602, 2602}, {2613}, {2340, 2341, 2341, 2342}, {2609, 2610, 2610, 2610, 2611},
    {2335},       {2333},       {2355}, {2359}, {2302},
    {2298},       {2297},       {2243}, {2323}, {2327},
    {2326},       {2377, 2376}, {2246, 2245}, {2398},
};
constexpr int kCelebrationCount = static_cast<int>(std::size(kCelebrations));
// (He starts once his name is whole: some celebrations turn him round, his
// name on his back, round 18.) A step whose motion has not come in
// kCelebrateLost frames ends it; the show ends kCelebrateAfter after it.
constexpr int kCelebrateAt = kStarHidden + kStarSpell, kCelebrateLost = 20, kCelebrateAfter = 20, kStarLongest = 1000;  // frames
constexpr gekko::u32 kMotionFrame = 0x100, kMotionLength = 0x108;  // a player's motion: its frame, its length (floats)
constexpr gekko::u16 kFaceCamera = 0x0E10;
// Standing at ease, arms down (round 19: the kick-off's ready stance, 7,
// looked twisted in the close-up, its elbows out; 3 the same).
constexpr gekko::u16 kStandMotion = 1;
constexpr gekko::u32 kPlayerHeading = 0x14, kPlayerPlaceAt = 0x1C, kPlayerHeadingCopy = 0x142, kPlayerMotion = 0xF0;
struct Celebrating {
  gekko::u32 player = 0;  // 0 none
  int celebration = 0;
  gekko::u8 pose[0x14], copy[0x10];  // +0x14 to +0x27, +0x140 to +0x14F as he was
  gekko::u16 motion = 0;
  int step = 0;                            // the celebration's step going
  gekko::u32 asked_at = 0, done_at = 0;    // show frames: its motion asked for, the last ended (0 not yet)
};
Celebrating g_celebrating[2];
// SCENARIOS' opening (scenario.h): the same close-ups, a player of each
// side, as the announcer calls the teams; no celebration, his country and
// his name below him (scenario_intro).
bool g_intro = false;
constexpr gekko::u32 kIntroHold = 170;  // frames a close-up

void ask_motion(::ppc::Context& ctx, gekko::u8* base, gekko::u32 player, gekko::u16 motion) {
  const ::ppc::Context saved = ctx;
  ctx.lr = 0, ctx.gpr[3] = player, ctx.gpr[4] = motion, ctx.gpr[5] = 0x40000000u, ctx.gpr[6] = 1;
  ctx.fpr[1].fill(1.0);
  ctx.fpr[2].fill(1.0);
  fn_800B25F8(ctx, base);
  ctx = saved;
}

// The same motion started at once, as fn_800B256C starts those asked for
// (fn_800B2094: player, motion, 0x40000000, f1 1.0, f2 1.0, 1), not a frame
// later: the close-up's first frame shows him in it.
void start_motion_now(::ppc::Context& ctx, gekko::u8* base, gekko::u32 player, gekko::u16 motion) {
  const ::ppc::Context saved = ctx;
  ctx.lr = 0, ctx.gpr[3] = player, ctx.gpr[4] = motion, ctx.gpr[5] = 0x40000000u, ctx.gpr[6] = 1;
  ctx.fpr[1].fill(1.0);
  ctx.fpr[2].fill(1.0);
  fn_800B2094(ctx, base);
  ctx = saved;
}

// In a walk-on the camera comes from elsewhere (the teams' pictures): he
// faces where it is (its eye, +4 and +0xC), never with his back to it.
bool g_face_live_camera = false;
constexpr gekko::u32 kWalkOnCamera = 0x8046B354u;  // r13-0xEC8's
void face_camera(gekko::u8* base, gekko::u32 player) {
  gekko::u16 heading = kFaceCamera;
  if (g_face_live_camera) {
    const float dx = load_float(base + kWalkOnCamera + 4) - load_float(base + player + 0x1C);
    const float dz = load_float(base + kWalkOnCamera + 0xC) - load_float(base + player + 0x24);
    if (dx != 0.0f || dz != 0.0f)
      heading = static_cast<gekko::u16>(static_cast<int>(std::lround(std::atan2(dx, dz) * 65536.0 / (2.0 * 3.14159265358979))) & 0xFFFF);
  }
  ppc::store_be<gekko::u16>(base + player + kPlayerHeading, heading);
  ppc::store_be<gekko::u16>(base + player + kPlayerHeadingCopy, heading);
}

void start_celebrating(gekko::u8* base, int side, gekko::u32 player) {
  static std::mt19937 rng{std::random_device{}()};
  Celebrating& c = g_celebrating[side];
  c.player = player;
  std::memcpy(c.pose, base + player + kPlayerHeading, sizeof c.pose);
  std::memcpy(c.copy, base + player + 0x140, sizeof c.copy);
  c.motion = ppc::load_be<gekko::u16>(base + player + kPlayerMotion);
  // Never the one before (the other star's, shown just before).
  static int last = -1;
  do c.celebration = std::uniform_int_distribution<int>(0, kCelebrationCount - 1)(rng);
  while (c.celebration == last);
  last = c.celebration;
  if (!g_intro) face_camera(base, player);
  std::fprintf(stderr, "[vs4] superstar of side %d celebrates: motion %u\n", side, kCelebrations[c.celebration][0]);
}

// The close-ups show the star alone: every other figure on the pitch (the
// 27 at r13-0x998: 22 players, the referees) is under the pitch meanwhile
// (its height, +0x20 and its copy +0x148, -30 each frame after the
// kick-off's own moves), its height put back as the show ends.
constexpr gekko::u32 kFigures = 27, kPlayerHeight = 0x20, kPlayerHeightCopy = 0x148;
struct Hidden {
  gekko::u32 figure = 0, height = 0, height_copy = 0;
};
Hidden g_hidden[kFigures];

void hide_others(gekko::u8* base, gekko::u32 star) {
  const gekko::u32 figures = ppc::load_be<gekko::u32>(base + kPitchPlayers);
  if (!figures) return;
  const float under = -30.0f;
  gekko::u32 word;
  std::memcpy(&word, &under, sizeof word);
  for (gekko::u32 i = 0; i < kFigures; ++i) {
    const gekko::u32 figure = ppc::load_be<gekko::u32>(base + figures + 4 * i);
    Hidden& h = g_hidden[i];
    if (!figure || figure == star) continue;
    if (!h.figure) {  // its height as it was (the first star's: as he is hidden for the second)
      h.figure = figure;
      h.height = ppc::load_be<gekko::u32>(base + figure + kPlayerHeight);
      h.height_copy = ppc::load_be<gekko::u32>(base + figure + kPlayerHeightCopy);
    }
    ppc::store_be<gekko::u32>(base + figure + kPlayerHeight, word);
    ppc::store_be<gekko::u32>(base + figure + kPlayerHeightCopy, word);
  }
}

void show_others(gekko::u8* base) {
  for (Hidden& h : g_hidden) {
    if (!h.figure) continue;
    ppc::store_be<gekko::u32>(base + h.figure + kPlayerHeight, h.height);
    ppc::store_be<gekko::u32>(base + h.figure + kPlayerHeightCopy, h.height_copy);
    h = Hidden{};
  }
}

// Each frame of a star's close-up.
void celebrate_step(::ppc::Context& ctx, gekko::u8* base, int side, gekko::u32 frame) {
  Celebrating& c = g_celebrating[side];
  if (!c.player) return;
  if (!g_intro) hide_others(base, c.player);  // (SCENARIOS: in the set piece, all of them as they stand)
  if (g_intro) return;  // as he stands
  if (frame < static_cast<gekko::u32>(kCelebrateAt)) {
    face_camera(base, c.player);
    return;
  }
  if (c.done_at) return;
  const gekko::u16* steps = kCelebrations[c.celebration];
  if (frame == static_cast<gekko::u32>(kCelebrateAt)) {
    c.step = 0, c.asked_at = frame;
    ask_motion(ctx, base, c.player, steps[0]);
    return;
  }
  // The step's motion going (it starts the frame after it is asked for: a
  // repeat's own end not taken for the new one's): the next when it has
  // played to its end, as the scripts' 0x0B steps.
  if (frame <= c.asked_at + 2) return;
  const bool playing = ppc::load_be<gekko::u16>(base + c.player + kPlayerMotion) == steps[c.step];
  const bool ended = playing && load_float(base + c.player + kMotionFrame) >= load_float(base + c.player + kMotionLength);
  const bool lost = !playing && frame - c.asked_at > static_cast<gekko::u32>(kCelebrateLost);  // never started, or the game took him over
  if (!ended && !lost) return;
  if (!lost && c.step + 1 < kCelebrationSteps && steps[c.step + 1]) {
    ++c.step, c.asked_at = frame;
    ask_motion(ctx, base, c.player, steps[c.step]);
    return;
  }
  c.done_at = frame;
}

// Whether the shown star's celebration has played out (and a moment after).
bool celebration_over(int side, gekko::u32 frame) {
  const Celebrating& c = g_celebrating[side];
  return !c.player || (c.done_at && frame >= c.done_at + static_cast<gekko::u32>(kCelebrateAfter));
}

void end_celebrating(::ppc::Context& ctx, gekko::u8* base) {
  show_others(base);
  for (Celebrating& c : g_celebrating) {
    if (!c.player) continue;
    std::memcpy(base + c.player + kPlayerHeading, c.pose, sizeof c.pose);
    std::memcpy(base + c.player + 0x140, c.copy, sizeof c.copy);
    if (!g_intro) ask_motion(ctx, base, c.player, c.motion);  // (the opening's: never changed)
    c = Celebrating{};
  }
}

// A record's name in its characters ("\ddd" one character).
std::vector<std::string> name_units(const gekko::u8* base, gekko::u32 record) {
  std::vector<std::string> units;
  for (gekko::u32 i = 0; i < 0x14 && base[record + i];) {
    const gekko::u8* c = base + record + i;
    const gekko::u32 n = c[0] == '\\' && i + 3 < 0x14 && c[1] && c[2] && c[3] ? 4 : 1;
    units.emplace_back(reinterpret_cast<const char*>(c), n);
    i += n;
  }
  return units;
}
char unit_char(const std::string& u) {
  return u.size() == 4 ? static_cast<char>(((u[1] - '0') << 6) + ((u[2] - '0') << 3) + (u[3] - '0')) : u[0];
}

bool original_face(const gekko::u8* base, gekko::u32 record) {
  const gekko::u32 table = ppc::load_be<gekko::u32>(base + kPlayerTableAt);
  if (!table) return false;
  const auto name_at = [base](gekko::u32 at) {
    return std::string(reinterpret_cast<const char*>(base + at), strnlen(reinterpret_cast<const char*>(base + at), 0x14));
  };
  const std::string name = name_at(record);
  if (name.empty()) return false;
  for (const auto& [team, place] : kOriginalFaces)
    if (name == name_at(table + static_cast<gekko::u32>(team) * kTableTeam + static_cast<gekko::u32>(place) * kTableRecord)) return true;
  return false;
}

void choose_stars(gekko::u8* base) {
  g_show_pending = false;
  for (int side = 0; side < 2; ++side) {
    g_stars[side] = Star{};
    if (!vs4_random_selection::active(side)) continue;
    std::vector<std::pair<int, gekko::u32>> field;  // (overall, info)
    for (gekko::u32 place = 0; place < kSquadInfoCount; ++place) {
      const gekko::u32 info = squad_info(base, side, place);
      if (!info || !(base[info + 0xC] & 0x80u) || base[info + 0x10] == 0) continue;
      if (const int overall = row_overall(base, info); overall >= 0) field.emplace_back(overall, info);
    }
    if (field.empty()) continue;
    std::stable_sort(field.begin(), field.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    gekko::u32 star = field[0].second;
    bool own_face = false;
    for (std::size_t i = 0; i < std::min<std::size_t>(3, field.size()); ++i)
      if (original_face(base, ppc::load_be<gekko::u32>(base + field[i].second + 8))) {
        star = field[i].second;
        own_face = true;
        break;
      }
    const gekko::u32 star_record = ppc::load_be<gekko::u32>(base + star + 8);
    std::fprintf(stderr, "[vs4] superstar of side %d: %.20s%s\n", side, reinterpret_cast<const char*>(base + star_record),
                 own_face ? " (his own face)" : "");
    g_stars[side].info = star;
    g_stars[side].record = ppc::load_be<gekko::u32>(base + star + 8);
    g_show_pending = true;
  }
}

// In the walk-on's list: the star's name as "???".
bool star_name(::ppc::Context& ctx, gekko::u8* base) {
  if (static_cast<gekko::u32>(ctx.lr) != kStarNameFrom || !vs4_random_menu::on()) return false;
  const gekko::u32 record = static_cast<gekko::u32>(ctx.gpr[3]);
  const gekko::u32 now = ppc::load_be<gekko::u32>(base + kFrameCount);
  if (g_circle_stage < 0 && (now - g_stars_frame > 30 || now < g_stars_frame)) choose_stars(base);  // a new walk-on
  g_stars_frame = now;
  for (const Star& s : g_stars) {
    if (!s.record || s.record != record || s.revealed) continue;
    gekko::u8 kept[0x14];
    std::memcpy(kept, base + record, sizeof kept);
    std::memset(base + record, 0, sizeof kept);
    std::memcpy(base + record, "???", 3);
    __imp__fn_80167510(ctx, base);
    std::memcpy(base + record, kept, sizeof kept);
    return true;
  }
  return false;
}

void star_camera(::ppc::Context& ctx, gekko::u8* base, gekko::u32 kind) {
  const ::ppc::Context saved = ctx;
  // (SCENARIOS' opening at a free kick or a penalty: the camera in its set
  // piece's kind, 4 or 5, fn_80023770 takes no other; it is set back with
  // the camera kept, star_show_end.)
  if (g_intro)
    if (const gekko::u32 camera = ppc::load_be<gekko::u32>(base + kCamera); camera && (base[camera] == 4 || base[camera] == 5)) base[camera] = 0;
  ctx.lr = 0, ctx.gpr[3] = kind, ctx.gpr[4] = ppc::load_be<gekko::u32>(base + kTheBall);
  fn_80023770(ctx, base);
  ctx = saved;
}

// SCENARIOS' opening (round 23: another player crossed the view): the
// camera's path chosen so that no other figure (the 27 on the pitch, as
// they stand: the set piece waits) comes between it and him over the
// close-up: turned from his facing by little first, either way round; the
// one least in the way if none is clear.
constexpr gekko::u32 kIntroHoldFrames = 170;  // (kIntroHold, below)
void intro_camera_path(const gekko::u8* base, gekko::u32 player) {
  const gekko::u32 figures = ppc::load_be<gekko::u32>(base + kPitchPlayers);
  const float x = load_float(base + player + 0x1C), z = load_float(base + player + 0x24);
  float best_turn = 0.0f;
  int best_way = 1, best = 1 << 30;
  for (float turn : {0.0f, 0.2f, -0.2f, 0.4f, -0.4f, 0.6f, -0.6f, 0.9f, -0.9f, 1.2f, -1.2f, 1.5f, -1.5f}) {  // (his face in view first; his side at most)
    for (int way : {1, -1}) {
      if (std::fabs(turn) > 0.7f && (turn > 0.0f) == (way > 0)) continue;  // round further away: his back
      g_intro_turn = turn, g_intro_way = way;
      int blocked = 0;
      for (gekko::u32 f = 0; f <= kIntroHoldFrames; f += 10) {
        float spot[3];
        star_camera_offset(base, player, static_cast<int>(f), way, spot);
        const float cx = x + spot[0], cz = z + spot[2];
        for (gekko::u32 i = 0; figures && i < kFigures; ++i) {
          const gekko::u32 other = ppc::load_be<gekko::u32>(base + figures + 4 * i);
          if (!other || other == player) continue;
          const float ox = load_float(base + other + 0x1C) - cx, oz = load_float(base + other + 0x24) - cz;
          const float dx = x - cx, dz = z - cz, length = dx * dx + dz * dz;
          if (length <= 0.0f) continue;
          const float along = (ox * dx + oz * dz) / length;  // 0 the camera, 1 him
          if (along < -0.1f || along > 0.95f) continue;
          // in the corridor to him, or near the camera in its view (a cone:
          // close by, a figure fills the picture's side)
          const float across = std::fabs(ox * dz - oz * dx) / std::sqrt(length), ahead = along * std::sqrt(length);
          if (across < 0.7f || (along < 0.5f && ahead > 0.2f && across < 0.4f * ahead)) ++blocked;
        }
      }
      if (blocked < best) best = blocked, best_turn = turn, best_way = way;
      if (best == 0) break;
    }
    if (best == 0) break;
  }
  g_intro_turn = best_turn, g_intro_way = best_way;
  std::fprintf(stderr, "[vs4] scenario: the close-up's camera turned %.1f, way %d (%d in the way)\n", best_turn, best_way, best);
}

// The close-up of the star of `side` or after it (false: none left).
bool star_close_up(::ppc::Context& ctx, gekko::u8* base, int side) {
  const gekko::u32 players = ppc::load_be<gekko::u32>(base + kPitchPlayers), match = ppc::load_be<gekko::u32>(base + kMatchBlock);
  for (; side < 2; ++side) {
    if (!g_stars[side].record || g_stars[side].revealed || !players || !match) continue;
    for (gekko::u32 i = 0; i < 22; ++i) {
      const gekko::u32 player = ppc::load_be<gekko::u32>(base + players + 4 * i);
      if (!player || ppc::load_be<gekko::u32>(base + player + kPlayerPlace) != g_stars[side].info) continue;
      base[match + kScorer] = static_cast<gekko::u8>(i);
      g_show.state = ppc::load_be<gekko::u32>(base + kPlayState);
      g_face_live_camera = g_show.state != kKickOffState;
      start_celebrating(base, side, player);
      if (g_show.state == kKickOffState) g_camera_kept.clear();
      else if (g_camera_kept.empty()) g_camera_kept.assign(base + kStarCamera, base + kStarCamera + kStarCameraSize);  // (the camera before the first of a row of close-ups)
      star_camera(ctx, base, 9);
      // In a walk-on the close-up's camera would come from the teams'
      // pictures, round his back (his name on the shirt): put at once where
      // it goes (its eye +4 and +0x10, kStarCameraSpot from him; its look
      // +0x1C, his chest).
      if (g_intro) intro_camera_path(base, player);
      if (g_show.state != kKickOffState) star_camera_spot(base, player);
      // He turns to it at once (the second team's picture has him with his
      // back to where it now is; the next frame would show his name).
      if (!g_intro) face_camera(base, player);
      // Standing (the kick-off's motion, 7): the circle's would turn him
      // round meanwhile, the picture's has him crouching.
      if (g_show.state != kKickOffState && !g_intro) {
        start_motion_now(ctx, base, player, kStandMotion);
        face_camera(base, player);  // (again: in case the motion set his heading)
      }
      g_show.side = side;
      g_show.start = ppc::load_be<gekko::u32>(base + kFrameCount);
      g_show.revealed = false;
      return true;
    }
  }
  return false;
}

void star_show_end(::ppc::Context& ctx, gekko::u8* base) {
  if (g_show.side >= 0) g_stars[g_show.side].revealed = true;
  g_show.side = -1;
  ppc::store_be<gekko::u32>(base + kStateTimer, g_show.timer);
  if (const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatchBlock)) base[match + kScorer] = 0xFE;  // none, as the kick-off had it
  end_celebrating(ctx, base);
  lower_panels_back(ctx, base);
  if (g_camera_kept.size() == kStarCameraSize) std::memcpy(base + kStarCamera, g_camera_kept.data(), kStarCameraSize);
  else star_camera(ctx, base, 2);  // the kick-off's own (fn_80074280's)
  g_camera_kept.clear();
}

bool star_showing() { return g_show.side >= 0; }
bool star_show_on(const gekko::u8* base) { return g_show.side >= 0 && ppc::load_be<gekko::u32>(base + kPlayState) == g_show.state; }

// The close-up camera's each frame (fn_800207F0): ours over it while a star
// is shown (above).
PPC_FUNC(fn_800207F0) {
  __imp__fn_800207F0(ctx, base);
  if (g_show.side < 0 || !g_celebrating[g_show.side].player || !star_show_on(base)) return;
  const gekko::u32 now = ppc::load_be<gekko::u32>(base + kFrameCount);
  star_camera_spot(base, g_celebrating[g_show.side].player, static_cast<int>(now - g_show.start), g_show.side ? -1 : 1);
}

// Each frame of the kick-off while a star is shown.
void star_show_step(::ppc::Context& ctx, gekko::u8* base) {
  ppc::store_be<gekko::u32>(base + kStateTimer, g_show.timer);
  const gekko::u32 now = ppc::load_be<gekko::u32>(base + kFrameCount);
  // (The camera takes its new place over a frame or two after its kind; from
  // the walk-on's circle it would fly round from behind him, his name on his
  // back: put in front of him at once, round 18; then going slowly round him
  // all through the show, star_camera_spot, here and after fn_800207F0.)
  if (g_celebrating[g_show.side].player)
    star_camera_spot(base, g_celebrating[g_show.side].player, static_cast<int>(now - g_show.start), g_show.side ? -1 : 1);
  celebrate_step(ctx, base, g_show.side, now - g_show.start);
  bool pressed = false;
  for (int player = 0; player < 2; ++player)
    pressed = pressed || (ppc::load_be<gekko::u16>(base + kPressed + 0x14u * static_cast<gekko::u32>(player)) & 0x700u);
  const gekko::u32 full = static_cast<gekko::u32>(kStarHidden + kStarSpell + kStarHold);
  bool next = false;
  if (g_intro) {  // the opening's: its time, a press the next at once
    next = pressed || now - g_show.start >= kIntroHold;
    if (next && (g_show.single || !star_close_up(ctx, base, g_show.side + 1))) star_show_end(ctx, base);
    return;
  }
  if (pressed && !g_show.revealed) g_show.revealed = true, g_show.revealed_at = now;
  else if (pressed) next = true;
  // (Not before his celebration has played out, round 18: kStarLongest the
  // most, in case.)
  if (g_show.revealed ? now - g_show.revealed_at >= kStarAfterSkip
                      : (now - g_show.start >= full && celebration_over(g_show.side, now - g_show.start)) || now - g_show.start >= static_cast<gekko::u32>(kStarLongest))
    next = true;
  if (next) std::fprintf(stderr, "[vs4] superstar of side %d shown %u frames\n", g_show.side, now - g_show.start);
  if (next && (g_show.single || !star_close_up(ctx, base, g_show.side + 1))) star_show_end(ctx, base);
}

// A big line in the lettering of the teams' names (font 2), centred at x, y,
// its size `scale`: its width (fn_80087B34 r3 0, r4 the text: f1, in the
// lettering and size set).
double star_line(::ppc::Context& ctx, gekko::u8* base, const std::string& text, double y, double scale, gekko::u32 colour, int font = -1,
                 double x = 320.0, bool draw = true) {
  std::memset(base + kLineupHint, 0, 0x30);
  std::memcpy(base + kLineupHint, text.data(), std::min<std::size_t>(text.size(), 0x2F));
  ppc::store_be<gekko::u32>(base + kCaptionColour, colour);
  const ::ppc::Context saved = ctx;
  auto call = [&](void (*fn)(::ppc::Context&, gekko::u8*)) {
    ctx.lr = 0;
    fn(ctx, base);
  };
  call(fn_8008A8C0);
  // Font 2, the match display's; in a walk-on (its own fonts loaded) its
  // teams' bar's, 3.
  ctx.gpr[3] = font >= 0 ? static_cast<gekko::u32>(font) : ppc::load_be<gekko::u32>(base + kPlayState) == kKickOffState ? 2 : 3;
  call(fn_8008A878);
  ctx.gpr[3] = kCaptionColour;
  call(fn_8008A84C);
  ctx.fpr[1].fill(scale);
  ctx.fpr[2].fill(scale);
  call(fn_8008A808);
  ctx.gpr[3] = 0x80000000u;
  call(fn_8008A7D0);
  // In front, as the walk-on's lists set it (fn_80174304: fn_8008A7F8 with
  // r2-0x26B8); the match's display needs none.
  ctx.fpr[1].fill(load_float(base + static_cast<gekko::u32>(saved.gpr[2]) - 0x26B8));
  call(fn_8008A7F8);
  call(fn_8008A784);
  ctx.gpr[3] = 1;
  call(fn_8008A7C0);
  ctx.gpr[3] = 0, ctx.gpr[4] = kLineupHint;
  call(fn_80087B34);
  const double width = ctx.fpr[1].d0();
  if (!draw) {
    ctx = saved;
    return width;
  }
  ctx.fpr[1].fill(x);
  ctx.fpr[2].fill(y);
  call(fn_8008A688);
  ctx.gpr[3] = kLineupHint;
  call(fn_800882F8);
  ctx = saved;
  return width;
}

// Where the match's lower display is: SUPERSTAR, his name, his line.
constexpr double kStarLinesY = 366.0;  // below his chest (v1.5 round 14: lower)
constexpr double kStarNumberScale = 1.7, kStarNumberGap = 14.0;
constexpr int kStarLinesAfter = 4;  // frames
void star_show_lines(::ppc::Context& ctx, gekko::u8* base) {
  const Star& s = g_stars[g_show.side];
  const gekko::u32 now = ppc::load_be<gekko::u32>(base + kFrameCount);
  const std::vector<std::string> units = name_units(base, s.record);
  if (g_intro) {  // SCENARIOS' opening: his country, his name (the match display's font, 2)
    std::string name;
    for (const std::string& u : units) name += unit_char(u);
    star_line(ctx, base, vs4_scenario::intro_team(base, g_show.side), kStarLinesY, 1.6, 0xFFD228FFu, 2);
    star_line(ctx, base, name, kStarLinesY + 40.0, 1.4, 0xFFFFFFFFu, 2);
    return;
  }
  const int f = static_cast<int>(now - g_show.start);
  // In a walk-on its first frames still show the picture's or the circle's
  // shot (the others, their names on their backs): nothing said over it yet.
  if (g_show.state != kKickOffState && f < kStarLinesAfter) return;
  // (In a walk-on its dark bands are left out meanwhile, round 19: where
  // at the kick-off; before, above the bottom one, its edge through them.)
  const double top = kStarLinesY;
  const int letters = g_show.revealed ? static_cast<int>(units.size()) : star_letters(f, static_cast<int>(units.size()));
  std::string name, marks;
  for (int i = 0; i < std::min<int>(letters, static_cast<int>(units.size())); ++i) name += unit_char(units[static_cast<std::size_t>(i)]);
  for (int i = letters; i < 3; ++i) marks += '?';
  star_line(ctx, base, "SUPERSTAR", top, 1.6, 0xFFD228FFu);
  // His overall before his name (round 18), from the start, in gold; the
  // name's letters so far, then its "?"s. In a walk-on its own font (3) has
  // no digits and no "?": those in font 1 there. All centred together.
  const int small = ppc::load_be<gekko::u32>(base + kPlayState) == kKickOffState ? -1 : 1;
  const double small_scale = small < 0 ? 1.4 : kStarNumberScale;
  struct Part {
    std::string text;
    int font;
    double scale, gap;
    gekko::u32 colour;
    double width = 0.0;
  };
  Part parts[] = {{std::to_string(row_overall(base, s.info)), small, small_scale, kStarNumberGap, 0xFFD228FFu},
                  {name, -1, 1.4, 0.0, 0xFFFFFFFFu},
                  {marks, small, small_scale, 0.0, 0xFFFFFFFFu}};
  double total = 0.0;
  for (Part& part : parts) {
    if (part.text.empty()) continue;
    part.width = star_line(ctx, base, part.text, 0.0, part.scale, 0, part.font, 320.0, false);
    total += part.width + part.gap;
  }
  double x = 320.0 - total / 2.0;
  for (const Part& part : parts) {
    if (part.text.empty()) continue;
    star_line(ctx, base, part.text, top + 40.0, part.scale, part.colour, part.font, x + part.width / 2.0);
    x += part.width + part.gap;
  }
  if (letters >= static_cast<int>(units.size())) {
    static const char* const kLines[] = {"GK", "DF", "MF", "FW"};
    const int line = place_line(base, s.info);
    const std::string text = kLines[line >= 0 ? line : base[s.record + 0x17] & 3];
    star_line(ctx, base, text, top + 74.0, 1.0, 0xFFFFFFFFu);
  }
}

// The kick-off's each frame (PMD_KickOff's, fn_80074054).
PPC_FUNC(fn_80074054) {
  if (g_show.side >= 0) star_show_step(ctx, base);
  __imp__fn_80074054(ctx, base);
}

// RANDOM SELECTION's superstars in the walk-on (v1.5 round 17): team A, its
// star's close-up, team B, its star's, then on to the kick-off. The walk-on
// is one of two, the game's choice: the circle (PMD_Circle, state 1; entry
// fn_800750F4, each frame fn_80074EFC) or the teams' pictures
// (PMD_VersusDisp, 2; fn_80074A50, fn_80074860). Each shows one team, then
// the other: its timer (r13-0xCD4) from 0x1E0 down, at 0xF0 the players of
// the team shown first marked (+0x11A6 1: the team not shown), at 0 on.
// Its entry has the announcer say the first team's name (30 frames on),
// "versus" (160) and the second's (235). Here: as the timer comes to 0xF0
// the walk-on waits for the shown team's star, the two calls held back and
// said as the second team's turn begins; as it comes to 1 it waits for the
// second's. Meanwhile its update is left out (its camera, the referees'
// places), its timer held; the lists' place shows the star's lines
// (fn_80174304). A pass or a shot in a team's turn (fn_80077288 from the
// update, which would end the walk-on) brings its star's close-up at once.
constexpr gekko::u32 kCircleSwitch = 0xF0, kCircleEnd = 1;
constexpr gekko::u32 kWalkOnCallsFrom[2][2] = {{0x8007527Cu, 0x80075288u}, {0x80074BD8u, 0x80074BE4u}};  // circle, pictures: versus, team B
constexpr gekko::u32 kSecondTeamCallLater = 0xEB - 0xA0;
constexpr gekko::u32 kPlayerSide = 0x8, kPlayerHidden = 0x11A6;

// The side the walk-on shows now (-1 none).
int circle_side(const gekko::u8* base) {
  const gekko::u32 players = ppc::load_be<gekko::u32>(base + kPitchPlayers);
  for (gekko::u32 i = 0; players && i < 22; ++i) {
    const gekko::u32 player = ppc::load_be<gekko::u32>(base + players + 4 * i);
    if (player && base[player + kPlayerHidden] == 1) return static_cast<int>(ppc::load_be<gekko::u32>(base + player + kPlayerSide) & 1) ^ 1;
  }
  return -1;
}

void circle_star(::ppc::Context& ctx, gekko::u8* base, int side) {
  g_show.timer = ppc::load_be<gekko::u32>(base + kStateTimer);
  g_show.single = true;
  if (side >= 0 && side < 2 && !g_stars[side].revealed) star_close_up(ctx, base, side);
  g_show.single = g_show.side >= 0;
}

// A walk-on's entry (before the game's).
void walk_on_entry() {
  g_circle_stage = vs4_random_menu::on() ? 0 : -1;
  g_circle_calls[0] = g_circle_calls[1] = 0;
}
// After it.
void walk_on_entered(gekko::u8* base) {
  if (g_circle_stage < 0) return;
  choose_stars(base);
  g_stars_frame = ppc::load_be<gekko::u32>(base + kFrameCount);
}
// Each frame of a walk-on, before its update: true while it waits.
bool walk_on_waits(::ppc::Context& ctx, gekko::u8* base) {
  if (!((g_circle_stage >= 0 && g_circle_stage < 2) || g_show.side >= 0)) return false;
  g_stars_frame = ppc::load_be<gekko::u32>(base + kFrameCount);  // (the lists are not drawn meanwhile)
  const gekko::u32 state = ppc::load_be<gekko::u32>(base + kPlayState);
  if (g_show.side >= 0 && g_show.state == state) {
    star_show_step(ctx, base);
    if (g_show.side >= 0) return true;
    // The first star shown: the second team's turn, its calls.
    if (g_circle_stage == 1)
      for (int i = 0; i < 2; ++i) {
        if (!g_circle_calls[i]) continue;
        const ::ppc::Context saved = ctx;
        ctx.lr = 0, ctx.gpr[3] = g_circle_calls[i], ctx.gpr[4] = i ? kSecondTeamCallLater : 0;
        fn_8008EF0C(ctx, base);
        ctx = saved;
        g_circle_calls[i] = 0;
      }
    return false;
  }
  if (g_circle_stage < 0) return false;
  const auto timer = static_cast<gekko::s32>(ppc::load_be<gekko::u32>(base + kStateTimer));
  if (g_circle_stage == 0 && timer <= static_cast<gekko::s32>(kCircleSwitch)) {
    g_circle_stage = 1;
    circle_star(ctx, base, circle_side(base));
  } else if (g_circle_stage == 1 && timer <= static_cast<gekko::s32>(kCircleEnd)) {
    g_circle_stage = 2;
    g_show_pending = false;
    circle_star(ctx, base, circle_side(base));
  }
  return g_show.side >= 0;
}


// SCENARIOS' opening (scenario.h intro_due): as the set piece (or the
// kick-off) is set up, the close-up of a player of the person's side as the
// announcer calls its name (the walk-on's calls: a team's at 0x82012000 by
// its code, the match's +0x1D a side, 0x18 apart; "versus" A902_2E), then
// the other side's player, "versus" and its name. Meanwhile the match waits
// (the set piece's update left out, below - the whole state machine left
// out, the players' figures stretched; at the kick-off its own update holds
// it, as for the superstars); a pass or a shot goes on to the next.
constexpr gekko::u32 kTeamCalls = 0x82012000u, kVersusCall = 0xA9022E00u;
int g_intro_side = -1;  // the side shown and called
void intro_call(::ppc::Context& ctx, gekko::u8* base, int side) {
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
  if (!match || ppc::g_mem1_size < (kTeamCalls & 0x0FFFFFFFu) + 0x400) return;
  const gekko::u32 code = base[match + 0x18u * static_cast<gekko::u32>(side) + 0x1D];
  const gekko::u32 call = code < 0x100 ? ppc::load_be<gekko::u32>(base + kTeamCalls + 4 * code) : 0;
  const ::ppc::Context saved = ctx;
  if (side == 1) {
    ctx.lr = 0, ctx.gpr[3] = kVersusCall, ctx.gpr[4] = 0;
    fn_8008EF0C(ctx, base);
  }
  if (call) {
    ctx.lr = 0, ctx.gpr[3] = call, ctx.gpr[4] = side == 1 ? kSecondTeamCallLater : 0;
    fn_8008EF0C(ctx, base);
  }
  ctx = saved;
  std::fprintf(stderr, "[vs4] scenario: the opening's close-up of side %d (call %08X; state %u)\n", side, call,
               ppc::load_be<gekko::u32>(base + kPlayState));
}
// Each frame before the state machine: the opening started, its calls; true
// while it runs.
bool scenario_intro(::ppc::Context& ctx, gekko::u8* base) {
  if (!g_intro) {
    if (!vs4_scenario::intro_due(base) || star_showing()) return false;
    for (int side = 0; side < 2; ++side) {
      gekko::u32 info = 0;
      const gekko::u32 record = vs4_scenario::intro_player(base, side, &info);
      g_stars[side] = Star{record, info, false};
    }
    g_intro = true;
    g_intro_side = -1;
    g_show.timer = ppc::load_be<gekko::u32>(base + kStateTimer);
    g_show.single = false;
    if (!star_close_up(ctx, base, 0)) {
      g_intro = false;
      return false;
    }
  }
  if (g_show.side < 0) {  // shown: the match goes on
    g_intro = false;
    g_stars[0] = g_stars[1] = Star{};
    return false;
  }
  if (g_show.side != g_intro_side) {
    g_intro_side = g_show.side;
    intro_call(ctx, base, g_intro_side);
  }
  return true;  // the show runs in the state's update (fn_80074054, set_piece_waits)
}

// The set pieces' updates (PMD_CornerKick, _FreeKick, _PenaltyKick): the
// show instead while the opening runs.
bool set_piece_waits(::ppc::Context& ctx, gekko::u8* base) {
  if (!g_intro || g_show.side < 0 || !star_show_on(base)) return false;
  star_show_step(ctx, base);
  return true;
}
PPC_FUNC(fn_800730F4) {
  if (!set_piece_waits(ctx, base)) __imp__fn_800730F4(ctx, base);
}
PPC_FUNC(fn_80073014) {
  if (!set_piece_waits(ctx, base)) __imp__fn_80073014(ctx, base);
}
PPC_FUNC(fn_80072F5C) {
  if (!set_piece_waits(ctx, base)) __imp__fn_80072F5C(ctx, base);
}
// (And the foul's, PMD_Foul: a free kick's opening runs in it, scenario.cpp.)
PPC_FUNC(fn_80073744) {
  if (!set_piece_waits(ctx, base)) __imp__fn_80073744(ctx, base);
}

PPC_FUNC(fn_800750F4) {
  walk_on_entry();
  __imp__fn_800750F4(ctx, base);
  walk_on_entered(base);
}
PPC_FUNC(fn_80074A50) {
  walk_on_entry();
  __imp__fn_80074A50(ctx, base);
  walk_on_entered(base);
}
PPC_FUNC(fn_80074EFC) {
  if (walk_on_waits(ctx, base)) return;
  __imp__fn_80074EFC(ctx, base);
}
PPC_FUNC(fn_80074860) {
  if (walk_on_waits(ctx, base)) return;
  __imp__fn_80074860(ctx, base);
}

// A pass or a shot in a walk-on (it would end it): on to the shown team's
// star (the timer just above the stage's point: it comes there next frame).
bool circle_skipped(gekko::u8* base) {
  if (g_circle_stage < 0 || g_circle_stage >= 2) return false;
  ppc::store_be<gekko::u32>(base + kStateTimer, (g_circle_stage == 0 ? kCircleSwitch : kCircleEnd) + 1);
  return true;
}

// The walk-on's line-ups (fn_80174304 draws them in states 1 and 2): with the
// line-up after Start, in a person's match the line about it in the band at
// the bottom.
PPC_FUNC(fn_80174304) {
  // A superstar's close-up in a walk-on: the bar with the teams on, the list
  // left out (its rows, its panel: layout 0x12's 1 and 2, the game's each
  // frame), his lines instead.
  if (star_show_on(base)) {
    g_walk_on_rows_hidden = true;
    __imp__fn_80174304(ctx, base);
    g_walk_on_rows_hidden = false;
    const ::ppc::Context saved = ctx;
    for (gekko::u32 panel : {1u, 2u}) {
      ctx.lr = 0, ctx.gpr[3] = 0x12, ctx.gpr[4] = panel;
      fn_8011BDEC(ctx, base);
    }
    ctx = saved;
    star_show_lines(ctx, base);
    return;
  }
  __imp__fn_80174304(ctx, base);
  // SCENARIO (scenario.h): the scenario's title, minute and score below the walk-on's list.
  if (walk_on(base))
    if (const std::string caption = vs4_scenario::caption(base); !caption.empty()) hint_line(ctx, base, caption.c_str(), 412.0, 320.0, 0xFFD040FFu);
  if (line_up_on_start() && ppc::load_be<gekko::u32>(base + kLineup) == kLineupNone && walk_on(base) &&
      !vs4_league::penalties() && !vs4_random_menu::on() && !vs4_scenario::on() && (human(base, 0) || human(base, 1)))
    hint_line(ctx, base, "PRESS START TO SWITCH PLAYERS", 412.0);
}

PPC_FUNC(fn_80198AA4) {
  const bool in_play = ppc::load_be<gekko::u32>(base + kInPlay) == kInPlayOn;
  const bool ours = in_play || ppc::load_be<gekko::u32>(base + kLineup) == kLineupOn;
  const gekko::u32 scene = ppc::load_be<gekko::u32>(base + kSceneNow);
  if (in_play) {  // room for the change: the match's display away; the crowd's scene kept
    ppc::store_be<gekko::u32>(base + kCrowdSceneKept, ppc::load_be<gekko::u32>(base + kCrowdScene));
    clear_pairs(base);
    const ::ppc::Context saved = ctx;
    ctx.lr = 0;
    fn_8016D320(ctx, base);
    ctx = saved;
  }
  if (ours) ppc::store_be<gekko::u32>(base + kSceneNow, kHalfTimeScene);
  __imp__fn_80198AA4(ctx, base);
  if (ours) ppc::store_be<gekko::u32>(base + kSceneNow, scene);
}

PPC_FUNC(fn_80074280) {
  // SCENARIOS (scenario.h): no walk-on, the kick-off's entry as after it.
  if (vs4_scenario::walk_on_skipped()) ppc::store_be<gekko::u32>(base + kPreviousState, kVersusState);
  if (ppc::load_be<gekko::u32>(base + kLineup) == kLineupKickOff) {
    ppc::store_be<gekko::u32>(base + kPreviousState, kVersusState);
    ppc::store_be<gekko::u32>(base + kLineup, kLineupNone);
  }
  // After a change at a stoppage and the walk-on, as after the change.
  if (ppc::load_be<gekko::u32>(base + kInPlay) == kInPlayResuming && ppc::load_be<gekko::u32>(base + kPreviousState) == kLatterHalfStart)
    ppc::store_be<gekko::u32>(base + kPreviousState, kMemberChange);
  __imp__fn_80074280(ctx, base);
  extra_time_kick_off(base);
  // RANDOM SELECTION's superstars, after the walk-on (above).
  // (In the circle both are shown before: here only one it missed.)
  g_circle_stage = -1;
  if (g_show_pending && vs4_random_menu::on()) {
    g_show_pending = false;
    g_show.timer = ppc::load_be<gekko::u32>(base + kStateTimer);
    g_show.single = false;
    star_close_up(ctx, base, 0);
  }
}

// SCENARIOS' stadium (scenario.h venue_name): the stadium's name
// (fn_800DC80C, r3 its slot or -1 the match's: a pointer to it) and its
// capacity (fn_800DC7C4: the number), as the match-ups' box (fn_80177744)
// shows them; its spectators the match's record's (r13-0x930, +0xC) before
// it is drawn.
PPC_FUNC(fn_800DC80C) {
  if (static_cast<gekko::s32>(ctx.gpr[3]) == -1)
    if (const gekko::u32 name = vs4_scenario::venue_name(base)) {
      ctx.gpr[3] = name;
      return;
    }
  __imp__fn_800DC80C(ctx, base);
}
PPC_FUNC(fn_800DC7C4) {
  if (static_cast<gekko::s32>(ctx.gpr[3]) == -1)
    if (const int capacity = vs4_scenario::venue_capacity(); capacity > 0) {
      ctx.gpr[3] = static_cast<gekko::u32>(capacity);
      return;
    }
  __imp__fn_800DC7C4(ctx, base);
}
PPC_FUNC(fn_80177744) {
  if (const int spectators = vs4_scenario::venue_spectators(); spectators > 0)
    if (const gekko::u32 record = ppc::load_be<gekko::u32>(base + kR13 - 0x930))
      ppc::store_be<gekko::u32>(base + record + 0xC, static_cast<gekko::u32>(spectators));
  __imp__fn_80177744(ctx, base);
}

PPC_FUNC(fn_80177100) {
  __imp__fn_80177100(ctx, base);
  if (ppc::load_be<gekko::u32>(base + kR13 - 0xCF4) != kWalkOnScreen) return;
  const std::string caption = vs4_names::stadium_caption(base, g_match_stadium);
  if (caption.empty()) return;
  std::memset(base + kCaptionText, 0, 0x40);
  std::memcpy(base + kCaptionText, caption.data(), std::min<std::size_t>(caption.size(), 0x3F));
  text_line(ctx, base, kCaptionText, 320.0, 426.0, true);
}

// The SEGA CUP's list (league.h) over its bracket (screen 24, fn_8017D3A4
// draws it): each COM team's level in its cell, the team chosen and the
// buttons below. And the new teams' flags (menus.h).
PPC_FUNC(fn_8017D3A4) {
  __imp__fn_8017D3A4(ctx, base);
  vs4_menus::bracket_flags(ctx, base);
  for (const vs4_league::SegaText& t : vs4_league::sega_list_texts(base)) text_line(ctx, base, t.text, t.x, t.y, t.centred);
}

PPC_FUNC(fn_800DBBE0) {
  if (static_cast<gekko::u32>(ctx.lr) == kStadiumChoiceLoad) {
    int stadium = g_stadium.load(std::memory_order_relaxed);
    if (stadium == -2) {
      stadium = std::uniform_int_distribution<int>(0, kStadiumSlots - 2)(g_stadium_random);
      if (stadium >= kTestStage) ++stadium;
    }
    if (stadium >= 0 && stadium < kStadiumSlots && stadium != kTestStage) {
      ctx.gpr[3] = static_cast<gekko::u32>(stadium);
      const int round = static_cast<gekko::s8>(base[kRound]);
      if (round >= 0 && round < 5) ppc::store_be<gekko::u32>(base + kRoundStadiums + 4u * static_cast<gekko::u32>(round), static_cast<gekko::u32>(stadium));
    }
    g_match_stadium = static_cast<gekko::s8>(ctx.gpr[3]);
  }
  const int time = g_time_of_day.load(std::memory_order_relaxed);
  if (time != 0) {
    const gekko::u32 stage = ppc::load_be<gekko::u32>(base + kStage);
    const gekko::u32 record = static_cast<gekko::u32>(ctx.gpr[4]);
    const int stadium = record ? static_cast<gekko::s8>(base[record + 5]) : static_cast<gekko::s8>(ctx.gpr[3]);
    if (stage) base[stage + 8] = static_cast<gekko::u8>(stadium == 16 ? 0 : time == 1 ? 0 : time);
  }
  __imp__fn_800DBBE0(ctx, base);
}


}  // namespace guest

namespace guest {
// More teams (teams.h). The game loads its countries and builds the team
// select's lists from them (fn_801844E4 calls fn_801840E0): with the tables of
// 128 made, the lists are built again, the new teams in them.
PPC_FUNC(fn_801844E4) {
  __imp__fn_801844E4(ctx, base);
  vs4_teams::on_countries_loaded(base);
  fn_801840E0(ctx, base);
}

PPC_FUNC(fn_801840E0) {
  __imp__fn_801840E0(ctx, base);
  vs4_teams::after_select_lists(base);
}

// A team's name in the game's other script: r4 the team (fn_801BAFE8), or the
// team at +4 of r3's record (fn_801BB02C). The game has none for 72 on.
PPC_FUNC(fn_801BAFE8) {
  if (const gekko::u32 name = vs4_teams::japanese_name(base, static_cast<int>(ctx.gpr[4]))) {
    ctx.gpr[3] = name;
    return;
  }
  __imp__fn_801BAFE8(ctx, base);
}

// A league match ends as two players' would (league.h): no "QUALIFIED", no
// "YOU LOSE".
PPC_FUNC(fn_8006C0AC) {
  __imp__fn_8006C0AC(ctx, base);
  vs4_league::after_result(base);
}

PPC_FUNC(fn_8006BF44) {
  __imp__fn_8006BF44(ctx, base);
  vs4_league::after_result(base);
}

// The league's team choice skips the step of the ghost to record (league.h),
// going on and back.
PPC_FUNC(fn_801BC4AC) {
  const gekko::u32 steps = static_cast<gekko::u32>(ctx.gpr[3]);
  __imp__fn_801BC4AC(ctx, base);
  if (ctx.gpr[3] == 0 && vs4_league::after_step(base, steps)) {
    ctx.gpr[3] = steps;
    __imp__fn_801BC4AC(ctx, base);
  }
}

PPC_FUNC(fn_801BC270) {
  const gekko::u32 steps = static_cast<gekko::u32>(ctx.gpr[3]);
  __imp__fn_801BC270(ctx, base);
  if (ctx.gpr[3] == 0 && vs4_league::after_step(base, steps)) {
    ctx.gpr[3] = steps;
    __imp__fn_801BC270(ctx, base);
  }
}

// The team a league place stands for (fn_801BAD18, r3 the place's record,
// the team at +4; 65-71 a random one of a region): the game's gives Japan (0)
// for 72 on, so a new team would play as Japan.
PPC_FUNC(fn_801BAD18) {
  const int team = static_cast<int>(ppc::load_be<gekko::u32>(base + static_cast<gekko::u32>(ctx.gpr[3]) + 4));
  if (vs4_teams::is_new(team)) {
    ctx.gpr[3] = static_cast<gekko::u32>(team);
    return;
  }
  __imp__fn_801BAD18(ctx, base);
}

PPC_FUNC(fn_801BB02C) {
  const int team = static_cast<int>(ppc::load_be<gekko::u32>(base + static_cast<gekko::u32>(ctx.gpr[3]) + 4));
  if (const gekko::u32 name = vs4_teams::japanese_name(base, team)) {
    ctx.gpr[3] = name;
    return;
  }
  __imp__fn_801BB02C(ctx, base);
}

// A match's kit files load as objects (r3): recomp.toml makes the two places
// that load the teams' ask for team + 0x200 (the kit) and team + 0x300 (its
// numbers); here they become the game's team + 1 and team + 0x42, or for a new
// team the referee's (64) with the team's code lent to it.
PPC_FUNC(fn_8005FAEC) {
  const gekko::u32 object = static_cast<gekko::u32>(ctx.gpr[3]);
  if (object < 0x200) {
    __imp__fn_8005FAEC(ctx, base);
    return;
  }
  const bool numbers = object >= 0x300;
  const int team = static_cast<int>(object - (numbers ? 0x300 : 0x200));
  const bool lent = vs4_teams::lend_code(base, team);
  const int as = lent ? 64 : team;
  ctx.gpr[3] = static_cast<gekko::u32>(numbers ? as + 0x42 : as + 1);
  __imp__fn_8005FAEC(ctx, base);
  if (lent) vs4_teams::restore_code(base);
}

// The pictures and layouts the game loads by number: their table is moved to
// spare memory (recomp.toml) and made before its first use (teams.h).
PPC_FUNC(fn_8011BE74) {
  vs4_teams::make_resources(base);
  __imp__fn_8011BE74(ctx, base);
}

PPC_FUNC(fn_8011DE6C) {
  vs4_teams::make_resources(base);
  __imp__fn_8011DE6C(ctx, base);
}

PPC_FUNC(fn_8011E0AC) {
  vs4_teams::make_resources(base);
  __imp__fn_8011E0AC(ctx, base);
}

// The team select list's flags (teams.h): its layout once bound, and the
// rows' flags set before a player's list is drawn.
PPC_FUNC(fn_80237E28) {
  const gekko::u32 data = static_cast<gekko::u32>(ctx.gpr[4]);
  __imp__fn_80237E28(ctx, base);
  vs4_teams::on_layout_bound(base, data);
}

// The match display's parts off (Settings::hud_*): its layout (4) nodes
// left out as they are drawn, with the nodes under them, the game's own
// state untouched (its animations, which panel is in or out). A node of a
// layout (fn_80237420, r3: +4 its animation, +0x18 its first child, +0x1C
// the next) is drawn, then its children (fn_80236558 from 802365A4, the
// list): a child of one left out is left out. Layout 4's animations are
// the slot's (the layouts' table at r13+0x46C, 64 bytes a slot, the slot
// of layout 4 a byte at 8042D388 + 4 * 12 + 1) table at +8, 0x80 bytes each,
// +0xC of them; a node's animation is its part (hud_part_of). Also the
// statistics board's codes of the new teams (teams.h).
constexpr gekko::u32 kLayoutSlots = 0x8042D388, kLayoutsTable = kR13 + 0x46C;
int layout_animation(const gekko::u8* base, gekko::u32 node, gekko::u32 layout) {
  const gekko::u32 table = ppc::load_be<gekko::u32>(base + kLayoutsTable);
  if (!table) return -1;
  const gekko::u32 slot = table + 64u * base[kLayoutSlots + layout * 12 + 1];
  const gekko::u32 animations = ppc::load_be<gekko::u32>(base + slot + 8), count = ppc::load_be<gekko::u32>(base + slot + 0xC);
  const gekko::u32 a = ppc::load_be<gekko::u32>(base + node + 4);
  if (!animations || a < animations || a >= animations + 0x80u * count || (a - animations) % 0x80u) return -1;
  return static_cast<int>((a - animations) / 0x80u);
}
int layout4_animation(const gekko::u8* base, gekko::u32 node) { return layout_animation(base, node, 4); }
// A superstar's close-up in a walk-on (round 18): the bar at the top with
// the teams (the walk-on's layout, 0x12: its animations 3 to 8, the bars,
// "VS" and the flags; their names left out where drawn, fn_8008A688 and
// fn_80088260 from 80174804 and 80174824) left out as the scoreboard; and
// its dark bands at the top and the bottom (its 0, round 19: "the grey
// behind" disturbing too).
constexpr gekko::u32 kWalkOnLayout = 0x12;
constexpr int kWalkOnBands = 0, kWalkOnBarFirst = 3, kWalkOnBarLast = 8;
bool star_show_on(const gekko::u8* base);
bool walk_on_bar_hidden(const gekko::u8* base, gekko::u32 node) {
  if (!star_show_on(base)) return false;
  const int animation = layout_animation(base, node, kWalkOnLayout);
  return animation == kWalkOnBands || (animation >= kWalkOnBarFirst && animation <= kWalkOnBarLast);
}
PPC_FUNC(fn_80237420) {
  {
    const int animation = layout4_animation(base, static_cast<gekko::u32>(ctx.gpr[3]));
    const int part = animation >= 0 ? hud_part_of(animation) : 0;
    g_hud_last_hidden = g_hud_parent_hidden || (part && hud_hidden(part)) || walk_on_bar_hidden(base, static_cast<gekko::u32>(ctx.gpr[3]));
    if (g_hud_last_hidden) return;
  }
  vs4_teams::before_node_drawn(base, static_cast<gekko::u32>(ctx.gpr[3]), ctx.fpr[1].d0());
  __imp__fn_80237420(ctx, base);
  vs4_teams::after_node_drawn();
  g_hud_last_hidden = false;  // (whatever it drew in between)
}

PPC_FUNC(fn_80237D98) {
  const gekko::u32 layout = static_cast<gekko::u32>(ctx.gpr[3]), out = static_cast<gekko::u32>(ctx.gpr[4]);
  const gekko::u32 cell = static_cast<gekko::u32>(ctx.gpr[5]);
  __imp__fn_80237D98(ctx, base);
  vs4_teams::after_cell_picked(base, layout, cell, out);
  vs4_league::after_cell_picked(base, out);
  // The match-ups screen's first word (league.h match_word_v).
  if (ppc::load_be<gekko::u32>(base + kR13 - 0xCF4) == 41) {
    auto uv = [&](int k) {
      const gekko::u32 b = ppc::load_be<gekko::u32>(base + out + 4u * static_cast<gekko::u32>(k));
      float f;
      std::memcpy(&f, &b, 4);
      return f * 256.0f;
    };
    const float v = vs4_league::match_word_v(base);
    if (v >= 0 && std::fabs(uv(0) - 122.5f) < 0.6f && std::fabs(uv(1) - 242.5f) < 0.6f && std::fabs(uv(3) - 256.5f) < 0.6f)
      for (const auto& [k, value] : {std::pair<int, float>{1, v}, {3, v + 14.0f}}) {
        const float f = value / 256.0f;
        gekko::u32 b;
        std::memcpy(&b, &f, 4);
        ppc::store_be<gekko::u32>(base + out + 4u * static_cast<gekko::u32>(k), b);
      }
  }
}

PPC_FUNC(fn_801716B8) {
  vs4_teams::before_list_drawn(base, static_cast<gekko::u32>(ctx.gpr[3]), static_cast<gekko::s16>(ctx.gpr[4]));
  __imp__fn_801716B8(ctx, base);
}

// Scrolling a team select tab of more than 10 teams (teams.h): the cursor of
// the team list (moved at 800CA838 and 800CA880, r4 the row) and the game
// looking for a team's place (fn_80183FB8, r3 the team).
PPC_FUNC(fn_800C8C60) {
  const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
  const gekko::u32 row_at = static_cast<gekko::u32>(ctx.gpr[4]);
  const bool list = from == 0x800CA83Cu || from == 0x800CA884u;
  const int before = list ? static_cast<int>(ppc::load_be<gekko::u32>(base + row_at)) : 0;
  int before_grid = 0;
  const bool grid_column = from == 0x801BB1A8u, grid_row = from == 0x801BB1C4u;  // the league's country grid
  if (grid_column || grid_row) before_grid = static_cast<int>(ppc::load_be<gekko::u32>(base + row_at + (grid_column ? 4 : 0)));
  if (grid_row) ctx.gpr[6] = vs4_league::kGridRows - 1;  // its last row
  __imp__fn_800C8C60(ctx, base);
  if (list) vs4_teams::after_cursor_moved(base, row_at, before);
  if (from == 0x80160AD0u) vs4_league::after_top_cursor(base, row_at);
  if (grid_column || grid_row) vs4_league::after_grid_cursor(base, grid_row ? row_at - 4 : row_at, grid_row, before_grid);
  vs4_teams::refresh_icons(base);
}

// The league's country grid (league.h): its cells' teams from the tabs' whole
// lists, no row of regions. fn_801BAF30 (r4 column, r5 row): the team;
// fn_801BAEF0: whether the cell has one; fn_801BAF84 (r3 a place's record):
// the place takes the cell's team (+4); fn_801BADE8 (r3 the record, r4 and
// r5 where to put the column and row): the cell of the place's team. The
// drawing asks fn_80183FAC (r3 the column) how many rows have a team.
PPC_FUNC(fn_801BAF30) {
  ctx.gpr[3] = static_cast<gekko::u32>(std::max(vs4_league::grid_team(static_cast<int>(ctx.gpr[4]), static_cast<int>(ctx.gpr[5])), 0));
}

PPC_FUNC(fn_801BAEF0) {
  const int team = vs4_league::grid_team(static_cast<int>(ctx.gpr[4]), static_cast<int>(ctx.gpr[5]));
  ctx.gpr[3] = team >= 0 ? 1 : 0;
  // Confirmed (the grid's button): not a team an earlier row has.
  if (team >= 0 && static_cast<gekko::u32>(ctx.lr) == 0x801BB204u && vs4_league::team_taken(base, team)) ctx.gpr[3] = 0;
}

PPC_FUNC(fn_801BAF84) {
  const int team = vs4_league::grid_team(static_cast<int>(ctx.gpr[4]), static_cast<int>(ctx.gpr[5]));
  ppc::store_be<gekko::u32>(base + static_cast<gekko::u32>(ctx.gpr[3]) + 4, static_cast<gekko::u32>(std::max(team, 0)));
}

PPC_FUNC(fn_801BADE8) {
  int column = 0, row = 0;
  vs4_league::grid_find(static_cast<int>(ppc::load_be<gekko::u32>(base + static_cast<gekko::u32>(ctx.gpr[3]) + 4)), &column, &row);
  ppc::store_be<gekko::u32>(base + static_cast<gekko::u32>(ctx.gpr[4]), static_cast<gekko::u32>(column));
  ppc::store_be<gekko::u32>(base + static_cast<gekko::u32>(ctx.gpr[5]), static_cast<gekko::u32>(row));
}

PPC_FUNC(fn_80183FAC) {
  if (static_cast<gekko::u32>(ctx.lr) == 0x801BB0C8u) {
    ctx.gpr[3] = static_cast<gekko::u32>(std::min(vs4_teams::tab_size(static_cast<gekko::s8>(ctx.gpr[3])), vs4_league::kGridRows));
    return;
  }
  __imp__fn_80183FAC(ctx, base);
}

PPC_FUNC(fn_80183FB8) {
  vs4_teams::before_find(base, static_cast<gekko::s8>(ctx.gpr[3]));
  __imp__fn_80183FB8(ctx, base);
}

PPC_FUNC(fn_80057330) {
  vs4_teams::before_qualifying();
  __imp__fn_80057330(ctx, base);
}

// A qualifying group (teams.h): the new teams of its confederation play in it.
PPC_FUNC(fn_80056FBC) {
  const gekko::u32 list = static_cast<gekko::u32>(ctx.gpr[4]);
  const int count = static_cast<gekko::s8>(ctx.gpr[3]);
  int n = 0;
  const gekko::u32 ours = vs4_teams::group_with_new_teams(base, list, count, &n);
  if (!ours) {
    __imp__fn_80056FBC(ctx, base);
    return;
  }
  ctx.gpr[3] = static_cast<gekko::u32>(n);
  ctx.gpr[4] = ours;
  __imp__fn_80056FBC(ctx, base);
  vs4_teams::group_played(base, ours, list, count);
}

// The announcer's calls (fn_8008EFBC: r3 the call, said now). The game has
// more calls than it says: these are said too, mixed in among its own.
// - A goal (fn_80072BD4, from 80072DCC): the game picks one of eleven
//   (A902_45 to 4F, never one twice running); six more of the same kind come
//   in as often each (A902_40, 51, 5C; A908_24, 2A, 2D), never the same of
//   these twice running. In the golden goal's time "Golden goal" (A902_55);
//   a lucky goal (below) half the time "Lucky goal" (A908_32).
// - An own goal (from 80072C48, A902_56): one of the four own goals'
//   (A902_56 to 59).
// - The shoot-out's start (fn_80070E9C, "PK" A902_33): half the time "PK
//   match" (A902_62).
// A lucky goal: one the last touch before it was the other team's (a
// defender's or the keeper's) yet given to the scoring team's shooter, no own
// goal. The goal's scorer is found by fn_8006CDCC (each frame; M = r13-0xED8,
// +0x7BC set in a goal's frame alone): the side
// that scores, its +0x7D1 and +0x207 through r13-0x8C8 (+0x74 a word each);
// +0x207 the side of the ball's last touch. The own goal's flag (r13-0xBAC)
// is set after it when the scorer is the other side's.
constexpr gekko::u32 kGoalCallFrom = 0x80072DD0, kOwnGoalCallFrom = 0x80072C54, kShootOutCallFrom = 0x80070F04;
constexpr gekko::u32 kGoalCalls = 11, kGoalCallExtras[] = {0xA9024000, 0xA9025100, 0xA9025C00, 0xA9082400, 0xA9082A00, 0xA9082D00};
constexpr gekko::u32 kOwnGoalCalls[] = {0xA9025600, 0xA9025700, 0xA9025800, 0xA9025900};
constexpr gekko::u32 kGoldenGoalCall = 0xA9025500, kLuckyGoalCall = 0xA9083200, kPkMatchCall = 0xA9026200;
constexpr gekko::u32 kBallState = kR13 - 0xED8, kGoalSides = kR13 - 0x8C8, kOwnGoal = kR13 - 0xBAC;
std::mt19937 g_call_random{std::random_device{}()};
bool g_lucky_goal = false;  // the last goal's

PPC_FUNC(fn_8006CDCC) {
  const gekko::u32 m = ppc::load_be<gekko::u32>(base + kBallState);
  const int touch = static_cast<gekko::s8>(base[m + 0x207]);
  int scoring = -1;
  if (base[m + 0x7BC] && (touch == 0 || touch == 1)) {
    const gekko::u32 sides = ppc::load_be<gekko::u32>(base + kGoalSides + 4u * static_cast<gekko::u32>(touch));
    const gekko::u32 net = static_cast<gekko::u32>(static_cast<gekko::s8>(base[m + 0x7D1]));
    scoring = static_cast<gekko::s8>(base[sides + 4u * net + 0x74 + 3]);
  }
  const bool goal = base[m + 0x7BC] != 0;  // each frame: a goal's only once
  __imp__fn_8006CDCC(ctx, base);
  if (!goal) return;
  g_lucky_goal = scoring >= 0 && touch != scoring && !ppc::load_be<gekko::u32>(base + kOwnGoal);
}

gekko::u32 goal_call(gekko::u8* base, gekko::u32 call) {
  const bool lucky = std::exchange(g_lucky_goal, false);
  if (ppc::load_be<gekko::u32>(base + kClockFlags) & kGoldenGoal) return kGoldenGoalCall;
  if (lucky && std::uniform_int_distribution<int>(0, 1)(g_call_random)) return kLuckyGoalCall;  // now and then
  static gekko::u32 last = 0;
  constexpr gekko::u32 extras = sizeof kGoalCallExtras / sizeof kGoalCallExtras[0];
  if (std::uniform_int_distribution<gekko::u32>(0, kGoalCalls + extras - 1)(g_call_random) < kGoalCalls) return call;
  gekko::u32 pick;
  do pick = kGoalCallExtras[std::uniform_int_distribution<gekko::u32>(0, extras - 1)(g_call_random)];
  while (pick == last);
  return last = pick;
}

// Start on the title (its sound A900_02 from 80051F28): the team
// selection's start next is the main menu's (below).
constexpr gekko::u32 kTitleStartCallFrom = 0x80051F28;
constexpr gekko::u32 kHalfTimeCallFrom = 0x800718A0, kHalfTimeCall = 0xA9025E00;
bool g_title_started = false;
PPC_FUNC(fn_8008EFBC) {
  const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
  const gekko::u32 call = static_cast<gekko::u32>(ctx.gpr[3]);
  if (from == kTitleStartCallFrom) g_title_started = true;
  if (g_change_cursor_muted && call == kFormationSound) return;
  // The half time's entry (fn_80071604, from 800718A0) says "Half time"
  // (A902_5E): not at the breaks before extra time and between its halves
  // (the match's +0x13 7 or 9, see fn_80071B40), where nothing is said.
  if (from == kHalfTimeCallFrom && call == kHalfTimeCall)
    if (const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
        match && (base[match + 0x13] == kExtraTimeBreak1 || base[match + 0x13] == kExtraTimeBreak2))
      return;
  if (from == kGoalCallFrom) ctx.gpr[3] = goal_call(base, call);
  else if (from == kOwnGoalCallFrom) ctx.gpr[3] = kOwnGoalCalls[std::uniform_int_distribution<int>(0, 3)(g_call_random)];
  else if (from == kShootOutCallFrom && std::uniform_int_distribution<int>(0, 1)(g_call_random)) ctx.gpr[3] = kPkMatchCall;
  __imp__fn_8008EFBC(ctx, base);
}

// A voice is queued (r3 its sound, r4 its delay, frames). The new teams have
// no call of their name (sound 0): nothing is said.
// The league's match-up (fn_8015F660) says "Exhibition match" second
// (from 8015F748): the tournament's round instead, nothing in the league
// (league.h match_up_call), and then its later calls (the stadium) come as
// much sooner as that call's room (72 frames). The line-up before the match
// (fn_80194A40, from 80194AAC) says "Suspension": the change of players'
// call instead (fn_80193864's, A9022D00).
constexpr gekko::u32 kMatchUpsCall = 0x8015F708, kExhibitionCallFrom = 0x8015F748, kMatchUpCallsEnd = 0x8015F8C4;
constexpr gekko::u32 kExhibitionCallRoom = 72;
constexpr gekko::u32 kSuspensionCall = 0xA9080D00, kSuspensionCallFrom = 0x80194AAC, kChangePlayersCall = 0xA9022D00;
// The match's opening (PMD 1) calls the first team, "versus", the second
// (from 80075270, 8007527C, 80075288); the highlights' start (PMD_GoalRush)
// calls "Highlights" (A9040000, from 800704C0).
constexpr gekko::u32 kOpeningCalls[3] = {0x80075270, 0x8007527C, 0x80075288}, kHighlightsCallFrom = 0x800704C0;
constexpr gekko::u32 kWaitingCalls = 0x8049D228;
constexpr gekko::u32 kWinnerCallFrom = 0x8006B438, kWinnerCall = 0xA9040200, kVictoryCall = 0xA9081200;
constexpr gekko::u32 kSelectTeamCallFrom = 0x800CBBAC, kSelectTeamCall = 0xA9020000, kWelcomeCall = 0xA9081F00;
constexpr gekko::u32 kNearMissCallFrom[2] = {0x800727FC, 0x80072810}, kSaveCalls[2] = {0xA9023E00, 0xA9023F00};
// Whether the player at a place on the pitch (r13-0x998) is a goalkeeper
// (his squad record's +0x14 low bits 0, as com_keeper_frame reads it); and
// whether the ball's last touch in play (r13-0xED8 +0x204, a place, kept
// as g_live_touch with g_live_touch_keeper) was one's.
bool keeper_at(const gekko::u8* base, int slot) {
  const gekko::u32 players = ppc::load_be<gekko::u32>(base + kR13 - 0x998);
  if (!players || slot < 0 || slot >= 22) return false;
  const gekko::u32 player = ppc::load_be<gekko::u32>(base + players + 4u * static_cast<gekko::u32>(slot));
  const gekko::u32 info = player ? ppc::load_be<gekko::u32>(base + player + 0x1630) : 0;
  const gekko::u32 record = info ? ppc::load_be<gekko::u32>(base + info + 8) : 0;
  if (record < kMatchSquads || record + 0x4C > kMatchSquads + 2 * kSquadSize) return false;
  return (ppc::load_be<gekko::u32>(base + record + 0x14) & 3u) == 0;
}
bool last_touch_keeper(const gekko::u8*) { return g_live_touch >= 0 && g_live_touch_keeper; }
gekko::u32 g_match_up_sooner = 0;
PPC_FUNC(fn_8008EF0C) {
  const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
  // The circle's "versus" and second team, held back (fn_80074EFC above).
  if (g_circle_stage == 0)
    for (const auto& calls : kWalkOnCallsFrom)
      for (int i = 0; i < 2; ++i)
        if (from == calls[i]) {
          g_circle_calls[i] = static_cast<gekko::u32>(ctx.gpr[3]);
          return;
        }
  // The instant replay says nothing (its start's "So close", "Nice save").
  if (g_ir != Ir::idle) return;
  if (from == kMatchUpsCall) g_match_up_sooner = 0;
  // SCENARIOS: after "Match ups" and its round, the stadium is not called
  // (its box shows the scenario's own, below).
  if (vs4_scenario::on() && from > kExhibitionCallFrom && from < kMatchUpCallsEnd) return;
  if (from == kExhibitionCallFrom) {
    ctx.gpr[3] = vs4_league::match_up_call(base);
    if (!ctx.gpr[3]) g_match_up_sooner = kExhibitionCallRoom;
  } else if (from > kExhibitionCallFrom && from < kMatchUpCallsEnd) {
    ctx.gpr[4] = static_cast<gekko::u32>(std::max(0, static_cast<int>(ctx.gpr[4]) - static_cast<int>(g_match_up_sooner)));
  }
  if (from == kSuspensionCallFrom && static_cast<gekko::u32>(ctx.gpr[3]) == kSuspensionCall && pre_match_line_up(base))
    ctx.gpr[3] = kChangePlayersCall;
  // The match's winner (fn_8006B324, from 8006B434, "Winner" A9040200):
  // half the time "Victory" (A908_12).
  if (from == kWinnerCallFrom && static_cast<gekko::u32>(ctx.gpr[3]) == kWinnerCall && std::uniform_int_distribution<int>(0, 1)(g_call_random))
    ctx.gpr[3] = kVictoryCall;
  // The team selection's start (fn_800CBAC8, from 800CBBA8, "Select team"
  // A902_00) comes for the main menu (the modes) too: there, right after
  // Start on the title, "Welcome" (A908_1F); "Select team" for the teams.
  if (from == kSelectTeamCallFrom && static_cast<gekko::u32>(ctx.gpr[3]) == kSelectTeamCall && g_title_started)
    ctx.gpr[3] = kWelcomeCall;
  if (from == kSelectTeamCallFrom) g_title_started = false;
  // A replay of a chance that was no goal (fn_800726C4, the replay's state 14:
  // no scorer) says "So close" or "Almost" (A902_3B, 3A, from 800727F8 and
  // 8007280C). When the ball's last touch was a goalkeeper's it was a save:
  // then "Nice save" or "Miracle save" (A902_3E, 3F, as often) instead.
  if ((from == kNearMissCallFrom[0] || from == kNearMissCallFrom[1]) && last_touch_keeper(base)) {
    ctx.gpr[3] = kSaveCalls[std::uniform_int_distribution<int>(0, 1)(g_call_random)];
  }
  // PENALTIES goes to the shoot-out as the match opens: the opening's calls
  // (the teams' names and "versus") would come over the shoot-out's "PK".
  if (vs4_league::penalties() && (from == kOpeningCalls[0] || from == kOpeningCalls[1] || from == kOpeningCalls[2])) return;
  // The calls waiting their delay (8049D228: a word of 16 bits, a slot's
  // in use, then 16 slots of 12 bytes: sound, delay) are the screens'
  // before: the match-ups' ("Exhibition match", then the stadium) came on
  // over the opening's when the screen was left quickly (marked). The
  // opening clears them.
  if (from == kOpeningCalls[0]) ppc::store_be<gekko::u32>(base + kWaitingCalls, 0);
  // After a shoot-out there are no highlights (fn_80070210): no "Highlights".
  if (from == kHighlightsCallFrom) {
    const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
    if (match && base[match + 0x13] == kPenaltiesPhase) return;
  }
  if (static_cast<gekko::u32>(ctx.gpr[3]) == 0) return;
  __imp__fn_8008EF0C(ctx, base);
}
// The unused countries' numbers (teams.h): fn_800B03F0 makes a side's shirt
// numbers from the numbers file the loader holds ([r13-0xC18]+4).
//
// It makes them for 16 players a side at most (side r3, the squad's words
// r4 to r5 at 80617478, each with a number, +0xC bits 13-18, and +0x10 not
// 0x2A): each player's four pictures into its room of 0x1600 bytes twice
// (8051D020 + 0x2C000 a side: 16 rooms, then 16 more at +0x16000), the
// pictures by number in two tables (80575020 and 80575220, 0x100 a side:
// 8 bytes a number, cleared first). It leaves out the players not among the
// match's sixteen (+0x10 0x2A), whom a complete squad (Settings::squads)
// brings on: every real player of the squad (complete_squads) the game has
// not made is made by a second pass (those made left out as 0x2A, the others
// counted in as the bench's 0x29 for it), whose pictures move to our memory
// (kMoreNumbers, the same layout) and whose numbers join the first tables.
// The numbers file is only loaded for this (fn_8005FAEC, 8005F9F8 after
// it), so every player's numbers are made here, before the match.
constexpr gekko::u32 kNumberRooms = 0x8051D020, kNumberRoomsSide = 0x2C000, kNumberRoomCount = 16;
constexpr gekko::u32 kNumberTables[2] = {0x80575020, 0x80575220}, kNumberTableSide = 0x100;
constexpr gekko::u32 kMoreNumbers = vs4_menus::kLeagueText + 0x10000;  // ours: 2 x 0x2C000
constexpr gekko::u8 kOutOfSquad = 0x2A, kOnBench = 0x29;  // a squad's place +0x10: its position, 0x29 the bench, 0x2A none
static_assert(kMoreNumbers + 2 * kNumberRoomsSide <= vs4_menus::kLeagueText + 0x80000, "in our spare memory");

// A squad's real player with a number (not a "Dummy", complete_squads).
bool real_number(const gekko::u8* base, gekko::u32 info) {
  const gekko::u32 record = info ? ppc::load_be<gekko::u32>(base + info + 8) : 0;
  return record && std::strncmp(reinterpret_cast<const char*>(base + record), "Dummy", 5) != 0 &&
         ((ppc::load_be<gekko::u32>(base + info + 0xC) >> 13) & 0x3F) != 0;
}

PPC_FUNC(fn_800B03F0) {
  const gekko::u32 loader = ppc::load_be<gekko::u32>(base + kR13 - 0xC18);
  if (loader) vs4_teams::before_numbers(base, ppc::load_be<gekko::u32>(base + loader + 4));
  const ::ppc::Context args = ctx;
  __imp__fn_800B03F0(ctx, base);
  const int side = static_cast<gekko::s8>(args.gpr[3]);
  const int first = static_cast<int>(args.gpr[4]), last = static_cast<int>(args.gpr[5]);
  if (side < 0 || side > 1 || !loader || !ppc::load_be<gekko::u32>(base + loader + 4) || first < 0 || last >= 2 * 0x21) return;
  // The players the game made (the first 16 with a number) and the rest.
  std::vector<gekko::u32> made, rest;
  for (int k = first; k <= last; ++k) {
    const gekko::u32 info = ppc::load_be<gekko::u32>(base + kSquadInfos + 4u * static_cast<gekko::u32>(k));
    if (k - first >= static_cast<int>(kRealPlaces) || !real_number(base, info)) continue;
    (base[info + 0x10] != kOutOfSquad && made.size() < kNumberRoomCount ? made : rest).push_back(info);
  }
  if (rest.size() > kNumberRoomCount) rest.resize(kNumberRoomCount);
  if (rest.empty() || g_squads.load(std::memory_order_relaxed) != 1) return;
  const gekko::u32 rooms = kNumberRooms + kNumberRoomsSide * static_cast<gekko::u32>(side);
  const gekko::u32 more = kMoreNumbers + kNumberRoomsSide * static_cast<gekko::u32>(side);
  std::vector<gekko::u8> rooms_made(base + rooms, base + rooms + kNumberRoomsSide);
  gekko::u8 tables[2][kNumberTableSide];
  for (int t = 0; t < 2; ++t) std::memcpy(tables[t], base + kNumberTables[t] + kNumberTableSide * static_cast<gekko::u32>(side), kNumberTableSide);
  std::vector<std::pair<gekko::u32, gekko::u8>> marks;  // each player's +0x10 as it was
  for (const gekko::u32 info : made) marks.emplace_back(info, base[info + 0x10]), base[info + 0x10] = kOutOfSquad;
  for (const gekko::u32 info : rest)
    if (base[info + 0x10] == kOutOfSquad) marks.emplace_back(info, kOutOfSquad), base[info + 0x10] = kOnBench;
  ctx = args;
  __imp__fn_800B03F0(ctx, base);
  for (const auto& [info, mark] : marks) base[info + 0x10] = mark;
  // The second pass's pictures to our memory, its numbers into the tables.
  std::memcpy(base + more, base + rooms, kNumberRoomsSide);
  std::memcpy(base + rooms, rooms_made.data(), kNumberRoomsSide);
  for (int t = 0; t < 2; ++t) {
    const gekko::u32 table = kNumberTables[t] + kNumberTableSide * static_cast<gekko::u32>(side);
    for (gekko::u32 at = 0; at < kNumberTableSide; at += 4) {
      const gekko::u32 picture = ppc::load_be<gekko::u32>(base + table + at);
      if (picture >= rooms && picture < rooms + kNumberRoomsSide) ppc::store_be<gekko::u32>(tables[t] + at, picture - rooms + more);
    }
    std::memcpy(base + table, tables[t], kNumberTableSide);
  }
  ctx = args;
}

// Complete squads: every player's face. fn_800AFF4C makes the match's faces
// before it (the referees' after, fn_800B0220): for each side the face pool
// (fn_801042DC side; fn_80103F40 makes 17 rooms of 0x1060 from the heap
// r13-0x12B8, their count at r13-0x7E8), then a face for each of the side's
// 33 squad words (80617478) not out of the match's sixteen (+0x10 0x2A), the
// 33rd always, built from the player's looks into a free room
// (fn_80103534, -1 when none is free) whose index goes to the player's +0xE
// bits 7-12, by which the match draws his head. A substitute from the bottom
// of a complete squad (Settings::squads) had none: no head, and the index he
// kept from before named another player's room. So every real player of the
// squad (real_number) is counted in for it (0x2A as the bench's 0x29), and
// the side's pool has a room for each.
//
// A side's faces live in its own heap (Kao1Heap r13-0xD6C, Kao2Heap
// r13-0xD68), 0xE0000 bytes each from the arena at start-up (fn_8003B080,
// fn_800F29FC start r3, end r4). Seventeen faces leave about 0x33000 of it
// free after their textures (fn_80103900); a face takes about 0x5800 with
// its room, and more faces need more of the textures. Thirty faces do not
// fit: the textures' allocation fails and their reading writes anywhere.
// So the two heaps are made in our memory instead (vs4_menus::kFaceHeaps),
// 0x180000 bytes each; the game's own two stay unused.
constexpr gekko::u32 kFaceHeapFrom[2] = {0x8003B15C, 0x8003B180};
constexpr gekko::u32 kFaceHeapSize = 0x180000;
static_assert(2 * kFaceHeapSize <= vs4_menus::kFaceMemory, "in our spare memory");
PPC_FUNC(fn_800F29FC) {
  const gekko::u32 from = static_cast<gekko::u32>(ctx.lr);
  for (gekko::u32 side = 0; side < 2; ++side)
    if (from == kFaceHeapFrom[side] && ppc::g_mem1_size >= (vs4_menus::kFaceHeaps & ~ppc::MEM1_CACHED) + vs4_menus::kFaceMemory) {
      ctx.gpr[3] = vs4_menus::kFaceHeaps + side * kFaceHeapSize;
      ctx.gpr[4] = ctx.gpr[3] + kFaceHeapSize;
    }
  __imp__fn_800F29FC(ctx, base);
}
constexpr gekko::u32 kFacePoolFrom = 0x800AFFB8;  // fn_800AFF4C's fn_80103F40 for a side
constexpr gekko::u32 kFaceSide = kR13 - 0x7F0;    // the pool fn_801042DC chose: the side
constexpr gekko::u32 kFaceWords = 0x21, kFaceRooms = 0x11;
gekko::u32 g_face_rooms[2] = {0, 0};
PPC_FUNC(fn_80103F40) {
  if (static_cast<gekko::u32>(ctx.lr) == kFacePoolFrom) {
    const gekko::u32 side = ppc::load_be<gekko::u32>(base + kFaceSide);
    if (side < 2 && g_face_rooms[side] > ctx.gpr[3]) ctx.gpr[3] = g_face_rooms[side];
  }
  __imp__fn_80103F40(ctx, base);
}
PPC_FUNC(fn_800AFF4C) {
  std::vector<std::pair<gekko::u32, gekko::u8>> marks;  // each player's +0x10 as it was
  g_face_rooms[0] = g_face_rooms[1] = 0;
  if (g_squads.load(std::memory_order_relaxed) == 1)
    for (gekko::u32 side = 0; side < 2; ++side) {
      gekko::u32 rooms = 0;
      for (gekko::u32 k = 0; k < kFaceWords; ++k) {
        const gekko::u32 info = ppc::load_be<gekko::u32>(base + kSquadInfos + 4u * (side * kFaceWords + k));
        if (!info) continue;
        if (k < kRealPlaces && base[info + 0x10] == kOutOfSquad && real_number(base, info))
          marks.emplace_back(info, kOutOfSquad), base[info + 0x10] = kOnBench;
        rooms += k == kFaceWords - 1 || base[info + 0x10] != kOutOfSquad;
      }
      g_face_rooms[side] = std::max(rooms, kFaceRooms);
    }
  __imp__fn_800AFF4C(ctx, base);
  for (const auto& [info, mark] : marks) base[info + 0x10] = mark;
  g_face_rooms[0] = g_face_rooms[1] = 0;
}
}  // namespace guest

namespace guest {
// SCENARIOS: the set pieces' takers a side's (fn_800DEB6C, r3 the side) as
// chosen, the scenario's then put in (scenario.h takers_chosen).
PPC_FUNC(fn_800DEB6C) {
  const int side = static_cast<gekko::s16>(ctx.gpr[3]);
  __imp__fn_800DEB6C(ctx, base);
  vs4_scenario::takers_chosen(base, side);
}
}  // namespace guest

bool vs4_scenario::intro_showing() { return guest::g_intro; }
