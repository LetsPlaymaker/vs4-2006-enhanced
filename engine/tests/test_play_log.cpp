// SPDX-License-Identifier: GPL-3.0-or-later
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <string>

#include "app/benchmark.h"

using app::PlayLog;

namespace {

// Frames at 60 Hz for `seconds`; from `drop_at` for one second every
// frame takes two retraces in the scene `drop_scene`.
std::string play(PlayLog& log, int seconds, int drop_at, const char* drop_scene) {
  std::string out;
  app::Benchmark::Frame f;
  PlayLog::Sample s;
  s.active = true;
  for (int i = 0; i < seconds * 60; ++i) {
    const bool dropping = i >= drop_at * 60 && i < drop_at * 60 + 30;
    s.retraces += dropping ? 2 : 1;
    s.scene = dropping ? drop_scene : "play";
    f.present_ns = s.retraces * 16'666'667ull;
    f.finished_ns = f.present_ns;
    if (const std::string line = log.on_frame(f, s); !line.empty()) out += line + "\n";
  }
  return out;
}

}  // namespace

TEST_CASE("a second with drops names its scenes") {
  PlayLog log;
  const std::string out = play(log, 30, 20, "corner");
  CHECK(out.find("[perf] ") != std::string::npos);
  CHECK(out.find("scenes: ") != std::string::npos);
  CHECK(out.find("scenes: corner 29, play 2") != std::string::npos);  // (the second began a frame later)
  CHECK(out.find("[perf] summary") == std::string::npos);
}

// (The processor's speed is in it only with the probe set up, by the launcher.)
TEST_CASE("every ten minutes a summary: frames on time, the frames lost by scene") {
  PlayLog log;
  const std::string out = play(log, PlayLog::kSummarySeconds + 30, 100, "goal replay");
  const auto at = out.find("[perf] summary");
  REQUIRE(at != std::string::npos);
  const std::string summary = out.substr(at, out.find('\n', at) - at);
  CHECK(summary.find("[perf] summary 0-600 s: 35971 frames for 36001 retraces (99.9 % on time)") != std::string::npos);
  CHECK(summary.find("1 second with drops, 29 frames lost (goal replay 29)") != std::string::npos);
  CHECK(out.find("[perf] summary", at + 1) == std::string::npos);  // one in 630 s
}

