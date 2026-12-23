// SPDX-License-Identifier: GPL-3.0-or-later
//
// RANDOM SELECTION (v1.5): two squads of 23 drawn at random from the players
// of chosen nations or confederations, after the PES mode of the same name
// (no trading, no second draw). This file is the draw alone, with no guest
// memory: the caller reads the players from the game's personal_data and
// puts the drawn records on the places of the side's carrier team.
//
// A squad is 3 keepers and 20 field players. The field players follow the
// side's main formation: each line's count doubled (4-4-2 -> 8/8/4), at least
// kMinPerLine in each, taken from the largest line (5-4-1 -> 9/8/3; 3-4-3 ->
// 6/8/6). Their strength is like PES's: 3 or 4 stars from the best 10 % of
// the pool's field players, 5 or 6 weak ones from its lowest 30 %, the rest
// from between; of the keepers at most one from the best 10 % of the pool's
// keepers. Ranks are taken within the pool (an African pool's stars are
// weaker than the world's) and apart for keepers, whose overall (from their
// 3 keeper values) runs higher than the field players'.
//
// No player is in both squads. A pool too small for a line (or for the
// keepers) is widened: first the confederations of the chosen nations, then
// the world (Candidate::level 1 and 2, given by the caller).
//
// A side may choose one ability and one build to favour: they weigh every
// drawn player (not by position) within each strength band, so the bands
// stay as they are.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace vs4_random_squads {

enum class Ability : std::uint8_t { None, Speed, Shooting, Passing, Technique, Defence, Heading, Stamina, Count };
enum class Build : std::uint8_t { None, Tall, Short, Strong, Slim, Count };

const char* ability_name(Ability a);
const char* build_name(Build b);

// Position as the record keeps it (+0x17 bits 0-1): 0 GK, 1 DF, 2 MF, 3 FW.
enum Position : std::uint8_t { kGK = 0, kDF = 1, kMF = 2, kFW = 3 };

struct Candidate {
  std::uint16_t team = 0;   // team id (personal_data row / 33)
  std::uint8_t place = 0;   // place in the team (0-28)
  std::uint8_t position = kMF;
  std::uint8_t overall = 0;  // 10-99 (v1.4's)
  std::uint8_t height = 0;   // 0-31, about 166 cm + value
  std::uint8_t build = 3;    // 1 slim .. 4 strong
  std::uint8_t level = 0;    // 0 chosen pool, 1 widened to the confederation, 2 the world
  std::array<std::uint8_t, 16> ability{};  // the 16 values 1-9 (+0x23..+0x2A)
};

struct Lines {
  int df = 4, mf = 4, fw = 2;
};

constexpr int kSquad = 23, kKeepers = 3, kField = kSquad - kKeepers, kMinPerLine = 3;

// A formation's three lines from its name ("4-4-2", "3-4-3 LINE",
// "4-2-3-1", "5-4-1DDH FREE"): the first number the defence, the last the
// attack, those between the midfield. {0,0,0} when no numbers summing to 10.
Lines lines_of(const std::string& formation);
// The 20 field players' counts per line for a formation's lines.
Lines field_quota(Lines formation);

// The game's 63 formations (its names at 8025A034): 21 shapes, each with a
// line of defence (LINE), a sweeper (SWP) or free (FREE); index = shape +
// 21 * defence, as a country record's +0x4F (shape) and +0x50 (defence).
constexpr int kShapes = 21, kDefences = 3, kFormations = kShapes * kDefences;
extern const char* const kShapeNames[kShapes];
extern const char* const kDefenceNames[kDefences];
std::string formation_name(int formation);  // "4-4-2 (LINE)"
Lines formation_lines(int formation);

struct Spec {
  Lines formation;
  Ability ability = Ability::None;
  Build build = Build::None;
};

struct Drawn {
  std::vector<Candidate> squad;  // keepers first, then DF, MF, FW, each by overall (best first)
  bool widened = false;          // took players from level 1 or 2
  bool short_of_players = false;  // even the world could not fill it
};

// A small generator of its own, the same on every platform.
class Rng {
 public:
  explicit Rng(std::uint64_t seed) : s_(seed ? seed : 0x9E3779B97F4A7C15ull) {}
  std::uint64_t next();
  int below(int n);       // 0..n-1
  double unit();          // [0,1)
 private:
  std::uint64_t s_;
};

// Draws one squad from candidates (of all levels; their order does not
// matter), leaving out those in taken (team << 8 | place keys); the drawn
// are added to taken.
Drawn draw(const std::vector<Candidate>& candidates, const Spec& spec, Rng& rng, std::vector<std::uint32_t>& taken);

inline std::uint32_t key(const Candidate& c) { return static_cast<std::uint32_t>(c.team) << 8 | c.place; }

// A player's overall at a position (v1.5): the weighted mean of his 16
// values x 11 (10-99), each position weighing its own values more: a
// defender's (8 and 13, which defenders have most) 5 times, a forward's
// (1, 15, 16) 5 times, a midfielder's (4 four times; 7, 9, 10 three);
// what a position needs least counts a quarter. At GK his 3 keeper values
// alone. So a keeper drawn into the attack is no 99 there (Buffon: GK 99,
// FW 38) and a defender up front loses (Cannavaro: DF 83, FW 73).
int position_overall(const std::array<std::uint8_t, 16>& ability, const std::array<std::uint8_t, 3>& keeper, std::uint8_t position);

// The score a side's choice favours (higher = more wanted).
double ability_score(const Candidate& c, Ability a);
double build_score(const Candidate& c, Build b);

}  // namespace vs4_random_squads
