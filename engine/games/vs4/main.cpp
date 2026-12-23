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
#include <string>
#include <utility>
#include <vector>

#include "app/launcher.h"
#include "arcade.h"
#include "balls.h"
#include "boards.h"
#include "disc/disc.h"
#include "disc_files.h"
#include "game_log.h"
#include "league.h"
#include "scenario.h"
#include "menus.h"
#include "music.h"
#include "names.h"
#include "ppc/memory.h"
#include "rev_a.h"
#include "shirts.h"
#include "teams.h"
#include "titles.h"
#include "voices.h"
#include "vs2002.h"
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
void vs4_set_hud(gekko::u8* base, int shown);               // patches.cpp
void vs4_set_button_hints(gekko::u8* base, bool on);         // patches.cpp
void vs4_set_com_level(gekko::u8* base, int level);          // patches.cpp
void vs4_set_com_keeper(gekko::u8* base, int keeper);        // patches.cpp
void vs4_set_match_clock(gekko::u8* base, int clock);        // patches.cpp
void vs4_set_substitutions(gekko::u8* base, int subs);       // patches.cpp
void vs4_set_line_up(gekko::u8* base, int line_up);          // patches.cpp
void vs4_set_player_switch(gekko::u8* base, int change);     // patches.cpp
void vs4_set_action_buffer(gekko::u8* base, bool on);         // patches.cpp
void vs4_set_extra_buttons(gekko::u8* base, bool on);         // patches.cpp
void vs4_set_squads(gekko::u8* base, int squads);            // patches.cpp
void vs4_set_offside(gekko::u8* base, bool on);              // patches.cpp
void vs4_set_draws(gekko::u8* base, int draws);              // patches.cpp
void vs4_set_stadium(gekko::u8* base, int stadium);          // patches.cpp
const char* vs4_scene(const gekko::u8* base);                // patches.cpp
void vs4_test_menu_controls(triforce::Controls& controls);   // patches.cpp
void vs4_own_buttons(triforce::Controls& controls);   // patches.cpp
void vs4_patches_state(hw::StateIO& io);                    // patches.cpp
app::Game::MatchOptions vs4_match_options(const gekko::u8* base);  // patches.cpp
void vs4_change_players(int player);                         // patches.cpp
void vs4_instant_replay();                                   // patches.cpp
bool vs4_screenshot_asked();                                 // patches.cpp
int vs4_replay_shown();                                     // patches.cpp
bool vs4_replay_save_asked();                               // patches.cpp
void vs4_quit_match();                                       // patches.cpp
void vs4_mark(const std::string& folder);                    // patches.cpp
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
  game.set_edited_data = [](gekko::u8* base, const std::string& user_dir, bool on) {
    vs4_league::set_user_dir(user_dir);  // the SEGA CUP's level kept there (league.h)
    vs4_scenario::set_user_dir(user_dir);  // the scenarios cleared (scenario.h)
    vs4_names::set_edited_data(base, user_dir, on);
  };
  game.set_free_play = guest::vs4_set_free_play;
  game.set_camera_distance = guest::vs4_set_camera_distance;
  game.set_ball = guest::vs4_set_ball;
  game.set_time_limits = guest::vs4_set_time_limits;
  game.set_match_length = guest::vs4_set_match_length;
  game.set_time_of_day = guest::vs4_set_time_of_day;
  game.set_marker_size = guest::vs4_set_marker_size;
  game.set_best_replays = guest::vs4_set_best_replays;
  game.set_ball_trail = guest::vs4_set_ball_trail;
  game.set_hud = guest::vs4_set_hud;
  game.set_button_hints = guest::vs4_set_button_hints;
  game.set_com_level = guest::vs4_set_com_level;
  game.set_com_keeper = guest::vs4_set_com_keeper;
  game.set_match_clock = guest::vs4_set_match_clock;
  game.set_substitutions = guest::vs4_set_substitutions;
  game.set_line_up = guest::vs4_set_line_up;
  game.set_player_switch = guest::vs4_set_player_switch;
  game.set_action_buffer = guest::vs4_set_action_buffer;
  game.set_extra_buttons = guest::vs4_set_extra_buttons;
  game.set_squads = guest::vs4_set_squads;
  game.set_offside = guest::vs4_set_offside;
  game.set_draws = guest::vs4_set_draws;
  game.set_stadium = guest::vs4_set_stadium;
  game.scene = guest::vs4_scene;
  // Save states: taken at the top of the main loop's frame (patches.cpp),
  // with what the hooks keep outside guest memory.
  game.quit_wanted = [](const gekko::u8*) { return vs4_league::quit_wanted(); };
  // The options menu of a match (v1.4): CHANGE PLAYERS, INSTANT REPLAY.
  game.match_options = guest::vs4_match_options;
  game.change_players = guest::vs4_change_players;
  game.instant_replay = guest::vs4_instant_replay;
  game.screenshot_asked = guest::vs4_screenshot_asked;
  game.replay_shown = guest::vs4_replay_shown;
  game.replay_save_asked = guest::vs4_replay_save_asked;
  game.quit_match = guest::vs4_quit_match;
