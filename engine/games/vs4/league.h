// SPDX-License-Identifier: GPL-3.0-or-later
//
// The main menu and the league (v1.1), both the game's own: its programmers'
// "start menu" (mode 7: Game Start, Ghost League, back to the title) and
// "Ghost League" (mode 10: a league of 2 to 8 teams, each a player or the
// COM, with a table; its ghosts, recorded players' play, need the arcade's
// card and stay unused). The arcade never shows either. Here the start menu
// is the main menu: after Start on the title the game's team selection is
// left at once for it (the team selection's start sets up what the league
// needs: from the title directly it crashes); "Arcade Cup" goes back to the
// team selection. Their texts, Japanese and in a font with few kanji, are
// put in English; the league's country grid and table show each country's
// Japanese name (country_data +0x16), which here is its English one, short.
#pragma once

#include <string>
#include <vector>

#include "gekko/types.h"
#include "hw/state.h"

namespace vs4_league {

// Each frame, from the main loop (fn_80051D18), before the game's own.
// As the table comes, it takes no button for 1.5 s (one pressed to get
// through the match's end would go on to the next match at once).
void on_frame(gekko::u8* base);
// The controls of a league match: the game reads a side's from the player
// of its number (the first side, at home, player 1's), so a person playing
// away would play with player 2's. A match with one side a person's is
// played with the controls (the host's player 1 or 2: a gamepad, its keys)
// that went on from the table: true while the host's two players are to be
// swapped for it. From the host's input (any thread).
bool ports_swapped();
// The main menu's third entry (the game's BACK, to the title) is QUIT: true
// once it is chosen (the launcher ends the program, app::Game::quit_wanted).
bool quit_wanted();
// What the league keeps of its own (a skip under way, whose controls), in a
// save state (save_states.h).
void state(hw::StateIO& io);
// Skipping a replay or the highlights after the final whistle (a pass or a
// shot): the game takes it from the person of a certain side only (the
// goal's scorer's, fn_800774B8; the winner's, PMD_GoalRush, fn_80070210),
// which in the league, where it counts a COM's side as a person's too, can be
// the COM's. A league's match takes it from any person playing:
// person_skips(), the game's check true; skip_buttons(), the buttons the
// persons pressed (pressed for each player during GoalRush's update).
bool person_skips(const gekko::u8* base);
gekko::u16 skip_buttons(const gekko::u8* base);

// The league's country grid: a column for each tab of the team select, its
// rows the tab's whole list (up to 12; teams.h), without the game's last row
// of "a random team of the region" (65-71). recomp.toml makes its drawing
// (fn_801BB074) begin a row higher and draw 12 rows with no region row; the
// hooks of patches.cpp ask here. grid_team(): the team in a cell, -1 if none;
// grid_find(): a team's cell (column 0, row 0 if it has none).
inline constexpr int kGridRows = 12;
int grid_team(int column, int row);
void grid_find(int team, int* column, int* row);
// The grid's cursor has moved (fn_800C8C60 from 801BB1A8, the column, or
// 801BB1C4, the row): `at` its column and row (two words), `row_before` the
// row before. It stays on a team: down past a column's last goes to the
// first, up past the first to the last, to another column at most its last.
void after_grid_cursor(gekko::u8* base, gekko::u32 at, bool row_moved, int row_before);

// The league's first screen (fn_80160AA8) has moved its cursor (fn_800C8C60
// from 80160ACC, `at` the row: 0-2 the ghosts' matches, which need the
// arcade's card, 3 the league): it stays on the league.
void after_top_cursor(gekko::u8* base, gekko::u32 at);

// The team choice has gone a step on (fn_801BC4AC) or back (fn_801BC270),
// `steps` its record (r3), and not left the screen: true if the step is the
// ghost to record, which is then left as none and skipped (go on again).
bool after_step(gekko::u8* base, gekko::u32 steps);

// A match's end has set its result (fn_8006C0AC at the end of a half or of
// the match, fn_8006BF44 after penalties): the game's match record (r13 -
// 0xC10) +0x14. The arcade's single player game gives it from the player's
// side (+0xC): 3 won, 4 lost, 7 a draw, and goes on to "QUALIFIED", "YOU
// LOSE" or the next round's draw; two players' (+0x11 1) from the sides': 1
// the first won, 2 the second, 6 a draw. A league match is made the latter.
void after_result(gekko::u8* base);

// Simulating a match. The table (screen 40) before any match: a pass plays
// it (or, COM against COM, watches it: the game's), a shot simulates it
// (also one a person plays): the match is not played, the
// game's own simulation of a match (fn_800525CC, which plays the qualifying
// groups' other matches) gives its score, and the table has it at once. While
// such a match is watched, Start leaves it: the score so far stays, the time
// left is simulated on top (the simulation of a whole match, each of its
// goals kept as likely as the time left is of the match), so a team can only
// add goals. Either goes to the match's end screen (44), whose exit puts the
// score in the table (fn_8015F8C4 reads it from the match's record).
enum class Skip { none, simulate, leave };
// Each frame, from the main loop, before the game's: a skip asked for (the
// button is taken away). The caller asks for screen 44 and has the score
// made (simulate(), from the guest's code).
Skip com_button(gekko::u8* base);
// The teams of the match set up (the setup at r13-0x5B90, +0x58 a side's,
// 0x18 apart: fn_80160EBC puts them there leaving the table).
int side_team(const gekko::u8* base, int side);
// For "leave": the score so far, and the part of the match still to play (0
// to 1).
void score_so_far(const gekko::u8* base, int goals[2], double* left);
// A match to simulate whole waits for screen 44's exit (its teams set up).
bool skip_wanted_whole();
// The score a skipped match ends with (set before screen 44's exit, which
// reads it): kept until then.
void set_skip_score(int first, int second);
// Screen 44's exit (fn_8015F8C4) is about to put the match in the table: a
// skipped match's score is put in its record first.
void before_end_exit(gekko::u8* base);
// The markers over the players: their labels are loaded as a match is set
// up (fn_80053A70), "P1"/"P2" for a side whose byte says a person plays it,
// else "COM". The league says so for the COM's sides too: a side the COM
// plays gets "COM" (as in the Arcade Cup). `human` the game's byte.
gekko::u32 marker_human(const gekko::u8* base, int side, gekko::u8 human);

// The winner's cheers (PMD_Win, 21) show "WINNER" and the side's label,
// "P1" or "P2", cells of bmp/gameend_a.txb (256x256: "P1" at 0.0332,0.502,
// "P2" at 0.4395,0.252); the game has no "COM" in that lettering. When the
// COM has won a league match the label's cell is pointed at an empty place
// of the picture: "WINNER" alone. In a league match always so, whoever won
// (the side's label is no person's: the home side is "P1" whoever plays it).
// From fn_80237D98 (a cell picked, `out` its UVs u0 v0 u1 v1).
void after_cell_picked(gekko::u8* base, gekko::u32 out);

// The music (fn_8008E3F0, r3 the piece) the highlights after the final
// whistle start (PMD_GoalRush, 19, from 800704E4 to 80070578): a single
// player's match takes its round's (0 the group round's "highlight_qualify",
// whose announcer says the team has qualified for the International Cup),
// two players' 0x28 (the versus one). A league match takes the latter.
void before_music(const gekko::u8* base, gekko::u32 from, gekko::u32* piece);

// The announcer's call as the winner cheers (fn_8006B324, from PMD_Win's
// start): a single player's match in the group round (a league match is set
// up so) gets A9 04 01, "Qualified, proceeding to the International Cup".
// A league match gets the plain one of the same group instead, A9 04 02
// "Winner!", whoever won, as the picture shows "WINNER" alone (A9 04 03 / 04
// "Player 1 / 2, winner!" would go by the side, not by who plays it). 0: not
// the league (the game's own call).
gekko::u32 winner_call(const gekko::u8* base);

// Each frame of a match, before its state machine (fn_80075EE4). A league
// match is set up as a single player's (the match's kind, +0x11, 0): after a
// draw (PMD_Draw, 25) the game asks for "CONTINUE?" (20), as for a player who
// has not won (two players' show "GAME OVER"). A league match ends there, as
// after the winner's cheers: the flag "over" (r13-0xBBC 0x20000000) set, its
// screen goes on to the match's end and the table.
void before_match_frame(gekko::u8* base);

// The league's end. The game's table (fn_80161620) shows each place's rank,
// player, team, results, goal difference and points; at the end only "All
// matches played". Its order (fn_8017F620, after each match) is redone here
// (`table` its record): points, then goal difference, then goals scored, then
// the matches among the teams still level (their points, difference, goals).
// At the end teams level on all of it share their rank; the champions are
// those of rank 0, none when all are level (a draw).
void after_sort(gekko::u8* base, gekko::u32 table);
// At the end: the champions' places, 0 if none; their teams.
int champion_places(const gekko::u8* base, int places[8]);
int champion_teams(const gekko::u8* base, int teams[8]);
// The line below the table at the end (its guest address): "CHAMPION: <its
// team>" (yellow) or "DRAW - no champion.", then what the buttons do.
gekko::u32 end_text(gekko::u8* base, const std::vector<std::string>& names);
// A cell of the table's row `row` (0 the headings) drawn with `text`: the
// text to draw instead (yellow in a champion's row), `league` its record.
gekko::u32 champion_cell(gekko::u8* base, gekko::u32 league, int row, gekko::u32 text);
// The cell of a row's player (the second column, the game's "<place>P",
// fn_80161620 from 80161848): "C" for the COM, "P1", "P2", ... for the
// persons, in the order of their places. Then as champion_cell().
gekko::u32 player_text(gekko::u8* base, gekko::u32 league, int row, gekko::u32 text);
// A results column's heading (the game's "<place>P", from 80161928; `column`
// its position, in the rows' order): the team's code ("BEL").
gekko::u32 column_text(gekko::u8* base, gekko::u32 league, int column, gekko::u32 text);
// The text of the column of goals scored (GF, drawn before GD) in row `row`.
gekko::u32 goals_for_text(gekko::u8* base, gekko::u32 league, int row);
// The table at the end, each frame before the game's: a pass starts a new
// league (the league's first screen, 38, the caller asks for it), a shot goes
// to the main menu (asked for here). The button is taken away.
enum class End { none, new_league, main_menu };
End end_button(gekko::u8* base);
// True once as the table at the end is first shown with a champion: the
// announcer's "Winner!" (A9 04 02), then the champion's name (each
// champion's, when shared), as the match's start calls a team's.
bool end_call_due(const gekko::u8* base);

// The English short name for a country's Japanese name field (at most 14
// characters, what the league's grid has room for).
void short_name(const char* english, char out[23]);

}  // namespace vs4_league
