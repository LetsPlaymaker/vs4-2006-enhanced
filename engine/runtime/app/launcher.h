// SPDX-License-Identifier: GPL-3.0-or-later
//
// The launcher the games share: reads the command line and the player's
// settings, boots the disc image through an emulated Triforce, installs the
// recompiled game and runs it in a window with sound, controls and the menu.
// The game runs on its own thread; the main thread owns the window and
// renders the frames it produces.
//
//   vs4e-<game> [--iso PATH] [--user-dir PATH] [--timeout SECONDS] [--status SECONDS]
//                 [--fullscreen | --windowed] [--aspect RATIO] [--scale N]
//                 [--headless] [--no-video] [--screenshot FRAME]... [--screenshot-every N]
//                 [--input SCRIPT] [--input-file PATH] [--free-play] [--test-menu]
//                 [--no-audio] [--volume PERCENT] [--audio-dump PATH] [--game-log]
//                 [--cabinet 1-4] [--lan] [--verbose] [--version]
//
// Options override user/settings.toml for one run (see docs/building.md).
#pragma once

#include <functional>

#include "app/settings.h"
#include "gekko/types.h"
#include "hw/state.h"
#include "os/reboot.h"
#include "ppc/module.h"
#include "triforce/io_ports.h"

namespace disc {
class Image;
}

