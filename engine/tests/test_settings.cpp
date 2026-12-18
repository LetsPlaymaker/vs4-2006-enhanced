// SPDX-License-Identifier: GPL-3.0-or-later
//
// Unit tests for the player's settings (runtime/app/settings.h), the save
// reboot files
// (runtime/os/reboot.h).
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <filesystem>
#include <fstream>

#include "app/settings.h"
#include "os/atomic_file.h"
#include "os/reboot.h"
#include "test_temp.h"

namespace fs = std::filesystem;

namespace {

// A fresh folder for a test's files.
fs::path temp_dir(const char* name) { return vs4e_test::temp_dir(name); }

void write(const fs::path& path, const std::string& text) { std::ofstream(path, std::ios::binary) << text; }

}  // namespace

TEST_CASE("settings: a missing file keeps the defaults") {
  app::Settings s;
  std::string error;
  CHECK(app::load_settings((temp_dir("missing") / "settings.toml").string(), &s, &error));
  CHECK(s == app::Settings{});
}

TEST_CASE("settings: save and load round trip") {
  const fs::path path = temp_dir("round_trip") / "settings.toml";
  app::Settings s;
  s.fullscreen = true;
  s.window_mode = app::WindowMode::Fullscreen;
  s.window_width = 1600;
  s.window_height = 900;
  s.aspect = app::AspectRatio::Wide21x9;
  s.internal_resolution = 3;
  s.vsync = false;
  s.even_pacing = app::Pacing::On;
  s.match_refresh_rate = false;
  s.supersampling = true;
  s.anisotropy = 8;
  s.volume = 42;
  s.free_play = true;
  s.edited_data = true;
  s.camera_distance = 105;
  s.ball = 6;
  s.time_limits = false;
  s.match_length = 150;
  s.time_of_day = 2;
  s.marker_size = 25;
  s.best_replays = true;
  s.ball_trail = false;
  s.hud_names = false;
  s.hud_scoreboard = false;
  s.hud_gauge = false;
  s.replay_videos = false;
  s.button_hints = false;
  s.shirt_names = true;
  s.music = 2;
  s.half_time_music = 1;
  s.ad_boards = 4;
  s.com_keeper = 3;
  s.match_clock = 1;
  s.substitutions = 1;
  s.line_up = 1;
  s.squads = 1;
  s.offside = false;
  s.extra_buttons = false;
  s.draws = 1;
  s.stadium = 17;
  s.auto_resolution_limit = 2;
  s.cabinet = 3;
  s.lan = true;
  s.link_port = 30000;
  std::string error;
  REQUIRE_MESSAGE(app::save_settings(path.string(), s, &error), error);
  app::Settings loaded;
  REQUIRE_MESSAGE(app::load_settings(path.string(), &loaded, &error), error);
  CHECK(loaded == s);
}

TEST_CASE("settings: a game's file has its own parts only") {
  app::Settings s;
  const std::string all = app::settings_text(s);
  CHECK(all.find("camera_distance") != std::string::npos);
  CHECK(all.find("[link]") != std::string::npos);

  app::SettingsParts striker;
  striker.link = false;
  const std::string vs4 = app::settings_text(s, striker);
  for (const char* other : {"[camera]", "[link]"})
    CHECK_MESSAGE(vs4.find(other) == std::string::npos, other);
  CHECK(vs4.find("camera_distance") != std::string::npos);
  CHECK(vs4.find("first_run_hint") != std::string::npos);

  app::SettingsParts other;
  other.virtua_striker = false;
  CHECK(app::settings_text(s, other).find("Virtua Striker") == std::string::npos);

  // What a file leaves out keeps its value when read back.
  app::Settings changed = s;
  changed.marker_size = 25;
  changed.lan = true;
  app::Settings back;
  back.lan = true;
  std::string error;
  REQUIRE(app::read_settings(app::settings_text(changed, striker), "vs4", &back, &error));
  CHECK(back == changed);
}

