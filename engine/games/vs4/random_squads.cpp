// SPDX-License-Identifier: GPL-3.0-or-later
#include "random_squads.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace vs4_random_squads {

namespace {

constexpr double kStarShare = 0.10, kWeakShare = 0.30, kTopKeeperShare = 0.10;
// How strongly a side's ability/build choice pulls: a player one standard
// deviation above the band's mean is exp(kPull) times as likely.
constexpr double kPull = 1.2;

int nib(const Candidate& c, int k) { return c.ability[static_cast<std::size_t>(k - 1)]; }

bool contains(const std::vector<std::uint32_t>& v, std::uint32_t k) { return std::find(v.begin(), v.end(), k) != v.end(); }

bool by_overall(const Candidate* a, const Candidate* b) {
  if (a->overall != b->overall) return a->overall > b->overall;
  return key(*a) < key(*b);  // the same order on every run
}

int line_of(std::uint8_t position) { return position == kDF ? 0 : position == kMF ? 1 : 2; }

}  // namespace

const char* ability_name(Ability a) {
  switch (a) {
    case Ability::Speed: return "SPEED";
    case Ability::Shooting: return "SHOOTING";
    case Ability::Passing: return "PASSING";
    case Ability::Technique: return "TECHNIQUE";
    case Ability::Defence: return "DEFENCE";
    case Ability::Heading: return "HEADING";
    case Ability::Stamina: return "STAMINA";
    default: return "ANY";
  }
}

const char* build_name(Build b) {
  switch (b) {
    case Build::Tall: return "TALL";
    case Build::Short: return "SHORT";
    case Build::Strong: return "STRONG";
    case Build::Slim: return "SLIM";
    default: return "ANY";
  }
}

Lines lines_of(const std::string& formation) {
  std::vector<int> n;
  std::size_t i = 0;
  while (i < formation.size() && std::isdigit(static_cast<unsigned char>(formation[i]))) {
    n.push_back(formation[i] - '0');
    ++i;
    if (i < formation.size() && formation[i] == '-') ++i;
    else break;
  }
  int sum = 0;
  for (int v : n) sum += v;
  if (n.size() < 3 || sum != 10) return {0, 0, 0};
  Lines l{n.front(), 0, n.back()};
  for (std::size_t k = 1; k + 1 < n.size(); ++k) l.mf += n[k];
  return l;
}

Lines field_quota(Lines f) {
  std::array<int, 3> q{2 * f.df, 2 * f.mf, 2 * f.fw};
  int sum = q[0] + q[1] + q[2];
  if (sum != kField) q = {8, 8, 4};
  for (int line = 0; line < 3; ++line)
    while (q[static_cast<std::size_t>(line)] < kMinPerLine) {
      auto largest = std::max_element(q.begin(), q.end());
      --*largest;
      ++q[static_cast<std::size_t>(line)];
    }
  return {q[0], q[1], q[2]};
}

const char* const kShapeNames[kShapes] = {"3-4-3", "3-4-3DDH", "3-4-1-2", "3-5-2", "3-5-2DDH", "3-6-1", "4-2-2-2",
                                           "4-2-3-1", "4-3-2-1", "4-3-3", "4-3-3DDH", "4-3-1-2", "4-4-2", "4-4-2DDH",
                                           "4-4-1-1", "4-5-1", "4-5-1DDH", "5-3-2", "5-3-2DDH", "5-4-1", "5-4-1DDH"};
const char* const kDefenceNames[kDefences] = {"LINE", "SWP", "FREE"};

std::string formation_name(int f) {
  if (f < 0 || f >= kFormations) return {};
  return std::string(kShapeNames[f % kShapes]) + " (" + kDefenceNames[f / kShapes] + ")";
}
Lines formation_lines(int f) { return f < 0 || f >= kFormations ? Lines{0, 0, 0} : lines_of(kShapeNames[f % kShapes]); }

std::uint64_t Rng::next() {  // splitmix64
  std::uint64_t z = (s_ += 0x9E3779B97F4A7C15ull);
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
  return z ^ (z >> 31);
}
int Rng::below(int n) { return n <= 1 ? 0 : static_cast<int>(next() % static_cast<std::uint64_t>(n)); }
double Rng::unit() { return static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0); }

