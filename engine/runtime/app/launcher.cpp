// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/launcher.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <exception>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "app/hang_watch.h"
#include "app/paths.h"
#include "app/this_pc.h"
#include "app/refresh.h"
#include "app/settings.h"
#include "audio/wav.h"
#include "disc/disc.h"
#include "hw/dsp.h"
#include "hw/vi.h"
#include "input/script.h"
#include "machine.h"
#include "save_states.h"
#include "os/activity.h"
#include "os/atomic_file.h"
#include "os/crash.h"
#include "os/display.h"
#include "os/notice.h"
#include "os/printf.h"
#include "os/profiler.h"
#include "os/reboot.h"
#include "os/thread_priority.h"
#include "os/thread_stats.h"
#include "os/verbose.h"
#include "ppc/hooks.h"
#include "ppc/trace.h"

#ifdef VS4E_VIDEO
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "app/benchmark.h"
#include "app/menu.h"
#include "app/profiler.h"
#include "audio/host.h"
#include "input/host.h"
#include "video/recorder.h"
#include "video/renderer.h"
#endif

namespace app {

namespace {

// The match display's parts shown (Game::set_hud): 1 names, 2 tactics, 4 radar, 8 scoreboard,
// 16 markers, 32 gauge.
int hud_shown(const Settings& s) {
  return (s.hud_names ? 1 : 0) | (s.hud_tactics ? 2 : 0) | (s.hud_radar ? 4 : 0) | (s.hud_scoreboard ? 8 : 0) |
         (s.hud_markers ? 16 : 0) | (s.hud_gauge ? 32 : 0);
}

namespace fs = std::filesystem;

// user/tuning.txt (for tests; no file, the defaults): lines "key = value",
//   cores = auto | own | shared   the game's threads on a core of their own
//   wake  = auto | batched | each  how often the game wakes the graphics decoder
void read_tuning(const fs::path& path) {
  std::FILE* in = os::fopen_utf8(os::utf8(path), "r");
  if (!in) return;
  char line[128];
  while (std::fgets(line, sizeof line, in)) {
    char key[32] = {}, value[32] = {};
    if (std::sscanf(line, " %31[a-z] = %31[a-z]", key, value) != 2) continue;
    const std::string k = key, v = value;
    const int mode = v == "auto" ? -1 : (v == "own" || v == "batched") ? 1 : (v == "shared" || v == "each") ? 0 : -2;
    if (mode == -2) {
      std::fprintf(stderr, "[tuning] %s: \"%s\" not understood\n", key, value);
      continue;
    }
    if (k == "cores") os::set_core_placement(mode);
    else if (k == "wake") gx::Gpu::set_batched_wakes(mode);
    else continue;
    std::fprintf(stderr, "[tuning] %s = %s (user/tuning.txt)\n", key, value);
  }
  std::fclose(in);
}

// A quick look at what this computer (and its system: Windows or Proton)
// charges for the things the game does all the time: a clock read (every
// read of the game's time base), waking another thread and being woken back
// (the graphics decoder), and plain arithmetic (the processor's own speed).
// Measured once at start, ~40 ms; for the log, to compare machines.
std::string probe_system() {
  using clock = std::chrono::steady_clock;
  auto us_since = [](clock::time_point t) { return std::chrono::duration<double, std::micro>(clock::now() - t).count(); };

  constexpr int kReads = 100000;
  auto t = clock::now();
  long long sink = 0;
  for (int i = 0; i < kReads; ++i) sink += clock::now().time_since_epoch().count() & 1;
  const double read_ns = us_since(t) * 1000.0 / kReads;

  constexpr int kTrips = 2000;
  std::mutex m;
  std::condition_variable cv;
  int turn = 0;  // even: the other thread's, odd: this one's
  std::thread other([&] {
    for (int i = 0; i < kTrips; ++i) {
      std::unique_lock lock(m);
      cv.wait(lock, [&] { return turn == 2 * i + 1; });
      ++turn;
      cv.notify_all();
    }
  });
  t = clock::now();
  for (int i = 0; i < kTrips; ++i) {
    std::unique_lock lock(m);
    ++turn;
    cv.notify_all();
    cv.wait(lock, [&] { return turn == 2 * i + 2; });
  }
  const double trip_us = us_since(t) / kTrips;
  other.join();

  // Integer and floating-point work, as the translated game code does.
  // (also the measure for the speed now in the log's [perf] lines: os::speed_now)
  const double compute_ms = os::arithmetic_ms(20000000);

  char text[200];
  std::snprintf(text, sizeof(text), "clock read %.0f ns, thread wake and back %.1f us, arithmetic %.1f ms%s", read_ns,
                trip_us, compute_ms, sink == 42 ? " " : "");
  return text;
}

// The version and the commit it was built from: "1.0.4 (2cd29b2)" ("+" after
// the commit: with changes not committed), or the version alone.
std::string version_text() {
  const std::string commit = VS4E_ENGINE_COMMIT;
  return commit.empty() ? std::string(VS4E_ENGINE_VERSION) : std::string(VS4E_ENGINE_VERSION) + " (" + commit + ")";
}

constexpr const char* kUsage =
    "usage: %s [--iso PATH] [--data-dir PATH] [--timeout SECONDS] [--status SECONDS]\n"
    "          [--fullscreen | --windowed] [--window-mode borderless|fullscreen]\n"
    "          [--aspect auto|4:3|16:9|16:10|21:9] [--resolution auto|1-8]\n"
    "          [--preset recommended|original|steamdeck] [--set KEY=VALUE]...\n"
    "          [--headless] [--no-video] [--screenshot FRAME]... [--screenshot-every N] [--efb-dump FRAME]...\n"
    "          [--keep-replay-videos]\n"
    "          [--input SCRIPT] [--input-file PATH] [--free-play] [--test-menu]\n"
    "          [--no-audio] [--volume PERCENT] [--audio-dump PATH] [--game-log]\n"
    "          [--cabinet 1-4] [--lan] [--profile-overlay] [--verbose]\n"
    "          [--benchmark SECONDS] [--warmup SECONDS] [--load-state PATH] [--save-state-at FRAME]\n"
    "          [--speed RATE] [--bench-label TEXT] [--bench-csv PATH]\n"
    "          [--version] [--help]\n";

// --help: what the options do, and the exit codes (for a launcher of one's
// own).
constexpr const char* kHelp =
    "\n"
    "  --iso PATH           the disc image (else the one it was built from, or ISO/)\n"
    "  --data-dir PATH      the folder for settings, controls, saves and logs (else user/;\n"
    "                       --user-dir is the same)\n"
    "  --fullscreen, --windowed, --window-mode borderless|fullscreen\n"
    "                       full screen or a window; how full screen is shown\n"
    "  --resolution auto|1-8  how sharply the game draws (times 640x528; --scale is the same)\n"
    "  --preset recommended|original|steamdeck  that preset's settings\n"
    "  --set KEY=VALUE      any setting of the settings file, e.g. --set camera_distance=1.25;\n"
    "                       SECTION.KEY where a name is in two sections\n"
    "  The settings given here are for this start only: the settings file keeps its own\n"
    "  (changes made in the menu are saved). They apply after the file, in this order:\n"
    "  --preset, --set, then the others.\n"
    "  --version            the version, and the game's ID\n"
    "\n"
    "  --benchmark SECONDS  measures that long (after --warmup, 5 s by default), writes\n"
    "                       benchmark.txt into the data folder, then quits\n"
    "  --load-state PATH    starts from that save state (the same scene every run)\n"
    "  --save-state-at FRAME  saves a state at that frame (into the data folder)\n"
    "  --speed RATE         runs the game's clock RATE times real time (with --no-audio)\n"
    "  --bench-label TEXT, --bench-csv PATH  a name for the run; a table to add a line to\n"
    "\n"
    "exit codes: 0 ended normally, 1 another problem (see the message), 2 a wrong command\n"
    "line, 3 no disc image found, 4 the image is not this game or not its supported\n"
    "release, 5 another copy of the game uses the data folder, 6 graphics could not start,\n"
    "7 the game could not start from the image.\n";

// Saves an EFB dump (--efb-dump) as three PNGs next to the screenshots, and
// says how much of it is not black.
void save_efb_dump(const fs::path& dir, u64 number, const video::EfbDump& dump) {
  std::error_code ec;
  fs::create_directories(dir, ec);
  const std::string stem = "efb_" + std::to_string(number);
  for (const auto& [img, part] : {std::pair{&dump.color, "color"}, {&dump.alpha, "alpha"}, {&dump.depth, "depth"}})
    video::write_png(os::utf8(dir / (stem + "_" + part + ".png")), *img);
  unsigned long long lit = 0;
  unsigned max_rgb = 0;
  for (std::size_t i = 0; i + 3 < dump.color.rgba.size(); i += 4) {
    const unsigned m = std::max({dump.color.rgba[i], dump.color.rgba[i + 1], dump.color.rgba[i + 2]});
    lit += m != 0;
    max_rgb = std::max(max_rgb, m);
  }
  std::fprintf(stderr, "[vs4e] EFB dump %s (%s): %llu of %u pixels not black, brightest channel %u\n",
               os::utf8(dir / stem).c_str(), dump.before_xfb_copy ? "before the XFB copy" : "end of frame", lit,
               dump.color.width * dump.color.height, max_rgb);
}

struct Options {
  std::vector<std::string> args;  // as given, for restarts (without --reboot and --frame-offset)
  std::string reboot;             // file describing the reboot this run continues
  u64 frame_offset = 0;           // frames shown by the runs before the reboot
  bool test_menu = false;         // start in the game's test menu
  std::string image;
  std::string user_dir;  // UTF-8
  int timeout_s = -1, status_s = -1;  // status: -1 is every 5 s with --verbose, else none
  bool headless = false, use_video = true, use_audio = true;
  bool profile_overlay = false;
  bool game_log = false;  // print the game's debug messages
  std::set<u64> screenshots;
  u64 screenshot_every = 0;
  std::set<u64> efb_dumps;  // frames whose EFB to save (video::EfbDump)
  bool keep_replay_videos = false;  // every replay's video kept, as if the save key had been pressed
  input::Script script;
  std::string audio_dump;
  // Settings for this run only.
  std::optional<bool> fullscreen, free_play;
  std::optional<WindowMode> window_mode;
  std::optional<AspectRatio> aspect;
  std::optional<u32> scale;  // 0: automatic
  std::optional<Preset> preset;
  std::vector<std::string> sets;  // --set KEY=VALUE, in order
  std::optional<int> volume;
  std::optional<int> cabinet;
  std::optional<bool> lan;
  // The benchmark (app/benchmark.h) and its save state.
  double benchmark_s = 0, warmup_s = 5, speed = 0;
  bool profile = false;  // --profile: samples the threads while the benchmark measures
  std::string load_state, bench_label, bench_csv;
  std::optional<u64> save_state_at;
};

// Returns 0 to go on, -1 to end at once (--help), or an exit code.
int parse_options(const std::vector<std::string>& args, Options& o) {
  std::string error;
  const int argc = static_cast<int>(args.size());
  std::vector<const char*> argv_storage;
  for (const std::string& a : args) argv_storage.push_back(a.c_str());
  const char* const* argv = argv_storage.data();
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if ((a == "--reboot" || a == "--frame-offset") && i + 1 < argc) ++i;
    else if (a != "--test-menu") o.args.push_back(a);
  }
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    const bool has_value = i + 1 < argc;
    if (a == "--reboot" && has_value) {
      o.reboot = argv[++i];
      continue;
    }
    if (a == "--frame-offset" && has_value) {
      o.frame_offset = std::strtoull(argv[++i], nullptr, 10);
      continue;
    }
    if (a == "--help" || a == "-h") {
      std::printf(kUsage, argc ? argv[0] : "vs4e");
      std::printf("%s", kHelp);
      return -1;
    }
    if (a == "--iso" && has_value) o.image = argv[++i];
    else if ((a == "--user-dir" || a == "--data-dir") && has_value) o.user_dir = argv[++i];
    else if (a == "--timeout" && has_value) o.timeout_s = std::atoi(argv[++i]);
    else if (a == "--status" && has_value) o.status_s = std::atoi(argv[++i]);
    else if ((a == "--resolution" || a == "--scale") && has_value) {
      const std::string v = argv[++i];
      const int n = std::atoi(v.c_str());
      if (v != "auto" && (n < 1 || n > 8 || std::to_string(n) != v)) {
        std::fprintf(stderr, "resolution %s: give auto or 1 to 8 (times 640x528)\n", v.c_str());
        return 2;
      }
      o.scale = v == "auto" ? 0u : static_cast<u32>(n);
    } else if (a == "--window-mode" && has_value) {
      const std::string v = argv[++i];
      if (v != "borderless" && v != "fullscreen") {
        std::fprintf(stderr, "window mode %s: give borderless or fullscreen\n", v.c_str());
        return 2;
      }
      o.window_mode = v == "fullscreen" ? WindowMode::Fullscreen : WindowMode::Borderless;
    } else if (a == "--preset" && has_value) {
      const std::string v = argv[++i];
      if (v != "recommended" && v != "original" && v != "steamdeck") {
        std::fprintf(stderr, "preset %s: give recommended, original or steamdeck\n", v.c_str());
        return 2;
      }
      o.preset = v == "original" ? Preset::Original : v == "steamdeck" ? Preset::SteamDeck : Preset::Recommended;
    } else if (a == "--set" && has_value) {
      // Checked now (a wrong key ends the start at once); applied with the
      // settings.
      Settings check;
      if (!set_setting(argv[++i], &check, &error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
      }
      o.sets.push_back(argv[i]);
    }
    else if (a == "--screenshot" && has_value) o.screenshots.insert(std::strtoull(argv[++i], nullptr, 10));
    else if (a == "--screenshot-every" && has_value) o.screenshot_every = std::strtoull(argv[++i], nullptr, 10);
    else if (a == "--efb-dump" && has_value) o.efb_dumps.insert(std::strtoull(argv[++i], nullptr, 10));
    else if (a == "--keep-replay-videos") o.keep_replay_videos = true;
    else if (a == "--profile-overlay") o.profile_overlay = true;
    else if (a == "--headless") o.headless = true;
    else if (a == "--benchmark" && has_value) o.benchmark_s = std::atof(argv[++i]);
    else if (a == "--warmup" && has_value) o.warmup_s = std::atof(argv[++i]);
    else if (a == "--speed" && has_value) o.speed = std::atof(argv[++i]);
    else if (a == "--load-state" && has_value) o.load_state = argv[++i];
    else if (a == "--save-state-at" && has_value) o.save_state_at = std::strtoull(argv[++i], nullptr, 10);
    else if (a == "--bench-label" && has_value) o.bench_label = argv[++i];
    else if (a == "--bench-csv" && has_value) o.bench_csv = argv[++i];
    else if (a == "--profile") o.profile = true;
    else if (a == "--test-menu") o.test_menu = true;
    else if (a == "--no-video") o.use_video = false;
    else if (a == "--fullscreen") o.fullscreen = true;
    else if (a == "--windowed") o.fullscreen = false;
    else if (a == "--free-play") o.free_play = true;
    else if (a == "--audio-dump" && has_value) o.audio_dump = argv[++i];
    else if (a == "--no-audio") o.use_audio = false;
    else if (a == "--game-log") o.game_log = true;
    else if (a == "--verbose") os::g_verbose = true;
    else if (a == "--volume" && has_value) o.volume = std::clamp(std::atoi(argv[++i]), 0, 100);
    else if (a == "--lan") o.lan = true;
    else if (a == "--cabinet" && has_value) {
      const int n = std::atoi(argv[++i]);
      if (n < 1 || n > 4) {
        std::fprintf(stderr, "cabinet %s: give a number from 1 to 4\n", argv[i]);
        return 2;
      }
      o.cabinet = n;
    }
    else if (a == "--aspect" && has_value) {
      AspectRatio aspect;
      if (!parse_aspect(argv[++i], &aspect)) {
        std::fprintf(stderr, "unknown aspect ratio %s (auto, 4:3, 16:9, 16:10 or 21:9)\n", argv[i]);
        return 2;
      }
      o.aspect = aspect;
    } else if ((a == "--input" || a == "--input-file") && has_value) {
      std::string text = argv[++i];
      if (a == "--input-file") {
        std::ifstream f(os::utf8_path(text), std::ios::binary);
        if (!f) {
          std::fprintf(stderr, "cannot read %s\n", text.c_str());
          return 2;
        }
        text.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
      }
      if (!o.script.parse(text, &error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
      }
    } else {
      std::fprintf(stderr, kUsage, argc ? argv[0] : "vs4e");
      return 2;
    }
  }
  return 0;
}

void apply_options(const Options& o, Settings& s) {
  if (o.preset) apply_preset_here(*o.preset, &s);
  for (const std::string& set : o.sets) {
    std::string error;
    if (!set_setting(set, &s, &error)) std::fprintf(stderr, "[settings] %s\n", error.c_str());
  }
  if (o.preset || !o.sets.empty()) {
    std::string what = o.preset ? std::string("preset ") + preset_name(*o.preset) : "";
    for (const std::string& set : o.sets) what += (what.empty() ? "" : ", ") + set;
    std::fprintf(stderr, "[settings] for this start: %s\n", what.c_str());
  }
  if (o.fullscreen) s.fullscreen = *o.fullscreen;
  if (o.window_mode) s.window_mode = *o.window_mode;
  if (o.free_play) s.free_play = *o.free_play;
  if (o.aspect) s.aspect = *o.aspect;
  if (o.scale) s.internal_resolution = *o.scale;
  if (o.volume) s.volume = *o.volume;
  if (o.cabinet) s.cabinet = *o.cabinet;
  if (o.lan) s.lan = *o.lan;
}

// The window's size in settings.toml is in units of the display's scale (as
// Windows' display settings count it), so the default 1280 x 720 is the same
// size on a 4K display at 200% as on a 1080p one at 100%. This is how many of
// SDL's window units one of them is: the display's scale where SDL's window
// sizes are pixels (Windows, X11), 1 where they are already scaled (macOS,
// Wayland).
float window_units(SDL_Window* window) {
  const float display = SDL_GetWindowDisplayScale(window);
  const float density = SDL_GetWindowPixelDensity(window);
  if (!(display > 0.0f) || !(density > 0.0f)) return 1.0f;
  return display / density;
}

// Sizes a new (hidden) window from the settings for its display, no larger
// than the display's usable area, and centres it.
void size_window(SDL_Window* window, int width, int height) {
  const float units = window_units(window);
  float w = std::round(static_cast<float>(width) * units), h = std::round(static_cast<float>(height) * units);
  SDL_Rect usable;
  if (SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window), &usable) && usable.w > 0 && usable.h > 0) {
    // Room for the title bar and borders.
    const float fit = std::min({1.0f, usable.w * 0.95f / w, usable.h * 0.9f / h});
    w = std::round(w * fit);
    h = std::round(h * fit);
  }
  SDL_SetWindowSize(window, static_cast<int>(w), static_cast<int>(h));
  SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
}

