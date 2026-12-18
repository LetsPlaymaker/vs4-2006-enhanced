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

#include <functional>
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
// The league's next match (the league's run, its exhibition and its
// tournament): whether a person plays each side, as the game sets the
// match's controllers when that match is set up. False when there is none.
bool next_match_people(const gekko::u8* base, bool people[2]);
// The main menu's third entry (the game's BACK, to the title) is QUIT: true
// once it is chosen (the launcher ends the program, app::Game::quit_wanted).
bool quit_wanted();
// Y / Triangle (Through pass / Keeper out's key) was pressed, from the host's
// input (any thread): in the screens a main menu's entry leads to it goes
// back (on_frame): the league's first screen and its team choice (the game's
// own back, 0x40, which no key of the pad gave) and the team selection of the
// Arcade and the Sega Cup (to the main menu). Pressed elsewhere, nothing.
void back_pressed();
// The league's run is an exhibition (the main menu's EXHIBITION: one match,
// two teams; league.cpp): draws are decided there as in the Arcade Cup.
bool exhibition();
// The exhibition is PENALTIES (a penalty shoot-out only): its shoot-out is
// REAL PK (five each, then one each until a winner) whatever Draws says.
bool penalties();
// The league's run is a TOURNAMENT (a knock-out cup of 4 or 8 teams): every
// match is decided. before_advance(): the table (r3 of fn_8017F7C4) is about
// to go on to its next match: the cup's rounds are steered there.
bool tournament();
void before_advance(gekko::u8* base, gekko::u32 table);
// What the league keeps of its own (a skip under way, whose controls), in a
// save state (save_states.h).
void state(hw::StateIO& io);
// Skipping a replay or the highlights after the final whistle (a pass or a
// shot): the game takes it from the person of a certain side only (the
// goal's scorer's, fn_800774B8; the winner's, PMD_GoalRush, fn_80070210),
// which in the league, where it counts a COM's side as a person's too, can be
// the COM's, and elsewhere is the COM's after its goal (a person could not
// skip its replay: the Sega Cup, v1.4). Every match (any mode; the title's
// demo has no person) takes it from any person playing:
// person_skips(), the game's check true; skip_buttons(), the buttons the
// persons pressed (pressed for each player during GoalRush's update).
bool person_skips(const gekko::u8* base);

// The league's first screen (38, drawn by fn_80160888 as one flow of text:
// three rows, then the league's with LEAGUE < n TEAMS >, the cursor's): its
// hint (home and away, the lever up/down to change it) is drawn below the
// league's row, its text's address here (0 elsewhere, and in a tournament
// or an exhibition).
gekko::u32 top_hint(const gekko::u8* base);

// Back on the main menu from a match of the league's run (exhibition,
// penalties, tournament, league): the game starts no music there (its own
// comes from the title through the team select). True once, on the menu's
// first update after such a return: its music (the team select's) is due.
bool menu_music_due(const gekko::u8* base);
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

// FREE CUP (the main menu's): the Arcade Cup (mode 4) without its play-off,
// every match decided (golden goal, then penalties). Its 16 teams are the
// game's own draw, the bracket its INTERNATIONAL CUP (screen 24). As the
// first match is set up (screen 22's start, the round at +4 of the cup's
// record still 0), patches.cpp does what winning the play-off does
// (fn_80054284): round 1, the next opponent from the record's draw (+0x28
// a round), so screen 22 goes on to the bracket.
bool free_cup();

// The main menu shows it as SEGA CUP with its COM's level: lever left/right
// on its line chooses ARCADE (the Arcade Cup's own level, which the game
// gives every COM outside the league: 5), LEVEL 0-4 or RANDOM. sega_level_at:
// where the game's cursor function (fn_800C8C60) moves the choice this frame,
// 0 if the line is not chosen; after_sega_level takes it from there.
gekko::u32 sega_level_at(gekko::u8* base);
void after_sega_level(gekko::u8* base);
// The level is kept between starts in the player's folder (sega_cup_vs4.toml,
// `com_level = "arcade"`, 0 to 4 or "random"): read at start-up, written
// when it changes.
void set_user_dir(const std::string& user_dir);
// A free cup's COM's level for a match against `team`: -1 the Arcade Cup's
// own, else 0-4 (RANDOM: drawn anew each time). The team's from the list
// below, else the main menu's.
int sega_cup_level(int team);

