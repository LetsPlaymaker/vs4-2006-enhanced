// SPDX-License-Identifier: GPL-3.0-or-later
//
// SCENARIOS (v1.5): famous matches taken up in their second half - the
// score, the minute and the way play goes on (a kick-off, a corner, a free
// kick, a penalty) as they were; the person's side must win before the
// final whistle (a draw is not enough). Each scenario cleared is kept in the
// player's folder (scenarios_vs4.toml).
//
// It is an exhibition (league.h): the main menu's SCENARIO runs the league's
// own run with two places. Its team choice (39) is not shown: the places are
// put in (the scenario's teams, the person's side first, the COM's level)
// and the table (40) comes at once; there the scenario screens are drawn as
// RANDOM SELECTION's (random_menu.h layout, the same cells and boxes): the
// list (lever up/down, a pass plays, a shot goes back to the main menu) and,
// after a match, its result (a pass plays it again, a shot back to the
// list). Playing again goes through the league's first screen (38) once
// more (a new run: the old table is played).
//
// In the match (match_frame, before the state machine each frame): the
// walk-on as usual; as the kick-off is asked for the half is turned as the
// second half's start does (flags 0x20000, the ends; the match's phase +0x13
// 3, so that its time up is the final whistle) and the score put in; as the
// kick-off comes its half's time is set to the minute's (the match length
// as set) and, for a set piece, the ball is put out of play as the game
// does it itself (the ball's out record, the set piece's record) and the
// ball-out state (6) asked for, which sets a corner up; a free kick or a
// penalty is a foul as the game's (the foul state, 5: its spot in the
// penalty area a penalty). Players sent off before the minute go by the
// game's own sending-off (its card routine). VS4E_SCN_TEST tries the starts
// on the scenario chosen (scenario.cpp).
#pragma once

#include <string>
#include <vector>

#include "gekko/types.h"
#include "ppc/context.h"
#include "random_menu.h"

namespace vs4_scenario {

// The main menu's SCENARIO chosen (on) or another entry (off).
void choose(bool on);
bool on();
// While a scenario's match is set up or played.
bool active();

// Read the cleared scenarios from the player's folder (at start-up).
void set_user_dir(const std::string& user_dir);

// Each frame in the league's mode while on, before the game's: the team
// choice skipped, the list and the result screens on the table (they take
// every button). True once a scenario is chosen (the table may go on to the
// match: the caller presses for it).
bool frame(gekko::u8* base);
// A screen to ask for now (fn_80051CD0; 0 none), once.
gekko::u32 screen_due(gekko::u8* base);
// Back on the main menu or the title: off.
void leave(gekko::u8* base);

// The screens' layout (random_menu.h's types).
bool layout(gekko::u8* base, std::vector<vs4_random_menu::Cell>* cells, std::vector<vs4_random_menu::Box>* boxes,
            std::vector<vs4_random_menu::Flag>* flags);
const char* heading();

// Each frame of a match, before its state machine (fn_80075EE4).
void match_frame(::ppc::Context& ctx, gekko::u8* base);
// The draws' settings while a scenario's match is played: none (a draw is a
// draw: not cleared).
bool no_draw_rules();
// The walk-on left out (the kick-off asked for at once): true once, as the
// kick-off's entry comes (it then runs as after the walk-on).
bool walk_on_skipped();
// The opening's close-ups (patches.cpp, the superstars' show in the set
// piece's state, or the kick-off's): due now, once (the set piece set up).
bool intro_due(const gekko::u8* base);
bool intro_showing();  // the opening shown now (patches.cpp)
// Its player of a side (his record, his squad place in *info), the side's
// country's name.
gekko::u32 intro_player(const gekko::u8* base, int side, gekko::u32* info);
std::string intro_team(const gekko::u8* base, int side);
// The match-ups (and the match): the scenario's stadium - its name (guest
// memory written, 0 none), capacity, spectators (0 the game's) - and the
// round the announcer calls (0 the special match's; the stadium's name is
// not called).
gekko::u32 venue_name(gekko::u8* base);
// The match's picture black (its kick-off's, the walk-on left out) until the
// scenario's set piece is set up.
int cover_due(const gekko::u8* base);
// A side's set pieces' takers chosen (fn_800DEB6C): the scenario's put in.
void takers_chosen(gekko::u8* base, int side);  // its opacity, 0 (none) to 7
int venue_capacity();
int venue_spectators();
gekko::u32 match_up_call();
// The caption over the match's first seconds (the scenario's title, the
// minute and the task), "" none.
std::string caption(const gekko::u8* base);

}  // namespace vs4_scenario