// The machine's clock rate for the window's display (Hardware::set_clock_rate):
// the game's retraces come at 59.94 Hz, NTSC's rate. On a display whose
// refresh is within half a percent of a multiple of it (60 Hz, 120 Hz), with
// vsync on, the machine runs that much faster so that each of its frames
// gets the same number of refreshes: at real time, one frame in 1000 is shown
// twice on a 60 Hz display (a hitch every 16.7 seconds). The sound speeds up
// the same 0.1%, which no one hears. Otherwise (other rates, variable
// refresh, no vsync), and in a linked race, real time.
double display_clock_rate(SDL_Window* window, bool vsync) {
  if (!window || !vsync) return 1.0;
  const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
  if (!mode) return 1.0;
  const double hz = mode->refresh_rate_numerator > 0 && mode->refresh_rate_denominator > 0
                        ? static_cast<double>(mode->refresh_rate_numerator) / mode->refresh_rate_denominator
                        : static_cast<double>(mode->refresh_rate);
  constexpr double kGameHz = 2.0 * static_cast<double>(hw::kTimebaseHz) / static_cast<double>(hw::ViDevice::kTicksPerFrame);
  for (int k = 1; k <= 4; ++k) {
    const double rate = hz / (k * kGameHz);
    if (std::fabs(rate - 1.0) <= 0.005) return rate;
  }
  return 1.0;
}

// The window's full screen mode: in window mode "fullscreen" the display's
// own resolution at `hz` (0: the desktop's rate), the display to the game
// (the OS sets the desktop back when the window leaves full screen or the
// game ends, however it ends); else borderless, at the desktop's mode.
void set_fullscreen_mode(SDL_Window* window, bool exclusive, u32 hz) {
  const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
  const SDL_DisplayMode* desktop = exclusive ? SDL_GetDesktopDisplayMode(display) : nullptr;
  SDL_DisplayMode mode{};
  if (desktop && !SDL_GetClosestFullscreenDisplayMode(display, desktop->w, desktop->h,
                                                      hz ? static_cast<float>(hz) : desktop->refresh_rate, true, &mode))
    mode = *desktop;
  if (!SDL_SetWindowFullscreenMode(window, desktop ? &mode : nullptr))
    std::fprintf(stderr, "[video] full screen mode not set: %s\n", SDL_GetError());
  else if (desktop && hz)
    std::fprintf(stderr, "[video] full screen at %dx%d, %.2f Hz\n", mode.w, mode.h, mode.refresh_rate);
}

// What SDL and the OS tell of the display `window` is on, for choose_refresh.
RefreshFacts refresh_facts(SDL_Window* window, void* native_window, MeasuredRefresh measured, double interval_ms,
                           bool exclusive) {
  RefreshFacts f;
  f.measured = measured;
  f.interval_ms = interval_ms;
  f.exclusive = exclusive;
  const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
  if (const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(display))
    f.hz = static_cast<u32>(std::lround(mode->refresh_rate));
  // The rates offered at the desktop's resolution.
  const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(display);
  int count = 0;
  if (SDL_DisplayMode** modes = desktop ? SDL_GetFullscreenDisplayModes(display, &count) : nullptr) {
    for (int k = 0; k < count; ++k) {
      const u32 hz = static_cast<u32>(std::lround(modes[k]->refresh_rate));
      if (modes[k]->w == desktop->w && modes[k]->h == desktop->h && hz &&
          std::find(f.rates.begin(), f.rates.end(), hz) == f.rates.end())
        f.rates.push_back(hz);
    }
    SDL_free(modes);
  }
  f.vrr_capable = native_window && os::display_supports_vrr(native_window);
  f.steam_deck = os::steam_deck();
  return f;
}

// The hint a new player gets once, a few seconds after the game starts: how
// to open the menu and put in a coin (by their own bindings).
std::string first_run_hint(const input::HostInput* in, bool free_play) {
  using Kind = input::HostInput::DeviceKind;
  auto labels = [in](Kind kind, std::string_view control) -> std::vector<std::string> {
    if (!in) return {};
    for (std::size_t c = 0; c < in->control_count(); ++c)
      if (control == in->control_name(c)) return in->binding_labels(kind, c);
    return {};
  };
  auto first = [&](Kind kind, std::string_view control) -> std::string {
    const std::vector<std::string> l = labels(kind, control);
    return l.empty() ? "" : l.front();
  };
  // The coin key: C when it is bound (easier to find than 5), else the first.
  const std::vector<std::string> coin_keys = labels(Kind::Keyboard, "coin");
  std::string coin = coin_keys.empty() ? "" : coin_keys.front();
  for (const std::string& k : coin_keys)
    if (k == "C") coin = k;
  // The gamepad's buttons, when they are still the defaults.
  const bool pad_coin = first(Kind::Gamepad, "coin") == "back";
  // (Player 1's start, on cabinets with a lever and buttons for each player.)
  const char* const start = in && !in->steers() ? "p1_start" : "start";
  const bool pad_menu = pad_coin && first(Kind::Gamepad, start) == "start";
  std::string text = "Welcome to VS4 v.2006 Enhanced. Use Escape on keyboard";
  text += pad_menu ? " or Back + Start on gamepad to open the menu." : " to open the menu.";
  if (!free_play && !coin.empty()) text += " Use " + coin + (pad_coin ? " or Back" : "") + " to insert a coin.";
  text += " Have fun!";
  return text;
}

// What to save: the settings file's values, except those changed (in the
// menu, or by resizing the window) since start-up. Command-line options stay
// out of the file.
Settings settings_to_save(const Settings& file, const Settings& start, const Settings& now) {
  Settings s = file;
#define VS4E_KEEP_CHANGE(field) \
  if (now.field != start.field) s.field = now.field
  VS4E_KEEP_CHANGE(fullscreen);
  VS4E_KEEP_CHANGE(window_mode);
  VS4E_KEEP_CHANGE(window_width);
  VS4E_KEEP_CHANGE(window_height);
  VS4E_KEEP_CHANGE(aspect);
  VS4E_KEEP_CHANGE(internal_resolution);
  VS4E_KEEP_CHANGE(auto_resolution_limit);
  VS4E_KEEP_CHANGE(vsync);
  VS4E_KEEP_CHANGE(even_pacing);
  VS4E_KEEP_CHANGE(match_refresh_rate);
  VS4E_KEEP_CHANGE(supersampling);
  VS4E_KEEP_CHANGE(anisotropy);
  VS4E_KEEP_CHANGE(volume);
  VS4E_KEEP_CHANGE(free_play);
  VS4E_KEEP_CHANGE(edited_data);
  VS4E_KEEP_CHANGE(camera_distance);
  VS4E_KEEP_CHANGE(ball);
  VS4E_KEEP_CHANGE(time_limits);
  VS4E_KEEP_CHANGE(match_length);
  VS4E_KEEP_CHANGE(time_of_day);
  VS4E_KEEP_CHANGE(marker_size);
  VS4E_KEEP_CHANGE(best_replays);
  VS4E_KEEP_CHANGE(ball_trail);
  VS4E_KEEP_CHANGE(replay_videos);
  VS4E_KEEP_CHANGE(hud_names);
  VS4E_KEEP_CHANGE(hud_tactics);
  VS4E_KEEP_CHANGE(hud_radar);
  VS4E_KEEP_CHANGE(hud_scoreboard);
  VS4E_KEEP_CHANGE(hud_markers);
  VS4E_KEEP_CHANGE(hud_gauge);
  VS4E_KEEP_CHANGE(button_hints);
  VS4E_KEEP_CHANGE(shirt_names);
  VS4E_KEEP_CHANGE(music);
  VS4E_KEEP_CHANGE(half_time_music);
  VS4E_KEEP_CHANGE(ad_boards);
  VS4E_KEEP_CHANGE(com_level);
  VS4E_KEEP_CHANGE(com_keeper);
  VS4E_KEEP_CHANGE(match_clock);
  VS4E_KEEP_CHANGE(substitutions);
  VS4E_KEEP_CHANGE(line_up);
  VS4E_KEEP_CHANGE(player_switch);
  VS4E_KEEP_CHANGE(action_buffer);
  VS4E_KEEP_CHANGE(squads);
  VS4E_KEEP_CHANGE(extra_buttons);
  VS4E_KEEP_CHANGE(offside);
  VS4E_KEEP_CHANGE(draws);
  VS4E_KEEP_CHANGE(stadium);
  VS4E_KEEP_CHANGE(pause_in_menu);
  VS4E_KEEP_CHANGE(pause_in_background);
  VS4E_KEEP_CHANGE(first_run_hint);
  VS4E_KEEP_CHANGE(cabinet);
  VS4E_KEEP_CHANGE(lan);
  VS4E_KEEP_CHANGE(link_port);
#undef VS4E_KEEP_CHANGE
  return s;
}

// The machine's network, so that the other cabinets hear when this one stops:
// the process ends with os::end_process, without destructors.
triforce::Network* g_network = nullptr;
void stop_link() {
  if (g_network) g_network->stop_link();
}

// The player's devices, so that a wheel's forces stop with the process (it
// ends with os::end_process, without destructors).
#ifdef VS4E_VIDEO
input::HostInput* g_host_input = nullptr;
#endif
// The display's refresh (app/refresh.h: Settings::even_pacing "auto",
// match_refresh_rate, window_mode). A few seconds after the game first shows
// a frame, a thread measures the display's refreshes: with a variable
// refresh rate (FreeSync, G-Sync) they follow the game's 60 frames a second
// instead of the display's own rate. What to do about it is decided once,
// by choose_refresh. A desktop switched to another rate is set back at the
// end; the mode to go back to is also kept in a file in the user folder, so
// that after a game that died without setting it back the next start does.
// (A full screen mode of the game's own, window mode "fullscreen", needs
// none of that: see set_fullscreen_mode.)
enum : int { kRefreshPending = -1, kRefreshFixed = 0, kRefreshVariable = 1, kRefreshUnknown = 2 };
std::atomic<int> g_refresh{kRefreshPending};  // the last measurement that counted
std::atomic<double> g_refresh_interval_ms{0};  // and its median time between refreshes
std::mutex g_refresh_mutex;
std::optional<os::DisplayMode> g_refresh_to_restore;
fs::path g_refresh_file;  // where that mode is kept ("" before start-up)

bool save_refresh_file(const os::DisplayMode& mode) {
  std::ofstream f(g_refresh_file, std::ios::trunc);
  f << mode.device << '\n' << mode.width << ' ' << mode.height << ' ' << mode.hz << '\n';
  return static_cast<bool>(f);
}

