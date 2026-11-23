// SPDX-License-Identifier: GPL-3.0-or-later
//
// More teams (v1.1, work in progress): the countries the game has kits for on
// its disc but no team (the kits, numbers and fans' banners of texture/ and
// stgtex/ by the country's code) become teams of their own, with numbers from
// 72 on (65-71 are the game's "a random team of ..." numbers, 64 the referee).
//
// The game keeps its teams in tables of 65: the countries (country_data) and
// their players (personal_data), loaded from its files; per team in its
// program the parts of the kits (which pictures of the kit file go where,
// 80292070), the announcer's call of the name (8028EF70, 8028F074) and the
// team select's data (80609970, 80609F88). Here each gets a table of 128 in
// the spare memory with the game's 65 copied: the loaded tables and the kit
// parts by their pointers, the rest by patched instructions (recomp.toml).
// A new team takes what it has no own of (its strengths, the parts of a kit
// file laid out like its own) from a "donor" team of the game.
//
// Shirt numbers: a team's numbers (texture/tex_sw_<team>_num.tpl) are 256
// pictures: four kits of 64, the numbers 1 to 32 twice (two looks). The game
// takes them by that layout (fn_800B03F0: (number-1)*2 + 0x40 * kit). Some of
// the unused countries have an older file of 240 pictures: four kits of 60,
// numbers 1 to 30. For those the game is given a list of 256 in that layout
// instead, with 31 and 32 showing 30.
#pragma once

#include "gekko/types.h"
#include "hw/state.h"

namespace disc {
class Image;
}

namespace vs4_teams {

// The spare memory this needs, after the shirts' (vs4_shirts::kSpareMemory).
inline constexpr gekko::u32 kSpareMemory = 1u << 20;

// At start-up, before the game runs: the new teams' select panels and kit
// icons are made and laid over the disc (panels.h).
void prepare(gekko::u8* base, const disc::Image& disc);

// The game has loaded its countries (r13-0x360) and built the team select's
// lists from them (fn_801844E4): the tables of 128 are made here.
void on_countries_loaded(gekko::u8* base);

// The game has loaded its players (80683F60, fn_8006AE20): their table of 128.
void on_players_loaded(gekko::u8* base);

// fn_801840E0 has made the team select's data and lists for the game's teams:
// the new teams' data, and the lists again with them.
void after_select_lists(gekko::u8* base);

// The kit icon beside a player's list shows the team the cursor is on
// (update_icons, also when the list is drawn); refresh_icons() for both
// players, after the cursor moves (before the game picks the icon's key).
void update_icons(gekko::u8* base, int player);
void refresh_icons(gekko::u8* base);

// Scrolling a tab of more than 10 teams (teams.cpp): the list of 10 the game
// has is a window of the whole one. show_window() puts the tab's window in
// place; after_cursor_moved() follows a cursor move in the list (fn_800C8C60
// from the team select, `row_at` the row, the tab before it; `before` the row
// before the move); before_find() moves the window to a team the game looks
// for (fn_80183FB8).
void show_window(gekko::u8* base, int tab);
void after_cursor_moved(gekko::u8* base, gekko::u32 row_at, int before);
void before_find(gekko::u8* base, int team);

// A qualifying group is played through (fn_80056FBC: r3 the number of teams,
// r4 their entries of 4 bytes: team, points, goals for, against; sorted by
// the standing after it). For a group of one confederation the new teams of
// it join: the group is played in a list of its own (returned, with the new
// count; 0 if none join), whose first `count` entries go back to the game's
// with group_played().
gekko::u32 group_with_new_teams(gekko::u8* base, gekko::u32 list, int count, int* new_count);
void group_played(gekko::u8* base, gekko::u32 ours, gekko::u32 list, int count);
// The qualifying is played again (fn_80057330): every new team is free to join.
void before_qualifying();

// A team's name in the game's other script (fn_801BAFE8, fn_801BB02C) for a
// new team, or 0 for the game's own.
gekko::u32 japanese_name(gekko::u8* base, int team);
// The announcer's call of a team's name (the first of its two, as the match's
// start calls the teams: 8028EF70's), 0 if it has none.
gekko::u32 name_call(const gekko::u8* base, int team);

// Whether `team` is one of the new ones (72 on).
bool is_new(int team);

// A tab's whole list (every team of it, by name, as the team select has it;
// built by after_select_lists): its size, the team in a row (-1 if none).
int tab_size(int tab);
int tab_team(int tab, int row);

// The kit files load by the team's code in its country record (fn_8005FAEC,
// for teams up to 64). For a new team the referee's record lends its place:
// it gets the team's code until restore_code(). Returns false for the game's
// own teams.
bool lend_code(gekko::u8* base, int team);
void restore_code(gekko::u8* base);

// A layout (ESCA) is bound (fn_80237E28, r4): the team select's is kept.
void on_layout_bound(gekko::u8* base, gekko::u32 data);

// The statistics board shows a new team's code (vs4_panels::make_stats_codes):
// around a layout node's drawing (fn_80237420: node r3, time f1) its time is looked at; a
// cell picked meanwhile (fn_80237D98: layout r3, (texture << 16) | cell r5,
// its u0 v0 u1 v1 written to r4) is made the team's.
void before_node_drawn(gekko::u8* base, gekko::u32 node, double time);
void after_node_drawn();
void after_cell_picked(gekko::u8* base, gekko::u32 layout, gekko::u32 cell, gekko::u32 out);

// A player's team list is about to be drawn (fn_801716B8: r3 the select's
// record, r4 the player): its rows' flags are set for the tab it shows.
void before_list_drawn(gekko::u8* base, gekko::u32 select, int player);

// The table of pictures the game loads by number, moved (recomp.toml): made
// before the game first uses it (each of its three functions calls this).
void make_resources(gekko::u8* base);

// fn_800B03F0 is about to make a side's numbers from the numbers file at
// `numbers` (the game's record of it: count, pictures, data).
void before_numbers(gekko::u8* base, gekko::u32 numbers);

// What the team select keeps of its own (its lists, its layout's
// addresses), in a save state (save_states.h).
void state(hw::StateIO& io);

}  // namespace vs4_teams