int position_overall(const std::array<std::uint8_t, 16>& ability, const std::array<std::uint8_t, 3>& keeper, std::uint8_t position) {
  double v = 0.0;
  if (position == kGK) {
    v = (keeper[0] + keeper[1] + keeper[2]) / 3.0;
  } else {
    // Weights of values 1-16 (by the positions' means in the game's data:
    // defenders highest in 8 and 13, forwards in 1, 2, 15, 16, midfielders
    // in 4, 7, 9, 10; 6, 11, 12, 14 alike everywhere).
    static constexpr double kWeights[3][16] = {
        // 1     2    3    4    5    6    7     8    9   10   11   12   13   14    15    16
        {0.25, 2.0, 0.5, 1.0, 1.0, 2.0, 0.5, 5.0, 1.0, 1.0, 2.0, 2.0, 5.0, 2.0, 0.25, 0.25},  // DF
        {1.0, 0.5, 1.5, 4.0, 2.0, 1.0, 3.0, 1.0, 3.0, 3.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0},     // MF
        {5.0, 2.5, 1.0, 1.0, 1.0, 1.0, 2.0, 0.25, 1.0, 0.5, 1.5, 1.5, 0.25, 2.0, 5.0, 5.0},   // FW
    };
    const double* w = kWeights[std::min<int>(position, kFW) - 1];
    double sum = 0.0, total = 0.0;
    for (std::size_t k = 0; k < 16; ++k) sum += w[k] * ability[k], total += w[k];
    v = sum / total;
  }
  return std::clamp(static_cast<int>(std::lround(11.0 * v)), 10, 99);
}

double ability_score(const Candidate& c, Ability a) {
  if (c.position == kGK) return 0.0;  // the keepers' own values are apart
  switch (a) {
    case Ability::Speed: return 2.0 * nib(c, 14) + nib(c, 11);
    case Ability::Shooting: return 2.0 * nib(c, 1) + nib(c, 3);
    case Ability::Passing: return 2.0 * nib(c, 4) + nib(c, 5);
    case Ability::Technique: return 2.0 * nib(c, 7) + nib(c, 3);
    case Ability::Defence: return nib(c, 8) + nib(c, 13);
    case Ability::Heading: return 2.0 * nib(c, 2) + c.height / 6.0;
    case Ability::Stamina: return nib(c, 10);
    default: return 0.0;
  }
}

double build_score(const Candidate& c, Build b) {
  switch (b) {
    case Build::Tall: return c.height;
    case Build::Short: return -static_cast<double>(c.height);
    case Build::Strong: return 4.0 * c.build + 0.25 * c.height;
    case Build::Slim: return -4.0 * c.build - 0.1 * c.height;
    default: return 0.0;
  }
}

namespace {

// One weighted pick out of pool (none: -1). Each of the side's two choices
// adds kPull * its z-score within the pool to the player's log weight.
int pick(const std::vector<const Candidate*>& pool, const Spec& spec, Rng& rng) {
  if (pool.empty()) return -1;
  std::vector<double> logw(pool.size(), 0.0);
  auto add = [&](auto score) {
    double mean = 0.0, sq = 0.0;
    for (const Candidate* c : pool) mean += score(*c);
    mean /= static_cast<double>(pool.size());
    for (const Candidate* c : pool) sq += (score(*c) - mean) * (score(*c) - mean);
    const double sd = std::sqrt(sq / static_cast<double>(pool.size()));
    if (sd < 1e-9) return;
    for (std::size_t i = 0; i < pool.size(); ++i) logw[i] += kPull * (score(*pool[i]) - mean) / sd;
  };
  if (spec.ability != Ability::None) add([&](const Candidate& c) { return ability_score(c, spec.ability); });
  if (spec.build != Build::None) add([&](const Candidate& c) { return build_score(c, spec.build); });
  const double top = *std::max_element(logw.begin(), logw.end());
  double total = 0.0;
  for (double& w : logw) total += (w = std::exp(w - top));
  double r = rng.unit() * total;
  for (std::size_t i = 0; i < pool.size(); ++i) {
    r -= logw[i];
    if (r < 0.0) return static_cast<int>(i);
  }
  return static_cast<int>(pool.size()) - 1;
}

}  // namespace

