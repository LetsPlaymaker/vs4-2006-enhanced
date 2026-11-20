// SPDX-License-Identifier: GPL-3.0-or-later
//
// Virtua Striker 4 Ver.2006's launcher (see runtime/app/launcher.h for the
// options). The build compiles it with the game's manifest (game.toml) as
// definitions: VS4E_GAME_ID, VS4E_GAME_TITLE, VS4E_DOL_SHA1,
// VS4E_SYMBOLS. Of the shared hooks only the restart into the
// test menu applies (the arcade library's, which VS4 shares: pressing Test it
// keeps the same 0x100 bytes at 811FFF00 with a first word of 1); camera,
// cabinets and menus do not. Its own: free play (the game's own switch, see
// patches.cpp), "Edited data" (names.h), the match camera's distance, the
// ball and the time limits (patches.cpp), the players' names on their backs
// (shirts.h).

#include "app/launcher.h"
#include "arcade.h"
#include "game_log.h"
#include "names.h"
#include "shirts.h"
#include "ppc_recomp_shared.h"

namespace guest {
void vs4_set_free_play(gekko::u8* base, bool on);  // patches.cpp
void vs4_set_camera_distance(gekko::u8* base, int percent);  // patches.cpp
void vs4_set_ball(gekko::u8* base, int ball);                // patches.cpp
void vs4_set_time_limits(gekko::u8* base, bool on);          // patches.cpp
void vs4_set_match_length(gekko::u8* base, int percent);     // patches.cpp
void vs4_set_time_of_day(gekko::u8* base, int time);         // patches.cpp
void vs4_set_marker_size(gekko::u8* base, int percent);      // patches.cpp
void vs4_set_best_replays(gekko::u8* base, bool best);       // patches.cpp
void vs4_set_ball_trail(gekko::u8* base, bool on);           // patches.cpp
void vs4_set_button_hints(gekko::u8* base, bool on);         // patches.cpp
void vs4_test_menu_controls(triforce::Controls& controls);   // patches.cpp
}

int main(int argc, char** argv) {
  app::Game game;
  game.id = VS4E_GAME_ID;
  game.title = VS4E_GAME_TITLE;
  game.module = &guest::g_module;
  game.symbols = VS4E_SYMBOLS;
  game.dol_sha1 = VS4E_DOL_SHA1;
  game.set_game_log = vs4_log::enable;
  game.test_menu = arcade::test_menu_reboot;
  game.set_edited_data = vs4_names::set_edited_data;
  game.set_free_play = guest::vs4_set_free_play;
  game.set_camera_distance = guest::vs4_set_camera_distance;
  game.set_ball = guest::vs4_set_ball;
  game.set_time_limits = guest::vs4_set_time_limits;
  game.set_match_length = guest::vs4_set_match_length;
  game.set_time_of_day = guest::vs4_set_time_of_day;
  game.set_marker_size = guest::vs4_set_marker_size;
  game.set_best_replays = guest::vs4_set_best_replays;
  game.set_ball_trail = guest::vs4_set_ball_trail;
  game.set_button_hints = guest::vs4_set_button_hints;
  game.adjust_controls = guest::vs4_test_menu_controls;
  game.set_shirt_names = vs4_shirts::set_on;
  game.spare_memory = vs4_shirts::kSpareMemory;
  game.presets = true;
  // The uber-shader keeps up with at most 4x at 60 frames a second on a
  // mid-range card (RTX 3060, 4K): "Auto" chooses no more for now.
  game.max_auto_scale = 4;
  // Its main loop needs 13 ms a frame (Ryzen 5 5600X), a third of it to
  // decode the graphics, and more in full scenes: decoded beside it.
  game.gx_thread = true;
  game.player_controls = true;
  game.controls_file = "controls_vs4.toml";
  game.settings_file = "settings_vs4.toml";
  return app::run(game, argc, argv);
}
