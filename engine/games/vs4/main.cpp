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
// (shirts.h), and the music of 2005 (rev_a.h).

#include <cstdio>
#include <utility>
#include <vector>

#include "app/launcher.h"
#include "arcade.h"
#include "disc/disc.h"
#include "disc_files.h"
#include "game_log.h"
#include "league.h"
#include "menus.h"
#include "names.h"
#include "ppc/memory.h"
#include "rev_a.h"
#include "shirts.h"
#include "teams.h"
#include "voices.h"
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
void vs4_set_com_level(gekko::u8* base, int level);          // patches.cpp
void vs4_test_menu_controls(triforce::Controls& controls);   // patches.cpp
void vs4_patches_state(hw::StateIO& io);                    // patches.cpp
}

namespace {

// A league match played with the other player's controls (league.h).
// Player 1's Start is the cabinet's general one (c.start).
void swap_league_controls(triforce::Controls& c) {
  if (!vs4_league::ports_swapped()) return;
  std::swap(c.players[0], c.players[1]);
  const bool first_start = c.start;
  c.start = c.players[0].start;
  c.players[0].start = false;
  c.players[1].start = first_start;
}

}  // namespace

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
  game.set_com_level = guest::vs4_set_com_level;
  // Save states: taken at the top of the main loop's frame (patches.cpp),
  // with what the hooks keep outside guest memory.
  game.quit_wanted = [](const gekko::u8*) { return vs4_league::quit_wanted(); };
  game.save_states = true;
  // Not while the disc driver has a read under way (executing, 806849D8: none,
  // or its dummy block 80619CE0): its completion could not be put back.
  game.save_state_ready = [](const gekko::u8* base) {
    const gekko::u32 executing = ppc::load_be<gekko::u32>(base + 0x806849D8u);
    return executing == 0 || executing == 0x80619CE0u;
  };
  game.save_state = [](hw::StateIO& io) {
    guest::vs4_patches_state(io);
    vs4_league::state(io);
    vs4_teams::state(io);
    vs4_names::state(io);
  };
  game.adjust_controls = [](triforce::Controls& c) {
    guest::vs4_test_menu_controls(c);
    swap_league_controls(c);
  };
  // At start-up (and when names on shirts are switched): the new teams'
  // panels and the announcer's calls are made the first time (teams.h,
  // voices.h).
  game.set_shirt_names = [](gekko::u8* base, const disc::Image& disc, bool on) {
    static bool prepared = false;
    if (!prepared) {
      prepared = true;
      vs4_teams::prepare(base, disc);
      vs4_voices::prepare(base, disc);
      vs4_menus::prepare(base, disc);
    }
    vs4_shirts::set_on(base, disc, on);
  };
  // The title's and team select's music of the 2005 release, from a Rev A
  // image beside the game's (rev_a.h): its files laid over this release's.
  game.set_music_2005 = [](gekko::u8* base, const disc::Image& disc, bool on) {
    const disc::Image* rev_a = vs4_rev_a::image(disc);
    if (!rev_a) return false;
    if (!on) return true;
    int done = 0;
    for (const auto& [from, to] : {std::pair<const char*, const char*>{"sound/BGM/title.adx", "sound/BGM/title_2006.adx"},
                                   {"sound/BGM/select_main.adx", "sound/BGM/select_2006.adx"}}) {
      std::vector<gekko::u8> bytes;
      if (rev_a->read_file(from, &bytes) && vs4_disc_files::replace(base, disc, to, std::move(bytes))) ++done;
    }
    std::fprintf(stderr, "[vs4] music of 2005: %d of 2 pieces\n", done);
    return true;
  };
  game.spare_memory = vs4_shirts::kSpareMemory + vs4_teams::kSpareMemory + vs4_menus::kSpareMemory;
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
