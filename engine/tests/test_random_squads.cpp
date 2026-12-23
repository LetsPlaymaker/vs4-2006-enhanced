// SPDX-License-Identifier: GPL-3.0-or-later
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "../games/vs4/random_squads.h"

#include <algorithm>
#include <set>

using namespace vs4_random_squads;

namespace {

// A made-up world: teams of 26 (3 GK, 8 DF, 9 MF, 6 FW), overalls spread
// by team strength and place; abilities from the place.
std::vector<Candidate> world(int teams, std::uint8_t level = 0, int first_team = 0) {
  std::vector<Candidate> v;
  for (int t = first_team; t < first_team + teams; ++t)
    for (int p = 0; p < 26; ++p) {
      Candidate c;
      c.team = static_cast<std::uint16_t>(t);
      c.place = static_cast<std::uint8_t>(p);
      c.position = p < 3 ? kGK : p < 11 ? kDF : p < 20 ? kMF : kFW;
      c.overall = static_cast<std::uint8_t>(std::clamp(55 + (t * 7 + p * 13) % 31, 10, 99));
      if (c.position == kGK) c.overall = static_cast<std::uint8_t>(c.overall + 15);
      c.height = static_cast<std::uint8_t>((t * 5 + p * 3) % 32);
      c.build = static_cast<std::uint8_t>(1 + (t + p) % 4);
      c.level = level;
      for (int k = 0; k < 16; ++k) c.ability[static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(1 + (t * 3 + p * 5 + k * 7) % 9);
      v.push_back(c);
    }
  return v;
}

int count_pos(const Drawn& d, std::uint8_t pos) {
  return static_cast<int>(std::count_if(d.squad.begin(), d.squad.end(), [&](const Candidate& c) { return c.position == pos; }));
}

}  // namespace

TEST_CASE("formation lines and the field quota") {
  auto eq = [](Lines a, Lines b) { return a.df == b.df && a.mf == b.mf && a.fw == b.fw; };
  CHECK(eq(lines_of("4-4-2"), {4, 4, 2}));
  CHECK(eq(lines_of("3-4-3 LINE"), {3, 4, 3}));
  CHECK(eq(lines_of("4-2-3-1"), {4, 5, 1}));
  CHECK(eq(lines_of("5-4-1DDH FREE"), {5, 4, 1}));
  CHECK(eq(lines_of("rubbish"), {0, 0, 0}));
  CHECK(eq(field_quota({4, 4, 2}), {8, 8, 4}));
  CHECK(eq(field_quota({3, 4, 3}), {6, 8, 6}));
  CHECK(eq(field_quota({4, 3, 3}), {8, 6, 6}));
  CHECK(eq(field_quota({5, 4, 1}), {9, 8, 3}));
  CHECK(eq(field_quota({4, 5, 1}), {8, 9, 3}));
  CHECK(eq(field_quota({0, 0, 0}), {8, 8, 4}));
}

TEST_CASE("two squads from the world: sizes, lines, bands, no player twice") {
  const auto pool = world(40);
  for (std::uint64_t seed = 1; seed <= 200; ++seed) {
    Rng rng(seed);
    std::vector<std::uint32_t> taken;
    Spec a{{3, 4, 3}}, b{{5, 4, 1}};
    const Drawn da = draw(pool, a, rng, taken), db = draw(pool, b, rng, taken);
    REQUIRE(da.squad.size() == 23);
    REQUIRE(db.squad.size() == 23);
    CHECK_FALSE(da.widened);
    CHECK_FALSE(da.short_of_players);
    CHECK(count_pos(da, kGK) == 3);
    CHECK(count_pos(da, kDF) == 6);
    CHECK(count_pos(da, kMF) == 8);
    CHECK(count_pos(da, kFW) == 6);
    CHECK(count_pos(db, kDF) == 9);
    CHECK(count_pos(db, kFW) == 3);
    std::set<std::uint32_t> all;
    for (const auto& c : da.squad) all.insert(key(c));
    for (const auto& c : db.squad) all.insert(key(c));
    CHECK(all.size() == 46);

    // Bands of squad a, measured on the whole pool (a drew first).
    std::vector<int> field;
    std::vector<int> keepers;
    for (const auto& c : pool) (c.position == kGK ? keepers : field).push_back(c.overall);
    std::sort(field.rbegin(), field.rend());
    std::sort(keepers.rbegin(), keepers.rend());
    const int star_line = field[static_cast<std::size_t>(field.size() / 10)];
    const int weak_line = field[static_cast<std::size_t>(field.size() * 7 / 10)];
    const int top_keeper = keepers[keepers.size() / 10];
    int stars = 0, weak = 0, top_keepers = 0;
    for (const auto& c : da.squad) {
      if (c.position == kGK) top_keepers += c.overall > top_keeper;
      else {
        stars += c.overall > star_line;
        weak += c.overall <= weak_line;  // bands go by rank: ties at the line count
      }
    }
    CHECK(stars <= 4);
    CHECK(stars >= 1);
    CHECK(weak >= 5);
    CHECK(top_keepers <= 1);
    // Keepers first, then the lines, each best first.
    CHECK(da.squad.front().position == kGK);
    CHECK(da.squad.back().position == kFW);
  }
}

TEST_CASE("a small pool is widened") {
  auto pool = world(1);         // one nation, 26 players
  auto more = world(20, 2, 10);  // the world
  pool.insert(pool.end(), more.begin(), more.end());
  Rng rng(7);
  std::vector<std::uint32_t> taken;
  const Drawn a = draw(pool, Spec{{3, 4, 3}}, rng, taken);  // needs 6 FW, the nation has 6
  const Drawn b = draw(pool, Spec{{3, 4, 3}}, rng, taken);  // the nation has none left
  CHECK(a.squad.size() == 23);
  CHECK(b.squad.size() == 23);
  CHECK(b.widened);
  CHECK_FALSE(b.short_of_players);
}

TEST_CASE("even the world too small") {
  Rng rng(3);
  std::vector<std::uint32_t> taken;
  // One nation of 3 GK, 8 DF, 9 MF, 6 FW and nothing else; 5-4-1 wants 9 DF.
  const Drawn d = draw(world(1), Spec{{5, 4, 1}}, rng, taken);
  CHECK(d.short_of_players);
  CHECK(d.squad.size() == 22);
}

TEST_CASE("an ability or build choice pulls the squad that way") {
  const auto pool = world(40);
  auto mean = [&](Spec spec, auto score) {
    double sum = 0.0;
    int n = 0;
    for (std::uint64_t seed = 1; seed <= 100; ++seed) {
      Rng rng(seed);
      std::vector<std::uint32_t> taken;
      for (const auto& c : draw(pool, spec, rng, taken).squad)
        if (c.position != kGK) sum += score(c), ++n;
    }
    return sum / n;
  };
  auto speed = [](const Candidate& c) { return ability_score(c, Ability::Speed); };
  auto tall = [](const Candidate& c) { return build_score(c, Build::Tall); };
  CHECK(mean(Spec{{4, 4, 2}, Ability::Speed}, speed) > mean(Spec{{4, 4, 2}}, speed) + 1.0);
  CHECK(mean(Spec{{4, 4, 2}, Ability::None, Build::Tall}, tall) > mean(Spec{{4, 4, 2}}, tall) + 3.0);
}

TEST_CASE("the same seed draws the same squad") {
  const auto pool = world(30);
  std::vector<std::uint32_t> t1, t2;
  Rng r1(42), r2(42);
  const Drawn a = draw(pool, Spec{{4, 4, 2}, Ability::Passing}, r1, t1);
  const Drawn b = draw(pool, Spec{{4, 4, 2}, Ability::Passing}, r2, t2);
  REQUIRE(a.squad.size() == b.squad.size());
  for (std::size_t i = 0; i < a.squad.size(); ++i) CHECK(key(a.squad[i]) == key(b.squad[i]));
}

TEST_CASE("position overall: a position weighs its own values") {
  using namespace vs4_random_squads;
  // A keeper: keeper values 9, field values low (as Buffon's).
  const std::array<std::uint8_t, 16> keeper_field{2, 2, 2, 5, 2, 6, 3, 3, 5, 5, 6, 5, 4, 3, 4, 4};
  const std::array<std::uint8_t, 3> top_keeper{9, 9, 9};
  CHECK(position_overall(keeper_field, top_keeper, kGK) == 99);
  CHECK(position_overall(keeper_field, top_keeper, kFW) < 50);
  // A defender: 8 and 13 high, shooting low.
  const std::array<std::uint8_t, 16> defender{3, 7, 4, 6, 5, 7, 5, 9, 6, 6, 7, 7, 9, 7, 4, 4};
  const std::array<std::uint8_t, 3> no_keeper{1, 2, 1};
  const int df = position_overall(defender, no_keeper, kDF), fw = position_overall(defender, no_keeper, kFW);
  CHECK(df > fw + 10);
  CHECK(position_overall(defender, no_keeper, kGK) < 25);
  // All values alike: the same everywhere in the field.
  std::array<std::uint8_t, 16> even{};
  even.fill(7);
  CHECK(position_overall(even, no_keeper, kDF) == 77);
  CHECK(position_overall(even, no_keeper, kMF) == 77);
  CHECK(position_overall(even, no_keeper, kFW) == 77);
}
