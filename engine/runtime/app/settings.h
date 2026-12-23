// SPDX-License-Identifier: GPL-3.0-or-later
//
// The player's settings (user/settings.toml): video, sound and game options.
// The launcher reads them at start-up, command-line options override them for
// one run, and the in-game menu changes and saves them.
#pragma once

#include <string>

#include "gekko/types.h"

namespace app {

using namespace gekko;

// Even frame pacing: always, never, or when the display refreshes at a
// variable rate (FreeSync, G-Sync), which the launcher measures.
enum class Pacing : u8 { Off, On, Auto };

// How full screen is shown: a borderless window over the whole display, at
// the desktop's resolution and refresh rate, or the display to the game
// itself, at a refresh rate of its own (see Settings::match_refresh_rate).
enum class WindowMode : u8 { Borderless, Fullscreen };

enum class AspectRatio : u8 {
  Auto,      // the window's shape (4:3 or wider)
  Original,  // 4:3
  Wide16x9,
  Wide16x10,
  Wide21x9,
};


// The farthest the match camera goes (Settings::camera_distance), in
// percent: the most of the pitch the side camera shows.
inline constexpr int kMaxCameraDistance = 200;

struct Settings {
  // [video]
  bool fullscreen = false;
  WindowMode window_mode = WindowMode::Borderless;  // how full screen is shown
  int window_width = 1280, window_height = 720;  // the window's size when not fullscreen, at 100% display scale
  AspectRatio aspect = AspectRatio::Auto;
  u32 internal_resolution = 0;  // 0: from the window's size, else 1 to 8 times 640x528
  // The highest internal resolution Auto chooses on this computer, 0 for no
  // limit: set when the graphics card was measured not to keep up (and
  // lowered again if it still does not).
  u32 auto_resolution_limit = 0;
  // The computer these settings were last adapted to (app::PcEstimate::mark:
  // its graphics card and the estimate's revision, or "Steam Deck"); on
  // another one, or after a new estimate, they are adapted at
  // start (app::adapt_to_this_pc). "" before 1.2.
  std::string adapted_to;
  bool vsync = true;
  Pacing even_pacing = Pacing::Auto;  // show each frame at the game's next retrace (even, for FreeSync/G-Sync)
  // Without a variable refresh rate, a display whose rate is no multiple of
  // the game's 60 Hz (144 Hz) runs at 120 or 60 Hz while the game does: the
  // full screen mode's own rate, else the desktop's (set back at the end).
  bool match_refresh_rate = true;
  bool supersampling = false;  // antialiasing: twice the automatic internal resolution, averaged down
  u32 anisotropy = 1;          // anisotropic filtering: 1 (off), 2, 4, 8 or 16

  // [audio]
  int volume = 100;  // percent