namespace app {

using namespace gekko;

struct Game {
  const char* id = "";     // disc ID, e.g. "GVSJ8P"
  const char* title = "";  // e.g. "Virtua Striker 4 Ver.2006"
  const ppc::RecompiledModule* module = nullptr;
  const char* symbols = nullptr;  // decomp-toolkit symbols.txt, for function names in backtraces
  // SHA-1 of the main.dol the build was recompiled from: the launcher runs only
  // with an image that holds it.
  const char* dol_sha1 = nullptr;
  // Turns free play on or off: at start-up (before the game runs) and from
  // the menu (while it runs). `base` is guest memory.
  std::function<void(u8* base, bool on)> set_free_play;
  // "Edited data": the game's data replaced from the player's files in
  // `user_dir` (Virtua Striker 4: its players' names), or the game's own:
  // at start-up and from the menu.
  std::function<void(u8* base, const std::string& user_dir, bool on)> set_edited_data;
  // How far the match camera is, in percent of the game's distance (100:
  // the game's own; Virtua Striker 4): at start-up and from the menu.
  std::function<void(u8* base, int percent)> set_camera_distance;
  // The ball the matches are played with (Settings::ball: 0 the game's own,
  // else one of kBalls; Virtua Striker 4): at start-up and from the menu
  // (the game loads its ball once, when it starts).
  std::function<void(u8* base, int ball)> set_ball;
  // The time limits of the screens where the player chooses
  // (Settings::time_limits; Virtua Striker 4): at start-up and from the menu.
  std::function<void(u8* base, bool on)> set_time_limits;
  // How long a match lasts (Settings::match_length, percent; Virtua Striker
  // 4): at start-up and from the menu (from the next match).
  std::function<void(u8* base, int percent)> set_match_length;
  // The matches' time of day (Settings::time_of_day; Virtua Striker 4): at
  // start-up and from the menu.
  std::function<void(u8* base, int time)> set_time_of_day;
  // The markers over the players (Settings::marker_size, percent; Virtua
  // Striker 4): at start-up and from the menu.
  std::function<void(u8* base, int percent)> set_marker_size;
  // The replay after a goal (Settings::best_replays; Virtua Striker 4): at
  // start-up and from the menu.
  std::function<void(u8* base, bool best)> set_best_replays;
  // The ball's trail in replays (Settings::ball_trail; Virtua Striker 4): at
  // start-up and from the menu.
  std::function<void(u8* base, bool on)> set_ball_trail;
  // The button hints at set pieces (Settings::button_hints; Virtua Striker
  // 4): at start-up and from the menu.
  std::function<void(u8* base, bool on)> set_button_hints;
  // The players' names on their backs (Settings::shirt_names; Virtua Striker
  // 4): at start-up and from the menu. `disc` has the game's files.
  std::function<void(u8* base, const disc::Image& disc, bool on)> set_shirt_names;
  // The music (Settings::music; Virtua Striker 4): at start-up only. Gives
  // what the game can offer besides its own: 1 2005's, 2 2002's (the menu
  // leaves out the others).
  std::function<int(u8* base, const disc::Image& disc, int music)> set_music;
  // The half time's music (Settings::half_time_music; Virtua Striker 4): at
  // start-up only (offered with set_music's 2002).
  std::function<void(u8* base, const disc::Image& disc, int music)> set_half_time_music;
  // The advertising boards (Settings::ad_boards; Virtua Striker 4): at
  // start-up only. Gives whether 2005's can be offered (a Rev A image).
  std::function<bool(u8* base, const disc::Image& disc, int boards)> set_ad_boards;
  // The COM's strength (Settings::com_level; Virtua Striker 4): at start-up
  // and from the menu (from the next match).
  std::function<void(u8* base, int level)> set_com_level;
  // The COM's goalkeeper (Settings::com_keeper; Virtua Striker 4): at
  // start-up and from the menu (from the next match).
  std::function<void(u8* base, int keeper)> set_com_keeper;
  // The match clock (Settings::match_clock; Virtua Striker 4): at start-up
  // and from the menu (at once).
  std::function<void(u8* base, int clock)> set_match_clock;
  // Substitutions in a match (Settings::substitutions; Virtua Striker 4):
  // at start-up and from the menu (from the next change of players).
  std::function<void(u8* base, int substitutions)> set_substitutions;
  // The line-up before a match (Settings::line_up; Virtua Striker 4): at
  // start-up and from the menu (from the next match).
  std::function<void(u8* base, int line_up)> set_line_up;
  // The change of the player a person controls (Settings::player_switch;
  // Virtua Striker 4): at start-up and from the menu (at once).
  std::function<void(u8* base, int player_switch)> set_player_switch;
  // Settings::action_buffer (Virtua Striker 4): at start-up and from the
  // menu (at once).
  std::function<void(u8* base, bool on)> set_action_buffer;
  // Settings::extra_buttons (Virtua Striker 4): at start-up and from the
  // menu.
  std::function<void(u8* base, bool on)> set_extra_buttons;
  // The squads (Settings::squads; Virtua Striker 4): at start-up and from
  // the menu (from the next match).
  std::function<void(u8* base, int squads)> set_squads;
  // The offside rule (Settings::offside; Virtua Striker 4): at start-up and
  // from the menu (at once).
  std::function<void(u8* base, bool on)> set_offside;
  // A match drawn at the end (Settings::draws; Virtua Striker 4): at start-up
  // and from the menu (from the next match).
  std::function<void(u8* base, int draws)> set_draws;
  // The matches' stadium (Settings::stadium; Virtua Striker 4): at start-up
  // and from the menu (from the next match).
  std::function<void(u8* base, int stadium)> set_stadium;
  // RAM after the game's own, which the game is not told about (see
  // Machine::set_spare_memory): for VS4 v.2006 Enhanced's own use by the game's hooks.
  u32 spare_memory = 0;
  // The game offers presets (app/presets.h): the menu has them, and a first
  // start (no settings file yet) has "Recommended".
  bool presets = false;
  // The internal resolution "Auto" chooses at most (before supersampling).
  u32 max_auto_scale = 8;
  // The GX FIFO is decoded on a thread of its own (gx::Gpu::set_threaded),
  // for a game whose frames are too much work for the one thread.
  bool gx_thread = false;
  // The game calls save_states::frame_point() at the top of its frames: the
  // player can save and resume its state.
  bool save_states = false;
  // The reboot into the game's test menu (the operator's settings), if the
  // menu offers it.
  std::function<os::Reboot()> test_menu;
  // Prints the game's own debug messages (--game-log), before the game runs.
  std::function<void(bool on)> set_game_log;
  // The cabinet's number for linking (1-4, or 0 for the game's own setting),
  // and whether other cabinets have been found that the game is not linked
  // with yet (asked while it starts), before the game runs.
  std::function<void(int number, std::function<bool()> linking)> set_cabinet;
  // Whether the game has stopped because it lost its link to the other
  // cabinets, read from guest memory while the game runs.
  std::function<bool(const u8* base)> link_error;
  // Whether the player has chosen to quit in the game's own menu (e.g. a
  // main menu's QUIT), read each frame: the program ends as from its menu.
  std::function<bool(const u8* base)> quit_wanted;
  // The cabinet has a lever and buttons for each player (Virtua Striker 4):
  // the player's devices fill triforce::Controls::players.
  bool player_controls = false;
  // Changes the player's controls before the game gets them (each frame).
  std::function<void(triforce::Controls& controls)> adjust_controls;
  // The game's own state in a save state (save_states.h): what it keeps
  // outside guest memory (written, or read back).
  std::function<void(hw::StateIO& io)> save_state;
  // Whether a state can be taken or put back now (see Machine::state_ready).
  std::function<bool(const gekko::u8* base)> save_state_ready;
  // The player's bindings, in the user folder (each set of controls has its
  // own file).
  const char* controls_file = "controls.toml";
  // The player's settings, in the user folder: a game whose settings differ
  // from the others' (presets) keeps its own file, so that changing them
  // leaves the other games in the folder as they were.
  const char* settings_file = "settings.toml";
};

// The parts of the settings file `game` has (those its menu shows).
SettingsParts settings_parts(const Game& game);
// The highest internal resolution Auto chooses: Game::max_auto_scale, or
// lower when it was measured on this computer (Settings::auto_resolution_limit).
u32 auto_limit(const Settings& settings, const Game& game);

// Runs the game; returns the process exit code.
int run(const Game& game, int argc, char** argv);

}  // namespace app