#ifdef VS4E_MARKER
  game.mark = guest::vs4_mark;  // test builds only (VS4E_MARKER)
#endif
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
    guest::vs4_own_buttons(c);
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
      vs4_titles::prepare(base, disc);
      vs4_balls::prepare(base, disc);  // (after set_ball: points the sheet as it chose)
    }
    vs4_shirts::set_on(base, disc, on);
  };
  // The music (Settings::music): 2005's title and team select from a Rev A
  // image beside the game's (rev_a.h), its files laid over this release's;
  // 2002's from Virtua Striker 2002's image there (music.h).
  game.set_music = [](gekko::u8* base, const disc::Image& disc, int music) {
    const disc::Image* rev_a = vs4_rev_a::image(disc);
    const bool vs2002 = !vs4_vs2002::find_music(disc.path()).empty();
    if (music == 1 && rev_a) {
      int done = 0;
      for (const auto& [from, to] : {std::pair<const char*, const char*>{"sound/BGM/title.adx", "sound/BGM/title_2006.adx"},
                                     {"sound/BGM/select_main.adx", "sound/BGM/select_2006.adx"}}) {
        std::vector<gekko::u8> bytes;
        if (rev_a->read_file(from, &bytes) && vs4_disc_files::replace(base, disc, to, std::move(bytes))) ++done;
      }
      std::fprintf(stderr, "[vs4] music of 2005: %d of 2 pieces\n", done);
    } else if (music == 2 && vs2002) {
      vs4_music::use_2002(base, disc);
    }
    return (rev_a ? 1 : 0) | (vs2002 ? 2 : 0);
  };
  game.set_half_time_music = [](gekko::u8* base, const disc::Image& disc, int music) {
    if (music == 1) vs4_music::use_2002_half_time(base, disc);
  };
  game.set_ad_boards = vs4_boards::apply;
  game.spare_memory = vs4_shirts::kSpareMemory + vs4_teams::kSpareMemory + vs4_menus::kSpareMemory +
                      vs4_menus::kFaceMemory + vs4_menus::kRandomMemory;
  game.presets = true;
  // "Auto" chooses up to 8x: the graphics card's own limit (app::estimate_pc,
  // lowered further when frames are missed) keeps it to what the card draws
  // (an RTX 3060 4x, a Steam Deck 2x).
  // Its main loop needs 13 ms a frame (Ryzen 5 5600X), a third of it to
  // decode the graphics, and more in full scenes: decoded beside it.
  game.gx_thread = true;
  game.player_controls = true;
  game.controls_file = "controls_vs4.toml";
  game.settings_file = "settings_vs4.toml";
  return app::run(game, argc, argv);
}