// Sets the display back (at the end, or after a crash: so try_lock).
void restore_refresh_rate() {
  std::unique_lock lock(g_refresh_mutex, std::try_to_lock);
  if (!lock.owns_lock() || !g_refresh_to_restore) return;
  std::string error;
  if (os::set_display_mode(*g_refresh_to_restore, &error)) {
    std::fprintf(stderr, "[video] display back at %u Hz\n", g_refresh_to_restore->hz);
    std::error_code ec;
    fs::remove(g_refresh_file, ec);
  } else {
    std::fprintf(stderr, "[video] display not set back to %u Hz: %s\n", g_refresh_to_restore->hz, error.c_str());
  }
  g_refresh_to_restore.reset();
}

// At start-up: a mode left in the file by a game that ended without setting
// the display back.
void recover_refresh_rate(const fs::path& user_dir) {
  g_refresh_file = user_dir / "refresh_rate_restore.txt";
  std::ifstream f(g_refresh_file);
  if (!f) return;
  os::DisplayMode mode;
  std::getline(f, mode.device);
  f >> mode.width >> mode.height >> mode.hz;
  f.close();
  if (!mode.device.empty() && mode.hz) {
    std::lock_guard lock(g_refresh_mutex);
    g_refresh_to_restore = mode;
  }
  restore_refresh_rate();
  std::error_code ec;
  fs::remove(g_refresh_file, ec);
}

// Switches the desktop of the display `window` is on to `hz` (or the whole
// Hz next to it that the display offers: 119 for 120) while the game runs,
// unless it is at a multiple of 60 Hz already. False if it could not.
bool switch_desktop_rate(void* window, u32 hz) {
  os::DisplayMode mode;
  if (!os::window_display_mode(window, &mode)) return false;
  if (os::multiple_of_60(mode.hz)) return true;  // (switched already)
  const std::vector<u32> rates = os::refresh_rates(mode);
  os::DisplayMode wanted = mode;
  wanted.hz = 0;
  for (u32 r : {hz, hz - 1, hz + 1}) {
    if (std::find(rates.begin(), rates.end(), r) != rates.end()) {
      wanted.hz = r;
      break;
    }
  }
  std::lock_guard lock(g_refresh_mutex);
  std::string error = "not offered";
  if (!wanted.hz || !save_refresh_file(mode)) {  // never without a way back
    if (wanted.hz) error = "the user folder cannot be written to";
    std::fprintf(stderr, "[video] desktop not switched to %u Hz: %s\n", hz, error.c_str());
    return false;
  }
  if (!os::set_display_mode(wanted, &error)) {
    std::fprintf(stderr, "[video] desktop not switched to %u Hz: %s\n", wanted.hz, error.c_str());
    std::error_code ec;
    fs::remove(g_refresh_file, ec);
    return false;
  }
  if (!g_refresh_to_restore) g_refresh_to_restore = mode;
  std::fprintf(stderr, "[video] desktop switched from %u Hz to %u Hz while the game runs\n", mode.hz, wanted.hz);
  return true;
}

// Measures whether the display refreshes at a variable rate (on a thread:
// it takes two seconds), into g_refresh: at a fixed rate above 75 Hz its
// refreshes come at that rate, with a variable one as often as the game's
// frames. While the game shows no frames (loading), the desktop's own
// refreshes come at the fixed rate even with a variable one: so a
// measurement counts only if the game showed nearly 60 frames a second
// (`shown` counts them) meanwhile and its window was in front (a driver may
// give a window the variable rate only then, as NVIDIA's G-Sync set for full
// screen only did here), else g_refresh stays as it was for another try:
// better nothing decided than the wrong thing. Where it cannot be measured
// (`window` null: only Windows can, for now), kRefreshUnknown.
std::atomic<bool> g_refresh_measuring{false};
std::atomic<bool> g_window_in_front{true};  // set each frame
void measure_refresh(void* window, const std::atomic<unsigned long long>* shown) {
  g_refresh_measuring = true;
  std::thread([window, shown] {
    const auto done = [](int refresh) {
      if (refresh != kRefreshPending) g_refresh = refresh;
      g_refresh_measuring = false;
    };
    os::DisplayMode mode;
    if (!window || !os::window_display_mode(window, &mode)) return done(kRefreshUnknown);
    if (mode.hz <= 75) return done(kRefreshFixed);  // at 60 Hz the two look alike, and need nothing
    // Under Wine (Proton, the Steam Deck) the retraces waited for are only
    // estimated: what it measures says nothing about the display.
    if (os::under_wine()) return done(kRefreshUnknown);
    const auto start = std::chrono::steady_clock::now();
    const unsigned long long shown_before = shown->load();
    const bool in_front = g_window_in_front.load();
    const double interval = os::measure_refresh_interval(window, 120);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    const double frame_rate = static_cast<double>(shown->load() - shown_before) / seconds;
    if (interval <= 0) return done(kRefreshUnknown);
    if (frame_rate < 54 || !in_front || !g_window_in_front.load()) {
      if (os::verbose() && in_front)
        std::fprintf(stderr, "[video] refresh not measured: the game showed %.1f frames a second meanwhile\n", frame_rate);
      return done(kRefreshPending);
    }
    g_refresh_interval_ms = interval;
    done(interval > 1.5 * 1000.0 / mode.hz ? kRefreshVariable : kRefreshFixed);
  }).detach();
}

void stop_outputs() {
#ifdef VS4E_VIDEO
  if (g_host_input) g_host_input->stop_outputs();
#endif
  restore_refresh_rate();
}

// The reboot the game asked for (set on the guest thread; the main thread
// restarts the process).
std::mutex g_reboot_mutex;
std::optional<os::Reboot> g_pending_reboot;
std::atomic<bool> g_reboot_requested{false};

// The reboot file (os/reboot.h): one per game, so that both games can run
// from one folder at once.
std::string g_reboot_file = "reboot.bin";

// Restarts the process to continue with `reboot` (see os/reboot.h).
// `frames` is how many frames have been shown since power-on.
[[noreturn]] void restart(const Options& o, const fs::path& user_dir, const char* argv0, const os::Reboot& reboot,
                          u64 frames) {
  // Messages the window can no longer show (a save just before the restart
  // failed): see quit().
  for (const std::string& notice : os::take_player_notices()) std::fprintf(stderr, "[unseen] %s\n", notice.c_str());
  const std::string path = os::utf8(user_dir / g_reboot_file);
  if (!os::save_reboot(path, reboot)) {
    std::fprintf(stderr, "[vs4e] cannot write %s\n", path.c_str());
    os::end_process(1);
  }
  stop_link();
  stop_outputs();
  std::vector<std::string> args = o.args;
  args.push_back("--reboot");
  args.push_back(path);
  args.push_back("--frame-offset");
  args.push_back(std::to_string(frames));
  std::fprintf(stderr, "[vs4e] restarting\n");
  os::restart_process(argv0, args);
}

// What a reboot the game asks for comes back up as. On a Triforce, games
// reboot through SegaBoot's system menu, which starts either the game's test
// menu or the game: a game may reboot with the same "test mode" memory
// both to enter its test menu (the test button) and to leave it (EXIT). So a
// reboot from a boot that kept memory (the test menu) boots afresh.
os::Reboot next_boot(const os::Reboot& requested) {
  if (os::g_previous_boot && !os::g_previous_boot->region.empty() && !requested.region.empty()) {
    os::Reboot fresh;
    fresh.restart = false;
    return fresh;
  }
  return requested;
}

// Whether start-up failures also show a message box: for a game started for a
// window, whose console (if any) may close with it. Not when the VS4 v.2006 Enhanced
// launcher started it: the launcher shows the message from the log.
bool g_error_box = false;

// settings.toml could not be read nor set aside: it is never overwritten.
bool g_keep_settings_file = false;

// The exit codes of a start that fails (--help lists them).
enum ExitCode : int {
  kExitProblem = 1,
  kExitNoImage = 3,
  kExitWrongImage = 4,
  kExitFolderInUse = 5,
  kExitNoGraphics = 6,
  kExitBootFailed = 7,
};

// Reports a problem that stops the game from starting; returns `code`.
int start_failed(const std::string& message, int code = kExitProblem) {
  // On one line in the log, whose last line the VS4 v.2006 Enhanced launcher shows; the
  // box keeps the paragraphs.
  std::string line;
  for (const char c : message) {
    if (c != '\n') line += c;
    else if (!line.empty() && line.back() != ' ') line += ' ';
  }
  std::fprintf(stderr, "%s\n", line.c_str());
#ifdef VS4E_VIDEO
  if (g_error_box) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "VS4 v.2006 Enhanced", message.c_str(), nullptr);
#endif
  return code;
}

// The game's image: the one it was installed from (user/images.toml), else
// the first in ISO/ or private/ with its ID, else one holding its main.dol
// under another ID (a placeholder header).
std::string find_image(const Game& game, const fs::path& user_dir) {
  // The installer records it in the package's user/images.toml; another user
  // folder (--user-dir, for a second cabinet) may have its own.
  const fs::path dirs[] = {user_dir, home_dir() / "user"};
  for (std::size_t i = 0; i < 2; ++i) {
    if (i == 1 && dirs[1].lexically_normal() == dirs[0].lexically_normal()) break;  // the same folder
    if (std::string image = remembered_image(dirs[i], game.id); !image.empty()) {
      std::error_code ec;
      if (fs::is_regular_file(os::utf8_path(image), ec)) return image;
      std::fprintf(stderr, "[vs4e] %s's image is no longer at %s: looking in ISO/ and private/\n", game.title,
                   image.c_str());
    }
  }
  std::vector<std::string> others;
  for (const char* folder : {"ISO", "private"}) {
    const fs::path dir = home_dir() / folder;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) continue;
    // Never throws: an unreadable folder in there is skipped.
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
      std::string ext = os::utf8(it->path().extension());
      std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
      if (ext != ".iso" && ext != ".gcm") continue;
      const std::string path = os::utf8(it->path());
      disc::Image img;
      if (!img.open(path, nullptr)) continue;
      // The same ID is not enough: an older release can have it (Virtua
      // Striker 4's of 2005 has Ver.2006's).
      if (img.game_id() == game.id && (!game.dol_sha1 || disc::dol_sha1(img) == game.dol_sha1)) return path;
      others.push_back(path);
    }
  }
  if (game.dol_sha1) {
    for (const std::string& path : others) {
      disc::Image img;
      if (img.open(path, nullptr) && disc::dol_sha1(img) == game.dol_sha1) return path;
    }
  }
  return {};
}

// The build runs only with the release of the game it was recompiled from: the
// image must hold the same executable. (The recompiled code needs the game's
// data and everything else from the image, which is not part of VS4 v.2006 Enhanced.)
bool check_image(const Game& game, const std::string& path) {
  disc::Image img;
  std::string error;
  if (!img.open(path, &error)) {
    start_failed(error);
    return false;
  }
  const std::string actual = game.dol_sha1 ? disc::dol_sha1(img) : std::string();
  if (game.dol_sha1 && actual == game.dol_sha1) {
    if (img.game_id() != game.id)
      std::fprintf(stderr, "[vs4e] %s says it is %s, but holds %s's main.dol: using it as %s\n", path.c_str(),
                   img.game_id().c_str(), game.id, game.id);
    return true;
  }
  if (img.game_id() != game.id) {
    start_failed(path + " is " + img.game_id() + ", not " + game.title + " (" + game.id + ").");
    return false;
  }
  if (!game.dol_sha1) return true;
  start_failed(path + ": its main.dol (SHA-1 " + (actual.empty() ? std::string("unreadable") : actual) +
               ") is not the release of " + game.title + " this build supports (SHA-1 " + game.dol_sha1 +
               "). See docs/building.md.");
  return false;
}

// Function names for backtraces, from the decomp-toolkit symbol file (UTF-8;
// an installed game's is relative to its executable's folder).
std::map<u32, std::string> load_function_names(const char* path) {
  std::map<u32, std::string> names;
  if (!path) return names;
  fs::path file = os::utf8_path(path);
  if (file.is_relative()) file = executable_dir() / file;
  std::ifstream f(file);
  if (!f) {
    std::fprintf(stderr, "[vs4e] cannot read %s: reports show addresses without names\n", os::utf8(file).c_str());
    return names;
  }
  std::string line;
  while (std::getline(f, line)) {
    if (line.find("type:function") == std::string::npos) continue;
    const auto eq = line.find(" = ");
    const auto colon = line.find(":0x", eq);
    if (eq == std::string::npos || colon == std::string::npos) continue;
    names[static_cast<u32>(std::strtoul(line.c_str() + colon + 3, nullptr, 16))] = line.substr(0, eq);
  }
  return names;
}

std::string describe(const std::map<u32, std::string>& names, u32 addr) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%08X", addr);
  auto it = names.find(addr);
  return it == names.end() ? std::string(buf) : std::string(buf) + " " + it->second;
}

#ifdef VS4E_VIDEO
audio::HostOutput* g_audio_out = nullptr;
#endif
audio::WavWriter* g_audio_dump = nullptr;
// The replay's video being made (its sound comes from the sound's thread).
std::atomic<video::Recorder*> g_replay_recorder{nullptr};
// As the game quits: the replay's video ended (kept if asked) and written.
std::function<void()> g_finish_video;

std::atomic<unsigned long long> g_rendered{0};
std::atomic<unsigned long long> g_render_ns{0}, g_wait_ns{0};  // render thread: rendering, idle


unsigned long long elapsed_ns(std::chrono::steady_clock::time_point since) {
  return static_cast<unsigned long long>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - since).count());
}

}  // namespace

u32 auto_limit(const Settings& settings, const Game& game) {
  return settings.auto_resolution_limit ? std::min(settings.auto_resolution_limit, game.max_auto_scale)
                                        : game.max_auto_scale;
}

SettingsParts settings_parts(const Game& game) {
  SettingsParts parts;
  parts.virtua_striker = static_cast<bool>(game.set_edited_data);
  parts.link = static_cast<bool>(game.set_cabinet);
  return parts;
}