TEST_CASE("settings: partial files, clamping and errors") {
  const fs::path path = temp_dir("partial") / "settings.toml";
  write(path, "[video]\naspect_ratio = \"16:9\"\ninternal_resolution = 99\n[audio]\nvolume = 300\n");
  app::Settings s;
  std::string error;
  REQUIRE_MESSAGE(app::load_settings(path.string(), &s, &error), error);
  CHECK(s.aspect == app::AspectRatio::Wide16x9);
  CHECK(s.internal_resolution == 8);
  CHECK(s.volume == 100);
  CHECK(s.window_width == app::Settings{}.window_width);  // not in the file

  // Even pacing: true, false or "auto" (the default).
  CHECK(app::Settings{}.even_pacing == app::Pacing::Auto);
  write(path, "[video]\neven_pacing = true\n");
  REQUIRE_MESSAGE(app::load_settings(path.string(), &s, &error), error);
  CHECK(s.even_pacing == app::Pacing::On);
  write(path, "[video]\neven_pacing = \"auto\"\nmatch_refresh_rate = false\n");
  REQUIRE_MESSAGE(app::load_settings(path.string(), &s, &error), error);
  CHECK(s.even_pacing == app::Pacing::Auto);
  CHECK(!s.match_refresh_rate);

  // Time limits: "original" (the default) or "off".
  CHECK(app::Settings{}.time_limits);
  write(path, "[game]\ntime_limits = \"off\"\n");
  REQUIRE_MESSAGE(app::load_settings(path.string(), &s, &error), error);
  CHECK(!s.time_limits);

  // Window mode: "borderless" (the default) or "fullscreen".
  CHECK(app::Settings{}.window_mode == app::WindowMode::Borderless);
  write(path, "[video]\nwindow_mode = \"fullscreen\"\n");
  REQUIRE_MESSAGE(app::load_settings(path.string(), &s, &error), error);
  CHECK(s.window_mode == app::WindowMode::Fullscreen);

  // Anisotropic filtering: a power of two from 1 to 16; antialiasing by name.
  write(path, "[video]\nanisotropy = 5\nantialiasing = \"ssaa\"\n");
  REQUIRE_MESSAGE(app::load_settings(path.string(), &s, &error), error);
  CHECK(s.anisotropy == 4);
  CHECK(s.supersampling);
  write(path, "[video]\nanisotropy = 64\nantialiasing = \"msaa\"\n");
  CHECK(app::load_settings(path.string(), &s, &error));
  CHECK(s.anisotropy == 16);
  CHECK(s.supersampling);  // unknown: kept, with a warning
  CHECK(error.find("antialiasing") != std::string::npos);
  error.clear();

  // The camera's distance: to the nearest 0.05, from 1.00 to 2.00.
  write(path, "[game]\ncamera_distance = 1.33\n");
  REQUIRE_MESSAGE(app::load_settings(path.string(), &s, &error), error);
  CHECK(s.camera_distance == 135);
  write(path, "[game]\ncamera_distance = 3\n");
  REQUIRE_MESSAGE(app::load_settings(path.string(), &s, &error), error);
  CHECK(s.camera_distance == 200);
  write(path, "[game]\ncamera_distance = 0.5\n");
  REQUIRE_MESSAGE(app::load_settings(path.string(), &s, &error), error);
  CHECK(s.camera_distance == 100);
  // A file of an earlier test package, with its test keys: they are left out.
  write(path, "[game]\ncamera_distance_max = 2.0\ncamera_approach = \"widen\"\nfloodlight_beams = \"off\"\n"
              "camera_distance = 1.8\n");
  REQUIRE_MESSAGE(app::load_settings(path.string(), &s, &error), error);
  CHECK(error.empty());
  CHECK(s.camera_distance == 180);

  // The match length: the nearest of those offered.
  write(path, "[game]\nmatch_length = 2\n");
  REQUIRE_MESSAGE(app::load_settings(path.string(), &s, &error), error);
  CHECK(s.match_length == 200);
  write(path, "[game]\nmatch_length = 2.7\n");
  REQUIRE_MESSAGE(app::load_settings(path.string(), &s, &error), error);
  CHECK(s.match_length == 300);
  write(path, "[game]\nmatch_length = 5\n");
  REQUIRE_MESSAGE(app::load_settings(path.string(), &s, &error), error);
  CHECK(s.match_length == 400);
  write(path, "[game]\nmatch_length = 0.5\n");
  REQUIRE_MESSAGE(app::load_settings(path.string(), &s, &error), error);
  CHECK(s.match_length == 100);

  // The ball by name; an unknown one is kept, with a warning.
  write(path, "[game]\nball = \"telstar\"\n");
  REQUIRE_MESSAGE(app::load_settings(path.string(), &s, &error), error);
  CHECK(s.ball == 3);
  write(path, "[game]\nball = \"tango\"\n");
  CHECK(app::load_settings(path.string(), &s, &error));
  CHECK(s.ball == 3);
  CHECK(error.find("ball") != std::string::npos);
  error.clear();

  write(path, "[link]\ncabinet = 9\nport = 80\n");
  REQUIRE_MESSAGE(app::load_settings(path.string(), &s, &error), error);
  CHECK(s.cabinet == 4);
  CHECK(s.link_port == 1024);
  // What the file leaves out keeps the values the first file gave.
  CHECK(s.internal_resolution == 8);
  CHECK(s.aspect == app::AspectRatio::Wide16x9);
  CHECK(s.volume == 100);

  // A value it does not know: a warning, and the rest of the file counts.
  write(path, "[video]\naspect_ratio = \"5:4\"\nvsync = false\n");
  REQUIRE(app::load_settings(path.string(), &s, &error));
  CHECK(error.find("5:4") != std::string::npos);
  CHECK(s.aspect == app::AspectRatio::Wide16x9);
  CHECK_FALSE(s.vsync);
  // A file that cannot be parsed at all.
  write(path, "[video\n");
  CHECK_FALSE(app::load_settings(path.string(), &s, &error));
  CHECK_FALSE(error.empty());

  // The window size's limits.
  write(path, "[video]\nwindow_width = 10\nwindow_height = 99999\n");
  REQUIRE(app::load_settings(path.string(), &s, &error));
  CHECK(s.window_width == 320);
  CHECK(s.window_height == 16384);
}

