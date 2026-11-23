// SPDX-License-Identifier: GPL-3.0-or-later
//
// Virtua Striker 4 Ver.2006 (GVSJ8P): replacements for recompiled functions.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

#include "league.h"
#include "menus.h"
#include "names.h"
#include "shirts.h"
#include "teams.h"
#include "os/reboot.h"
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

void vs4_set_ball(gekko::u8*, int ball) { g_ball.store(ball - 1, std::memory_order_relaxed); }

void vs4_set_time_limits(gekko::u8*, bool on) { g_time_limits.store(on, std::memory_order_relaxed); }

void vs4_set_match_length(gekko::u8*, int percent) { g_match_length.store(percent, std::memory_order_relaxed); }

void vs4_set_time_of_day(gekko::u8*, int time) { g_time_of_day.store(time, std::memory_order_relaxed); }

// "COM strength" (Settings::com_level): -1 the game's own, else 0 to 4. The
// COM's AI is made by fn_8015E764 (r5 its level: 0 to 4, or 5 "from the test
// menu's difficulty and the round", as the Arcade Cup asks; the league asks
// for the level the player chose, which stays).
std::atomic<int> g_com_level{-1};

void vs4_set_com_level(gekko::u8*, int level) { g_com_level.store(level, std::memory_order_relaxed); }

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
PPC_FUNC(fn_80189D78) {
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
PPC_HOOK(Vs4TableEndText) {
  const gekko::u32 league = static_cast<gekko::u32>(ctx.gpr[31]);
  int places[8];
  const int count = vs4_league::champion_places(base, places);
  std::vector<std::string> names;
  const gekko::u32 records = ppc::load_be<gekko::u32>(base + league + 0x178);  // the places, 0x68 bytes each
  const ::ppc::Context saved = ctx;
  for (int i = 0; i < count && records; ++i) {
    ctx.gpr[3] = records + static_cast<gekko::u32>(places[i]) * 0x68 + 0xC;
    fn_801BB02C(ctx, base);  // its team's name (as the table's TEAM)
    const gekko::u32 at = static_cast<gekko::u32>(ctx.gpr[3]);
    names.emplace_back(reinterpret_cast<const char*>(base + at), at ? strnlen(reinterpret_cast<const char*>(base + at), 22) : 0);
  }
  ctx = saved;
  ctx.gpr[3] = vs4_league::end_text(base, names);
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

PPC_FUNC(fn_8016F840) {
  if (in_replay_display(ctx)) return;
  __imp__fn_8016F840(ctx, base);
}

PPC_FUNC(fn_80167AB4) {
  if (in_replay_display(ctx)) return;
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

// After a goal (PMD_Goal, 13), while the players celebrate, the match display
// (fn_801704DC: the scoreboard, then from 801707C8 the lower part,
// fn_8016FDC4: tactics, names, radar) shows only the scoreboard, as a replay
// does: the lower part is left out and its panels switched off.
constexpr gekko::u32 kGoal = 13;
PPC_FUNC(fn_8016FDC4) {
  if (ctx.lr == 0x801707CCu && ppc::load_be<gekko::u32>(base + kPlayState) == kGoal) {
    lower_panels_off(ctx, base);
    return;
  }
  __imp__fn_8016FDC4(ctx, base);
}

// Skipping a replay, the cheers or the draw (fn_800774B8, r3 the side whose
// person may skip; true if one pressed a pass or a shot): in a league match
// any person playing may (league.h).
PPC_FUNC(fn_800774B8) {
  __imp__fn_800774B8(ctx, base);
  if (static_cast<gekko::s8>(ctx.gpr[3]) == 0 && vs4_league::person_skips(base)) ctx.gpr[3] = 1;
}

// The highlights after the final whistle (PMD_GoalRush's update) end on the
// winner's player's pass or shot: in a league match any person's is put to
// both players for it (league.h).
PPC_FUNC(fn_80070210) {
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
// queued as the game queues its (fn_8008EF0C, r4 0x1E frames).
PPC_FUNC(fn_8006B324) {
  const gekko::u32 call = vs4_league::winner_call(base);
  if (!call) {
    __imp__fn_8006B324(ctx, base);
    return;
  }
  ctx.gpr[3] = call;
  ctx.gpr[4] = 0x1E;
  fn_8008EF0C(ctx, base);
}

PPC_FUNC(fn_8015F8C4) {
  if (vs4_league::skip_wanted_whole()) {
    int goals[2];
    simulate_match(ctx, base, vs4_league::side_team(base, 0), vs4_league::side_team(base, 1), goals);
    vs4_league::set_skip_score(goals[0], goals[1]);
  }
  vs4_league::before_end_exit(base);
  __imp__fn_8015F8C4(ctx, base);
}

// The main loop (see kScreenTimer): the screens where the player chooses,
// and the TIME shown while changing players, wait. Between matches, the match
// length is put in place (see kMatchTimes). The title's opening can be
// skipped, and on the title any button starts (see kFilm).
PPC_FUNC(fn_80051D18) {
  // Save states are taken and put back here, at the top of a frame
  // (save_states.h): every other guest thread waits in the same place then.
  save_states::frame_point(ctx);
  vs4_names::on_frame(base);
  title_buttons(base);
  vs4_league::on_frame(base);
  league_skip(ctx, base);
  apply_match_length(base);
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
PPC_FUNC(fn_80075EE4) {
  vs4_league::before_match_frame(base);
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

PPC_FUNC(fn_8009472C) {
  g_goal_replay = ppc::load_be<gekko::u32>(base + kPlayState) == kGoalReplay;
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

PPC_FUNC(fn_80236558) {
  const int side = hint_panel(base, static_cast<gekko::u32>(ctx.gpr[3]));
  if (side >= 0 && (!g_button_hints.load(std::memory_order_relaxed) || com_side(base, side))) return;
  // The COM's side's seconds to choose, too.
  const int seconds = match_part(base, static_cast<gekko::u32>(ctx.gpr[3]), kHintSeconds);
  if (seconds >= 0 && com_side(base, seconds)) return;
  __imp__fn_80236558(ctx, base);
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
PPC_FUNC(fn_800DBBE0) {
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

// The statistics board's codes of the new teams (teams.h).
PPC_FUNC(fn_80237420) {
  vs4_teams::before_node_drawn(base, static_cast<gekko::u32>(ctx.gpr[3]), ctx.fpr[1].d0());
  __imp__fn_80237420(ctx, base);
  vs4_teams::after_node_drawn();
}

PPC_FUNC(fn_80237D98) {
  const gekko::u32 layout = static_cast<gekko::u32>(ctx.gpr[3]), out = static_cast<gekko::u32>(ctx.gpr[4]);
  const gekko::u32 cell = static_cast<gekko::u32>(ctx.gpr[5]);
  __imp__fn_80237D98(ctx, base);
  vs4_teams::after_cell_picked(base, layout, cell, out);
  vs4_league::after_cell_picked(base, out);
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
  ctx.gpr[3] = vs4_league::grid_team(static_cast<int>(ctx.gpr[4]), static_cast<int>(ctx.gpr[5])) >= 0 ? 1 : 0;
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

// A voice is queued (r3 its sound, r4 > 0). The new teams have no call of
// their name (sound 0): nothing is said.
PPC_FUNC(fn_8008EF0C) {
  if (static_cast<gekko::u32>(ctx.gpr[3]) == 0) return;
  __imp__fn_8008EF0C(ctx, base);
}

// The unused countries' numbers (teams.h): fn_800B03F0 makes a side's shirt
// numbers from the numbers file the loader holds ([r13-0xC18]+4).
PPC_FUNC(fn_800B03F0) {
  const gekko::u32 loader = ppc::load_be<gekko::u32>(base + kR13 - 0xC18);
  if (loader) vs4_teams::before_numbers(base, ppc::load_be<gekko::u32>(base + loader + 4));
  __imp__fn_800B03F0(ctx, base);
}
}  // namespace guest

namespace guest {
}  // namespace guest

