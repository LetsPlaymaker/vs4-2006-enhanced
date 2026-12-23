// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/settings.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <utility>

#include "os/atomic_file.h"

#define TOML_EXCEPTIONS 0
#include <toml.hpp>

namespace app {

namespace {

struct AspectInfo {
  AspectRatio aspect;
  const char* name;
  double ratio;  // width / height; 0 for the window's
};
constexpr AspectInfo kAspects[] = {
    {AspectRatio::Auto, "auto", 0.0},           {AspectRatio::Original, "4:3", 4.0 / 3.0},
    {AspectRatio::Wide16x9, "16:9", 16.0 / 9.0}, {AspectRatio::Wide16x10, "16:10", 16.0 / 10.0},
    {AspectRatio::Wide21x9, "21:9", 64.0 / 27.0},
};

// TOML string escaping for the few strings written (card names).
std::string quoted(const std::string& s) {
  std::string out = "\"";
  for (const char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    if (static_cast<unsigned char>(c) < 0x20) continue;
    out += c;
  }
  return out + "\"";
}


}  // namespace


const char* aspect_name(AspectRatio aspect) {
  for (const AspectInfo& a : kAspects)
    if (a.aspect == aspect) return a.name;
  return "auto";
}

bool parse_aspect(const std::string& name, AspectRatio* aspect) {
  for (const AspectInfo& a : kAspects) {
    if (name == a.name) {
      *aspect = a.aspect;
      return true;
    }
  }
  return false;
}

u32 widescreen_side(AspectRatio aspect, int window_width, int window_height) {
  double ratio = 4.0 / 3.0;
  for (const AspectInfo& a : kAspects)
    if (a.aspect == aspect) ratio = a.ratio;
  if (aspect == AspectRatio::Auto) {
    ratio = window_width > 0 && window_height > 0 ? static_cast<double>(window_width) / window_height : 4.0 / 3.0;
  }
  // The game's picture is 640x480 and 4:3, so its pixels are square: at
  // `ratio`, the picture is 480 * ratio pixels wide. Up to 32:9.
  ratio = std::min(ratio, 32.0 / 9.0);
  if (ratio <= 4.0 / 3.0 + 0.01) return 0;
  return static_cast<u32>(std::lround((480.0 * ratio - 640.0) / 2.0));
}

u32 internal_scale(u32 setting, int window_height, bool supersampling, u32 max_auto) {
  if (setting) return std::clamp(setting, 1u, 8u);
  if (window_height <= 0) return 1;
  // With supersampling, twice as fine as the window needs (up to 8x).
  const u32 needed = std::clamp(static_cast<u32>((window_height + 479) / 480), 1u, std::max(max_auto, 1u));
  return std::clamp(needed * (supersampling ? 2u : 1u), 1u, 8u);
}

bool load_settings(const std::string& path, Settings* settings, std::string* error) {
  std::ifstream f(os::utf8_path(path), std::ios::binary);
  if (!f) return true;  // defaults
  const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  return read_settings(text, path, settings, error);
}

bool read_settings(const std::string& text, const std::string& path, Settings* settings, std::string* error) {
  toml::parse_result parsed = toml::parse(text);
  if (!parsed) {
    const toml::source_position pos = parsed.error().source().begin;
    if (error) *error = path + ": line " + std::to_string(pos.line) + ": " + std::string(parsed.error().description());
    return false;
  }
  const toml::table& root = parsed.table();
  Settings s = *settings;
  std::string warnings;
  auto warn = [&](const std::string& what) { warnings += (warnings.empty() ? path + ": " : "; ") + what; };
  const auto video = root["video"];
  s.fullscreen = video["fullscreen"].value_or(s.fullscreen);
  if (const auto mode = video["window_mode"].value<std::string>()) {
    if (*mode == "borderless" || *mode == "fullscreen")
      s.window_mode = *mode == "fullscreen" ? WindowMode::Fullscreen : WindowMode::Borderless;
    else
      warn("unknown window_mode \"" + *mode + "\" (borderless or fullscreen)");
  }
  s.window_width = std::clamp(video["window_width"].value_or(s.window_width), 320, 16384);
  s.window_height = std::clamp(video["window_height"].value_or(s.window_height), 240, 16384);
  if (const auto aspect = video["aspect_ratio"].value<std::string>(); aspect && !parse_aspect(*aspect, &s.aspect))
    warn("unknown aspect_ratio \"" + *aspect + "\" (kept " + aspect_name(s.aspect) + ")");
  s.internal_resolution = static_cast<u32>(
      std::clamp(video["internal_resolution"].value_or(static_cast<int>(s.internal_resolution)), 0, 8));
  s.auto_resolution_limit = static_cast<u32>(
      std::clamp(video["auto_resolution_limit"].value_or(static_cast<int>(s.auto_resolution_limit)), 0, 8));
  s.adapted_to = video["adapted_to"].value_or(s.adapted_to);
  s.vsync = video["vsync"].value_or(s.vsync);
  // true, false or "auto" (on with a variable refresh rate)
  if (const auto pacing = video["even_pacing"].value<bool>()) s.even_pacing = *pacing ? Pacing::On : Pacing::Off;
  else if (const auto name = video["even_pacing"].value<std::string>()) {
    if (*name == "auto") s.even_pacing = Pacing::Auto;
    else warn("unknown even_pacing \"" + *name + "\" (true, false or \"auto\")");
  }
  s.match_refresh_rate = video["match_refresh_rate"].value_or(s.match_refresh_rate);
  if (const auto aa = video["antialiasing"].value<std::string>()) {
    if (*aa == "ssaa" || *aa == "off") s.supersampling = *aa == "ssaa";
    else warn("unknown antialiasing \"" + *aa + "\" (kept " + (s.supersampling ? "ssaa" : "off") + ")");
  }
  if (const auto af = video["anisotropy"].value<int>()) {
    int a = 1;
    while (a * 2 <= std::clamp(*af, 1, 16)) a *= 2;  // 1, 2, 4, 8 or 16
    s.anisotropy = static_cast<u32>(a);
  }
  s.volume = std::clamp(root["audio"]["volume"].value_or(s.volume), 0, 100);
  const auto game = root["game"];
  s.free_play = game["free_play"].value_or(s.free_play);
  s.edited_data = game["edited_data"].value_or(s.edited_data);
  if (const auto d = game["camera_distance"].value<double>())
    s.camera_distance = std::clamp(static_cast<int>(std::lround(*d * 20.0)) * 5, 100, kMaxCameraDistance);
  if (const auto limits = game["time_limits"].value<std::string>()) {
    if (*limits == "original" || *limits == "off") s.time_limits = *limits == "original";
    else warn("unknown time_limits \"" + *limits + "\" (original or off)");
  }
  if (const auto length = game["match_length"].value<double>()) {
    // The nearest of the lengths offered.
    const int percent = static_cast<int>(std::lround(*length * 100.0));
    int nearest = kMatchLengths[0];
    for (const int l : kMatchLengths)
      if (std::abs(l - percent) < std::abs(nearest - percent)) nearest = l;
    s.match_length = nearest;
  }
  if (const auto size = game["marker_size"].value<int64_t>()) {
    // The nearest of the sizes offered.
    int nearest = kMarkerSizes[0];
    for (const int m : kMarkerSizes)
      if (std::abs(m - *size) < std::abs(nearest - *size)) nearest = m;
    s.marker_size = nearest;
  }
  if (const auto replay = game["goal_replay"].value<std::string>()) {
    if (*replay == "original" || *replay == "best") s.best_replays = *replay == "best";
    else warn("unknown goal_replay \"" + *replay + "\" (original or best)");
  }
  s.ball_trail = game["ball_trail"].value_or(s.ball_trail);
  s.replay_videos = game["replay_videos"].value_or(s.replay_videos);
  s.hud_names = game["show_names"].value_or(s.hud_names);
  s.hud_tactics = game["show_tactics"].value_or(s.hud_tactics);
  s.hud_radar = game["show_radar"].value_or(s.hud_radar);
  s.hud_scoreboard = game["show_scoreboard"].value_or(s.hud_scoreboard);
  s.hud_markers = game["show_markers"].value_or(s.hud_markers);
  s.hud_gauge = game["show_gauge"].value_or(s.hud_gauge);
  if (const auto hints = game["button_hints"].value<std::string>()) {
    if (*hints == "on" || *hints == "off") s.button_hints = *hints == "on";
    else warn("unknown button_hints \"" + *hints + "\" (on or off)");
  } else {
    s.button_hints = game["button_hints"].value_or(s.button_hints);
  }
  s.shirt_names = game["shirt_names"].value_or(s.shirt_names);
  if (const auto music = game["music"].value<std::string>()) {
    const auto it = std::find(std::begin(kMusics), std::end(kMusics), *music);
    if (it != std::end(kMusics)) s.music = static_cast<int>(it - std::begin(kMusics));
    else warn("unknown music \"" + *music + "\" (2006, 2005 or 2002)");
  } else if (const auto year = game["music"].value<int64_t>()) {
    const std::string name = std::to_string(*year);
    const auto it = std::find(std::begin(kMusics), std::end(kMusics), name);
    if (it != std::end(kMusics)) s.music = static_cast<int>(it - std::begin(kMusics));
    else warn("unknown music " + name + " (2006, 2005 or 2002)");
  } else if (const auto old = game["music_2005"].value<bool>()) {
    s.music = *old ? 1 : 0;  // before v1.3: a switch for 2005's
  }
  if (const auto half = game["half_time_music"].value<std::string>()) {
    if (*half == "original" || *half == "2002") s.half_time_music = *half == "2002" ? 1 : 0;
    else warn("unknown half_time_music \"" + *half + "\" (original or 2002)");
  } else if (const auto year = game["half_time_music"].value<int64_t>()) {
    if (*year == 2002) s.half_time_music = 1;
    else warn("unknown half_time_music " + std::to_string(*year) + " (original or 2002)");
  }
  if (const auto boards = game["ad_boards"].value<std::string>()) {
    const auto it = std::find(std::begin(kAdBoards), std::end(kAdBoards), *boards);
    if (it != std::end(kAdBoards)) s.ad_boards = static_cast<int>(it - std::begin(kAdBoards));
    else warn("unknown ad_boards \"" + *boards + "\" (2006, 2005, 2002, sega or sonic)");
  } else if (const auto year = game["ad_boards"].value<int64_t>()) {
    const std::string name = std::to_string(*year);
    const auto it = std::find(std::begin(kAdBoards), std::end(kAdBoards), name);
    if (it != std::end(kAdBoards)) s.ad_boards = static_cast<int>(it - std::begin(kAdBoards));
    else warn("unknown ad_boards " + name + " (2006, 2005, 2002, sega or sonic)");
  }
  if (const auto keeper = game["com_keeper"].value<std::string>()) {
    const auto it = std::find(std::begin(kComKeepers), std::end(kComKeepers), *keeper);
    if (it != std::end(kComKeepers)) s.com_keeper = static_cast<int>(it - std::begin(kComKeepers));
    else warn("unknown com_keeper \"" + *keeper + "\" (original, weak, average, strong or superb)");
  }
  if (const auto clock = game["match_clock"].value<std::string>()) {
    const auto it = std::find(std::begin(kMatchClocks), std::end(kMatchClocks), *clock);
    if (it != std::end(kMatchClocks)) s.match_clock = static_cast<int>(it - std::begin(kMatchClocks));
    else warn("unknown match_clock \"" + *clock + "\" (original or football)");
  }
  if (const auto subs = game["substitutions"].value<std::string>()) {
    const auto it = std::find(std::begin(kSubstitutions), std::end(kSubstitutions), *subs);
    if (it != std::end(kSubstitutions)) s.substitutions = static_cast<int>(it - std::begin(kSubstitutions));
    else warn("unknown substitutions \"" + *subs + "\" (original or five)");
  }
  if (const auto line_up = game["line_up"].value<std::string>()) {
    const auto it = std::find(std::begin(kLineUps), std::end(kLineUps), *line_up);
    if (it != std::end(kLineUps)) s.line_up = static_cast<int>(it - std::begin(kLineUps));
    else warn("unknown line_up \"" + *line_up + "\" (auto or start)");
  }
  if (const auto change = game["player_switch"].value<std::string>()) {
    const auto it = std::find(std::begin(kPlayerSwitches), std::end(kPlayerSwitches), *change);
    if (it != std::end(kPlayerSwitches)) s.player_switch = static_cast<int>(it - std::begin(kPlayerSwitches));
    else warn("unknown player_switch \"" + *change + "\" (semi_auto or original)");
  }
  s.action_buffer = game["action_buffer"].value_or(s.action_buffer);
  if (const auto squads = game["squads"].value<std::string>()) {
    const auto it = std::find(std::begin(kSquads), std::end(kSquads), *squads);
    if (it != std::end(kSquads)) s.squads = static_cast<int>(it - std::begin(kSquads));
    else warn("unknown squads \"" + *squads + "\" (original or complete)");
  }
  s.extra_buttons = game["extra_buttons"].value_or(s.extra_buttons);
  s.offside = game["offside"].value_or(s.offside);
  if (const auto level = game["com_level"].value<std::string>()) {
    if (*level == "auto") s.com_level = -1;
    else warn("unknown com_level \"" + *level + "\" (\"auto\" or 0 to 4)");
  } else if (const auto level = game["com_level"].value<int64_t>()) {
    if (*level >= 0 && *level <= 4) s.com_level = static_cast<int>(*level);
    else warn("unknown com_level " + std::to_string(*level) + " (\"auto\" or 0 to 4)");
  }
  if (const auto draws = game["draws"].value<std::string>()) {
    const auto it = std::find(std::begin(kDraws), std::end(kDraws), *draws);
    if (it != std::end(kDraws)) s.draws = static_cast<int>(it - std::begin(kDraws));
    else warn("unknown draws \"" + *draws + "\" (original, penalties or golden_goal)");
  }
  if (const auto stadium = game["stadium"].value<std::string>()) {
    if (*stadium == "original") s.stadium = -1;
    else if (*stadium == "random") s.stadium = -2;
    else {
      const auto it = std::find_if(std::begin(kStadiums), std::end(kStadiums),
                                   [&](const char* name) { return *name && *stadium == name; });
      if (it != std::end(kStadiums)) s.stadium = static_cast<int>(it - std::begin(kStadiums));
      else warn("unknown stadium \"" + *stadium + "\" (original, random or a stadium's name)");
    }
  }
  if (const auto time = game["time_of_day"].value<std::string>()) {
    const auto it = std::find(std::begin(kTimesOfDay), std::end(kTimesOfDay), *time);
    if (it != std::end(kTimesOfDay)) s.time_of_day = static_cast<int>(it - std::begin(kTimesOfDay));
    else warn("unknown time_of_day \"" + *time + "\" (clock, day, evening or night)");
  }
  if (const auto ball = game["ball"].value<std::string>()) {
    const auto it = std::find(std::begin(kBalls), std::end(kBalls), *ball);
    if (it != std::end(kBalls)) s.ball = static_cast<int>(it - std::begin(kBalls));
    else warn("unknown ball \"" + *ball + "\" (kept " + kBalls[s.ball] + ")");
  }
  s.pause_in_menu = game["pause_in_menu"].value_or(s.pause_in_menu);
  s.pause_in_background = game["pause_in_background"].value_or(s.pause_in_background);
  s.first_run_hint = game["first_run_hint"].value_or(s.first_run_hint);
  const auto link = root["link"];
  s.cabinet = std::clamp(link["cabinet"].value_or(s.cabinet), 0, 4);
  s.lan = link["lan"].value_or(s.lan);
  s.link_port = std::clamp(link["port"].value_or(s.link_port), 1024, 65535 - 40);
  *settings = std::move(s);
  if (error) *error = warnings;
  return true;
}

bool save_settings(const std::string& path, const Settings& s, std::string* error, const SettingsParts& parts) {
  const std::string text = settings_text(s, parts);
  return os::write_file_atomically(path, text.data(), text.size(), error);
}

std::string settings_text(const Settings& s, const SettingsParts& parts) {
  std::ostringstream out;
  out << "# VS4 v.2006 Enhanced settings. The menu (Esc) changes them too.\n"
         "\n"
         "[video]\n"
         "fullscreen = "
      << (s.fullscreen ? "true" : "false")
      << "\n"
         "# Full screen as \"borderless\" (a window over the whole display, at the desktop's refresh\n"
         "# rate) or \"fullscreen\" (the display to the game, at a refresh rate of its own).\n"
         "window_mode = "
      << (s.window_mode == WindowMode::Fullscreen ? "\"fullscreen\"" : "\"borderless\"")
      << "\n"
         "# The window's size when not fullscreen, at 100% display scale (it grows with the scale).\n"
         "window_width = "
      << s.window_width << "\nwindow_height = " << s.window_height
      << "\n"
         "# \"auto\" (the window's shape), \"4:3\", \"16:9\", \"16:10\" or \"21:9\".\n"
         "aspect_ratio = \""
      << aspect_name(s.aspect)
      << "\"\n"
         "# 1 to 8 times the game's 640x528, or 0 to match the window's size.\n"
         "internal_resolution = "
      << s.internal_resolution
      << "\n# The highest resolution Auto chooses on this computer (0: no limit). The game lowers\n"
         "# it by itself when the graphics card does not keep up; set 0 to measure again.\n"
         "auto_resolution_limit = "
      << s.auto_resolution_limit
      << "\n# The computer these settings were made for (its graphics card and the estimate's revision,\n"
         "# or \"Steam Deck\"). On another one the game adapts them at start: the preset (Recommended,\n"
         "# Steam Deck) and Auto's limit.\n"
         "adapted_to = "
      << quoted(s.adapted_to) << "\nvsync = " << (s.vsync ? "true" : "false")
      << "\n"
         "# Show each frame on the game's own 60 Hz tick, as the cabinet's display does: evenly\n"
         "# spaced frames (smoother with FreeSync or G-Sync), about half a frame later.\n"
         "# \"auto\": when the display is found to refresh at a variable rate.\n"
         "even_pacing = "
      << (s.even_pacing == Pacing::Auto ? "\"auto\"" : s.even_pacing == Pacing::On ? "true" : "false")
      << "\n"
         "# Without FreeSync/G-Sync, a display whose refresh rate is no multiple of 60 Hz (144 Hz)\n"
         "# runs at 120 or 60 Hz while the game does: in full screen mode (window_mode \"fullscreen\")\n"
         "# as that mode's rate, else as the desktop's (set back when the game ends).\n"
         "match_refresh_rate = "
      << (s.match_refresh_rate ? "true" : "false")
      << "\n"
         "# \"ssaa\": supersampling, the game drawn at twice the automatic internal resolution\n"
         "# and averaged down to the window (smoother edges, more work for the GPU), or \"off\".\n"
         "antialiasing = \""
      << (s.supersampling ? "ssaa" : "off")
      << "\"\n"
         "# Anisotropic filtering of the game's textures: 1 (off, as the cabinet), 2, 4, 8 or 16.\n"
         "anisotropy = "
      << s.anisotropy << "\n"
         "\n"
         "[audio]\n"
         "volume = "
      << s.volume
      << "  # percent\n"
         "\n"
         "[game]\n"
         "# Play without coins.\n"
         "free_play = "
      << (s.free_play ? "true" : "false") << "\n";
  if (parts.virtua_striker)
    out << "# Virtua Striker 4: the players' names from names_edited.toml in this folder (\"Edited data\").\n"
         "edited_data = "
      << (s.edited_data ? "true" : "false")
      << "\n"
         "# Virtua Striker 4: how much more of the pitch the match's side camera shows, 1.00 (the game's)\n"
         "# to 2.00.\n"
         "camera_distance = "
      << s.camera_distance / 100 << "." << (s.camera_distance % 100 < 10 ? "0" : "") << s.camera_distance % 100
      << "\n"
         "# Virtua Striker 4: the matches' ball: \"original\" (the game's choice), \"teamgeist\", \"f50\",\n"
         "# \"telstar\", \"telstar_inv\" (white with black spots), \"pelias2\", \"pelias\", \"fevernova\" or \"roteiro\".\n"
         "ball = \""
      << kBalls[std::clamp(s.ball, 0, kBallCount - 1)]
      << "\"\n"
         "# Virtua Striker 4: the time limits of the screens where you choose (team, players, continue)\n"
         "# and of your set pieces:\n"
         "# \"original\", or \"off\" (they wait until you confirm, or take the set piece).\n"
         "time_limits = "
      << (s.time_limits ? "\"original\"" : "\"off\"")
      << "\n"
         "# Virtua Striker 4: how long a match lasts, times the test menu's TIME SET: 1.0, 1.5, 2.0, 3.0 or 4.0.\n"
         "match_length = "
      << s.match_length / 100 << "." << s.match_length % 100 / 10
      << "\n"
         "# Virtua Striker 4: the matches' time of day: \"clock\" (the game's choice by the computer's clock),\n"
         "# \"day\", \"evening\" or \"night\".\n"
         "time_of_day = \""
      << kTimesOfDay[std::clamp(s.time_of_day, 0, 3)]
      << "\"\n"
         "# Virtua Striker 4: the size of the markers over the players, in percent: 100, 75, 50 or 25.\n"
         "marker_size = "
      << s.marker_size << "\n"
         "# Virtua Striker 4: the replay after a goal: \"original\" (the game's choice) or \"best\" (always the\n"
         "# long one, the goal shown up to three times).\n"
         "goal_replay = "
      << (s.best_replays ? "\"best\"" : "\"original\"") << "\n"
         "# Virtua Striker 4: the ball's trail in the replay of the day's best goal (true: as the game draws it).\n"
         "ball_trail = "
      << (s.ball_trail ? "true" : "false") << "\n"
         "# Virtua Striker 4: replays' videos (true: while a replay plays, D-pad down or the cursor key down\n"
         "# saves it as an MP4 in the videos folder, with its sound).\n"
         "replay_videos = "
      << (s.replay_videos ? "true" : "false") << "\n"
         "# Virtua Striker 4: the match display's parts (true: shown, as the game has them): the players'\n"
         "# names along the foot, the tactics and formations, the radar, the scoreboard (score and clock).\n"
         "show_names = "
      << (s.hud_names ? "true" : "false") << "\n"
         "show_tactics = "
      << (s.hud_tactics ? "true" : "false") << "\n"
         "show_radar = "
      << (s.hud_radar ? "true" : "false") << "\n"
         "show_scoreboard = "
      << (s.hud_scoreboard ? "true" : "false") << "\n"
         "# ... the markers over the players (P1, P2, COM), the power gauge over a name (a kick's power).\n"
         "show_markers = "
      << (s.hud_markers ? "true" : "false") << "\n"
         "show_gauge = "
      << (s.hud_gauge ? "true" : "false") << "\n"
         "# Virtua Striker 4: the panel showing which button does what at a set piece: \"on\" or \"off\"\n"
         "# (the seconds to choose stay).\n"
         "button_hints = "
        << (s.button_hints ? "\"on\"" : "\"off\"") << "\n"
           "# Virtua Striker 4: each player's name on his back in place of the country (false: the country).\n"
           "shirt_names = "
        << (s.shirt_names ? "true" : "false") << "\n"
           "# Virtua Striker 4: the music: \"2006\" (the game's own), \"2005\" (the title's and team select's of\n"
           "# its 2005 release, from a Rev A image beside the game's) or \"2002\" (Virtua Striker 2002's, from its\n"
           "# image beside the game's).\n"
           "music = \""
        << kMusics[std::clamp(s.music, 0, 2)]
        << "\"\n"
           "# Virtua Striker 4: the half time's music: \"original\" (the game's) or \"2002\" (Virtua Striker\n"
           "# 2002's for a lead or for a deficit, by the score; from its image beside the game's).\n"
           "half_time_music = "
        << (s.half_time_music == 1 ? "\"2002\"" : "\"original\"")
        << "\n"
           "# Virtua Striker 4: the advertising boards round the pitch: \"2006\" (the game's own), \"2005\" (its\n"
           "# 2005 release's, from a Rev A image beside the game's), \"2002\" (Virtua Striker 2002's), \"sega\"\n"
           "# (SEGA's alone) or \"sonic\" (Sonic Team's, Sonic and Phantasy Star Online). From the next start.\n"
           "ad_boards = \""
        << kAdBoards[std::clamp(s.ad_boards, 0, 4)]
        << "\"\n"
           "# Virtua Striker 4: the COM's strength in the Arcade Cup: \"auto\" (the game's own, from the test\n"
           "# menu's difficulty and the round) or a level of 0 (weakest) to 4.\n"
           "com_level = "
        << (s.com_level < 0 ? std::string("\"auto\"") : std::to_string(s.com_level)) << "\n"
        << "# Virtua Striker 4: the COM's goalkeeper: \"original\" (as the game has him) or \"weak\", \"average\",\n"
           "# \"strong\" (as the game's best) or \"superb\" (his goalkeeping set so in every match; the COM's\n"
           "# strength above steers its other players only).\n"
           "com_keeper = \""
        << kComKeepers[std::clamp(s.com_keeper, 0, 4)] << "\"\n"
        << "# Virtua Striker 4: the clock at the top: \"original\" (a half's time left, e.g. 01:30 down to\n"
           "# 00:00) or \"football\" (the first half 00:00 to 45:00, the second 45:00 to 90:00, added time\n"
           "# counting on; a goal's time as its minute, 21').\n"
           "match_clock = \""
        << kMatchClocks[std::clamp(s.match_clock, 0, 1)] << "\"\n"
        << "# Virtua Striker 4: substitutions in a match, each team: \"original\" (three, as the game's\n"
           "# half time allows them) or \"five\"; changes before the kick-off are free.\n"
           "substitutions = \""
        << kSubstitutions[std::clamp(s.substitutions, 0, 1)] << "\"\n"
        << "# Virtua Striker 4: the line-up before a match you play: \"auto\" (the LINE UP screen before\n"
           "# the match-up) or \"start\" (CHANGE PLAYERS only after Start during the walk-on).\n"
           "line_up = \""
        << kLineUps[std::clamp(s.line_up, 0, 1)] << "\"\n"
        << "# Virtua Striker 4: the change of the player you control: \"semi_auto\" (the game's choice,\n"
           "# but kept a moment, not switched back and forth) or \"original\" (as the game has it).\n"
           "player_switch = \""
        << kPlayerSwitches[std::clamp(s.player_switch, 0, 1)] << "\"\n"
        << "# Virtua Striker 4: a pass or shot pressed while your pass is on its way is kept for the\n"
           "# player it goes to (true), or lost as in the game (false).\n"
           "action_buffer = "
        << (s.action_buffer ? "true" : "false") << "\n"
        << "# Virtua Striker 4: the squads: \"original\" (eleven and five on the bench) or \"complete\"\n"
           "# (every player of the team's squad on the bench). From the next match.\n"
           "squads = \""
        << kSquads[std::clamp(s.squads, 0, 1)] << "\"\n"
        << "# Virtua Striker 4: the buttons the cabinet does not have (Switch player, with Short pass a one-two; Y: through pass, Keeper out) work\n"
           "# (true) or do nothing (false).\n"
           "extra_buttons = "
        << (s.extra_buttons ? "true" : "false") << "\n"
        << "# Virtua Striker 4: the offside rule: true (as the game has it) or false (never called).\n"
           "offside = "
        << (s.offside ? "true" : "false") << "\n"
        << "# Virtua Striker 4: a match drawn at the end, against the COM and for two players (not in the\n"
           "# league): \"original\" (as the test menu sets it; a new cabinet: a draw), \"penalties\" (a penalty\n"
           "# shoot-out) or \"golden_goal\" (extra time, two halves of a third of a half, the first goal\n"
           "# winning, then penalties).\n"
           "draws = \""
        << kDraws[std::clamp(s.draws, 0, 2)] << "\"\n"
        << "# Virtua Striker 4: the matches' stadium: \"original\" (the game's choice), \"random\" (another for each\n"
           "# match) or one: st_read, nou_esperanza, sun_light, grand, rose_brick, velvet_road, square_garden,\n"
           "# sky_arena, soleil_arene, century, wuerde_berg, green_park, original_1, original_1_roof, original_2,\n"
           "# original_2_roof, original_3, original_3_roof (the player card's own stadium, 3 sizes).\n"
           "stadium = \""
        << (s.stadium == -2                                                          ? "random"
            : s.stadium >= 0 && s.stadium < kStadiumCount && *kStadiums[s.stadium] ? kStadiums[s.stadium]
                                                                                    : "original")
        << "\"\n";
  out << "# Pause the game while the menu is open, and while its window is in the background.\n"
         "pause_in_menu = "
      << (s.pause_in_menu ? "true" : "false") << "\npause_in_background = " << (s.pause_in_background ? "true" : "false")
      << "\n";
  out << "# Show the hint about coins and the menu the next time the game starts.\n"
         "first_run_hint = "
      << (s.first_run_hint ? "true" : "false") << "\n";
  if (parts.link)
    out << "\n"
           "[link]\n"
           "# Linked cabinets: give each VS4 v.2006 Enhanced its own number, 1 to 4 (0 keeps the game's own setting).\n"
           "cabinet = "
        << s.cabinet
        << "\n"
           "# Also link with cabinets on other computers on the local network.\n"
           "lan = "
        << (s.lan ? "true" : "false")
        << "\n"
           "# The first of the 40 ports the link uses on this computer.\n"
           "port = "
        << s.link_port << "\n";
  return out.str();
}

bool set_setting(const std::string& assignment, Settings* settings, std::string* error) {
  auto trim = [](std::string t) {
    t.erase(0, t.find_first_not_of(" \t"));
    t.erase(t.find_last_not_of(" \t") + 1);
    return t;
  };
  const std::size_t eq = assignment.find('=');
  std::string key = trim(assignment.substr(0, eq)), section;
  const std::string value = eq == std::string::npos ? std::string() : trim(assignment.substr(eq + 1));
  if (eq == std::string::npos || key.empty() || value.empty()) {
    *error = "--set " + assignment + ": give KEY=VALUE, KEY a setting of the settings file";
    return false;
  }
  // The section: given (video.fullscreen), else the one the settings file has
  // the key in.
  if (const std::size_t dot = key.find('.'); dot != std::string::npos) {
    section = key.substr(0, dot);
    key = key.substr(dot + 1);
  }
  const toml::parse_result file = toml::parse(settings_text(*settings));
  std::string found;
  int count = 0;
  for (const auto& [name, node] : file.table()) {
    const toml::table* table = node.as_table();
    if (!table || !table->contains(key) || (!section.empty() && name.str() != section)) continue;
    found = std::string(name.str());
    ++count;
  }
  if (count == 0) {
    *error = "--set " + assignment + ": there is no setting " + (section.empty() ? key : section + "." + key);
    return false;
  }
  if (count > 1) {
    *error = "--set " + assignment + ": " + key + " is in more than one section; write SECTION." + key;
    return false;
  }
  // The value as the file has it: a TOML value (true, 1.5, "text"), or else a
  // word, taken as text (borderless).
  std::string line = key + " = " + value;
  if (!toml::parse(line)) line = key + " = " + quoted(value);
  Settings changed = *settings;
  std::string problem;
  if (!read_settings("[" + found + "]\n" + line + "\n", "--set " + assignment, &changed, &problem) ||
      !problem.empty()) {
    *error = problem;
    return false;
  }
  *settings = changed;
  return true;
}

}  // namespace app