TEST_CASE("settings: --set KEY=VALUE for one start") {
  app::Settings s;
  std::string error;
  // A key as in the file, its section found; words need no quotes.
  CHECK(app::set_setting("camera_distance=1.25", &s, &error));
  CHECK(s.camera_distance == 125);
  CHECK(app::set_setting("window_mode = fullscreen", &s, &error));
  CHECK(s.window_mode == app::WindowMode::Fullscreen);
  CHECK(app::set_setting("video.fullscreen=true", &s, &error));
  CHECK(s.fullscreen);
  CHECK(app::set_setting("ball=\"telstar\"", &s, &error));
  CHECK(s.ball == 3);
  CHECK(app::set_setting("ball=\"telstar_inv\"", &s, &error));
  CHECK(s.ball == 4);
  CHECK(app::set_setting("ball=\"roteiro\"", &s, &error));
  CHECK(s.ball == app::kBallCount - 1);
  CHECK(app::set_setting("time_of_day=night", &s, &error));
  CHECK(s.time_of_day == 3);
  CHECK(app::set_setting("button_hints=off", &s, &error));
  CHECK(!s.button_hints);
  CHECK(app::set_setting("button_hints=on", &s, &error));
  CHECK(s.button_hints);
  // The music by its year, a number or a word; before v1.3 a switch for 2005's.
  CHECK(app::set_setting("music=2002", &s, &error));
  CHECK(s.music == 2);
  CHECK(app::set_setting("music=\"2005\"", &s, &error));
  CHECK(s.music == 1);
  CHECK(app::set_setting("music=2006", &s, &error));
  CHECK(s.music == 0);
  CHECK(app::set_setting("half_time_music=2002", &s, &error));
  CHECK(s.half_time_music == 1);
  CHECK(app::set_setting("half_time_music=original", &s, &error));
  CHECK(s.half_time_music == 0);
  CHECK(app::set_setting("ad_boards=sega", &s, &error));
  CHECK(s.ad_boards == 3);
  CHECK(app::set_setting("ad_boards=2005", &s, &error));
  CHECK(s.ad_boards == 1);
  CHECK(app::set_setting("ad_boards=2006", &s, &error));
  CHECK(s.ad_boards == 0);
  CHECK(app::set_setting("com_keeper=superb", &s, &error));
  CHECK(s.com_keeper == 4);
  CHECK(app::set_setting("com_keeper=original", &s, &error));
  CHECK(s.com_keeper == 0);
  CHECK(app::set_setting("match_clock=football", &s, &error));
  CHECK(s.match_clock == 1);
  CHECK(app::set_setting("match_clock=original", &s, &error));
  CHECK(s.match_clock == 0);
  CHECK(app::set_setting("substitutions=five", &s, &error));
  CHECK(s.substitutions == 1);
  CHECK(app::set_setting("substitutions=original", &s, &error));
  CHECK(s.substitutions == 0);
  CHECK(app::set_setting("line_up=start", &s, &error));
  CHECK(s.line_up == 1);
  CHECK(app::set_setting("squads=complete", &s, &error));
  CHECK(s.squads == 1);
  CHECK(app::set_setting("squads=original", &s, &error));
  CHECK(s.squads == 0);
  CHECK(app::set_setting("offside=false", &s, &error));
  CHECK(!s.offside);
  CHECK(app::set_setting("offside=true", &s, &error));
  CHECK(s.offside);
  {
    app::Settings old;
    REQUIRE(app::read_settings("[game]\nmusic_2005 = true\n", "old", &old, &error));
    CHECK(old.music == 1);
  }
  // Wrong: no such key, no value, a value the file would not take, the wrong
  // section. The settings stay as they were.
  const app::Settings before = s;
  CHECK_FALSE(app::set_setting("no_such_setting=1", &s, &error));
  CHECK(error.find("no setting no_such_setting") != std::string::npos);
  CHECK_FALSE(app::set_setting("fullscreen", &s, &error));
  CHECK_FALSE(app::set_setting("time_of_day=noon", &s, &error));
  CHECK(error.find("time_of_day") != std::string::npos);
  CHECK_FALSE(app::set_setting("music=1999", &s, &error));
  CHECK(error.find("music") != std::string::npos);
  CHECK_FALSE(app::set_setting("audio.fullscreen=true", &s, &error));
  CHECK(s == before);
}