// The SEGA CUP's list: its bracket (screen 24) waits before the first match
// with each of the 15 COM teams' level in its cell, first the main menu's.
// The lever up and down (either player's) chooses a team, left and right its
// level (ARCADE, LEVEL 0-4, RANDOM); Start or a short pass kicks off.
// sega_cup_new: a new SEGA CUP (its first match set up, patches.cpp).
// sega_list_open: each frame, whether the list is open (it opens then);
// sega_list_cursor_at / sega_list_level_at: the words the game's cursor
// function (fn_800C8C60) moves, after_sega_list takes them; close_sega_list:
// kicked off. sega_list_shown: open and not kicked off (the bracket's skip
// buttons wait, patches.cpp).
void sega_cup_new();
bool sega_list_open(gekko::u8* base);
int sega_list_count();
gekko::u32 sega_list_cursor_at(gekko::u8* base);
gekko::u32 sega_list_level_at(gekko::u8* base);
void after_sega_list(gekko::u8* base, bool cursor_moved);
void close_sega_list(gekko::u8* base);
// A SEGA CUP match's COM made (fn_80029A94) for `team`, its level's word at
// `at` (the Arcade Cup's own there): its level put there, again as the list
// closes.
void sega_com_made(gekko::u8* base, int team, gekko::u32 at);
bool sega_list_shown();
// Its texts to draw over the bracket (fn_8017D3A4): x, y (640x480), the
// text (guest), centred or not.
struct SegaText {
  float x = 0, y = 0;
  gekko::u32 text = 0;
  bool centred = true;
};
std::vector<SegaText> sega_list_texts(gekko::u8* base);

// RANDOM in the team choice's COM column (its sixth row, below LEVEL 4): the
// place's COM level is then kRandomComLevel (5), and each match draws 0-4
// for it (random_level) as its COM is made.
inline constexpr int kRandomComLevel = 5;
int random_level();

