// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the launcher does about the display's refresh (app/refresh.h): the
// fallback chain from what was measured.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "app/refresh.h"

using app::MeasuredRefresh;
using app::Pacing;

namespace {

app::RefreshFacts facts(MeasuredRefresh measured, std::uint32_t hz, std::vector<std::uint32_t> rates = {60, 100, 120, 144},
                        bool capable = true, bool exclusive = false) {
  app::RefreshFacts f;
  f.measured = measured;
  f.interval_ms = measured == MeasuredRefresh::Variable ? 16.68 : hz ? 1000.0 / hz : 0;
  f.hz = hz;
  f.rates = std::move(rates);
  f.vrr_capable = capable;
  f.exclusive = exclusive;
  return f;
}

}  // namespace

TEST_CASE("refresh: a variable refresh rate measured paces frames evenly") {
  const auto c = app::choose_refresh(facts(MeasuredRefresh::Variable, 144), Pacing::Auto, true);
  CHECK(c.even_pacing);
  CHECK(c.switch_to == 0);
  CHECK(c.hint.empty());
  CHECK(c.log.find("variable refresh rate") != std::string::npos);
  // Turned off: not paced.
  CHECK(!app::choose_refresh(facts(MeasuredRefresh::Variable, 144), Pacing::Off, true).even_pacing);
}

TEST_CASE("refresh: a multiple of 60 Hz stays, its clock followed") {
  for (std::uint32_t hz : {60u, 120u, 59u, 119u, 240u}) {
    const auto c = app::choose_refresh(facts(MeasuredRefresh::Fixed, hz), Pacing::Auto, true);
    CHECK(!c.even_pacing);
    CHECK(c.switch_to == 0);
    CHECK(c.log.find("multiple of 60") != std::string::npos);
  }
}

TEST_CASE("refresh: a fixed 144 Hz runs at 120 Hz, else 60 Hz") {
  auto c = app::choose_refresh(facts(MeasuredRefresh::Fixed, 144), Pacing::Auto, true);
  CHECK(c.switch_to == 120);
  CHECK(!c.even_pacing);
  CHECK(c.log.find("for the desktop") != std::string::npos);
  CHECK(!c.hint.empty());  // the display says it can do better

  c = app::choose_refresh(facts(MeasuredRefresh::Fixed, 144, {60, 100, 144}, true, true), Pacing::Auto, true);
  CHECK(c.switch_to == 60);
  CHECK(c.log.find("full screen mode") != std::string::npos);

  // Neither offered, or turned off: as it is.
  c = app::choose_refresh(facts(MeasuredRefresh::Fixed, 144, {100, 144}), Pacing::Auto, true);
  CHECK(c.switch_to == 0);
  CHECK(c.log.find("neither 120 nor 60") != std::string::npos);
  c = app::choose_refresh(facts(MeasuredRefresh::Fixed, 144), Pacing::Auto, false);
  CHECK(c.switch_to == 0);
  CHECK(c.log.find("match_refresh_rate is off") != std::string::npos);

  // No hint for a display that cannot refresh at a variable rate.
  CHECK(app::choose_refresh(facts(MeasuredRefresh::Fixed, 144, {60, 120, 144}, false), Pacing::Auto, true).hint.empty());
}

TEST_CASE("refresh: not measurable here changes nothing, pacing as set") {
  auto c = app::choose_refresh(facts(MeasuredRefresh::Unknown, 144), Pacing::Auto, true);
  CHECK(c.switch_to == 0);
  CHECK(!c.even_pacing);
  CHECK(c.hint.empty());
  CHECK(c.log.find("cannot be measured") != std::string::npos);
  c = app::choose_refresh(facts(MeasuredRefresh::Unknown, 0, {}), Pacing::On, true);
  CHECK(c.even_pacing);
  CHECK(c.switch_to == 0);
}
