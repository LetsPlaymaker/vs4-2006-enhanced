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
  if (const auto hints = game["button_hints"].value<std::string>()) {
    if (*hints == "on" || *hints == "off") s.button_hints = *hints == "on";
    else warn("unknown button_hints \"" + *hints + "\" (on or off)");
  } else {
    s.button_hints = game["button_hints"].value_or(s.button_hints);
  }
  s.shirt_names = game["shirt_names"].value_or(s.shirt_names);
  s.music_2005 = game["music_2005"].value_or(s.music_2005);
  if (const auto level = game["com_level"].value<std::string>()) {
    if (*level == "auto") s.com_level = -1;
    else warn("unknown com_level \"" + *level + "\" (\"auto\" or 0 to 4)");
  } else if (const auto level = game["com_level"].value<int64_t>()) {
    if (*level >= 0 && *level <= 4) s.com_level = static_cast<int>(*level);
    else warn("unknown com_level " + std::to_string(*level) + " (\"auto\" or 0 to 4)");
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
      << "\n# The computer these settings were made for (its graphics card, or \"Steam Deck\"). On another\n"
         "# one the game adapts them at start: the preset (Recommended, Steam Deck) and Auto's limit.\n"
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
         "# \"telstar\", \"pelias2\", \"pelias\", \"fevernova\" or \"roteiro\".\n"
         "ball = \""
      << kBalls[std::clamp(s.ball, 0, kBallCount - 1)]
      << "\"\n"
         "# Virtua Striker 4: the time limits of the screens where you choose (team, players, continue)\n"
         "# and of your set pieces:\n"
         "# \"original\", or \"off\" (they wait until you confirm, or take the set piece).\n"
         "time_limits = "
      << (s.time_limits ? "\"original\"" : "\"off\"")
      << "\n"
         "# Virtua Striker 4: how long a match lasts, times the test menu's TIME SET: 1.0, 1.5, 2.0 or 3.0.\n"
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
         "# Virtua Striker 4: the panel showing which button does what at a set piece: \"on\" or \"off\"\n"
         "# (the seconds to choose stay).\n"
         "button_hints = "
        << (s.button_hints ? "\"on\"" : "\"off\"") << "\n"
           "# Virtua Striker 4: each player's name on his back in place of the country (false: the country).\n"
           "shirt_names = "
        << (s.shirt_names ? "true" : "false") << "\n"
           "# Virtua Striker 4: the title's and team select's music of its 2005 release (from a Rev A image\n"
           "# beside the game's; without one, false is all there is).\n"
           "music_2005 = "
        << (s.music_2005 ? "true" : "false")
        << "\n"
           "# Virtua Striker 4: the COM's strength in the Arcade Cup: \"auto\" (the game's own, from the test\n"
           "# menu's difficulty and the round) or a level of 0 (weakest) to 4.\n"
           "com_level = "
        << (s.com_level < 0 ? std::string("\"auto\"") : std::to_string(s.com_level)) << "\n";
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