TEST_CASE("settings: widescreen sides") {
  using app::AspectRatio;
  CHECK(app::widescreen_side(AspectRatio::Original, 1920, 1080) == 0);
  CHECK(app::widescreen_side(AspectRatio::Wide16x9, 0, 0) == 107);    // 854 pixels wide
  CHECK(app::widescreen_side(AspectRatio::Wide16x10, 0, 0) == 64);    // 768
  CHECK(app::widescreen_side(AspectRatio::Wide21x9, 0, 0) == 249);    // 1138
  CHECK(app::widescreen_side(AspectRatio::Auto, 1920, 1080) == 107);  // the window's shape
  CHECK(app::widescreen_side(AspectRatio::Auto, 1024, 768) == 0);
  CHECK(app::widescreen_side(AspectRatio::Auto, 800, 800) == 0);      // narrower than 4:3: letterboxed
  CHECK(app::widescreen_side(AspectRatio::Auto, 0, 0) == 0);          // no window
  CHECK(app::widescreen_side(AspectRatio::Auto, 10000, 100) == 533);  // at most 32:9
}

TEST_CASE("settings: internal resolution") {
  CHECK(app::internal_scale(2, 2160) == 2);
  CHECK(app::internal_scale(0, 480) == 1);
  CHECK(app::internal_scale(0, 720) == 2);
  CHECK(app::internal_scale(0, 1080) == 3);
  CHECK(app::internal_scale(0, 2160) == 5);
  CHECK(app::internal_scale(0, 2160, false, 4) == 4);  // a game's cap on Auto
  CHECK(app::internal_scale(0, 1080, true, 4) == 6);   // supersampling doubles the capped scale
  CHECK(app::internal_scale(5, 2160, false, 4) == 5);  // a scale chosen by hand is not capped
  CHECK(app::internal_scale(0, 0) == 1);
  CHECK(app::internal_scale(0, 100000) == 8);
  // Supersampling: twice the automatic scale, up to 8; a fixed one stays.
  CHECK(app::internal_scale(0, 1440, true) == 6);
  CHECK(app::internal_scale(0, 2160, true) == 8);
  CHECK(app::internal_scale(3, 1440, true) == 3);
}

TEST_CASE("atomic file writes replace the file") {
  const fs::path path = temp_dir("atomic") / "sub" / "file.bin";
  REQUIRE(os::write_file_atomically(path.string(), "first", 5));
  REQUIRE(os::write_file_atomically(path.string(), "2nd", 3));
  std::ifstream f(path, std::ios::binary);
  const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  CHECK(text == "2nd");
  CHECK_FALSE(fs::exists(path.string() + ".tmp"));
}

TEST_CASE("reboot files") {
  const fs::path path = temp_dir("reboot") / "reboot.bin";
  os::Reboot r;
  r.restart = true;
  r.reset_code = 0x12345678;
  r.region_start = 0x811FFF00;
  r.region_end = 0x81200000;
  r.region.assign(0x100, 0);
  r.region[3] = 1;
  REQUIRE(os::save_reboot(path.string(), r));
  os::Reboot loaded;
  REQUIRE(os::load_reboot(path.string(), &loaded));
  CHECK(loaded.restart);
  CHECK(loaded.reset_code == r.reset_code);
  CHECK(loaded.region_start == r.region_start);
  CHECK(loaded.region_end == r.region_end);
  CHECK(loaded.region == r.region);

  write(path, "not a reboot");
  CHECK_FALSE(os::load_reboot(path.string(), &loaded));
  CHECK_FALSE(os::load_reboot((temp_dir("reboot") / "missing.bin").string(), &loaded));
}