int run(const Game& game, int argc, char** argv) {
  const std::vector<std::string> args = os::utf8_args(argc, argv);
  for (std::size_t i = 1; i < args.size(); ++i) {
    if (args[i] == "--version") {
      // "VS4 v.2006 Enhanced <version>:" first: the installer reads it (installer::is_installed).
      std::printf("VS4 v.2006 Enhanced %s: %s (%s)%s%s\n", VS4E_ENGINE_VERSION, game.title, game.id, *VS4E_ENGINE_COMMIT ? ", commit " : "",
                  VS4E_ENGINE_COMMIT);
      return 0;
    }
  }
  os::use_utf8_console();
  Options o;
  if (const int code = parse_options(args, o)) return code < 0 ? 0 : code;
#ifndef VS4E_VIDEO
  o.use_video = false;
#endif
  // With a window the game runs until it is closed; otherwise for 20 seconds.
  const bool windowed = o.use_video && !o.headless;
  if (o.timeout_s < 0) o.timeout_s = o.benchmark_s > 0 ? static_cast<int>(o.warmup_s + o.benchmark_s) + 180 : windowed ? 0 : 20;
  // Started by the VS4 v.2006 Enhanced launcher (it sets VS4E_LAUNCHER): the player has
  // no command line, so the messages point at the launcher instead.
  const bool from_launcher = std::getenv("VS4E_LAUNCHER") != nullptr;
  g_error_box = windowed && !from_launcher;
  const fs::path user_dir = o.user_dir.empty() ? home_dir() / "user" : os::utf8_path(o.user_dir);
  g_reboot_file = std::string("reboot-") + game.id + ".bin";
  if (!lock_user_dir(user_dir, game.id)) {
    if (from_launcher)
      return start_failed(std::string(game.title) + " is already running from this VS4 v.2006 Enhanced folder (" +
                              os::utf8(user_dir) + "). Close it before starting it again.",
                          kExitFolderInUse);
    return start_failed(std::string("Another copy of ") + game.title + " is using the folder " + os::utf8(user_dir) +
                            ". Give each copy its own folder with --data-dir.",
                        kExitFolderInUse);
  }
  keep_driver_cache_in(user_dir);
  read_tuning(user_dir / "tuning.txt");
  if (o.image.empty()) o.image = find_image(game, user_dir);
  if (o.image.empty()) {
    if (from_launcher)
      return start_failed(std::string("No disc image of ") + game.title + " (" + game.id +
                          ") found. In VS4 v.2006 Enhanced, choose the game and add its disc image (Add disc image), or put the "
                              "image in the ISO folder next to VS4 v.2006 Enhanced.",
                          kExitNoImage);
    return start_failed(std::string("No disc image of ") + game.title + " (" + game.id +
                        ") found. Put it in the ISO folder next to VS4 v.2006 Enhanced, or start the game with --iso PATH. If "
                        "you moved it, add it again in VS4 v.2006 Enhanced (or give it to vs4e-cli) so the game knows "
                            "where it is.",
                        kExitNoImage);
  }
  if (!check_image(game, o.image)) return kExitWrongImage;

  // Settings: the file, then this run's options.
  std::string error;
  const std::string settings_path = os::utf8(user_dir / game.settings_file);
  static Settings file_settings;
  static std::string settings_problem;
  // A first start: this PC's preset (Recommended, Steam Deck), when the game
  // has presets.
  const bool first_start = !fs::exists(os::utf8_path(settings_path));
  if (game.presets && first_start) apply_first_start_preset(&file_settings);
  if (!load_settings(settings_path, &file_settings, &error)) {
    // Kept aside, not overwritten by the next save: the player can fix it.
    std::error_code ec;
    fs::rename(os::utf8_path(settings_path), os::utf8_path(settings_path + ".bad"), ec);
    if (ec) {
      g_keep_settings_file = true;  // never overwrite it
      settings_problem = error + ". The default settings are used, and changes are not saved until it is fixed.";
    } else {
      settings_problem = error + ". It was kept as " + game.settings_file + ".bad; the default settings are used.";
    }
    file_settings = Settings{};
  } else {
    settings_problem = error;
  }
  if (!settings_problem.empty()) std::fprintf(stderr, "[settings] %s\n", settings_problem.c_str());
  // Made on another computer (copied, as from a PC to a Steam Deck): adapted
  // to this one, and saved so (the launcher does the same when it starts).
  if (game.presets && !first_start && settings_problem.empty()) {
    const std::string adapted_before = file_settings.adapted_to;
    const std::string adapted = adapt_to_this_pc(&file_settings);
    if (!adapted.empty()) std::fprintf(stderr, "[settings] %s\n", adapted.c_str());
    if (file_settings.adapted_to != adapted_before) {
      std::string why;
      if (!save_settings(settings_path, file_settings, &why, settings_parts(game)))
        std::fprintf(stderr, "[settings] not saved: %s\n", why.c_str());
    }
  }
  static Settings settings = file_settings;
  apply_options(o, settings);
  static const Settings start_settings = settings;

  // A reboot to continue (the game restarted itself, see os/reboot.h).
  static os::Reboot previous_boot;
  if (!o.reboot.empty()) {
    if (os::load_reboot(o.reboot, &previous_boot)) os::g_previous_boot = &previous_boot;
    else std::fprintf(stderr, "[vs4e] cannot read %s; booting afresh\n", o.reboot.c_str());
    std::error_code ec;
    fs::remove(os::utf8_path(o.reboot), ec);
  } else if (o.test_menu && game.test_menu) {
    previous_boot = game.test_menu();
    os::g_previous_boot = &previous_boot;
  }
  static vs4e::Machine machine;
  machine.set_user_dir(os::utf8(user_dir));
  machine.set_script(std::move(o.script));
  machine.set_frame_offset(o.frame_offset);
  // A reboot now: with a window, the main thread restarts (after saving the
  // settings); without one, at once.
  static const Options* options = &o;
  static fs::path reboot_dir = user_dir;
  static const char* argv0 = argc ? argv[0] : "vs4e";
  static bool main_thread_restarts = false;
  os::g_reboot_handler = [](const os::Reboot& r) {
    if (!main_thread_restarts)
      restart(*options, reboot_dir, argv0, next_boot(r), machine.frame_offset() + machine.gpu().frames());
    std::lock_guard lock(g_reboot_mutex);
    g_pending_reboot = r;
    g_reboot_requested = true;
  };

  os::BootResult boot;
  machine.set_game_id(game.id);
  machine.set_spare_memory(game.spare_memory);
  if (!machine.boot(o.image, &boot, &error)) return start_failed("The game could not start: " + error, kExitBootFailed);
  machine.gpu().set_threaded(game.gx_thread);  // made by boot(); the game runs later
  // Save states (save_states.h): one, in the user folder.
  machine.game_state = game.save_state;
  if (game.save_state_ready) machine.state_ready = [&game] { return game.save_state_ready(machine.base()); };
  save_states::attach(&machine, os::utf8(user_dir / "savestate.bin"));
  if (!o.load_state.empty()) save_states::request_load(o.load_state);
  machine.install(*game.module);
  if (game.set_free_play) game.set_free_play(machine.base(), settings.free_play);
  if (game.set_edited_data) game.set_edited_data(machine.base(), os::utf8(user_dir), settings.edited_data);
  if (game.set_camera_distance) game.set_camera_distance(machine.base(), settings.camera_distance);
  if (game.set_ball) game.set_ball(machine.base(), settings.ball);
  if (game.set_time_limits) game.set_time_limits(machine.base(), settings.time_limits);
  if (game.set_match_length) game.set_match_length(machine.base(), settings.match_length);
  if (game.set_time_of_day) game.set_time_of_day(machine.base(), settings.time_of_day);
  if (game.set_marker_size) game.set_marker_size(machine.base(), settings.marker_size);
  if (game.set_best_replays) game.set_best_replays(machine.base(), settings.best_replays);
  if (game.set_ball_trail) game.set_ball_trail(machine.base(), settings.ball_trail);
  if (game.set_hud) game.set_hud(machine.base(), hud_shown(settings));
  if (game.set_button_hints) game.set_button_hints(machine.base(), settings.button_hints);
  if (game.set_shirt_names) game.set_shirt_names(machine.base(), machine.disc(), settings.shirt_names);
  static int musics = 0;
  if (game.set_music) musics = game.set_music(machine.base(), machine.disc(), settings.music);
  if (game.set_half_time_music) game.set_half_time_music(machine.base(), machine.disc(), settings.half_time_music);
  static bool boards_2005 = false;
  if (game.set_ad_boards) boards_2005 = game.set_ad_boards(machine.base(), machine.disc(), settings.ad_boards);
  if (game.set_com_level) game.set_com_level(machine.base(), settings.com_level);
  if (game.set_com_keeper) game.set_com_keeper(machine.base(), settings.com_keeper);
  if (game.set_match_clock) game.set_match_clock(machine.base(), settings.match_clock);
  if (game.set_substitutions) game.set_substitutions(machine.base(), settings.substitutions);
  if (game.set_line_up) game.set_line_up(machine.base(), settings.line_up);
  if (game.set_player_switch) game.set_player_switch(machine.base(), settings.player_switch);
  if (game.set_action_buffer) game.set_action_buffer(machine.base(), settings.action_buffer);
  if (game.set_squads) game.set_squads(machine.base(), settings.squads);
  if (game.set_extra_buttons) game.set_extra_buttons(machine.base(), settings.extra_buttons);
  if (game.set_offside) game.set_offside(machine.base(), settings.offside);
  if (game.set_draws) game.set_draws(machine.base(), settings.draws);
  if (game.set_stadium) game.set_stadium(machine.base(), settings.stadium);
  if (game.set_game_log) game.set_game_log(o.game_log);
  machine.network().enable_link({game.id, static_cast<u16>(settings.link_port), settings.lan, VS4E_ENGINE_VERSION});
  if (game.set_cabinet) {
    game.set_cabinet(settings.cabinet, [] {
      const triforce::LinkStatus link = machine.network().link_status();
      for (int n = 1; n <= 4; ++n)
        if (link.found[n] && !link.linked[n]) return true;
      return false;
    });
  }
  g_network = &machine.network();
  machine.gpu().frontend().set_widescreen(widescreen_side(settings.aspect, 0, 0));

  static audio::WavWriter wav;
  if (!o.audio_dump.empty()) {
    if (!wav.open(o.audio_dump)) {
      std::fprintf(stderr, "cannot write %s\n", o.audio_dump.c_str());
      return 1;
    }
    g_audio_dump = &wav;
  }
  // The audio mixing (the AX command lists) beside the game's thread, as the
  // console's DSP: on a Steam Deck ~1 ms of each frame off that thread.
  machine.hardware().device<hw::DspDevice>()->set_threaded_ucode(true);
  machine.hardware().device<hw::DspDevice>()->set_audio_sink([](const s16* samples, u32 frames, u32 rate) {
    // A preview's sound (save_states::request_preview) is not heard: the
    // game goes back to before it.
    if (save_states::previewing()) return;
#ifdef VS4E_VIDEO
    if (g_audio_out) g_audio_out->push(samples, frames, rate);
#endif
    if (g_audio_dump) g_audio_dump->write(samples, frames, rate);
    if (video::Recorder* r = g_replay_recorder.load(std::memory_order_acquire)) r->push_sound(samples, frames, rate);
  });
  std::printf("VS4 v.2006 Enhanced %s: %s (%s)\n", version_text().c_str(), game.title, machine.disc().game_id().c_str());
  std::printf("  image:  %s\n", o.image.c_str());
  std::printf("  memory: %u MiB, entry %08X, FST %08X, arena %08X-%08X\n", machine.mem1_size() >> 20,
              boot.entry_point, boot.fst_address, boot.arena_lo, boot.arena_hi);
  std::fflush(stdout);

  static const auto names = load_function_names(game.symbols);
  auto print_status = [](const char* why, std::FILE* out = stderr) {
    auto* vi = machine.hardware().device<hw::ViDevice>();
    std::fprintf(out,
                 "[vs4e] %s: %llu retraces, %llu frames (%llu rendered), %llu draws, %d guest threads, "
                 "PI cause %05X mask %05X\n",
                 why, static_cast<unsigned long long>(vi ? vi->retrace_count() : 0),
                 static_cast<unsigned long long>(machine.gpu().frames()), g_rendered.load(),
                 static_cast<unsigned long long>(machine.gpu().draws()), machine.thread_count(),
                 machine.hardware().interrupt_cause(), machine.hardware().interrupt_mask());
    const gx::Frontend::Stats& st = machine.gpu().frontend().stats();
    auto sec = [](const std::atomic<u64>& ns) { return static_cast<double>(ns.load()) * 1e-9; };
    std::fprintf(out,
                 "  guest: draws %.1f s (state %.1f s, textures %.1f s, %llu vertices %.1f s), %llu EFB readbacks "
                 "%.1f s; renderer: %.1f s, idle %.1f s; exceptions %llu (%llu unwound)\n",
                 sec(st.draw_ns), sec(st.state_ns), sec(st.texture_ns), static_cast<unsigned long long>(st.vertices.load()),
                 sec(st.transform_ns), static_cast<unsigned long long>(st.readbacks.load()), sec(st.readback_ns),
                 static_cast<double>(g_render_ns.load()) * 1e-9, static_cast<double>(g_wait_ns.load()) * 1e-9,
                 static_cast<unsigned long long>(machine.exceptions_delivered()),
                 static_cast<unsigned long long>(machine.exception_returns()));
    std::fprintf(out,
                 "  threads: %llu switches between the game's threads; gx decoding woken %llu times (%llu as the game waited), "
                 "waited for %llu times; the game read its clock %llu times\n",
                 static_cast<unsigned long long>(machine.threads().switches()),
                 static_cast<unsigned long long>(machine.gpu().decoder_wakes()),
                 static_cast<unsigned long long>(machine.gpu().decoder_kicks()),
                 static_cast<unsigned long long>(machine.gpu().decoder_drains()),
                 static_cast<unsigned long long>(machine.hardware().guest_clock_reads()));
#ifdef VS4E_VIDEO
    if (g_audio_out)
      std::fprintf(out, "  audio: queue %.0f ms (target %.0f), %llu underruns, %llu overflows, %llu resyncs\n",
                   g_audio_out->queue_ms(), g_audio_out->target_ms(),
                   static_cast<unsigned long long>(g_audio_out->underruns()),
                   static_cast<unsigned long long>(g_audio_out->overflows()),
                   static_cast<unsigned long long>(g_audio_out->resyncs()));
#endif
    for (ppc::TraceStack* s : ppc::trace_all_stacks()) {
      const auto frames = ppc::trace_snapshot(*s);
      if (frames.empty()) continue;
      std::fprintf(out, "  stack:");
      const std::size_t first = frames.size() > 12 ? frames.size() - 12 : 0;
      for (std::size_t i = frames.size(); i-- > first;) std::fprintf(out, "\n    %s", describe(names, frames[i]).c_str());
      std::fprintf(out, "\n");
    }
    std::fflush(out);
  };
  // Crashes, fatal errors and uncaught exceptions end in a crash report:
  // user/crash-report.txt and the console, with the guest threads' stacks.
  static const auto status_on_crash = print_status;
  recover_refresh_rate(user_dir);
  const std::string header = "VS4 v.2006 Enhanced " + version_text() + ", " + game.title + " (" + game.id + ")";
  os::install_crash_handler(
      machine.base(),
      [](std::FILE* out) {
        if (out == stderr) {
          stop_link();
          stop_outputs();
        }
        status_on_crash("crash", out);
      },
      os::utf8(user_dir / "crash-report.txt"), header);
  ppc::g_hooks.fatal = [](const char* message) {
    char reason[512];
    std::snprintf(reason, sizeof(reason), "fatal: %s", message);
    os::crash_now(reason);
  };
  // Hang reports, from when the game starts running: a message about a
  // start-up failure can stay open for as long as the player likes.
  auto watch_for_hangs = [&user_dir, &header] {
    app::start_hang_watch(machine, names, user_dir / "hang-report.txt", header);
  };

  std::thread([timeout_s = o.timeout_s, status_s = o.status_s >= 0 ? o.status_s : os::verbose() ? 5 : 0, print_status] {
    using clock = std::chrono::steady_clock;
    const auto deadline = timeout_s > 0 ? clock::now() + std::chrono::seconds(timeout_s) : clock::time_point::max();
    for (;;) {
      auto wake = deadline;
      if (status_s > 0) wake = std::min(wake, clock::now() + std::chrono::seconds(status_s));
      std::this_thread::sleep_until(wake);
      if (clock::now() >= deadline) {
        // No g_finish_video here: the main thread may be finishing or
        // starting the replay's recording right now, and finishing it from
        // this thread too joined its writer twice (std::system_error, a
        // crash at the timeout during goal replays). A replay cut off by the
        // timeout is not worth keeping.
        print_status("timeout");
        stop_link();
        restore_refresh_rate();
        os::end_process(0);
      }
      if (status_s > 0) print_status("status");
    }
  }).detach();

#ifdef VS4E_VIDEO
  if (o.use_video) {
    main_thread_restarts = true;
    SDL_SetMainReady();
    if (!SDL_Init(SDL_INIT_VIDEO))
      return start_failed(std::string("SDL_Init failed: ") + SDL_GetError(), kExitNoGraphics);
    // Closing the console window quits as closing the game's window does:
    // the settings are saved and the other cabinets told.
    os::on_console_close([] {
      SDL_Event quit_event{};
      quit_event.type = SDL_EVENT_QUIT;
      SDL_PushEvent(&quit_event);
    });
    SDL_Window* window = nullptr;
    if (!o.headless) {
      const std::string title = "VS4 v.2006 Enhanced";
      window = SDL_CreateWindow(title.c_str(), settings.window_width, settings.window_height,
                                SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN |
                                    (settings.fullscreen ? SDL_WINDOW_FULLSCREEN : 0));
      if (!window) return start_failed(std::string("Could not create a window: ") + SDL_GetError(), kExitNoGraphics);
      set_fullscreen_mode(window, settings.window_mode == WindowMode::Fullscreen, 0);
      size_window(window, settings.window_width, settings.window_height);
      SDL_ShowWindow(window);
    }
    static video::Renderer renderer;
    {
      // Vulkan; Direct3D 12 only when it cannot be had, or asked for with
      // VS4E_GRAPHICS_API=direct3d12 (in development: SDL's Direct3D 12
      // backend makes a uniform buffer for every ~18 of the TEV uniform
      // pushes, thousands a frame, and its allocation fails after a few
      // frames; the frame's uniforms in one buffer will fix it).
      const char* env = std::getenv("VS4E_GRAPHICS_API");
      const bool d3d = env && std::string(env) == "direct3d12";
      renderer.set_graphics_api(d3d ? video::GraphicsApi::Direct3D12 : video::GraphicsApi::Vulkan);
      renderer.set_shader_cache(os::utf8(user_dir / "shader-cache"));
    }
    if (!renderer.init(window, internal_scale(settings.internal_resolution, 0, settings.supersampling, auto_limit(settings, game)), &error)) {
      return start_failed("The game cannot draw: " + error +
                          "\n\nVS4 v.2006 Enhanced needs a graphics card and driver with Vulkan (Windows and Linux) or Metal "
                          "(macOS). Updating the graphics driver often helps.",
                          kExitNoGraphics);
    }
    os::ask_not_to_throttle();  // (Windows: no power saving at the cost of this game's speed)
    const std::string probe = probe_system();  // before the shaders keep the processor busy
    {
      // Every pipeline the game is known to need, made now rather than in the
      // middle of a match (a first use can stall a frame by 100 ms).
      const auto start = std::chrono::steady_clock::now();
      const u32 made = renderer.prebuild_pipelines(os::utf8(executable_dir() / "pipelines.txt"),
                                                   os::utf8(user_dir / "pipelines.txt"));
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
      std::printf("  pipelines: %u made ahead (%.0f ms)\n", made, ms);
      if (const char* c = std::getenv("VS4E_COLLECT_TEV"); c && *c && *c != '0')
        renderer.collect_tev_configs(os::utf8(user_dir / "tev_configs.txt"));
      renderer.start_specialised_shaders(os::utf8(executable_dir() / "tev_configs.txt"));
    }
    std::printf("  video:  %s%s\n", renderer.driver(), o.headless ? ", headless" : "");
    std::printf("  system: %s (%u logical processors), %s%s%s; preset for it: %s\n", os::processor_name().c_str(),
                os::logical_processors(), os::graphics_card_name().c_str(), os::steam_deck() ? ", Steam Deck" : "",
                os::under_wine() ? ", Wine/Proton" : "", preset_name(machine_preset(this_pc())));
    std::printf("  probe:  %s\n", probe.c_str());
    if (const std::string power = os::power_text(); !power.empty()) std::printf("  power:  %s\n", power.c_str());
    std::printf("  cores:  %s; graphics decoder woken: %s\n", os::core_placement_text().c_str(),
                machine.gpu().wake_text());
    std::fflush(stdout);

    // The player's controls, sound and menu (not when headless: scripted
    // input only, no sound).
    static input::HostInput host_input;
    g_host_input = &host_input;
    bool use_input = false;
    static Menu menu;
    bool use_menu = false;
    if (!o.headless) {
      const std::string controls_path = os::utf8(user_dir / game.controls_file);
      error.clear();
      host_input.set_control_set(game.player_controls ? input::HostInput::ControlSet::Players
                                                      : input::HostInput::ControlSet::Wheel);
      host_input.load(controls_path, &error);
      if (!error.empty()) os::notify_player(error);
      if (!settings_problem.empty()) os::notify_player(settings_problem);
      use_input = host_input.init(&error);
      if (!use_input) std::fprintf(stderr, "[input] controllers unavailable: %s\n", error.c_str());
      std::printf("  input:  %s\n", controls_path.c_str());
      use_menu = menu.init(window, renderer.device(), renderer.window_format(), &error);
      if (use_menu) renderer.set_overlay(&menu);
      else std::fprintf(stderr, "[menu] %s\n", error.c_str());
    }
    static audio::HostOutput audio_out;
    if (!o.headless && o.use_audio) {
      if (audio_out.init(static_cast<float>(settings.volume) / 100.0f, &error)) {
        g_audio_out = &audio_out;
        std::printf("  audio:  %s\n", audio_out.device_name());
      } else {
        std::fprintf(stderr, "[audio] no sound: %s\n", error.c_str());
      }
    }
    std::fflush(stdout);

    // The specialised shaders made before the game starts, the player
    // waiting (a card with a bar from 0.3 s on): from the first frame the
    // game draws at its best, no ubershader while they are made beside it.
    // The first start makes them all (on a Steam Deck about half a minute);
    // later starts take them from the driver's cache on disk, in seconds.
    if (use_menu) {
      const u32 total = renderer.specialised_pending();
      if (total) {
        renderer.hurry_specialised_shaders(true);
        const auto start = std::chrono::steady_clock::now();
        MenuModel waiting;
        waiting.title = game.title;
        waiting.settings = &settings;
        for (u32 pending = total; pending;) {
          SDL_Event e;
          while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT) os::end_process(0);
            // The controllers connected at the start come as events too: not
            // dropped here, or none is opened until it is plugged in again
            // (first start on the Steam Deck: no controls until a restart).
            if (use_input && (e.type == SDL_EVENT_JOYSTICK_ADDED || e.type == SDL_EVENT_JOYSTICK_REMOVED))
              host_input.handle_event(e);
          }
          if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(300)) {
            const u32 done = total - pending;
            menu.set_prompt("Preparing the graphics for this computer",
                            std::to_string(done) + " of " + std::to_string(total) +
                                " shaders. The first start takes longest; later ones are quick.");
            menu.set_progress(static_cast<float>(done) / static_cast<float>(total));
            menu.update(waiting);
            renderer.redraw();
          }
          SDL_Delay(16);
          pending = renderer.specialised_pending();
        }
        renderer.hurry_specialised_shaders(false);
        menu.set_prompt("", "");
        menu.set_progress(-1);
        std::printf("  shaders: %u made before the game started (%.1f s)\n", total,
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
        std::fflush(stdout);
      }
    }

    static video::FrameQueue queue;
    machine.gpu().set_output(&queue);
    watch_for_hangs();  // once: the loop below never ends, it quits or restarts
    // VS4E_PROFILE=START,SECONDS (e.g. as a Steam launch option): where the
    // processor's time goes, into the log, the raw samples to user/profile_raw.txt.
    // Or the file user/profile.txt (no launch option needed).
    os::start_profiler_from_env(os::utf8(user_dir / "profile_raw.txt"), os::utf8(user_dir / "profile.txt"));
    std::thread([] {
      os::set_interactive_thread();
      os::name_this_thread("game");
      os::prepare_thread_for_crashes();  // as for the game's other threads
      machine.run();
      std::fprintf(stderr, "[vs4e] entry point returned\n");
    }).detach();

    auto save = [&settings_path, &use_input, &game] {
      if (use_input) {
        std::string why;
        if (!host_input.save(&why)) os::notify_player("The controls could not be saved: " + why);
      }
      if (settings == start_settings || g_keep_settings_file) return;
      const Settings s = settings_to_save(file_settings, start_settings, settings);
      if (s == file_settings) return;
      std::string why;
      if (save_settings(settings_path, s, &why, settings_parts(game))) file_settings = s;
      else os::notify_player("The settings could not be saved: " + why);
    };
    auto quit = [&save, &print_status](const char* why) {
      save();
      if (g_finish_video) g_finish_video();
      // What the player can no longer see in the window (a save that failed
      // just now): for the console, and for the launcher, which shows lines
      // that start "[unseen]" once the game has ended.
      for (const std::string& notice : os::take_player_notices()) std::fprintf(stderr, "[unseen] %s\n", notice.c_str());
      print_status(why);
      stop_link();
      stop_outputs();
      // Closed while the crash message was up (Windows): still a crash.
      os::end_process(os::crashing() ? 3 : 0);
    };

    // The display's refresh: measured once the game has shown frames for a
    // few seconds (see measure_refresh), again every 5 seconds until a
    // measurement counts, then every 10 (even pacing "auto" follows it). What
    // to do is decided once, from the first measurement that counts: not
    // back and forth when the window goes behind another and back. Its rate
    // goes where apply_refresh_rate says, again when the window mode changes.
    void* native_window = nullptr;
