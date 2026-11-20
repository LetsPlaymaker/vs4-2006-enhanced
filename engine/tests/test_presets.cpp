// SPDX-License-Identifier: GPL-3.0-or-later
//
// Presets (app/presets.h): one choice sets the settings, and changing one of
// them makes it Custom.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "app/presets.h"

using app::Preset;

TEST_CASE("presets: set, recognised, and Custom after a change") {
  app::Settings s;
  app::apply_preset(Preset::Original, &s);
  CHECK(app::preset_of(s) == Preset::Original);
  CHECK(s.aspect == app::AspectRatio::Original);
  CHECK(s.internal_resolution == 1);
  CHECK(!s.free_play);
  CHECK(s.time_limits);
  CHECK(!s.edited_data);
  CHECK(s.match_length == 100);
  CHECK(s.time_of_day == 0);  // the clock, in both
  CHECK(s.ball_trail);        // as the game draws it, in both
  CHECK(s.button_hints);
  CHECK(!s.shirt_names);
  CHECK(!s.fullscreen);  // a window

  app::apply_preset(Preset::Recommended, &s);
  CHECK(app::preset_of(s) == Preset::Recommended);
  CHECK(s.fullscreen);
  CHECK(s.window_mode == app::WindowMode::Fullscreen);
  s.fullscreen = false;  // the window changes; the preset stays
  CHECK(app::preset_of(s) == Preset::Recommended);
  s.fullscreen = true;
  CHECK(s.aspect == app::AspectRatio::Auto);
  CHECK(s.internal_resolution == 0);
  CHECK(s.anisotropy == 16);
  CHECK(s.free_play);
  CHECK(!s.time_limits);
  CHECK(s.edited_data);
  CHECK(s.match_length == 200);
  CHECK(s.camera_distance == 175);
  CHECK(s.marker_size == 50);
  CHECK(s.best_replays);
  CHECK(s.time_of_day == 0);
  CHECK(s.ball_trail);
  CHECK(!s.button_hints);
  CHECK(s.shirt_names);

  s.ball_trail = false;
  CHECK(app::preset_of(s) == Preset::Custom);
  s.ball_trail = true;

  s.time_of_day = 3;
  CHECK(app::preset_of(s) == Preset::Custom);
  s.time_of_day = 0;
  s.match_length = 300;
  CHECK(app::preset_of(s) == Preset::Custom);
  s.match_length = 200;
  s.ball = 3;
  CHECK(app::preset_of(s) == Preset::Custom);
  app::apply_preset(Preset::Custom, &s);  // changes nothing
  CHECK(s.ball == 3);
}

TEST_CASE("presets: the automatic video settings are no preset's") {
  app::Settings s;
  s.even_pacing = app::Pacing::Off;
  s.match_refresh_rate = false;
  s.window_mode = app::WindowMode::Fullscreen;
  s.volume = 40;
  app::apply_preset(Preset::Original, &s);
  CHECK(s.even_pacing == app::Pacing::Off);
  CHECK(!s.match_refresh_rate);
  CHECK(s.window_mode == app::WindowMode::Fullscreen);
  CHECK(s.volume == 40);
  CHECK(app::preset_of(s) == Preset::Original);
}
