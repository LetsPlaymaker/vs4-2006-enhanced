// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/benchmark.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <map>
#include <numeric>

namespace app {

using gekko::u64;

namespace {

constexpr double kRetraceHz = 59.94;
constexpr double kFrameMs = 1000.0 / kRetraceHz;

double ms(u64 ns) { return static_cast<double>(ns) * 1e-6; }

u64 delta(u64 now, u64 then) { return now >= then ? now - then : 0; }

std::string format(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
std::string format(const char* fmt, ...) {
  char buffer[1024];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(buffer, sizeof(buffer), fmt, args);
  va_end(args);
  return buffer;
}

std::string today() {
  const std::time_t now = std::time(nullptr);
  std::tm local{};
#ifdef _WIN32
  localtime_s(&local, &now);
#else
  localtime_r(&now, &local);
#endif
  char buffer[32];
  std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M", &local);
  return buffer;
}

// A CSV field: quoted if it holds a separator or a quote.
std::string field(const std::string& s) {
  if (s.find_first_of(";\"\n") == std::string::npos) return s;
  std::string out = "\"";
  for (char c : s) out += c == '"' ? std::string("\"\"") : std::string(1, c);
  return out + "\"";
}

}  // namespace

void Benchmark::begin(u64 now_ns) {
  begun_ = true;
  begin_ns_ = now_ns;
}

Benchmark::Stats Benchmark::stats_of(std::vector<double> v) {
  Stats s;
  if (v.empty()) return s;
  std::sort(v.begin(), v.end());
  auto at = [&](double q) { return v[std::min(v.size() - 1, static_cast<std::size_t>(q * static_cast<double>(v.size())))]; };
  s.median = at(0.5);
  s.p95 = at(0.95);
  s.p99 = at(0.99);
  s.max = v.back();
  s.mean = std::accumulate(v.begin(), v.end(), 0.0) / static_cast<double>(v.size());
  return s;
}

bool Benchmark::on_frame(const Frame& f, const Counters& counters) {
  if (!begun_ || done_) return done_;
  if (!measuring_) {
    if (static_cast<double>(delta(f.present_ns, begin_ns_)) * 1e-9 < warmup_s_) {
      last_ = f;
      have_last_ = true;
      return false;
    }
    measuring_ = true;
    start_ns_ = f.present_ns;
    start_counters_ = counters;
    start_process_ns_ = os::process_cpu_ns();
    start_threads_ = os::thread_times();
    last_ = f;
    last_counters_ = counters;
    have_last_ = true;
    return false;
  }
  ++frames_;
  if (have_last_) {
    interval_ms_.push_back(ms(delta(f.present_ns, last_.present_ns)));
    const u64 guest = delta(f.finished_ns, last_.finished_ns);
    const u64 idle = std::min(guest, delta(f.idle_ns, last_.idle_ns));
    const u64 wait = std::min(guest - idle, delta(f.wait_ns, last_.wait_ns));
    busy_ms_.push_back(ms(guest - idle - wait));
    Row row;
    row.t = static_cast<double>(delta(f.present_ns, start_ns_)) * 1e-9;
    row.number = f.number;
    row.retraces = delta(counters.retraces, last_counters_.retraces);
    row.draws = delta(counters.draws, last_counters_.draws);
    row.behind = delta(counters.gpu_behind, last_counters_.gpu_behind);
    row.pipelines = f.pipelines;
    row.textures = f.textures;
    rows_.push_back(row);
  }
  last_counters_ = counters;
  render_ms_.push_back(ms(f.render_ns));
  last_ = f;
  have_last_ = true;
  if (static_cast<double>(delta(f.present_ns, start_ns_)) * 1e-9 >= seconds_) {
    end_ns_ = f.present_ns;
    end_counters_ = counters;
    end_process_ns_ = os::process_cpu_ns();
    end_threads_ = os::thread_times();
    done_ = true;
  }
  return done_;
}

std::string Benchmark::report(const Setup& s) const {
  const double secs = static_cast<double>(delta(end_ns_, start_ns_)) * 1e-9;
  const double n = static_cast<double>(std::max<u64>(frames_, 1));
  const Counters& a = start_counters_;
  const Counters& b = end_counters_;
  const u64 retraces = delta(b.retraces, a.retraces);
  const Stats interval = stats_of(interval_ms_), busy = stats_of(busy_ms_), render = stats_of(render_ms_);
  const double slow_limit = kFrameMs / s.speed * 1.5;
  const auto slow = std::count_if(interval_ms_.begin(), interval_ms_.end(), [&](double x) { return x > slow_limit; });

  std::string r;
  r += "VS4 v.2006 Enhanced benchmark";
  if (!s.label.empty()) r += ": " + s.label;
  r += "\n";
  r += format("  %s, %s\n", today().c_str(), s.version.c_str());
  r += format("  processor: %s (%u logical)\n", s.processor.empty() ? "?" : s.processor.c_str(), s.logical_processors);
  r += format("  graphics:  %s (%s), %ux%u (%ux)\n", s.graphics_card.empty() ? "?" : s.graphics_card.c_str(),
              s.driver.c_str(), s.width, s.height, s.scale);
  if (s.speed != 1.0) r += format("  clock:     %.2fx real time\n", s.speed);
  r += format("  measured:  %.1f s, %llu frames\n\n", secs, static_cast<unsigned long long>(frames_));

  r += format("  frames a second    %.2f (the game's retraces: %.2f a second)\n", n / secs,
              static_cast<double>(retraces) / secs);
  r += format("  missed frames      %lld of %llu retraces (%.2f%%)\n",
              static_cast<long long>(retraces) - static_cast<long long>(frames_), static_cast<unsigned long long>(retraces),
              retraces ? 100.0 * (static_cast<double>(retraces) - n) / static_cast<double>(retraces) : 0.0);
  r += format("  frame interval     median %.2f ms, p95 %.2f, p99 %.2f, max %.2f; over %.1f ms: %lld\n", interval.median,
              interval.p95, interval.p99, interval.max, slow_limit, static_cast<long long>(slow));
  r += format("  game work/frame    median %.2f ms, p95 %.2f, p99 %.2f, max %.2f (budget %.2f)\n", busy.median, busy.p95,
              busy.p99, busy.max, kFrameMs / s.speed);
  r += format("  render/frame       median %.2f ms, p95 %.2f, p99 %.2f, max %.2f\n", render.median, render.p95, render.p99,
              render.max);
  const u64 gpu_frames = delta(b.gpu_frames, a.gpu_frames);
  r += format("  graphics card      behind in %.1f%% of frames\n",
              gpu_frames ? 100.0 * static_cast<double>(delta(b.gpu_behind, a.gpu_behind)) / static_cast<double>(gpu_frames)
                         : 0.0);
  r += format("  GX per frame       %.0f draws, %.0f vertices; decoding %.2f ms (draws %.2f, state %.2f, textures %.2f, "
              "transform %.2f)\n",
              static_cast<double>(delta(b.draws, a.draws)) / n, static_cast<double>(delta(b.vertices, a.vertices)) / n,
              ms(delta(b.draw_ns, a.draw_ns) + delta(b.state_ns, a.state_ns) + delta(b.texture_ns, a.texture_ns)) / n,
              ms(delta(b.draw_ns, a.draw_ns)) / n, ms(delta(b.state_ns, a.state_ns)) / n,
              ms(delta(b.texture_ns, a.texture_ns)) / n, ms(delta(b.transform_ns, a.transform_ns)) / n);
  const double process_ms = ms(delta(end_process_ns_, start_process_ns_));
  r += format("  processor time     %.2f ms a frame, %.2f cores busy on average\n", process_ms / n,
              process_ms / 1000.0 / secs);
  std::map<std::string, u64> before;
  for (const auto& t : start_threads_) before[t.name] = t.cpu_ns;
  std::vector<std::pair<double, std::string>> threads;
  for (const auto& t : end_threads_) threads.emplace_back(ms(delta(t.cpu_ns, before[t.name])) / n, t.name);
  std::sort(threads.rbegin(), threads.rend());
  for (const auto& [per_frame, name] : threads)
    if (per_frame >= 0.01) r += format("    %-16s %.2f ms a frame\n", name.c_str(), per_frame);

  // The worst seconds: those with the most missed retraces (frames.csv has
  // every frame).
  struct Second {
    long long missed = 0;
    double worst_interval = 0, worst_busy = 0, worst_render = 0;
    u64 first_number = 0, draws = 0, frames = 0, behind = 0;
  };
  std::map<int, Second> seconds;
  for (std::size_t i = 0; i < rows_.size(); ++i) {
    const Row& row = rows_[i];
    Second& sec = seconds[static_cast<int>(row.t)];
    if (sec.frames++ == 0) sec.first_number = row.number;
    sec.missed += row.retraces > 1 ? static_cast<long long>(row.retraces) - 1 : 0;
    sec.worst_interval = std::max(sec.worst_interval, interval_ms_[i]);
    sec.worst_busy = std::max(sec.worst_busy, busy_ms_[i]);
    sec.worst_render = std::max(sec.worst_render, render_ms_[i]);
    sec.draws += row.draws;
    sec.behind += row.behind;
  }
  std::vector<std::pair<int, Second>> worst(seconds.begin(), seconds.end());
  std::stable_sort(worst.begin(), worst.end(), [](const auto& x, const auto& y) {
    return x.second.missed != y.second.missed ? x.second.missed > y.second.missed
                                              : x.second.worst_interval > y.second.worst_interval;
  });
  if (worst.size() > 8) worst.resize(8);
  r += "\n  worst seconds      (s from start, game frame, missed, worst interval / game work / render ms, "
       "draws a frame, GPU behind)\n";
  for (const auto& [t, sec] : worst)
    r += format("    %4d s  frame %6llu  missed %3lld  %6.2f / %6.2f / %5.2f ms  %6.0f draws  behind %llu\n", t,
                static_cast<unsigned long long>(sec.first_number), sec.missed, sec.worst_interval, sec.worst_busy,
                sec.worst_render, static_cast<double>(sec.draws) / static_cast<double>(std::max<u64>(sec.frames, 1)),
                static_cast<unsigned long long>(sec.behind));
  return r;
}

std::string Benchmark::frames_csv() const {
  std::string out = "t;frame;retraces;interval ms;game work ms;render ms;draws;gpu behind;pipelines;textures\n";
  for (std::size_t i = 0; i < rows_.size(); ++i) {
    const Row& row = rows_[i];
    out += format("%.4f;%llu;%llu;%.3f;%.3f;%.3f;%llu;%llu;%llu;%llu\n", row.t,
                  static_cast<unsigned long long>(row.number), static_cast<unsigned long long>(row.retraces),
                  interval_ms_[i], busy_ms_[i], render_ms_[i], static_cast<unsigned long long>(row.draws),
                  static_cast<unsigned long long>(row.behind), static_cast<unsigned long long>(row.pipelines),
                  static_cast<unsigned long long>(row.textures));
  }
  return out;
}

std::string Benchmark::csv_header() {
  return "date;label;version;processor;graphics card;scale;speed;seconds;frames;fps;missed %;interval median;"
         "interval p99;interval max;slow frames;game work median;game work p99;render median;render p99;gpu behind %;"
         "draws/frame;vertices/frame;gx decode ms;cpu ms/frame;cores busy;game ms;gx decode thread ms;renderer ms;"
         "other ms\n";
}

std::string Benchmark::csv_line(const Setup& s) const {
  const double secs = static_cast<double>(delta(end_ns_, start_ns_)) * 1e-9;
  const double n = static_cast<double>(std::max<u64>(frames_, 1));
  const Counters& a = start_counters_;
  const Counters& b = end_counters_;
  const u64 retraces = delta(b.retraces, a.retraces);
  const Stats interval = stats_of(interval_ms_), busy = stats_of(busy_ms_), render = stats_of(render_ms_);
  const double slow_limit = kFrameMs / s.speed * 1.5;
  const auto slow = std::count_if(interval_ms_.begin(), interval_ms_.end(), [&](double x) { return x > slow_limit; });
  const u64 gpu_frames = delta(b.gpu_frames, a.gpu_frames);
  std::map<std::string, u64> before;
  for (const auto& t : start_threads_) before[t.name] = t.cpu_ns;
  std::map<std::string, double> per;
  for (const auto& t : end_threads_) per[t.name == "game" || t.name == "gx decode" || t.name == "renderer" ? t.name : "other"] +=
      ms(delta(t.cpu_ns, before[t.name])) / n;
  const double process_ms = ms(delta(end_process_ns_, start_process_ns_));
  std::string line = format("%s;", today().c_str()) + field(s.label) + ";" + field(s.version) + ";" + field(s.processor) +
                     ";" + field(s.graphics_card) + ";";
  line += format("%u;%.2f;%.1f;%llu;%.2f;%.2f;%.2f;%.2f;%.2f;%lld;%.2f;%.2f;%.2f;%.2f;%.1f;%.0f;%.0f;%.2f;%.2f;%.2f;%.2f;"
                 "%.2f;%.2f;%.2f\n",
                 s.scale, s.speed, secs, static_cast<unsigned long long>(frames_), n / secs,
                 retraces ? 100.0 * (static_cast<double>(retraces) - n) / static_cast<double>(retraces) : 0.0,
                 interval.median, interval.p99, interval.max, static_cast<long long>(slow), busy.median, busy.p99,
                 render.median, render.p99,
                 gpu_frames ? 100.0 * static_cast<double>(delta(b.gpu_behind, a.gpu_behind)) / static_cast<double>(gpu_frames)
                            : 0.0,
                 static_cast<double>(delta(b.draws, a.draws)) / n, static_cast<double>(delta(b.vertices, a.vertices)) / n,
                 ms(delta(b.draw_ns, a.draw_ns) + delta(b.state_ns, a.state_ns) + delta(b.texture_ns, a.texture_ns)) / n,
                 process_ms / n, process_ms / 1000.0 / secs, per["game"], per["gx decode"], per["renderer"], per["other"]);
  return line;
}

std::string PlayLog::on_frame(const Benchmark::Frame& f, const Sample& s) {
  if (!started_) {
    started_ = true;
    since_ns_ = session_ns_ = f.present_ns;
    last_ = f;
    first_ = s;
    threads_ = os::named_thread_times();
    return "";
  }
  const u64 guest = delta(f.finished_ns, last_.finished_ns);
  const u64 idle = std::min(guest, delta(f.idle_ns, last_.idle_ns));
  const u64 wait = std::min(guest - idle, delta(f.wait_ns, last_.wait_ns));
  const double busy = ms(guest - idle - wait);
  ++frames_;
  busy_sum_ += busy;
  busy_max_ = std::max(busy_max_, busy);
  wait_sum_ += ms(wait);
  render_sum_ += ms(f.render_ns);
  render_max_ = std::max(render_max_, ms(f.render_ns));
  interval_max_ = std::max(interval_max_, ms(delta(f.present_ns, last_.present_ns)));
  inactive_ |= !s.active;
  last_ = f;
  if (delta(f.present_ns, since_ns_) < 1'000'000'000ull) return "";

  std::string line;
  std::vector<os::ThreadTime> threads = os::named_thread_times();
  const os::Load load = os::load_since_last();  // every second: the share of this second
  const u64 retraces = delta(s.retraces, first_.retraces);
  // Over 3 retraces without a new frame in a second (a 60th of a second
  // each), and while playing: loading and menus may take their time.
  // Not in the first 10 seconds: the first frames make the textures and
  // warm up the graphics driver.
  const bool settled = delta(f.present_ns, session_ns_) > 10'000'000'000ull;
  if (settled && !inactive_ && frames_ > 0 && retraces > static_cast<u64>(frames_) + 3 && lines_ < kMaxLines) {
    ++lines_;
    const double n = frames_;
    char buf[512];
    std::snprintf(buf, sizeof buf,
                  "[perf] %.0f s: %d frames for %llu retraces; game work %.1f ms (max %.1f), waiting for the "
                  "renderer %.1f ms, render %.1f ms (max %.1f), graphics card behind %llu, longest gap %.0f ms%s%s%s",
                  static_cast<double>(delta(f.present_ns, session_ns_)) * 1e-9, frames_,
                  static_cast<unsigned long long>(retraces), busy_sum_ / n, busy_max_, wait_sum_ / n, render_sum_ / n,
                  render_max_, static_cast<unsigned long long>(delta(s.gpu_behind, first_.gpu_behind)), interval_max_,
                  s.pipelines != first_.pipelines ? ", new pipelines" : "",
                  s.audio_underruns != first_.audio_underruns ? ", sound ran dry" : "",
                  lines_ == kMaxLines ? " (no more of these lines this session)" : "");
    line = buf;
    // Where the processor's time went, a frame on average: the game's code
    // (game work above, less its waits), the graphics decoding, the renderer.
    if (!threads.empty()) {
      std::map<std::string, u64> before;
      for (const auto& t : threads_) before[t.name] = t.cpu_ns;
      line += "; processor a frame:";
      bool first = true;
      for (const char* name : {"game", "gx decode", "gx vertices", "renderer", "shaders"}) {
        for (const auto& t : threads) {
          if (t.name != name) continue;
          const double v = ms(delta(t.cpu_ns, before[t.name])) / n;
          if (v < 0.05) continue;
          std::snprintf(buf, sizeof buf, "%s %s %.1f ms", first ? "" : ",", name, v);
          line += buf;
          first = false;
        }
      }
    }
  }
  // Is the processor slower than at the start (its clock: heat, power saving),
  // or busy with other programs? (Only on these lines: the speed's probe takes
  // ~0.3 ms.)
  if (!line.empty()) {
    char buf[200];
    const double speed = os::speed_now();
    if (speed > 0) {
      std::snprintf(buf, sizeof buf, "; processor speed %.0f %% of the start's", speed * 100);
      line += buf;
    }
    if (const unsigned limit = os::clock_limit_mhz()) {
      std::snprintf(buf, sizeof buf, "; Windows limits the processor to %u MHz", limit);
      line += buf;
    }
    if (load.system >= 0) {
      std::snprintf(buf, sizeof buf, "; processors busy %.0f %% (this game %.0f %%, other programs %.0f %%)",
                    load.system * 100, std::max(0.0, load.process) * 100,
                    std::max(0.0, load.system - std::max(0.0, load.process)) * 100);
      line += buf;
    }
  }
  threads_ = std::move(threads);
  since_ns_ = f.present_ns;
  first_ = s;
  frames_ = 0;
  busy_sum_ = busy_max_ = wait_sum_ = render_sum_ = render_max_ = interval_max_ = 0;
  inactive_ = false;
  return line;
}

}  // namespace app
