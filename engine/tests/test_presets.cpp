// SPDX-License-Identifier: GPL-3.0-or-later
//
// Presets (app/presets.h): one choice sets the settings, and changing one of
// them makes it Custom.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <cstdint>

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
  CHECK(s.draws == 0);
  CHECK(s.time_of_day == 0);  // the clock, in both
  CHECK(s.ball_trail);        // as the game draws it, in both
  CHECK(s.offside);           // the game's rule, in both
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
  CHECK(s.draws == 2);
  CHECK(s.stadium == -1);
  CHECK(s.camera_distance == 175);
  CHECK(s.marker_size == 50);
  CHECK(s.best_replays);
  CHECK(s.time_of_day == 0);
  CHECK(s.ball_trail);
  CHECK(!s.button_hints);
  CHECK(s.shirt_names);
  CHECK(s.offside);

  s.offside = false;
  CHECK(app::preset_of(s) == Preset::Custom);
  s.offside = true;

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

TEST_CASE("presets: the Gameplay page's own choice") {
  app::Settings s;
  app::apply_preset(Preset::Recommended, &s);
  CHECK(app::gameplay_of(s) == Preset::Recommended);
  CHECK(s.extra_buttons);
  app::apply_gameplay(Preset::Original, &s);
  CHECK(app::gameplay_of(s) == Preset::Original);
  CHECK(!s.extra_buttons);
  CHECK(!s.action_buffer);
  CHECK(s.camera_distance == 100);
  CHECK(s.match_length == 200);  // not the pitch's: kept
  CHECK(s.shirt_names);
  CHECK(app::preset_of(s) == Preset::Custom);
  s.extra_buttons = true;
  CHECK(app::gameplay_of(s) == Preset::Custom);
  app::apply_gameplay(Preset::Recommended, &s);
  CHECK(app::preset_of(s) == Preset::Recommended);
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

TEST_CASE("a PC's graphics card sets how far Recommended's Auto resolution goes") {
  constexpr std::uint64_t kGb = std::uint64_t{1} << 30;
  const app::PcEstimate rtx3060 = app::estimate_pc("NVIDIA GeForce RTX 3060", 12 * kGb, false);
  CHECK(rtx3060.score == 100);
  CHECK(rtx3060.auto_limit == 4);
  CHECK(rtx3060.summary == "NVIDIA GeForce RTX 3060, 12 GB: Auto up to 4x");
  CHECK(app::estimate_pc("NVIDIA GeForce RTX 3060 Ti", 8 * kGb, false).score == 115);  // not the 3060's
  CHECK(app::estimate_pc("NVIDIA GeForce RTX 2060", 6 * kGb, false).auto_limit == 3);
  CHECK(app::estimate_pc("NVIDIA GeForce RTX 4090", 24 * kGb, false).auto_limit == 7);
  CHECK(app::estimate_pc("NVIDIA GeForce RTX 5090", 32 * kGb, false).auto_limit == 0);  // up to 8x
  // Measured: 8x at 60 fps at night, 6.1 ms a frame.
  const app::PcEstimate rtx5070ti = app::estimate_pc("NVIDIA GeForce RTX 5070 Ti", 16 * kGb, false);
  CHECK(rtx5070ti.auto_limit == 0);
  CHECK(rtx5070ti.summary == "NVIDIA GeForce RTX 5070 Ti, 16 GB: Auto up to 8x");
  CHECK(rtx5070ti.mark == "NVIDIA GeForce RTX 5070 Ti, estimate 2");
  CHECK(app::estimate_pc("NVIDIA GeForce RTX 5070", 12 * kGb, false).auto_limit == 7);
  CHECK(app::estimate_pc("AMD Custom GPU 0405", 1 * kGb, true).auto_limit == 2);       // Steam Deck
  // The Steam Deck by any of its names (the OLED's, Proton's), or told by the
  // system whatever the card says.
  for (const char* deck : {"AMD Custom GPU 0405", "AMD Custom GPU 0932", "AMD Custom GPU 0932 (RADV VANGOGH)",
                           "AMD Radeon Graphics (RADV VANGOGH)"}) {
    const app::PcEstimate e = app::estimate_pc(deck, 8 * kGb, false);
    CHECK(e.steam_deck);
    CHECK(e.auto_limit == 2);
    CHECK(e.id == "Steam Deck");
    CHECK(e.mark == "Steam Deck");
    CHECK(app::machine_preset(e) == Preset::SteamDeck);
  }
  CHECK(app::estimate_pc("AMD Radeon Graphics", 8 * kGb, false, true).auto_limit == 2);
  CHECK(app::estimate_pc("", 0, false, true).summary == "Steam Deck: Auto up to 2x");
  CHECK(app::machine_preset(app::estimate_pc("NVIDIA GeForce RTX 3060", 12 * kGb, false)) == Preset::Recommended);
  CHECK(app::estimate_pc("Intel(R) UHD Graphics 630", 128 << 20, true).auto_limit == 1);
  // Unknown cards: by their memory.
  CHECK(app::estimate_pc("Some Future GPU", 8 * kGb, false).auto_limit == 4);
  CHECK(app::estimate_pc("Some Built-in GPU", 0, true).auto_limit == 1);

  app::Settings s;
  app::apply_preset(Preset::Recommended, &s, app::estimate_pc("NVIDIA GeForce RTX 2060", 6 * kGb, false));
  CHECK(s.auto_resolution_limit == 3);
  CHECK(app::preset_of(s) == Preset::Recommended);  // the limit is no preset's
  app::apply_preset(Preset::Original, &s, app::estimate_pc("NVIDIA GeForce RTX 2060", 6 * kGb, false));
  CHECK(s.auto_resolution_limit == 3);  // Original sets no limit of its own
}

TEST_CASE("settings copied to another computer are adapted to it at start") {
  constexpr std::uint64_t kGb = std::uint64_t{1} << 30;
  const app::PcEstimate pc = app::estimate_pc("NVIDIA GeForce RTX 3060", 12 * kGb, false);
  const app::PcEstimate deck = app::estimate_pc("AMD Custom GPU 0932 (RADV VANGOGH)", 8 * kGb, false);

  // Recommended on the PC becomes Steam Deck there, and back.
  app::Settings s;
  app::apply_preset(Preset::Recommended, &s, pc);
  s.adapted_to = pc.id;
  CHECK(s.auto_resolution_limit == 4);
  CHECK_FALSE(app::adapt_to_pc(&s, deck).empty());
  CHECK(app::preset_of(s) == Preset::SteamDeck);
  CHECK(s.auto_resolution_limit == 2);
  CHECK(s.window_mode == app::WindowMode::Borderless);
  CHECK(s.adapted_to == "Steam Deck");
  CHECK(app::adapt_to_pc(&s, deck).empty());  // once
  CHECK_FALSE(app::adapt_to_pc(&s, pc).empty());
  CHECK(app::preset_of(s) == Preset::Recommended);
  CHECK(s.auto_resolution_limit == 4);

  // From a PC to a Steam Deck: the Steam Deck preset, all of it, even from
  // the player's own (Custom) settings; the message names only the Deck.
  app::Settings c;
  app::apply_preset(Preset::Recommended, &c, pc);
  c.marker_size = 25;
  c.time_of_day = 3;
  c.internal_resolution = 3;
  c.supersampling = true;
  c.window_mode = app::WindowMode::Fullscreen;
  c.adapted_to = pc.id;
  REQUIRE(app::preset_of(c) == Preset::Custom);
  const std::string said = app::adapt_to_pc(&c, deck);
  CHECK(said.find("Steam Deck") != std::string::npos);
  CHECK(said.find("3060") == std::string::npos);
  CHECK(app::preset_of(c) == Preset::SteamDeck);
  CHECK(c.internal_resolution == 0);
  CHECK(c.auto_resolution_limit == 2);
  CHECK_FALSE(c.supersampling);
  CHECK(c.anisotropy == 4);
  CHECK(c.window_mode == app::WindowMode::Borderless);
  CHECK(c.fullscreen);

  // Settings from before 1.2 on a Steam Deck: the Steam Deck preset too.
  app::Settings d;
  app::apply_preset(Preset::Recommended, &d, pc);
  d.match_length = 100;
  d.adapted_to = "";
  app::adapt_to_pc(&d, deck);
  CHECK(app::preset_of(d) == Preset::SteamDeck);

  // Another graphics card in a PC: the player's settings stay, Auto's limit
  // and a fixed resolution above it follow the card.
  const app::PcEstimate small = app::estimate_pc("NVIDIA GeForce GTX 1050", 2 * kGb, false);
  app::Settings e;
  app::apply_preset(Preset::Recommended, &e, pc);
  e.marker_size = 25;
  e.internal_resolution = 4;
  e.adapted_to = pc.id;
  CHECK_FALSE(app::adapt_to_pc(&e, small).empty());
  CHECK(e.marker_size == 25);
  CHECK(e.internal_resolution == 0);
  CHECK(e.auto_resolution_limit == small.auto_limit);
  CHECK(e.adapted_to == small.mark);

  // Before 1.2 on the same PC: a limit the game lowered by itself stays.
  app::Settings old;
  app::apply_preset(Preset::Recommended, &old, pc);
  old.auto_resolution_limit = 4;
  old.adapted_to = "";
  app::adapt_to_pc(&old, pc);
  CHECK(old.auto_resolution_limit == 4);
  CHECK(old.adapted_to == "NVIDIA GeForce RTX 3060, estimate 2");

  // Adapted by the estimate before 1.5 (the card's bare name): Auto's limit
  // again, the player's settings stay; then not again.
  const app::PcEstimate fast = app::estimate_pc("NVIDIA GeForce RTX 5070 Ti", 16 * kGb, false);
  app::Settings f;
  app::apply_preset(Preset::Recommended, &f, fast);
  f.auto_resolution_limit = 5;
  f.marker_size = 25;
  f.adapted_to = "NVIDIA GeForce RTX 5070 Ti";
  CHECK(app::adapt_to_pc(&f, fast) == "Graphics card NVIDIA GeForce RTX 5070 Ti: Auto up to 8x.");
  CHECK(f.auto_resolution_limit == 0);
  CHECK(f.marker_size == 25);
  CHECK(f.adapted_to == fast.mark);
  CHECK(app::adapt_to_pc(&f, fast).empty());
  // The Steam Deck's mark is as before: nothing to do there.
  app::Settings g;
  app::apply_preset(Preset::SteamDeck, &g, deck);
  g.adapted_to = "Steam Deck";
  CHECK(app::adapt_to_pc(&g, deck).empty());
}
