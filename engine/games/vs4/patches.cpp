// SPDX-License-Identifier: GPL-3.0-or-later
//
// Virtua Striker 4 Ver.2006 (GVSJ8P): replacements for recompiled functions.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "names.h"
#include "shirts.h"
#include "os/reboot.h"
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
// The match's states: the set pieces, changing players, half time, continue,
// name entry.
constexpr gekko::u32 kThrowIn = 7, kGoalKick = 8, kCornerKick = 9, kFreeKick = 10, kPenaltyKick = 11;
constexpr gekko::u32 kMemberChange = 12, kHalfTime = 16, kContinue = 20, kNameEntry = 28;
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
  const int percent = g_match_length.load(std::memory_order_relaxed);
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

// The main loop (see kScreenTimer): the screens where the player chooses,
// and the TIME shown while changing players, wait. Between matches, the match
// length is put in place (see kMatchTimes).
PPC_FUNC(fn_80051D18) {
  apply_match_length(base);
  if (ppc::load_be<gekko::u32>(base + kPlayState) != kGoalReplay) g_goal_replay = false;  // see fn_8009472C
  if (!g_time_limits.load(std::memory_order_relaxed)) {
    const gekko::u32 screen = ppc::load_be<gekko::u32>(base + kScreen);
    if (screen == kSelectCountry || screen == kSelectVsCountry || screen == kCoachName || screen == kManagement)
      hold(base, kScreenTimer, kConfirmed);
    else if (ppc::load_be<gekko::u32>(base + kPlayState) == kMemberChange &&
             ppc::load_be<gekko::u32>(base + kPlayersDone) != 1)
      hold(base, kScreenTimer, 0);
  }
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
PPC_FUNC(fn_80075EE4) {
  if (!g_time_limits.load(std::memory_order_relaxed) &&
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
  if (g_start_forced) {
    unforce_best(base, g_start_was);
    g_start_forced = false;
  }
  __imp__fn_8008E3F0(ctx, base);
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
std::atomic<bool> g_button_hints{true};

void vs4_set_button_hints(gekko::u8*, bool on) { g_button_hints.store(on, std::memory_order_relaxed); }

// Whether `part` is one of the match layout's hint panels.
bool hint_panel(const gekko::u8* base, gekko::u32 part) {
  const gekko::u32 scene = ppc::load_be<gekko::u32>(base + kScene);
  if (!scene) return false;
  const gekko::u32 object = scene + 0x40u * base[kLayouts + 12 * kMatchLayout + 1];
  const gekko::u32 parts = ppc::load_be<gekko::u32>(base + object + 8);
  const gekko::u32 count = ppc::load_be<gekko::u32>(base + object + 0xC);
  for (const gekko::u32 panel : kHintPanels)
    if (panel < count && part == parts + 0x80u * panel) return true;
  return false;
}

PPC_FUNC(fn_80236558) {
  if (!g_button_hints.load(std::memory_order_relaxed) && hint_panel(base, static_cast<gekko::u32>(ctx.gpr[3]))) return;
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
// loaded "excel" files) and keeps where it is at 80683F60: the names in it
// can be the player's own ("Edited data", names.h).
PPC_FUNC(fn_8006AE20) {
  __imp__fn_8006AE20(ctx, base);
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