  // [game]
  bool free_play = false;
  bool edited_data = false;  // the game's data replaced from the player's files (Virtua Striker 4's names)
  int camera_distance = 100;  // how much more of the pitch the match camera shows (Virtua Striker 4), percent: 100 to kMaxCameraDistance in steps of 5
  int ball = 0;              // the matches' ball (Virtua Striker 4): 0 the game's own, else kBalls[ball]
  // The time limits of the screens where the player chooses (Virtua
  // Striker 4: team selection, changing players, continue, the player's set
  // pieces): the game's own, or off (they wait until the player confirms or
  // takes the set piece).
  bool time_limits = true;
  // How long a match lasts (Virtua Striker 4), in percent of the test
  // menu's TIME SET: one of kMatchLengths.
  int match_length = 100;
  // The matches' time of day (Virtua Striker 4): 0 the game's choice by the
  // computer's clock, 1 day, 2 evening, 3 night (kTimesOfDay).
  int time_of_day = 0;
  // The size of the markers over the players (Virtua Striker 4: P1, COM,
  // the dash gauge), in percent: one of kMarkerSizes.
  int marker_size = 100;
  // The replay after a goal (Virtua Striker 4): false the game's choice, true
  // always its long one, "best" (the goal again, up to three times).
  bool best_replays = false;
  // The ball's trail in the replay of the day's best goal (Virtua Striker 4):
  // true as the game draws it, false none.
  bool ball_trail = true;
  // Virtua Striker 4: while a replay plays (a goal's, a chance's, the
  // highlights, the instant replay) its video is made, and the save key
  // keeps it (an MP4 in the user folder's videos).
  bool replay_videos = true;
  // The match display's parts (Virtua Striker 4): the players' names along
  // the foot, each side's tactics and formations, the radar, and the
  // scoreboard (score and clock) at the top; true as the game shows them.
  bool hud_names = true, hud_tactics = true, hud_radar = true, hud_scoreboard = true;
  // ... the markers over the players (P1, P2, COM, the arrow under them, the
  // bar beside them) and the power gauge over a name (a kick's power).
  bool hud_markers = true, hud_gauge = true;
  // The panel showing which button does what at a set piece (Virtua Striker
  // 4): true as the game shows it, false not (the seconds to choose stay).
  bool button_hints = true;
  // The names on the players' backs (Virtua Striker 4): false the country as
  // the game has it, true each player's own name in its place.
  bool shirt_names = false;
  // The title's and team select's music of the game's 2005 release (Virtua
  // Striker 4: from the player's Rev A image beside the game's, if there).
  // The music (Virtua Striker 4): 0 Ver.2006's own, 1 its 2005 release's
  // title and team select (from a Rev A image beside the game's), 2 Virtua
  // Striker 2002's (from its image beside the game's) in the screens that
  // have their like there (kMusics).
  int music = 0;
  // The half time's music (Virtua Striker 4): 0 the game's own, 1 Virtua
  // Striker 2002's for a lead or for a deficit, by the score (from its image
  // beside the game's).
  int half_time_music = 0;
  // The advertising boards round the pitch (Virtua Striker 4): 0 Ver.2006's
  // own, 1 its 2005 release's (from a Rev A image beside the game's), 2
  // Virtua Striker 2002's, 3 SEGA's alone, 4 Sonic's (kAdBoards).
  int ad_boards = 0;
  // The COM's strength in the Arcade Cup (Virtua Striker 4): -1 the game's
  // own (from the test menu's difficulty and the round), else a level of
  // 0 (weakest) to 4, as the league lets the player choose for its COMs.
  int com_level = -1;
  // The COM's goalkeeper (Virtua Striker 4): 0 as the game has him, else
  // his three goalkeeping values set for every match (kComKeepers: weak 5,
  // average 7, strong 9 as the best of the game's, superb 11).
  int com_keeper = 0;
  // The match clock (Virtua Striker 4): 0 as the game has it (a half's time
  // left, 1'30" down to 0), 1 football's time (0 to 45 minutes in the first
  // half, 45 to 90 in the second, added time counting on; goals by minute).
  int match_clock = 0;
  // Substitutions in a match (Virtua Striker 4), each team: 0 three, as the
  // game's half time allows them, 1 five; changes before the kick-off are
  // free.
  int substitutions = 0;
  // The line-up before a match a person plays (Virtua Striker 4): 0 the
  // LINE UP screen before the match-up, 1 CHANGE PLAYERS only after Start
  // during the walk-on (kLineUps).
  int line_up = 0;
  // The change of the player a person controls (Virtua Striker 4): 0
  // semi-automatic (the game's own choice, but not again and again: kept
  // for a moment unless the ball is touched), 1 as the game has it
  // (kPlayerSwitches). Switch player (a button)
  // works with both.
  int player_switch = 0;
  // Pass and shot buttons pressed while the ball is on its way from the
  // player controlled (Virtua Striker 4): true kept for the side's next
  // player at the ball (the game gives them to the one who played it, and
  // they are lost), false as the game has it.
  bool action_buffer = true;
  // The squads (Virtua Striker 4): 0 as the game has them (eleven and five
  // on the bench), 1 complete (every player of the team's squad on the
  // bench, up to 21) (kSquads).
  int squads = 0;
  // The buttons the cabinet does not have (Virtua Striker 4): Switch
  // player and Y (through pass, Keeper out) work (true), or do nothing (false).
  bool extra_buttons = true;
  // The offside rule (Virtua Striker 4): on as the game has it; off, the
  // referee never calls offside (no free kick, no offside replay).
  bool offside = true;
  // A match drawn at the end (Virtua Striker 4: against the COM and two
  // players, not the league): 0 as the test menu sets it (a new cabinet:
  // a draw, "Continue?" against the COM), 1 a penalty shoot-out, 2 extra
  // time with golden goal (two halves of a third of a half) and then a
  // penalty shoot-out (kDraws).
  int draws = 0;
  // The matches' stadium (Virtua Striker 4): -1 the game's choice (as at the
  // cabinet), -2 a random one for each match, else the stadium's load slot
  // (kStadiums; 16, a test stage, is never offered).
  int stadium = -1;
  bool pause_in_menu = true;        // the game pauses while the menu is open
  bool pause_in_background = false;  // ... and while its window is not the active one
  bool first_run_hint = true;   // show the hint about coins and the menu (once, then false)


  // [link] linked cabinets (read at start-up: changes take effect when the game restarts)
  int cabinet = 0;          // this cabinet's number, 1-4, or 0 for the game's own setting (its test menu)
  bool lan = false;         // link with cabinets on other computers on the local network too
  int link_port = 28500;    // the first of the host ports the link uses (40 of them)

