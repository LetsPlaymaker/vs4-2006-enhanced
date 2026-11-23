// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/presets.h"

namespace app {

namespace {

// What a preset sets. Change the values here (and nowhere else).
struct PresetValues {
  AspectRatio aspect;
  u32 internal_resolution;  // 0: Auto
  u32 anisotropy;
  bool supersampling;
  bool free_play;
  bool time_limits;
  bool edited_data;
  int ball;             // 0: the game's own
  int camera_distance;  // percent
  int match_length;     // percent
  int time_of_day;      // Settings::time_of_day
  int marker_size;      // percent
  bool best_replays;
  bool ball_trail;
  bool button_hints;
  bool shirt_names;
  bool music_2005;
  int com_level;  // Settings::com_level
  WindowMode window_mode;  // set with full_screen only, not telling presets apart
  bool full_screen;  // set when chosen; not part of telling presets apart (the window can change any time)
};

// As at the cabinet: 4:3, the cabinet's resolution, coins, the game's names,
// ball, camera and time limits.
constexpr PresetValues kOriginal = {
    .aspect = AspectRatio::Original,
    .internal_resolution = 1,
    .anisotropy = 1,
    .supersampling = false,
    .free_play = false,
    .time_limits = true,
    .edited_data = false,
    .ball = 0,
    .camera_distance = 100,
    .match_length = 100,
    .time_of_day = 0,
    .marker_size = 100,
    .best_replays = false,
    .ball_trail = true,
    .button_hints = true,
    .shirt_names = false,
    .music_2005 = false,
    .com_level = -1,
    .window_mode = WindowMode::Borderless,
    .full_screen = false,
};

// For a PC: the window's shape (widescreen), the resolution it needs
// (Game::max_auto_scale), sharp textures, no coins, screens that wait,
// the player's names, matches twice as long, more of the pitch in view,
// smaller markers over the players, no button hints at set pieces (the
// seconds to choose stay), full screen (exclusive: the smoothest). Supersampling stays off until it is
// known which graphics cards keep up with it.
constexpr PresetValues kRecommended = {
    .aspect = AspectRatio::Auto,
    .internal_resolution = 0,
    .anisotropy = 16,
    .supersampling = false,
    .free_play = true,
    .time_limits = false,
    .edited_data = true,
    .ball = 0,
    .camera_distance = 175,
    .match_length = 200,
    .time_of_day = 0,
    .marker_size = 50,
    .best_replays = true,
    .ball_trail = true,
    .button_hints = false,
    .shirt_names = true,
    .music_2005 = false,
    .com_level = -1,
    .window_mode = WindowMode::Fullscreen,
    .full_screen = true,
};

const PresetValues* values(Preset preset) {
  switch (preset) {
    case Preset::Recommended: return &kRecommended;
    case Preset::Original: return &kOriginal;
    case Preset::Custom: break;
  }
  return nullptr;
}

bool has(const Settings& s, const PresetValues& v) {
  return s.aspect == v.aspect && s.internal_resolution == v.internal_resolution && s.anisotropy == v.anisotropy &&
         s.supersampling == v.supersampling && s.free_play == v.free_play && s.time_limits == v.time_limits &&
         s.edited_data == v.edited_data && s.ball == v.ball && s.camera_distance == v.camera_distance &&
         s.match_length == v.match_length && s.time_of_day == v.time_of_day &&
         s.marker_size == v.marker_size && s.best_replays == v.best_replays &&
         s.ball_trail == v.ball_trail && s.button_hints == v.button_hints &&
         s.shirt_names == v.shirt_names && s.music_2005 == v.music_2005 && s.com_level == v.com_level;
}

}  // namespace

void apply_preset(Preset preset, Settings* s) {
  const PresetValues* v = values(preset);
  if (!v) return;
  s->aspect = v->aspect;
  s->internal_resolution = v->internal_resolution;
  s->anisotropy = v->anisotropy;
  s->supersampling = v->supersampling;
  s->free_play = v->free_play;
  s->time_limits = v->time_limits;
  s->edited_data = v->edited_data;
  s->ball = v->ball;
  s->camera_distance = v->camera_distance;
  s->match_length = v->match_length;
  s->time_of_day = v->time_of_day;
  s->marker_size = v->marker_size;
  s->best_replays = v->best_replays;
  s->ball_trail = v->ball_trail;
  s->button_hints = v->button_hints;
  s->shirt_names = v->shirt_names;
  s->music_2005 = v->music_2005;
  s->com_level = v->com_level;
  s->fullscreen = v->full_screen;
  if (v->full_screen) s->window_mode = v->window_mode;  // a window keeps the player's
}

Preset preset_of(const Settings& s) {
  for (Preset p : {Preset::Recommended, Preset::Original})
    if (has(s, *values(p))) return p;
  return Preset::Custom;
}

}  // namespace app