#ifdef _WIN32
    if (window) native_window = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#endif
    std::optional<std::chrono::steady_clock::time_point> first_shown;
    std::chrono::steady_clock::time_point next_refresh_measure;
    std::optional<RefreshFacts> refresh_facts_seen;  // at the decision
    int refresh_logged = kRefreshPending;
    bool refresh_switch_failed = false;
    // Measurements after one counted: a few, then none until the window mode
    // changes. Each opens the graphics driver's display outputs and waits
    // for 120 of their refreshes on a thread of its own, which, every 10
    // seconds through a whole match, could stall a frame now and then.
    int refresh_rechecks = 0;
    constexpr int kRefreshRechecks = 3;
    auto exclusive_full_screen = [&] { return settings.fullscreen && settings.window_mode == WindowMode::Fullscreen; };
    // The rate chosen goes to the full screen mode in window mode
    // "fullscreen", else to the desktop; none (turned off): set back.
    auto apply_refresh_rate = [&] {
      if (!window) return;
      const bool exclusive = exclusive_full_screen();
      u32 to = 0;
      if (refresh_facts_seen) {
        RefreshFacts f = *refresh_facts_seen;
        f.exclusive = exclusive;
        to = choose_refresh(f, settings.even_pacing, settings.match_refresh_rate).switch_to;
      }
      set_fullscreen_mode(window, exclusive, to);
      refresh_rechecks = 0;
      if (first_shown) next_refresh_measure = std::chrono::steady_clock::now() + std::chrono::seconds(3);
      if (!to) restore_refresh_rate();
      else if (!exclusive && !switch_desktop_rate(native_window, to) && !refresh_switch_failed) {
        refresh_switch_failed = true;
        os::notify_player("The display could not be switched to " + std::to_string(to) +
                          " Hz for smooth motion. Full screen with the window mode Fullscreen may run it at that rate.");
      }
    };
    // Applies settings that changed (in the menu, by resizing the window...).
    Settings applied = settings;
    int applied_width = -1, applied_height = -1;
    // A setting that shows in the picture (the camera's distance, the match
    // display's parts, the markers' size) changed while the game is paused:
    // the game, held two frames after a state it took (save_states::
    // request_hold), goes back to it and runs the same two frames again with
    // the setting (request_preview; their sound not heard): the picture
    // behind the menu is the same one, with the setting, and the game has
    // not gone on.
    bool preview_wanted = false;
    bool hold_fallback = false;  // this pause: no hold could be made (save_states::hold_failed)
    auto apply_settings = [&] {
      int pw = 0, ph = 0;
      if (window) SDL_GetWindowSizeInPixels(window, &pw, &ph);
      if (settings == applied && pw == applied_width && ph == applied_height) return;
      const bool refresh_changed = settings.window_mode != applied.window_mode ||
                                   settings.match_refresh_rate != applied.match_refresh_rate ||
                                   settings.fullscreen != applied.fullscreen;
      if (window && settings.fullscreen != applied.fullscreen) SDL_SetWindowFullscreen(window, settings.fullscreen);
      if (refresh_changed) apply_refresh_rate();
      if (settings.vsync != applied.vsync || applied_width < 0) renderer.set_vsync(settings.vsync);
      if (g_audio_out && settings.volume != applied.volume) g_audio_out->set_volume(static_cast<float>(settings.volume) / 100.0f);
      if (game.set_free_play && settings.free_play != applied.free_play) game.set_free_play(machine.base(), settings.free_play);
      if (game.set_edited_data && settings.edited_data != applied.edited_data)
        game.set_edited_data(machine.base(), os::utf8(user_dir), settings.edited_data);
      if (game.set_camera_distance && settings.camera_distance != applied.camera_distance)
        game.set_camera_distance(machine.base(), settings.camera_distance);
      if (settings.camera_distance != applied.camera_distance || hud_shown(settings) != hud_shown(applied) ||
          settings.marker_size != applied.marker_size)
        preview_wanted = true;
      if (game.set_ball && settings.ball != applied.ball) game.set_ball(machine.base(), settings.ball);
      if (game.set_time_limits && settings.time_limits != applied.time_limits)
        game.set_time_limits(machine.base(), settings.time_limits);
      if (game.set_match_length && settings.match_length != applied.match_length)
        game.set_match_length(machine.base(), settings.match_length);
      if (game.set_time_of_day && settings.time_of_day != applied.time_of_day)
        game.set_time_of_day(machine.base(), settings.time_of_day);
      if (game.set_marker_size && settings.marker_size != applied.marker_size)
        game.set_marker_size(machine.base(), settings.marker_size);
      if (game.set_best_replays && settings.best_replays != applied.best_replays)
        game.set_best_replays(machine.base(), settings.best_replays);
      if (game.set_ball_trail && settings.ball_trail != applied.ball_trail)
        game.set_ball_trail(machine.base(), settings.ball_trail);
      if (game.set_hud && hud_shown(settings) != hud_shown(applied)) game.set_hud(machine.base(), hud_shown(settings));
      if (game.set_button_hints && settings.button_hints != applied.button_hints)
        game.set_button_hints(machine.base(), settings.button_hints);
      if (game.set_shirt_names && settings.shirt_names != applied.shirt_names)
        game.set_shirt_names(machine.base(), machine.disc(), settings.shirt_names);
      if (game.set_com_level && settings.com_level != applied.com_level)
        game.set_com_level(machine.base(), settings.com_level);
      if (game.set_com_keeper && settings.com_keeper != applied.com_keeper)
        game.set_com_keeper(machine.base(), settings.com_keeper);
      if (game.set_match_clock && settings.match_clock != applied.match_clock)
        game.set_match_clock(machine.base(), settings.match_clock);
      if (game.set_substitutions && settings.substitutions != applied.substitutions)
        game.set_substitutions(machine.base(), settings.substitutions);
      if (game.set_line_up && settings.line_up != applied.line_up) game.set_line_up(machine.base(), settings.line_up);
      if (game.set_player_switch && settings.player_switch != applied.player_switch)
        game.set_player_switch(machine.base(), settings.player_switch);
      if (game.set_action_buffer && settings.action_buffer != applied.action_buffer)
        game.set_action_buffer(machine.base(), settings.action_buffer);
      if (game.set_extra_buttons && settings.extra_buttons != applied.extra_buttons)
        game.set_extra_buttons(machine.base(), settings.extra_buttons);
      if (game.set_squads && settings.squads != applied.squads) game.set_squads(machine.base(), settings.squads);
      if (game.set_offside && settings.offside != applied.offside) game.set_offside(machine.base(), settings.offside);
      if (game.set_draws && settings.draws != applied.draws) game.set_draws(machine.base(), settings.draws);
      if (game.set_stadium && settings.stadium != applied.stadium) game.set_stadium(machine.base(), settings.stadium);
      machine.gpu().frontend().set_widescreen(widescreen_side(settings.aspect, pw, ph));
      renderer.set_scale(internal_scale(settings.internal_resolution, ph, settings.supersampling, auto_limit(settings, game)));
      renderer.set_area_filter(settings.supersampling);
      renderer.set_anisotropy(settings.anisotropy);
      applied = settings;
      applied_width = pw, applied_height = ph;
    };
    apply_settings();
    // The machine's clock follows the display (display_clock_rate), looked at
    // again every second: the window may move to another display, vsync may
    // be turned off, a link may start.
    auto next_clock_check = std::chrono::steady_clock::now();
    auto match_display = [&] {
      const auto now = std::chrono::steady_clock::now();
      if (now < next_clock_check) return;
      // A linked race's pacing changes more often than the display does.
      next_clock_check = now + (machine.network().linked() ? std::chrono::milliseconds(250) : std::chrono::milliseconds(1000));
      // Linked: what the game asks for to stay in step with the host (most
      // 0.2% off real time), never the display's.
      const bool linked = machine.network().linked();
      const double rate = linked      ? std::clamp(hw::g_link_clock_rate.load(std::memory_order_relaxed), 0.997, 1.003)
                          : o.speed > 0 ? o.speed  // --speed
                                        : display_clock_rate(window, settings.vsync);
      if (std::fabs(rate - machine.hardware().clock_rate()) < 1e-7) return;
      machine.hardware().set_clock_rate(rate, o.speed > 0);
      if (linked || o.speed > 0) return;
      const SDL_DisplayMode* mode = window ? SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window)) : nullptr;
      std::fprintf(stderr, "[video] the game's clock runs at %.3f%% to match the display (%d/%d, %.3f Hz)\n",
                   rate * 100.0, mode ? mode->refresh_rate_numerator : 0, mode ? mode->refresh_rate_denominator : 0,
                   mode ? static_cast<double>(mode->refresh_rate) : 0.0);
    };

    const fs::path shot_dir = user_dir / "screenshots";
    // The replays' videos (Game::replay_shown): made while one plays, kept
    // when the save key is pressed during it (videos/), else thrown away.
    // 1920x1080 whatever the picture's size (fitted, with black bars), at
    // the game's 59.94 frames a second, each picture timed by its frame.
    constexpr u32 kVideoWidth = 1920, kVideoHeight = 1080;
    constexpr double kVideoFps = 60000.0 / 1001.0;
    const fs::path video_dir = user_dir / "videos";
    video::Recorder replay_recorder;
    bool replay_keep = false, replay_video_failed = false;
    int replay_kind = 0;
    u64 replay_first_frame = ~u64{0}, replay_last_frame = 0;
    video::Image replay_picture;
    auto replay_pictures = [&](bool wait) {
      u64 n = 0;
      while (renderer.take_video_frame(&replay_picture, &n, wait)) {
        if (replay_first_frame == ~u64{0}) replay_first_frame = n;
        replay_last_frame = n;
        replay_recorder.push_picture(std::move(replay_picture.rgba), static_cast<double>(n - replay_first_frame) / kVideoFps);
        replay_picture.rgba = {};
      }
    };
    auto video_name = [&] {
      const std::time_t now = std::time(nullptr);
      std::tm t{};
#ifdef _WIN32
      localtime_s(&t, &now);
#else
      localtime_r(&now, &t);
#endif
      char name[64];
      std::strftime(name, sizeof(name), "%Y-%m-%d_%H-%M-%S", &t);
      return os::utf8(video_dir / (std::string(replay_kind == 2 ? "instant_replay_" : "replay_") + name + ".mp4"));
    };
    auto end_replay_video = [&] {
      if (!replay_recorder.recording()) return;
      g_replay_recorder.store(nullptr, std::memory_order_release);
      replay_pictures(true);
      std::fprintf(stderr, "[video] the replay's frames %llu to %llu\n", static_cast<unsigned long long>(replay_first_frame),
                   static_cast<unsigned long long>(replay_last_frame));
      renderer.set_video_capture(0, 0);
      replay_recorder.finish(replay_keep ? video_name() : std::string());
      replay_keep = false;
    };
    struct ForgetFinishVideo {
      ~ForgetFinishVideo() { g_finish_video = nullptr; }
    } forget_finish_video;  // (before replay_recorder is gone)
    g_finish_video = [&] {
      if (replay_recorder.recording()) {
        g_replay_recorder.store(nullptr, std::memory_order_release);
        replay_recorder.finish(replay_keep ? video_name() : std::string());
      }
      replay_recorder.wait();
    };
    bool shot_requested = false;
    fs::path mark_shot;  // the screenshot's path for the marker (else shot_dir)
    // The marker (Game::mark): a folder for this moment, its screenshot there.
    auto mark = [&] {
      if (!game.mark) return;
      const std::time_t now = std::time(nullptr);
      std::tm t{};
#ifdef _WIN32
      localtime_s(&t, &now);
#else
      localtime_r(&now, &t);
#endif
      char name[32];
      std::strftime(name, sizeof name, "%Y-%m-%d_%H-%M-%S", &t);
      const fs::path folder = user_dir / "marks" / name;
      game.mark(os::utf8(folder));
      mark_shot = folder / "screen.png";
      shot_requested = true;
      if (use_menu) menu.notify(std::string("Marked: ") + name);
    };
    // The benchmark (--benchmark): from the first frame after the state was
    // loaded (--load-state), or the first frame.
    os::name_this_thread("renderer");
    std::optional<Benchmark> bench;
    if (o.benchmark_s > 0) bench.emplace(o.warmup_s, o.benchmark_s);
    bool cursor_hidden = false;
    auto last_present = std::chrono::steady_clock::now();
    bool pause_pressed = false;  // paused with the pause control
    bool replay_hints = false;   // the instant replay's bar is up (menu.set_hint_bar)
    int auto_replay_hint = 0;    // an automatic replay's plate: 1 its video can be saved, 2 it will be, 3 it was
    std::string auto_saved_text;  // 3's text, shown until auto_saved_until
    std::chrono::steady_clock::time_point auto_saved_until{};
    bool audio_paused = false;   // the sound output's pause
    // Save states (save_states.h), for a game that offers them: while
    // paused, Y (Triangle) saves the state; at start, a saved one can be
    // resumed (Y: yes, any other button: no; the game waits meanwhile).
    const bool states = use_menu && use_input && game.save_states;
    // (Only as the game first starts: not after a restart, e.g. from the test menu.)
    bool resume_prompt = states && o.frame_offset == 0 && !os::g_previous_boot && save_states::exists();
    if (resume_prompt) menu.set_prompt("Resume save state?", "Y / Triangle: yes        any other button: no (deletes it)");
    // Once a state is saved while paused: whether to quit the game (Y: yes,
    // any other button: no, back to the game).
    bool quit_prompt = false;
    menu.set_save_hint(states);
    auto next_link_check = std::chrono::steady_clock::now();
    std::optional<std::chrono::steady_clock::time_point> link_lost;  // when the game stopped with a link error
    MenuModel model;
    model.title = game.title;
    model.version = "VS4 v.2006 Enhanced " + version_text();
    model.settings = &settings;
    model.input = use_input ? &host_input : nullptr;
    model.quit = [&quit] { quit("quit from the menu"); };
    model.edited_data = static_cast<bool>(game.set_edited_data);
    model.camera_distance = static_cast<bool>(game.set_camera_distance);
    model.ball = static_cast<bool>(game.set_ball);
    model.time_limits = static_cast<bool>(game.set_time_limits);
    model.match_length = static_cast<bool>(game.set_match_length);
    model.time_of_day = static_cast<bool>(game.set_time_of_day);
    model.marker_size = static_cast<bool>(game.set_marker_size);
    model.best_replays = static_cast<bool>(game.set_best_replays);
    model.ball_trail = static_cast<bool>(game.set_ball_trail);
    model.replay_videos = static_cast<bool>(game.replay_shown);
    model.hud = static_cast<bool>(game.set_hud);
    model.button_hints = static_cast<bool>(game.set_button_hints);
    model.shirt_names = static_cast<bool>(game.set_shirt_names);
    model.music_2005 = (musics & 1) != 0;
    model.music_2002 = (musics & 2) != 0;
    model.ad_boards = static_cast<bool>(game.set_ad_boards);
    model.ad_boards_2005 = boards_2005;
    model.com_level = static_cast<bool>(game.set_com_level);
    model.com_keeper = static_cast<bool>(game.set_com_keeper);
    model.match_clock = static_cast<bool>(game.set_match_clock);
    model.substitutions = static_cast<bool>(game.set_substitutions);
    model.line_up = static_cast<bool>(game.set_line_up);
    model.player_switch = static_cast<bool>(game.set_player_switch);
    model.extra_buttons = static_cast<bool>(game.set_extra_buttons);
    model.action_buffer = static_cast<bool>(game.set_action_buffer);
    model.squads = static_cast<bool>(game.set_squads);
    model.offside = static_cast<bool>(game.set_offside);
    model.draws = static_cast<bool>(game.set_draws);
    model.stadium = static_cast<bool>(game.set_stadium);
    model.presets = game.presets;
    model.link_page = static_cast<bool>(game.set_cabinet);
    // A match's options (Game::match_options): the card's, and Start opens
    // the menu for a person playing it. CHANGE PLAYERS goes to the player
    // who opened it with Start, else the first person playing.
    Game::MatchOptions match;
    int menu_player = -1;
    bool start_held[2] = {};
    bool match_menu = false;  // the menu was opened in a match: the game pauses whatever the setting
    if (states) {
      model.save_state = [] {
        if (save_states::busy()) return;
        save_states::request_save(true);  // (the menu has paused it)
        menu.set_open(false);
      };
    }
    if (game.change_players) {
      model.change_players = [&] {
        const int player = menu_player >= 0 ? menu_player : match.person[0] ? 0 : 1;
        game.change_players(player);
      };
    }
    if (game.instant_replay) {
      model.instant_replay = [&] { game.instant_replay(); };
    }
    if (game.quit_match) model.quit_match = [&] { game.quit_match(); };
    Profiler profiler;
    bool profiler_overlay = o.profile_overlay;
    if (use_menu) menu.set_profiler_overlay(profiler_overlay);
    model.overlay = profiler_overlay;
    model.toggle_overlay = [&] {
      profiler_overlay = !profiler_overlay;
      model.overlay = profiler_overlay;
      if (use_menu) menu.set_profiler_overlay(profiler_overlay);
    };
    auto next_performance_status = std::chrono::steady_clock::now();
    // Auto's resolution follows the graphics card: when frames were missed
    // while it was behind (1 retrace in 20 of a 10 s span of play, or 1 in 50
    // in two spans in a row), one step lower (not below 2x; with
    // supersampling, 2 x 2x), kept for the next starts (auto_resolution_limit).
    // VS4E_LOG_GPU_LOAD=1 logs each 10 s (and measures without a window too).
    const bool log_gpu_load = std::getenv("VS4E_LOG_GPU_LOAD") != nullptr;
    video::Renderer::GpuLoad load_from;
    double load_seconds = 0;
    int load_over = 0;  // spans in a row with frames missed
    u64 load_retraces_from = 0;  // the retrace count at the span's start
    const auto load_start = std::chrono::steady_clock::now();
    auto load_last = load_start;
    // Even frame pacing: the retraces that say when to show each frame, and
    // when the last one was shown (steady clock, ns).
    hw::ViDevice* const vi = machine.hardware().device<hw::ViDevice>();
    u64 shown_ns = 0;
    if (game.test_menu) {
      model.test_menu = [&save, &o, &user_dir, &game, argv] {
        save();
        restart(o, user_dir, argv[0], game.test_menu(), machine.frame_offset() + machine.gpu().frames());
      };
    }
    bool menu_was_open = false;
    // After the menu closes, the game gets no controls until they are all
    // released: the press that closed it (Enter, A, a click) is not for it.
    bool release_guard = false, menu_open_at_poll = false;
    for (;;) {
      if (g_reboot_requested) {
        save();
        std::lock_guard lock(g_reboot_mutex);
        restart(o, user_dir, argv[0], next_boot(*g_pending_reboot), machine.frame_offset() + machine.gpu().frames());
      }
      if (use_menu) {
        for (const std::string& notice : os::take_player_notices()) menu.notify(notice, NoticeKind::Problem);
        // Once the game has started (about 10 s: its device checks).
        if (settings.first_run_hint && machine.gpu().frames() >= 600 && !menu.is_open()) {
          settings.first_run_hint = applied.first_run_hint = false;
          menu.notify(first_run_hint(use_input ? &host_input : nullptr, settings.free_play));
        }
        // The settings are saved when the menu closes, whatever closed it
        // (Esc, the Guide button, or its Resume button).
        if (menu_was_open && !menu.is_open()) save();
        menu_was_open = menu.is_open();
      }
      os::g_main_activity.set("handling the window's events");
      SDL_Event e;
      while (SDL_PollEvent(&e)) {
        switch (e.type) {
          case SDL_EVENT_QUIT: quit("window closed"); break;
          case SDL_EVENT_WINDOW_RESIZED:
            // Remember the window's size (not the fullscreen or maximised one).
            if (window && !(SDL_GetWindowFlags(window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED))) {
              const float units = window_units(window);
              settings.window_width = applied.window_width = static_cast<int>(std::lround(e.window.data1 / units));
              settings.window_height = applied.window_height = static_cast<int>(std::lround(e.window.data2 / units));
            }
            break;
          case SDL_EVENT_WINDOW_ENTER_FULLSCREEN: settings.fullscreen = applied.fullscreen = true; break;
          case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
            settings.fullscreen = applied.fullscreen = false;
            apply_refresh_rate();  // (leaving the full screen mode set the desktop's back)
            break;
          case SDL_EVENT_KEY_DOWN:
            if (e.key.repeat) break;
            if (e.key.key == SDLK_F12) shot_requested = true;
            if (e.key.key == SDLK_F8) mark();
            if (e.key.key == SDLK_F11 || (e.key.key == SDLK_RETURN && (e.key.mod & SDL_KMOD_ALT))) {
              settings.fullscreen = !settings.fullscreen;
              continue;  // not for the game (Enter is its start button)
            }
            break;
          case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            if (e.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_STICK && !(use_input && host_input.capturing())) mark();
            break;
          default: break;
        }
        // Choosing an input for a control in the menu takes the next one.
        if (use_input && host_input.capturing() && host_input.capture_event(e)) continue;
        // Save states: the question at start, Y while paused.
        if (states && (resume_prompt || quit_prompt || (pause_pressed && !menu.is_open()))) {
          const bool key = e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat;
          const bool button = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
          const bool yes = (key && e.key.key == SDLK_Y) || (button && e.gbutton.button == SDL_GAMEPAD_BUTTON_NORTH);
          if (resume_prompt && (key || button)) {
            resume_prompt = false;
            menu.set_prompt("", "");
            if (yes) save_states::request_load();
            else save_states::remove();  // no: the state goes (no question at the next start)
            continue;
          }
          if (quit_prompt && (key || button)) {
            quit_prompt = false;
            menu.set_prompt("", "");
            if (yes) quit("quit after saving the state");
            else pause_pressed = false;  // back to the game
            continue;
          }
          if (yes && !save_states::busy()) {
            save_states::request_save(true);
            continue;
          }
        }
        if (use_menu && menu.handle_event(e)) continue;
        if (use_input) host_input.handle_event(e);
      }
      // Pausing: with the pause control, while the menu is open, or while the
      // window is in the background (as the player chose). Only when playing
      // solo: once the game has linked to another cabinet, the others need it
      // to keep running.
      const bool linked = machine.network().linked();
      if (game.match_options) {
        match = game.match_options(machine.base());
        model.match = match.in_match;
        model.can_change_players = match.change_players && static_cast<bool>(game.change_players);
        model.change_wished = match.change_wished;
        model.can_replay = match.instant_replay && static_cast<bool>(game.instant_replay);
        if (game.screenshot_asked && game.screenshot_asked()) shot_requested = true;
        // While the instant replay has the controls: what they do, in a bar
        // along the foot (a gamepad's names when one is connected).
        if (match.replaying != replay_hints) {
          replay_hints = match.replaying;
          int pads = 0;
          SDL_free(SDL_GetGamepads(&pads));
          if (!replay_hints) menu.set_hint_bar({});
          else if (pads > 0)
            menu.set_hint_bar({{"RT", "2x speed"}, {"LT", "Rewind"}, {"Right stick", "Turn / zoom"}, {"A", "Pause / play"},
                               {"LB / RB", "Frame back / on"}, {"X", "Camera"}, {"Y", "Screenshot"}, {"D-pad down", "Save video"}, {"Start / Back", "Back to the match"}});
          else
            menu.set_hint_bar({{"Lever right", "2x speed"}, {"Lever left", "Rewind"}, {"Short pass", "Pause / play"},
                               {"Switch / Dash", "Frame back / on"}, {"Long pass", "Camera"}, {"Keeper out / F12", "Screenshot"}, {"Cursor down", "Save video"}, {"Start / pause key", "Back to the match"}});
        }
      }
      if (!menu.is_open()) {
        match_menu = false;
        menu_player = -1;
      }
      if (use_input && host_input.take_pause_press() && !menu.is_open()) {
        // A game with a match's options: in a match the pause control opens
        // the menu (in the instant replay: back to the match); elsewhere it
        // pauses, as in any game.
        if (game.match_options && use_menu && match.replaying) game.instant_replay();
        else if (game.match_options && use_menu && match.in_match && !pause_pressed) {
          menu.set_open(true);
          match_menu = true;
        } else if (linked) menu.notify("A linked game can't pause");
        else pause_pressed = !pause_pressed;
      }
      if (linked) pause_pressed = false;
      model.linked = linked;
      model.link = machine.network().link_status();
      model.restart_needed = settings.cabinet != start_settings.cabinet || settings.lan != start_settings.lan;
      const SDL_WindowFlags window_flags = window ? SDL_GetWindowFlags(window) : 0;
      const bool background = window && ((window_flags & SDL_WINDOW_MINIMIZED) || !(window_flags & SDL_WINDOW_INPUT_FOCUS));
      g_window_in_front.store(!background, std::memory_order_relaxed);
      // Saving runs the game to the top of its next frame, which pauses it again.
      const bool saving = save_states::saving();
      if (preview_wanted && save_states::held()) save_states::request_preview();
      preview_wanted = false;
      const bool previewing = save_states::previewing();
      const bool paused = !linked && ((pause_pressed && !saving) || resume_prompt || quit_prompt ||
                                      (menu.is_open() && (settings.pause_in_menu || match_menu)) ||
                                      (background && settings.pause_in_background));
      // A game with save states pauses as a hold (save_states::request_hold:
      // at its frame's top, two frames after a state it can go back to, for
      // a preview of a setting); the game pauses itself there.
      if (save_states::hold_failed()) hold_fallback = true;
      if (!paused) {
        hold_fallback = false;
        save_states::release_hold();
      }
      bool pause_machine = paused && !previewing;
      if (pause_machine && game.save_states && use_menu && !hold_fallback && !machine.hardware().paused_by_player()) {
        save_states::request_hold();
        pause_machine = false;
      }
      if (pause_machine != machine.hardware().paused_by_player()) machine.hardware().set_paused(pause_machine);
      // The sound stays paused while a save runs the game a frame on.
      const bool sound_paused = paused || (pause_pressed && saving) || previewing;
      if (g_audio_out && sound_paused != audio_paused) g_audio_out->set_paused(sound_paused);
      audio_paused = sound_paused;
      menu.set_paused(sound_paused);
      if (states) {
        std::string message;
        const save_states::Event event = save_states::take_event(&message);
        if (event == save_states::Event::saved) {
          menu.notify("State saved");
          if (pause_pressed && !menu.is_open()) {
            quit_prompt = true;
            menu.set_prompt("Quit the game?", "Y / Triangle: yes        any other button: no");
          }
        } else if (event == save_states::Event::loaded) menu.notify("State resumed");
        else if (event != save_states::Event::none) menu.notify(message, NoticeKind::Problem);
      }
      if (use_input) {
        // While the menu is open the game gets nothing (the menu has the keys).
        if (menu_open_at_poll && !menu.is_open()) release_guard = true;
        menu_open_at_poll = menu.is_open();
        triforce::Controls controls = host_input.poll();
        if (release_guard) {
          const bool held = controls.test || controls.service || controls.coin || controls.start || controls.item ||
                            controls.cancel || controls.gas > 0.0625f || controls.brake > 0.0625f;
          if (held) controls = triforce::Controls{};
          else release_guard = false;
        }
        if (game.adjust_controls) game.adjust_controls(controls);
        // In a match, a person's Start opens the menu (the game's sides, after
        // adjust_controls); the game gets it no more then.
        // (Player 1's Start is the cabinet's general one, controls.start.)
        for (int i = 0; i < 2; ++i) {
          const bool held = controls.players[i].start || (i == 0 && controls.start);
          const bool press = held && !start_held[i];
          start_held[i] = held;
          if (!use_menu || !match.in_match || match.replaying || !match.person[i]) continue;
          if (press && !menu.is_open()) {
            menu.set_open(true);
            match_menu = true;
            menu_player = i;
          }
          controls.players[i].start = false;
          if (i == 0) controls.start = false;
        }
        machine.set_controls(menu.is_open() ? triforce::Controls{} : controls);
        // A paused game's wheel forces stop too.
        host_input.set_outputs(paused ? triforce::Outputs{} : machine.outputs());
        const u32 actions = host_input.take_profiler_actions();
        if (!menu.is_open() && (actions & input::HostInput::kProfilerOverlay)) model.toggle_overlay();
      }
      apply_settings();
      match_display();
      if (game.quit_wanted && game.quit_wanted(machine.base())) quit("quit from the game's menu");
      // A linked game that loses its link (another cabinet stopped) stops
      // with a link error until the cabinet is restarted, as an attendant
      // would: VS4 v.2006 Enhanced restarts it.
      if (const auto now = std::chrono::steady_clock::now(); linked && game.link_error && now >= next_link_check) {
        next_link_check = now + std::chrono::milliseconds(500);
        if (!game.link_error(machine.base())) {
          link_lost.reset();
        } else if (!link_lost) {
          link_lost = now;
          menu.notify("The link to the other cabinets was lost: restarting", NoticeKind::Problem);
          std::fprintf(stderr, "[vs4e] the link to the other cabinets was lost: restarting\n");
        } else if (now - *link_lost >= std::chrono::seconds(4)) {
          save();
          os::Reboot fresh;
          fresh.restart = false;
          restart(o, user_dir, argv[0], fresh, machine.frame_offset() + machine.gpu().frames());
        }
      }
      if (window) {
        const bool hide = settings.fullscreen && !menu.is_open();
        if (hide != cursor_hidden) {
          if (hide) SDL_HideCursor();
          else SDL_ShowCursor();
          cursor_hidden = hide;
        }
      }

      const auto wait_start = std::chrono::steady_clock::now();
      os::g_main_activity.set("waiting for the game's next frame");
      auto frame = queue.pop(8);
      g_wait_ns.fetch_add(elapsed_ns(wait_start));
      if (!frame) {
        // The game has shown nothing new for a while (paused, loading, or
        // stuck): keep the menu alive.
        const auto redraw_after = std::chrono::milliseconds(paused ? 16 : 100);
        if (use_menu && menu.visible() && std::chrono::steady_clock::now() - last_present > redraw_after) {
          menu.update(model);
          renderer.redraw();
          last_present = std::chrono::steady_clock::now();
        }
        continue;
      }
      // Frames count from power-on, across the game's reboots.
      const u64 number = o.frame_offset + frame->number;
      const bool shoot = frame->xfb && (shot_requested || o.screenshots.count(number) ||
                                        (o.screenshot_every && number % o.screenshot_every == 0));
      if (use_menu && frame->xfb) {
        const u32 scale = renderer.scale();
        model.video_info = std::string(renderer.driver()) + ", " + std::to_string(frame->efb_width * scale) + "x" +
                           std::to_string(gx::kEfbHeight * scale) + " (" + std::to_string(scale) + "x)";
        menu.update(model);
      }
      video::Image shot;
      video::EfbDump efb_dump;
      const bool dump_efb = frame->xfb && o.efb_dumps.count(number);
      // With even frame pacing a frame is shown at the game's first retrace
      // after it was finished, as the display would show its XFB, instead of
      // as soon as it is drawn: the game's frames take more or less time, but
      // its retraces are evenly spaced, and a display with a variable refresh
      // rate (FreeSync, G-Sync) shows each frame as it comes. A frame whose
      // retrace has gone by (it is late) is shown at once.
      const bool even_pacing = settings.even_pacing == Pacing::On ||
                               (settings.even_pacing == Pacing::Auto && g_refresh.load(std::memory_order_relaxed) == kRefreshVariable);
      const bool paced = even_pacing && window && frame->xfb && vi;
      const auto render_start = std::chrono::steady_clock::now();
      os::g_main_activity.set("drawing a frame");
      renderer.render(*frame, shoot ? &shot : nullptr, !paced, dump_efb ? &efb_dump : nullptr);
      const u64 render_ns = elapsed_ns(render_start);
      g_render_ns.fetch_add(render_ns);
      // The replays' videos.
      if (game.replay_shown) {
        const int shown = settings.replay_videos && !replay_video_failed ? game.replay_shown() : 0;
        if (shown && !replay_recorder.recording()) {
          std::error_code ec;
          fs::create_directories(video_dir, ec);
          std::string error;
          if (replay_recorder.start(os::utf8(video_dir / ".replay.mp4"), kVideoWidth, kVideoHeight, kVideoFps, &error)) {
            renderer.set_video_capture(kVideoWidth, kVideoHeight);
            g_replay_recorder.store(&replay_recorder, std::memory_order_release);
            replay_first_frame = ~u64{0};
            replay_keep = o.keep_replay_videos;
            replay_kind = shown;
            auto_saved_until = {};  // a new replay's plate replaces the last one's "saved"
          } else {
            std::fprintf(stderr, "[video] no replay video: %s\n", error.c_str());
            replay_video_failed = true;  // not again this time
            if (use_menu) menu.notify("No replay videos: " + error, NoticeKind::Problem);
          }
        }
        if (replay_recorder.recording()) {
          replay_pictures(false);
          if (game.replay_save_asked() && !replay_keep) {
            replay_keep = true;
            std::fprintf(stderr, "[video] the replay's video will be kept\n");
            // An automatic replay says so in its plate (below).
            if (use_menu && replay_kind != 1) menu.notify("This replay will be saved as a video");
          }
          if (!shown) end_replay_video();
        } else if (game.replay_save_asked) {
          game.replay_save_asked();  // a press with no video: nothing
        }
      }
      video::Recorder::Result video_result;
      while (replay_recorder.take_result(&video_result)) {
        if (!video_result.kept.empty()) {
          std::fprintf(stderr, "[video] saved %s\n", video_result.kept.c_str());
          const std::string file = os::utf8(os::utf8_path(video_result.kept).filename());
          // An automatic replay's: in its plate a moment longer, not in a
          // notice at the side (the instant replay's are as before).
          if (use_menu && file.starts_with("replay_")) {
            auto_saved_text = "Video saved: videos\\" + file;
            auto_saved_until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
          } else if (use_menu) {
            menu.notify("Video saved: videos\\" + file);
          }
        } else {
          std::fprintf(stderr, "[video] %s\n", video_result.error.c_str());
          if (use_menu) menu.notify("The video could not be saved: " + video_result.error, NoticeKind::Problem);
        }
      }
      // In an automatic replay (a goal's, a chance's, the highlights): the
      // save key in a small plate at the bottom left, then for a moment that its
      // video was saved. The instant replay has its own bar (replay_hints).
      if (use_menu) {
        const auto now = std::chrono::steady_clock::now();
        const bool saved = auto_saved_until != std::chrono::steady_clock::time_point{} && now < auto_saved_until;
        int hint = 0;
        if (replay_hints) hint = 0;
        else if (replay_recorder.recording() && replay_kind == 1) hint = replay_keep ? 2 : 1;
        else if (saved) hint = 3;
        if (hint != auto_replay_hint) {
          const bool was = auto_replay_hint != 0;
          auto_replay_hint = hint;
          int pads = 0;
          SDL_free(SDL_GetGamepads(&pads));
          const char* key = pads > 0 ? "D-pad down" : "Cursor down";
          if (hint == 3) menu.set_hint_bar({{"", auto_saved_text}}, true);
          else if (hint) menu.set_hint_bar({{key, hint == 2 ? "Video saved after the replay" : "Save video"}}, true);
          else if (was && !replay_hints) menu.set_hint_bar({});
        }
      }
      if (paced) {
        // After the last frame's retrace too: one frame a retrace.
        const u64 due = vi->next_retrace_ns(std::max(frame->finished_ns, shown_ns));
        g_wait_ns.fetch_add(renderer.redraw(due));
        if (due) shown_ns = due;
      }
      if (frame->xfb) {
        g_rendered.fetch_add(1);
        last_present = std::chrono::steady_clock::now();
        if (window && !first_shown) {
          first_shown = last_present;
          next_refresh_measure = last_present + std::chrono::seconds(3);
        }
        const int refresh = g_refresh.load();
        if (first_shown && refresh != kRefreshUnknown && !g_refresh_measuring.load() &&
            g_window_in_front.load(std::memory_order_relaxed) && last_present >= next_refresh_measure &&
            refresh_rechecks < kRefreshRechecks) {
          next_refresh_measure = last_present + std::chrono::seconds(refresh == kRefreshPending ? 5 : 10);
          if (refresh != kRefreshPending) ++refresh_rechecks;
          measure_refresh(native_window, &g_rendered);
        }
        if (refresh != refresh_logged && refresh != kRefreshPending) {
          const MeasuredRefresh measured = refresh == kRefreshVariable ? MeasuredRefresh::Variable
                                           : refresh == kRefreshFixed  ? MeasuredRefresh::Fixed
                                                                       : MeasuredRefresh::Unknown;
          if (!refresh_facts_seen) {  // the decision
            refresh_facts_seen = refresh_facts(window, native_window, measured, g_refresh_interval_ms.load(), exclusive_full_screen());
            const RefreshChoice choice = choose_refresh(*refresh_facts_seen, settings.even_pacing, settings.match_refresh_rate);
            std::fprintf(stderr, "[video] %s\n", choice.log.c_str());
            // Advice, not a problem: shown as information.
            if (!choice.hint.empty()) {
              std::fprintf(stderr, "[vs4e] %s\n", choice.hint.c_str());
              if (use_menu) menu.notify(choice.hint, NoticeKind::Info);
            }
            apply_refresh_rate();
          } else if (settings.even_pacing == Pacing::Auto) {  // measured otherwise since
            std::fprintf(stderr, "[video] refresh: measured %s (%.2f ms) now; even pacing %s\n",
                         refresh == kRefreshVariable ? "a variable refresh rate" : "a fixed rate",
                         g_refresh_interval_ms.load(), refresh == kRefreshVariable ? "on" : "off");
          }
          refresh_logged = refresh;
        }
        if (last_present >= next_performance_status) {
          next_performance_status = last_present + std::chrono::seconds(1);
          profiler.sample_system_cpu();
        }
        Profiler::FrameInfo info;
        info.finished_ns = frame->finished_ns;
        info.present_ns = static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            last_present.time_since_epoch()).count());
        info.retrace = vi ? vi->retrace_count() : 0;
        info.idle_ns = machine.threads().idle_ns();
        const auto& counters = machine.gpu().frontend().stats();
        info.wait_ns = counters.wait_ns.load(std::memory_order_relaxed) +
                       counters.readback_ns.load(std::memory_order_relaxed);
        info.render_ns = render_ns;
        info.active = !paused && !menu.is_open();
        if (info.active && (log_gpu_load || (settings.internal_resolution == 0 && window))) {
          const auto now = std::chrono::steady_clock::now();
          load_seconds += std::min(std::chrono::duration<double>(now - load_last).count(), 0.1);
          load_last = now;
          if (load_seconds >= 10) {
            const video::Renderer::GpuLoad load = renderer.gpu_load();
            const u64 frames = load.frames - load_from.frames, behind = load.behind - load_from.behind;
            const u64 retraces = load_retraces_from && info.retrace > load_retraces_from ? info.retrace - load_retraces_from : 0;
            const u64 missed = retraces > frames ? retraces - frames : 0;
            const u32 scale = renderer.scale();
            if (log_gpu_load)
              std::fprintf(stderr, "[video] gpu load at %ux: behind in %llu of %llu frames, %llu of %llu retraces missed\n",
                           scale, static_cast<unsigned long long>(behind), static_cast<unsigned long long>(frames),
                           static_cast<unsigned long long>(missed), static_cast<unsigned long long>(retraces));
            // Frames missed (the game plays in slow motion: it waits for the
            // graphics card rather than drop frames) while the card was behind:
            // 1 in 20 of a span's retraces, or 1 in 50 in two spans in a row.
            // Behind alone says only that it was still drawing the frame
            // before (at 4x a fast card is so in a third of the frames, at
            // full speed): it held the game up when frames were missed too.
            const bool gpu_bound = frames && behind * 3 > frames;
            load_over = gpu_bound && missed * 50 > retraces ? load_over + 1 : 0;
            const bool overloaded = gpu_bound && (missed * 20 > retraces || load_over >= 2);
            // With supersampling the scale is twice the one chosen: one step
            // of that lower (2 x 2x at the least).
            const u32 chosen = settings.supersampling ? scale / 2 : scale;
            if (settings.internal_resolution == 0 && now - load_start > std::chrono::seconds(20) && overloaded &&
                chosen > 1u) {
              load_over = 0;
              settings.auto_resolution_limit = chosen - 1;
              const u32 lowered = settings.supersampling ? 2 * (chosen - 1) : chosen - 1;
              std::fprintf(stderr, "[video] the graphics card was behind in %llu of %llu frames at %ux: Auto now goes up to %ux%s\n",
                           static_cast<unsigned long long>(behind), static_cast<unsigned long long>(frames), scale,
                           chosen - 1, settings.supersampling ? " (supersampled)" : "");
              if (use_menu)
                menu.notify("Resolution lowered to " + std::to_string(lowered) +
                                "x: the graphics card did not keep up (Video page, Resolution).",
                            NoticeKind::Info);
              apply_settings();
            }
            load_from = renderer.gpu_load();
            load_retraces_from = info.retrace;
            load_seconds = 0;
          }
        } else {
          load_last = std::chrono::steady_clock::now();
        }
        if (g_audio_out) {
          info.audio_ms = g_audio_out->queue_ms();
          info.audio_underruns = g_audio_out->underruns();
        }
        info.textures = renderer.live_textures();
        info.pipelines = renderer.live_pipelines();
        info.texture_bytes = renderer.live_texture_bytes();
        profiler.on_frame(info);
        model.profile = profiler.live();
        if (o.save_state_at && number == *o.save_state_at) save_states::request_save();
        {
          // Seconds of play with clearly fewer frames than retraces, in the log.
          static PlayLog play_log;
          Benchmark::Frame pf;
          pf.present_ns = info.present_ns;
          pf.finished_ns = info.finished_ns;
          pf.idle_ns = info.idle_ns;
          pf.wait_ns = info.wait_ns;
          pf.render_ns = render_ns;
          PlayLog::Sample ps;
          ps.retraces = info.retrace;
          ps.gpu_behind = renderer.gpu_load().behind;
          ps.pipelines = info.pipelines;
          ps.audio_underruns = info.audio_underruns;
          ps.active = info.active;
          ps.scene = game.scene ? game.scene(machine.base()) : nullptr;
          if (const std::string line = play_log.on_frame(pf, ps); !line.empty()) std::fprintf(stderr, "%s\n", line.c_str());
        }
        if (bench) {
          if (!bench->begun()) {
            if (o.load_state.empty() || save_states::loads() > 0) {
              bench->begin(info.present_ns);
              if (o.profile) {
                // From the measuring's start (after the warm-up) to its end.
                std::thread([warmup = o.warmup_s, seconds = o.benchmark_s, raw = os::utf8(user_dir / "profile_raw.txt")] {
                  std::this_thread::sleep_for(std::chrono::duration<double>(warmup));
                  os::start_profiler(seconds, raw);
                }).detach();
              }
              std::fprintf(stderr, "[bench] warm-up %.0f s, then measuring %.0f s\n", o.warmup_s, o.benchmark_s);
            } else if (!save_states::busy()) {
              std::fprintf(stderr, "[bench] the save state %s was not loaded: no benchmark\n", o.load_state.c_str());
              stop_outputs();
              os::end_process(1);
            }
          }
          Benchmark::Counters c;
          c.retraces = info.retrace;
          c.draws = machine.gpu().draws();
          c.vertices = counters.vertices.load(std::memory_order_relaxed);
          c.draw_ns = counters.draw_ns.load(std::memory_order_relaxed);
          c.state_ns = counters.state_ns.load(std::memory_order_relaxed);
          c.texture_ns = counters.texture_ns.load(std::memory_order_relaxed);
          c.transform_ns = counters.transform_ns.load(std::memory_order_relaxed);
          const video::Renderer::GpuLoad gpu = renderer.gpu_load();
          c.gpu_frames = gpu.frames;
          c.gpu_behind = gpu.behind;
          Benchmark::Frame bf;
          bf.present_ns = info.present_ns;
          bf.finished_ns = info.finished_ns;
          bf.idle_ns = info.idle_ns;
          bf.wait_ns = info.wait_ns;
          bf.render_ns = render_ns;
          bf.number = number;
          bf.pipelines = info.pipelines;
          bf.textures = info.textures;
          if (bench->on_frame(bf, c)) {
            const video::Renderer::SpecStats spec = renderer.spec_stats();
            std::fprintf(stderr, "[video] specialised TEV shaders: %.1f%% of %llu draws, %u pipelines\n",
                         spec.draws ? 100.0 * static_cast<double>(spec.specialised) / static_cast<double>(spec.draws) : 0.0,
                         static_cast<unsigned long long>(spec.draws), spec.ready);
            Benchmark::Setup setup;
            setup.label = o.bench_label;
            setup.version = version_text();
            setup.processor = os::processor_name();
            setup.logical_processors = os::logical_processors();
            setup.graphics_card = os::graphics_card_name();
            setup.driver = renderer.driver();
            setup.scale = renderer.scale();
            setup.width = frame->efb_width * setup.scale;
            setup.height = gx::kEfbHeight * setup.scale;
            setup.speed = o.speed > 0 ? o.speed : 1.0;
            const std::string text = bench->report(setup);
            std::printf("%s", text.c_str());
            std::fflush(stdout);
            std::string why;
            if (!os::write_file_atomically(os::utf8(user_dir / "benchmark.txt"), text.data(), text.size(), &why))
              std::fprintf(stderr, "[bench] benchmark.txt not written: %s\n", why.c_str());
            const std::string frames = bench->frames_csv();
            if (!os::write_file_atomically(os::utf8(user_dir / "frames.csv"), frames.data(), frames.size(), &why))
              std::fprintf(stderr, "[bench] frames.csv not written: %s\n", why.c_str());
            if (!o.bench_csv.empty()) {
              std::error_code ec;
              const bool fresh = !fs::exists(os::utf8_path(o.bench_csv), ec);
              if (std::FILE* csv = os::fopen_utf8(o.bench_csv, "ab")) {
                if (fresh) std::fputs(Benchmark::csv_header().c_str(), csv);
                std::fputs(bench->csv_line(setup).c_str(), csv);
                std::fclose(csv);
              } else {
                std::fprintf(stderr, "[bench] %s not written\n", o.bench_csv.c_str());
              }
            }
            // The profile (--profile) is printed after its sampling ends.
            if (o.profile) {
              std::this_thread::sleep_for(std::chrono::milliseconds(500));
              while (os::profiler_running()) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            quit("benchmark done");
          }
        }
      }
      queue.give_back(std::move(frame));
      if (dump_efb) save_efb_dump(shot_dir, number, efb_dump);
      if (shoot && shot.width) {
        std::error_code ec;
        const fs::path path = !mark_shot.empty() ? mark_shot : shot_dir / ("frame_" + std::to_string(number) + ".png");
        mark_shot.clear();
        fs::create_directories(path.parent_path(), ec);
        if (video::write_png(os::utf8(path), shot)) {
          std::fprintf(stderr, "[vs4e] screenshot: %s\n", os::utf8(path).c_str());
          if (shot_requested && use_menu && path.filename() != "screen.png") menu.notify("Screenshot saved: " + os::utf8(path.filename()));
        } else if (shot_requested) {
          os::notify_player("The screenshot could not be saved to " + os::utf8(shot_dir));
        }
        shot_requested = false;
      }
    }
  }
#endif

  watch_for_hangs();
  machine.run();
  print_status("entry point returned");
  return 0;
}

}  // namespace app
