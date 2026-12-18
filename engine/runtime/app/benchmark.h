// SPDX-License-Identifier: GPL-3.0-or-later
//
// The benchmark (--benchmark SECONDS): measures the frames the game shows
// for that long, after a warm-up, then reports where the time went. Best
// from a save state (--load-state PATH), so that every run plays the same
// scene: the report of one build or setting can then be set against
// another's.
//
// What it reports: frames a second, frames the game missed (retraces without
// a new frame), the time between shown frames, the game's own work per frame
// (its guest threads, less their waits), the renderer's, the processor time
// of each named thread (os/thread_stats.h), the GX work (draws, vertices,
// decoding), and how often the graphics card was behind.
#pragma once

#include <string>
#include <vector>

#include "gekko/types.h"
#include "os/thread_stats.h"

namespace app {

class Benchmark {
 public:
  // One shown frame (steady clock, ns; counters are cumulative).
  struct Frame {
    gekko::u64 present_ns = 0, finished_ns = 0;
    gekko::u64 idle_ns = 0, wait_ns = 0;  // the game's threads: idle, waiting for the renderer
    gekko::u64 render_ns = 0;             // this frame's rendering (the render thread)
    gekko::u64 number = 0;                // the game's frame number (as in screenshots' names)
    gekko::u64 pipelines = 0, textures = 0;  // the renderer's, live (a new pipeline is made as it is first used)
  };
  // Cumulative counters, taken where the measurement starts and ends.
  struct Counters {
    gekko::u64 retraces = 0, draws = 0, vertices = 0;
    gekko::u64 draw_ns = 0, state_ns = 0, texture_ns = 0, transform_ns = 0;
    gekko::u64 gpu_frames = 0, gpu_behind = 0;
  };
  // The run's setup, for the report's head and the CSV line.
  struct Setup {
    std::string label, version, processor, graphics_card, driver;
    unsigned logical_processors = 0;
    gekko::u32 scale = 0, width = 0, height = 0;
    double speed = 1.0;
  };

  Benchmark(double warmup_s, double seconds) : warmup_s_(warmup_s), seconds_(seconds) {}

  // Starts the warm-up (at the first frame after the state was loaded).
  void begin(gekko::u64 now_ns);
  bool begun() const { return begun_; }
  // A shown frame; `counters` are read only where the measuring starts and
  // ends. Returns true once the measured time is over.
  bool on_frame(const Frame& frame, const Counters& counters);
  bool done() const { return done_; }

  // The report, for the console and benchmark.txt.
  std::string report(const Setup& setup) const;
  // One line for a table of runs (CSV), and its header.
  static std::string csv_header();
  std::string csv_line(const Setup& setup) const;
  // Every measured frame, one line each (frames.csv): to find the moments
  // where frames were missed.
  std::string frames_csv() const;

 private:
  struct Stats {
    double median = 0, p95 = 0, p99 = 0, max = 0, mean = 0;
  };
  static Stats stats_of(std::vector<double> values);

  double warmup_s_, seconds_;
  bool begun_ = false, measuring_ = false, done_ = false, have_last_ = false;
  gekko::u64 begin_ns_ = 0, start_ns_ = 0, end_ns_ = 0;
  Frame last_;
  Counters start_counters_, end_counters_;
  gekko::u64 start_process_ns_ = 0, end_process_ns_ = 0;
  std::vector<os::ThreadTime> start_threads_, end_threads_;
  std::vector<double> interval_ms_, busy_ms_, render_ms_;
  // Per measured frame (as interval_ms_): when (s from the start), the game's
  // frame number, retraces since the last frame, draws, frames the graphics
  // card was behind in.
  struct Row {
    double t = 0;
    gekko::u64 number = 0, retraces = 0, draws = 0, behind = 0, pipelines = 0, textures = 0;
  };
  std::vector<Row> rows_;
  Counters last_counters_;
  gekko::u64 frames_ = 0;
};

// During play: one line for the log for each second in which the game
// showed clearly fewer frames than its retraces (it runs slower than real
// time: stutters, "slow motion"), with what each part of a frame took, so
// that a player's log says whether the processor, the graphics card or the
// pacing held it up. At most kMaxLines a session.
class PlayLog {
 public:
  static constexpr int kMaxLines = 2000;
  struct Sample {
    gekko::u64 retraces = 0, gpu_behind = 0, pipelines = 0, audio_underruns = 0;
    bool active = false;  // playing (not paused, no menu)
    const char* scene = nullptr;  // what the game shows (Game::scene), or not told
  };
  // The line(s) to log for the second that ended with this frame, or "":
  // a [perf] line for a second with drops (with the scenes of its frames),
  // and every kSummarySeconds a summary (frames on time, the frames lost by
  // scene, the processor's speed once a minute against that in the seconds
  // with drops: is it the scenes or the processor's clock?).
  std::string on_frame(const Benchmark::Frame& f, const Sample& s);
  static constexpr int kSummarySeconds = 600;

 private:
  // Frames counted by scene: a few names, the rest under the last.
  struct SceneCounts {
    static constexpr int kNames = 8;
    const char* name[kNames] = {};
    long long count[kNames] = {};
    void add(const char* scene, long long n);
    const char* most() const;
    std::string text() const;  // "play 40, corner 15", most first
  };
  std::string summary(gekko::u64 now_ns, const Sample& s, const std::vector<os::ThreadTime>& threads);
  SceneCounts second_scenes_, lost_scenes_;
  gekko::u64 summary_ns_ = 0, minute_ns_ = 0;
  Sample summary_first_;
  long long summary_frames_ = 0, summary_lost_ = 0;
  int summary_drop_seconds_ = 0;
  std::vector<double> minute_speeds_, drop_speeds_;
  double load_system_ = 0, load_process_ = 0;
  int load_seconds_ = 0;
  std::vector<os::ThreadTime> summary_threads_;  // at the summary's start
  bool started_ = false;
  int lines_ = 0;
  gekko::u64 since_ns_ = 0, session_ns_ = 0;
  Benchmark::Frame last_;
  Sample first_;
  int frames_ = 0;
  double busy_sum_ = 0, busy_max_ = 0, wait_sum_ = 0, render_sum_ = 0, render_max_ = 0, interval_max_ = 0;
  bool inactive_ = false;
  std::vector<os::ThreadTime> threads_;  // at the second's start: processor time per thread
};

}  // namespace app
