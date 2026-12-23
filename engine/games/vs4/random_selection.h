// SPDX-License-Identifier: GPL-3.0-or-later
//
// RANDOM SELECTION (v1.5) in the game: the players of the game's table
// (personal_data, 0x4C bytes a record, 33 a team; vs4_teams' table of 128)
// as candidates for the draw (random_squads.h), and a drawn squad given to
// its side for the match in its carrier team's kit, name and flag.
//
// The game copies a side's team from the table into the match's squads
// ([r13-0x5B8C] + 8 + side * 0x9CC) as the team is chosen (fn_800523D8 side,
// team) and again for a line-up made anew (fn_80192178); right after either
// the side's drawn squad is put there instead (patches.cpp). The
// table stays as it is, so both sides may have the same carrier.
//
// A team's places: 0 its first keeper, 1-10 the starting eleven (defence,
// midfield, attack, as the formation's lines), 11 the second keeper, 12-15
// the bench, 16-28 the rest; 29-31 fillers ("POU"), 32 the coach. A drawn
// squad takes them the same way: 0 the best keeper; 1-10 the best of each
// line for the main formation; 11 the second keeper; 12-15 the best four
// left; 16 the third keeper; 17-22 the rest, weakest last; 23-28 become
// "Dummy" (not in the squad); 29-32 the carrier's. Each record moves whole
// (name, looks - the head is built from them -, values); its place (+0x14
// bits 0-5) is set to the new one, and its number (bits 7-11, less one) kept
// unless another of the squad has it (then the lowest free; keepers 1, 12,
// 23 first).
#pragma once

#include <array>
#include <vector>

#include "gekko/types.h"
#include "random_squads.h"

namespace vs4_random_selection {

struct Pool {
  std::vector<vs4_random_squads::Candidate> players;  // every real player, level 0
  std::vector<int> conf;  // by team number: country +0x35 (0 UEFA, 1 CAF, 2 AFC, 3 CONCACAF, 4 CONMEBOL, 5 OFC), -1 none
};
// Every real player of every team (the game's 64 and the new ones).
Pool read_pool(const gekko::u8* base);

// A record's overall at a position (0 GK, 1 DF, 2 MF, 3 FW; v1.5,
// random_squads.h position_overall) and at its own position.
int overall_at(const gekko::u8* record, int position);
int overall(const gekko::u8* record);

// The places 0-22 the squad's players take (an index into squad for each).
std::array<int, vs4_random_squads::kSquad> places(const std::vector<vs4_random_squads::Candidate>& squad,
                                                  vs4_random_squads::Lines formation);

// The side's squad for its next matches (until clear()): its 0x9CC bytes
// made now from the table (carrier's places 29-32 kept).
// formation: the game's number (0-62, random_squads.h); the carrier's
// country record plays it until clear().
void give(gekko::u8* base, int side, int carrier, const std::vector<vs4_random_squads::Candidate>& squad, int formation);
void clear(gekko::u8* base);
// Each drawn side's own formation in the match's formation block (r13-0x568,
// a side's: +0 the shape, +4 the defence): the match sets both from the
// carrier's record (fn_800E73E0, the line-up's), which two sides in one kit
// share; after it each plays its own (v1.5, way A).
void side_formations(gekko::u8* base);
// A drawn side's own formation (false: none drawn).
bool side_formation(int side, gekko::u8* shape, gekko::u8* defence);
// A drawn side's formation changed (the line-up's lever).
void set_side_formation(int side, gekko::u8 shape, gekko::u8 defence);
bool active(int side);

// The game has copied a side's team into the match's squads: the side's
// drawn squad goes there instead, if it has one.
void after_copy(gekko::u8* base, int side);


}  // namespace vs4_random_selection