Drawn draw(const std::vector<Candidate>& candidates, const Spec& spec, Rng& rng, std::vector<std::uint32_t>& taken) {
  Drawn out;
  std::vector<const Candidate*> free;
  for (const Candidate& c : candidates)
    if (!contains(taken, key(c))) free.push_back(&c);
  std::sort(free.begin(), free.end(), by_overall);

  auto take = [&](const Candidate* c) {
    out.squad.push_back(*c);
    taken.push_back(key(*c));
    if (c->level > 0) out.widened = true;
    free.erase(std::find(free.begin(), free.end(), c));
  };
  auto select = [&](auto&& wanted) {
    std::vector<const Candidate*> v;
    for (const Candidate* c : free)
      if (wanted(*c)) v.push_back(c);
    return v;
  };
  // Picks one from the first level (0, 1, 2) that has any wanted.
  auto pick_widening = [&](auto&& wanted) -> const Candidate* {
    for (int level = 0; level <= 2; ++level) {
      auto v = select([&](const Candidate& c) { return c.level == level && wanted(c); });
      const int i = pick(v, spec, rng);
      if (i >= 0) return v[static_cast<std::size_t>(i)];
    }
    return nullptr;
  };

  // Keepers: the first from all the pool's keepers, the others not from its
  // best 10 %, so that a squad has at most one top keeper.
  {
    std::vector<std::uint32_t> top;
    const auto keepers = select([](const Candidate& c) { return c.level == 0 && c.position == kGK; });
    const std::size_t n = keepers.size(), n_top = n ? std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(kTopKeeperShare * static_cast<double>(n)))) : 0;
    for (std::size_t i = 0; i < n_top; ++i) top.push_back(key(*keepers[i]));
    for (int k = 0; k < kKeepers; ++k) {
      const Candidate* c = pick_widening([&](const Candidate& x) { return x.position == kGK && (k == 0 || !contains(top, key(x))); });
      if (!c) c = pick_widening([](const Candidate& x) { return x.position == kGK; });  // only top keepers left
      if (!c) {
        out.short_of_players = true;
        break;
      }
      take(c);
    }
  }

  // Field players: bands by rank in the pool's field players (level 0).
  const Lines q = field_quota(spec.formation);
  std::array<int, 3> left{q.df, q.mf, q.fw};
  {
    const auto field = select([](const Candidate& c) { return c.level == 0 && c.position != kGK; });
    const std::size_t n = field.size();
    const std::size_t n_star = n ? std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(kStarShare * static_cast<double>(n)))) : 0;
    const std::size_t weak_from = static_cast<std::size_t>(std::floor((1.0 - kWeakShare) * static_cast<double>(n)));
    std::vector<std::uint32_t> stars, weak;
    for (std::size_t i = 0; i < n; ++i) {
      if (i < n_star) stars.push_back(key(*field[i]));
      else if (i >= weak_from) weak.push_back(key(*field[i]));
    }
    auto open = [&](const Candidate& c) { return c.position != kGK && left[static_cast<std::size_t>(line_of(c.position))] > 0; };
    auto band = [&](const std::vector<std::uint32_t>& keys, int count) {
      for (int k = 0; k < count; ++k) {
        auto v = select([&](const Candidate& c) { return c.level == 0 && open(c) && contains(keys, key(c)); });
        const int i = pick(v, spec, rng);
        if (i < 0) return;
        const Candidate* c = v[static_cast<std::size_t>(i)];
        --left[static_cast<std::size_t>(line_of(c->position))];
        take(c);
      }
    };
    band(stars, 3 + rng.below(2));
    band(weak, 5 + rng.below(2));
    // The rest from between, line by line; short lines from the stars or
    // the weak of the pool, then widened.
    for (int line = 0; line < 3; ++line) {
      const std::uint8_t pos = static_cast<std::uint8_t>(line + 1);
      while (left[static_cast<std::size_t>(line)] > 0) {
        auto v = select([&](const Candidate& c) { return c.level == 0 && c.position == pos && !contains(stars, key(c)) && !contains(weak, key(c)); });
        int i = pick(v, spec, rng);
        const Candidate* c = i >= 0 ? v[static_cast<std::size_t>(i)] : pick_widening([&](const Candidate& x) { return x.position == pos; });
        if (!c) {
          out.short_of_players = true;
          break;
        }
        --left[static_cast<std::size_t>(line)];
        take(c);
      }
    }
  }

  std::stable_sort(out.squad.begin(), out.squad.end(), [](const Candidate& a, const Candidate& b) {
    if (a.position != b.position) return a.position < b.position;
    return a.overall > b.overall;
  });
  return out;
}

}  // namespace vs4_random_squads