  bool operator==(const Settings&) const = default;
};

// Reads `path` over `settings` (what the file leaves out keeps its value).
// Returns false with `error` set if the file cannot be parsed; a missing file
// is not an error. A value it does not understand keeps the setting's value
// and is described in `error`, with true returned.
bool load_settings(const std::string& path, Settings* settings, std::string* error);

// load_settings from the file's text; `path` names it in messages.
bool read_settings(const std::string& text, const std::string& path, Settings* settings, std::string* error);

// The parts of the settings file that are one game's own: a game's file has
// those its menu shows (what it leaves out is read, and kept as it is, but
// not written).
struct SettingsParts {
  bool virtua_striker = true;  // edited_data, camera_distance... (Game::set_edited_data)
  bool link = true;            // [link] (Game::set_cabinet)
};

// Writes `settings` to `path` (replacing it only once written in full).
bool save_settings(const std::string& path, const Settings& settings, std::string* error,
                   const SettingsParts& parts = {});

// The settings file's text for `settings` (what save_settings writes).
std::string settings_text(const Settings& settings, const SettingsParts& parts = {});

// One setting for this start (--set): "KEY=VALUE" with KEY as in the settings
// file, or SECTION.KEY where the name is in more than one section, and VALUE
// as there (quotes optional for words). False with `error` set for a key the
// file does not have or a value it would not take.
bool set_setting(const std::string& assignment, Settings* settings, std::string* error);

// Aspect ratio names as used in the file and on the command line ("auto",
// "4:3", "16:9", "16:10", "21:9").
const char* aspect_name(AspectRatio aspect);
bool parse_aspect(const std::string& name, AspectRatio* aspect);

// Virtua Striker 4's balls by their names in the file, in the menu's order
// ("original" first: the game's own choice; "telstar_inv" its Telstar with
// the leather the other way round, white with black spots; the game's index
// for each in patches.cpp, vs4_set_ball).
inline constexpr const char* kBalls[] = {"original", "teamgeist", "f50",       "telstar", "telstar_inv",
                                         "pelias2",  "pelias",    "fevernova", "roteiro"};
inline constexpr int kBallCount = static_cast<int>(sizeof(kBalls) / sizeof(kBalls[0]));
// Settings::time_of_day's names, in its order.
inline constexpr const char* kTimesOfDay[] = {"clock", "day", "evening", "night"};
// Settings::music's names, in its order.
inline constexpr const char* kMusics[] = {"2006", "2005", "2002"};
// Settings::com_keeper's names, in its order.
inline constexpr const char* kComKeepers[] = {"original", "weak", "average", "strong", "superb"};
// Settings::match_clock's names, in its order.
inline constexpr const char* kMatchClocks[] = {"original", "football"};
// Settings::substitutions's names, in its order.
inline constexpr const char* kSubstitutions[] = {"original", "five"};
// Settings::line_up's names, in its order.
inline constexpr const char* kLineUps[] = {"auto", "start"};
// Settings::player_switch's names, in its order.
inline constexpr const char* kPlayerSwitches[] = {"semi_auto", "original"};
// Settings::squads's names, in its order.
inline constexpr const char* kSquads[] = {"original", "complete"};
// Settings::ad_boards's names, in its order.
inline constexpr const char* kAdBoards[] = {"2006", "2005", "2002", "sega", "sonic"};
// Settings::draws's names, in its order.
inline constexpr const char* kDraws[] = {"original", "penalties", "golden_goal"};
// Virtua Striker 4's stadiums by their names in the settings file, by load
// slot (stage/stgNN with NN the slot plus one); "" for 16, a test stage.
inline constexpr const char* kStadiums[] = {
    "st_read",     "nou_esperanza", "sun_light",     "grand",       "rose_brick",   "velvet_road", "square_garden",
    "sky_arena",   "soleil_arene",  "century",       "original_1",  "original_1_roof", "original_2", "original_2_roof",
    "original_3",  "original_3_roof", "",            "wuerde_berg", "green_park"};
inline constexpr int kStadiumCount = static_cast<int>(sizeof(kStadiums) / sizeof(kStadiums[0]));
// The marker sizes offered (Settings::marker_size), in percent.
inline constexpr int kMarkerSizes[] = {100, 75, 50, 25};
// The match lengths offered (Settings::match_length), in percent.
inline constexpr int kMatchLengths[] = {100, 150, 200, 300, 400};

// The pixels to add on each side of the game's 640-pixel-wide picture for an
// aspect ratio (see gx::Frontend::set_widescreen), given the window's size
// in pixels for AspectRatio::Auto (0x0: none, so 4:3).
u32 widescreen_side(AspectRatio aspect, int window_width, int window_height);

// The internal resolution for a setting: `setting` itself, or for 0 the
// smallest scale whose picture is at least as tall as the window.
u32 internal_scale(u32 setting, int window_height, bool supersampling = false, u32 max_auto = 8);

}  // namespace app