// No team twice (no mirror matches). The team choice's grid confirms a cell
// (fn_801BAEF0 from 801BB204, `team` the cell's): true if an earlier row has
// that team already; the hint under the grid then says so. (The grid has no
// region's random team, 65-71.)
bool team_taken(gekko::u8* base, int team);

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
// The match-ups screen before a match (41) says "EXHIBITION MATCH": its
// first word a cell of 256x256 lettering (u 122.5-256.5, v 242.5-256.5, the
// words right-aligned 14 apart: FINALE 172.5, MATCH 186.5, GROUP 200.5,
// DIVISION 214.5, SPECIAL 228.5, EXHIBITION 242.5). The word's top (v, in
// texels) for the match set up: DIVISION in the league, FINALE for the
// tournament's final, SPECIAL for its other rounds; -1 the game's own.
float match_word_v(const gekko::u8* base);
// Its announcer (fn_8015F660) says "Match ups" (A9021300), "Exhibition
// match" (A9021400), then the stadium. The second call for the match set up:
// the game's own in the exhibition, the tournament's round (as the Arcade
// Cup's map says them, fn_80054B80: A9020F00 the round of 16, A9021000 the
// quarter-final, A9021100 the semi-final, A9021200 the final), 0 (nothing)
// in the league.
gekko::u32 match_up_call(const gekko::u8* base);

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
// the league (the game's own call); kNoWinnerCall: none (the champion's
// ceremony comes, with its own).
constexpr gekko::u32 kNoWinnerCall = 0xFFFFFFFF;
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
// The table's rows as shown (menus.h draws behind them): each its team (the
// game's number: 0-63, 72 on the new ones; 65-71 a region's random one), who
// plays it (0 the COM, 1 on the persons in the places' order), whether it is
// first (with points) and, at the end, a champion. The count of rows, 0 when
// the table is not the league's (the tournament's bracket, no table).
struct TableRow {
  int team = -1;
  int person = 0;
  bool first = false;
  bool champion = false;
};
int table_rows(const gekko::u8* base, TableRow rows[8]);
// The team choice's rows (the places so far): each one's team once chosen,
// -1 before. The count of rows shown, 0 if not the team choice.
int choice_teams(const gekko::u8* base, int teams[8]);
// Its rows in all (+0x10 of its record: the league's teams), 0 none. The
// game draws them (fn_801BC718) centred: the headings' row at y 104 - 12 *
// (rows - 2), each row 24 high.
int choice_rows(const gekko::u8* base);
// The grid as drawn here (patches.cpp: Vs4ChoiceGrid*): with many rows the
// game's reached up over TEAM SELECT (eight: from y 20) and down to the
// tables under it; its headings' row now from y 64 at the highest, its rows
// lower (24 at most) so that it ends above y 244. `header_y` the headings'
// row's centre, `row` a row's height.
struct ChoiceGrid {
  int header_y, row;
};
ChoiceGrid choice_grid(int rows);
// The league's table has pages (the lever left/right, either player's): 0
// the table, then its fixtures, up to 7 rounds a page, each round's matches
// with their results (the next lit). table_page_at: the word the game's
// cursor function (fn_800C8C60) moves this frame, 0 if not the league's
// table (the tournament's bracket, the exhibition); table_pages: their count.
// table_page: the page shown (0 elsewhere). fixtures_cells: a fixtures
// page's cells to draw in place of the table (false on the table's page).
gekko::u32 table_page_at(gekko::u8* base);
// The table's results: the game draws each match in two cells (fn_80161248),
// the home team's row under the away team's column, then the other way
// round. A league of home and away has a match for each: only the first.
bool home_cells_only(const gekko::u8* base);
int table_pages(const gekko::u8* base);
int table_page(const gekko::u8* base);
// The last page: each team's statistics (played, won, drawn, lost, goals for
// and against, its last five results), in the table's order.
bool stats_page(const gekko::u8* base);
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
// The tournament's table (screen 40) is its bracket instead: columns for the
// rounds (QUARTER-FINALS, SEMI-FINALS, FINAL), each team a cell with its
// goals, and the CHAMPION. The next match's cells are lit (the league's blue),
// a played match's loser grey. `cup_bracket` gives the cells (fn_80189D78's:
// x and y the top left, the text, lit, the size) in place of the table's
// drawing (fn_80161620, `league` its r3), false if it is a league's;
// `name(place)` the place's team's name (none: the cells without texts).
// Left of each team's cell its flag (vs4_menus draws them and the rows'
// tints behind the cells, `flags`: where, the team, whose it is: 0 the COM,
// 1 P1, 2 P2, 3 a later person; the champion's too).
struct CupCell {
  int x, y, w, h;
  gekko::u32 text;
  bool lit;
};
struct CupFlag {
  int x, y, w, h;  // the flag's room; its row (flag, name, goals) row_w wide
  int row_w;
  int team, person;
  bool champion;
};
bool cup_bracket(gekko::u8* base, gekko::u32 league, const std::function<std::string(int)>& name,
                 std::vector<CupCell>& cells, std::vector<CupFlag>* flags = nullptr);
// The league table's fixtures page (table_page above).
bool fixtures_cells(gekko::u8* base, gekko::u32 league, std::vector<CupCell>& cells);

enum class End { none, new_league, main_menu };
End end_button(gekko::u8* base);
// True once as the table at the end is first shown with a champion: the
// announcer's "Winner!" (A9 04 02), then the champion's name (each
// champion's, when shared), as the match's start calls a team's.
bool end_call_due(const gekko::u8* base);
// The announcer's call for the main menu's entry just chosen, once (0:
// none): "Exhibition match" (A9 02 14) for EXHIBITION.
gekko::u32 menu_call_due();

// The English short name for a country's Japanese name field (at most 14
// characters, what the league's grid has room for).
void short_name(const char* english, char out[23]);

}  // namespace vs4_league
