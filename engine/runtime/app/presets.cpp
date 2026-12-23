// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/presets.h"

#include <algorithm>
#include <cctype>
#include <cmath>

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
  int music;  // Settings::music
  int half_time_music;
  int ad_boards;  // Settings::ad_boards
  int com_level;  // Settings::com_level
  int com_keeper;  // Settings::com_keeper
  int match_clock;  // Settings::match_clock
  int substitutions;  // Settings::substitutions
  int line_up;        // Settings::line_up
  int player_switch;  // Settings::player_switch
  bool action_buffer;
  bool extra_buttons;
  int squads;         // Settings::squads
  bool offside;       // Settings::offside
  int draws;      // Settings::draws
  int stadium;    // Settings::stadium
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
    .music = 0,
    .half_time_music = 0,
    .ad_boards = 0,
    .com_level = -1,
    .com_keeper = 0,
    .match_clock = 0,
    .substitutions = 0,
    .line_up = 1,
    .player_switch = 1,
    .action_buffer = false,
    .extra_buttons = false,
    .squads = 0,
    .offside = true,
    .draws = 0,
    .stadium = -1,
    .window_mode = WindowMode::Borderless,
    .full_screen = false,
};

// For a PC: the window's shape (widescreen), the resolution it needs
// (Game::max_auto_scale), sharp textures, no coins, screens that wait,
// the player's names, matches twice as long, more of the pitch in view,
// smaller markers over the players, every player of a squad on the bench,
// no button hints at set pieces (the
// seconds to choose stay), a draw decided by a golden goal and penalties, full screen (exclusive: the smoothest). Supersampling stays off until it is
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
    .music = 0,
    .half_time_music = 0,
    .ad_boards = 0,
    .com_level = -1,
    .com_keeper = 0,
    .match_clock = 1,
    .substitutions = 0,
    .line_up = 0,
    .player_switch = 0,
    .action_buffer = true,
    .extra_buttons = true,
    .squads = 1,
    .offside = true,
    .draws = 2,
    .stadium = -1,
    .window_mode = WindowMode::Fullscreen,
    .full_screen = true,
};

// For a Steam Deck (1280x800, its graphics built in): Recommended's game
// settings, with what keeps 60 fps there: Auto up to 2x (this_pc: lowered
// to 1x if frames are missed), 4x anisotropic filtering, and full screen as
// a borderless window (gamescope shows it; it has no modes of its own).
constexpr PresetValues kSteamDeck = [] {
  PresetValues v = kRecommended;
  v.anisotropy = 4;
  v.window_mode = WindowMode::Borderless;
  return v;
}();

const PresetValues* values(Preset preset) {
  switch (preset) {
    case Preset::Recommended: return &kRecommended;
    case Preset::Original: return &kOriginal;
    case Preset::SteamDeck: return &kSteamDeck;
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
         s.shirt_names == v.shirt_names && s.music == v.music && s.half_time_music == v.half_time_music &&
         s.ad_boards == v.ad_boards && s.com_level == v.com_level && s.com_keeper == v.com_keeper &&
         s.match_clock == v.match_clock && s.substitutions == v.substitutions &&
         s.line_up == v.line_up && s.player_switch == v.player_switch && s.action_buffer == v.action_buffer && s.extra_buttons == v.extra_buttons && s.squads == v.squads && s.offside == v.offside &&
         s.draws == v.draws && s.stadium == v.stadium;
}

// The settings of what happens on the pitch (the menus' Gameplay page).
bool has_gameplay(const Settings& s, const PresetValues& v) {
  return s.player_switch == v.player_switch && s.action_buffer == v.action_buffer && s.extra_buttons == v.extra_buttons &&
         s.time_limits == v.time_limits && s.offside == v.offside && s.camera_distance == v.camera_distance &&
         s.marker_size == v.marker_size && s.button_hints == v.button_hints;
}

}  // namespace

Preset gameplay_of(const Settings& s) {
  for (Preset p : {Preset::Recommended, Preset::Original})
    if (has_gameplay(s, *values(p))) return p;
  return Preset::Custom;
}

void apply_gameplay(Preset preset, Settings* s) {
  const PresetValues* v = values(preset);
  if (!v) return;
  s->player_switch = v->player_switch;
  s->action_buffer = v->action_buffer;
  s->extra_buttons = v->extra_buttons;
  s->time_limits = v->time_limits;
  s->offside = v->offside;
  s->camera_distance = v->camera_distance;
  s->marker_size = v->marker_size;
  s->button_hints = v->button_hints;
}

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
  s->music = v->music;
  s->half_time_music = v->half_time_music;
  s->ad_boards = v->ad_boards;
  s->com_level = v->com_level;
  s->com_keeper = v->com_keeper;
  s->match_clock = v->match_clock;
  s->substitutions = v->substitutions;
  s->line_up = v->line_up;
  s->player_switch = v->player_switch;
  s->action_buffer = v->action_buffer;
  s->extra_buttons = v->extra_buttons;
  s->squads = v->squads;
  s->offside = v->offside;
  s->draws = v->draws;
  s->stadium = v->stadium;
  s->fullscreen = v->full_screen;
  if (v->full_screen) s->window_mode = v->window_mode;  // a window keeps the player's
}

const char* preset_name(Preset preset) {
  switch (preset) {
    case Preset::Recommended: return "Recommended";
    case Preset::Original: return "Original";
    case Preset::SteamDeck: return "Steam Deck";
    case Preset::Custom: break;
  }
  return "Custom";
}

Preset preset_of(const Settings& s) {
  for (Preset p : {Preset::Recommended, Preset::Original, Preset::SteamDeck})
    if (has(s, *values(p))) return p;
  return Preset::Custom;
}

}  // namespace app

namespace app {

namespace {

// Graphics cards by name (lower case, the first match counts, so the longer
// names first), as fast as an RTX 3060 = 100: public benchmarks' rough
// relative frame rates, which for this game's fragment work hold well enough,
// except for the RTX 50 cards: this game's pixels are mostly integer
// arithmetic (the TEV stages, bit-exact), which those do on every shader
// unit. Measured (night scene, 8x, no frame cap): RTX 3060 ~21 ms a frame,
// RTX 5070 Ti 6.1 ms, 345 rather than the benchmarks' 210; the other RTX 50
// cards by the same factor (1.64).
struct CardScore {
  const char* name;
  int score;
};
constexpr CardScore kCards[] = {
    // NVIDIA
    {"rtx 5090", 625}, {"rtx 5080", 425}, {"rtx 5070 ti", 345}, {"rtx 5070", 270}, {"rtx 5060 ti", 215},
    {"rtx 5060", 190}, {"rtx 5050", 140},
    {"rtx 4090", 300}, {"rtx 4080", 230}, {"rtx 4070 ti", 180}, {"rtx 4070", 150}, {"rtx 4060 ti", 120},
    {"rtx 4060", 105}, {"rtx 4050", 80},
    {"rtx 3090", 190}, {"rtx 3080 ti", 180}, {"rtx 3080", 170}, {"rtx 3070 ti", 140}, {"rtx 3070", 130},
    {"rtx 3060 ti", 115}, {"rtx 3060", 100}, {"rtx 3050", 70},
    {"rtx 2080 ti", 145}, {"rtx 2080 super", 125}, {"rtx 2080", 115}, {"rtx 2070 super", 110}, {"rtx 2070", 95},
    {"rtx 2060 super", 90}, {"rtx 2060", 80},
    {"gtx 1660 ti", 70}, {"gtx 1660 super", 68}, {"gtx 1660", 62}, {"gtx 1650 super", 50}, {"gtx 1650", 40},
    {"gtx 1080 ti", 105}, {"gtx 1080", 85}, {"gtx 1070 ti", 75}, {"gtx 1070", 70}, {"gtx 1060", 50},
    {"gtx 1050 ti", 33}, {"gtx 1050", 27}, {"gtx 980 ti", 55}, {"gtx 980", 45}, {"gtx 970", 40}, {"gtx 960", 27},
    // AMD
    {"rx 9070 xt", 220}, {"rx 9070", 190}, {"rx 9060 xt", 120},
    {"rx 7900 xtx", 230}, {"rx 7900 xt", 200}, {"rx 7900 gre", 170}, {"rx 7800 xt", 160}, {"rx 7700 xt", 135},
    {"rx 7600", 95},
    {"rx 6950 xt", 185}, {"rx 6900 xt", 180}, {"rx 6800 xt", 170}, {"rx 6800", 150}, {"rx 6750 xt", 125},
    {"rx 6700 xt", 120}, {"rx 6700", 110}, {"rx 6650 xt", 100}, {"rx 6600 xt", 100}, {"rx 6600", 90},
    {"rx 6500 xt", 45}, {"rx 6400", 35},
    {"rx 5700 xt", 90}, {"rx 5700", 80}, {"rx 5600 xt", 75}, {"rx 5500 xt", 50},
    {"rx 590", 48}, {"rx 580", 45}, {"rx 570", 38}, {"rx 480", 42}, {"rx 470", 36}, {"vega 64", 70}, {"vega 56", 62},
    // AMD built into the processor (the Steam Deck: kSteamDeckCard)
    {"890m", 35}, {"880m", 30}, {"780m", 30}, {"760m", 25}, {"680m", 25}, {"660m", 18},
    {"vega 8", 10}, {"vega 7", 9}, {"vega 6", 8},
    // Intel
    {"arc b580", 110}, {"arc b570", 95}, {"arc a770", 95}, {"arc a750", 85}, {"arc a580", 70}, {"arc a380", 35},
    {"arc a310", 25}, {"arc 140v", 30}, {"arc 130v", 25}, {"arc graphics", 22}, {"iris xe", 15}, {"uhd", 8},
};

// The Steam Deck's graphics (Van Gogh, the OLED's too) by the names
// Windows' driver and Proton (RADV) give it: "AMD Custom GPU 0405" (LCD),
// "AMD Custom GPU 0932" (OLED), "... (RADV VANGOGH)".
constexpr const char* kSteamDeckCards[] = {"custom gpu 0405", "custom gpu 0932", "vangogh", "van gogh", "sephiroth"};
constexpr int kSteamDeckScore = 26;  // Auto up to 2x

}  // namespace

PcEstimate estimate_pc(const std::string& card, u64 dedicated_memory, bool integrated, bool steam_deck) {
  std::string lower = card;
  for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  PcEstimate e;
  for (const char* name : kSteamDeckCards)
    if (lower.find(name) != std::string::npos) steam_deck = true;
  e.steam_deck = steam_deck;
  if (steam_deck) e.score = kSteamDeckScore;
  for (const CardScore& k : kCards) {
    if (e.score) break;
    if (lower.find(k.name) != std::string::npos) {
      e.score = k.score;
      break;
    }
  }
  if (!e.score) {
    // Unknown: by its memory (cards with more are mostly faster ones).
    const u64 gb = dedicated_memory >> 30;
    e.score = integrated ? 10 : gb >= 16 ? 160 : gb >= 12 ? 120 : gb >= 8 ? 90 : gb >= 6 ? 70 : gb >= 4 ? 40 : 25;
  }
  // The highest scale whose frame the card draws in ~6.5 ms (of 16.7): the
  // pixels (the work) grow with the square of the scale, and an RTX 3060
  // (100) needs ~21 ms at 8x, so 8x from a score of 330. An RTX 3060 gets 4x
  // (5x, 8 ms, dropped a few frames in play by the touchline at night), an
  // RTX 2060 3x, an RTX 5070 Ti (6.1 ms at 8x, measured) 8x.
  const double scale = 8.0 * std::sqrt(static_cast<double>(e.score) / 330.0);
  const u32 limit = static_cast<u32>(std::clamp(scale, 1.0, 8.0));
  e.auto_limit = limit >= 8 ? 0 : limit;
  e.id = steam_deck ? "Steam Deck" : card;
  e.mark = steam_deck || card.empty() ? e.id : card + ", estimate 2";
  if (steam_deck) {
    e.summary = "Steam Deck" + (card.empty() ? std::string() : " (" + card + ")");
  } else if (!card.empty()) {
    e.summary = card;
    if (dedicated_memory >= (u64{1} << 30)) e.summary += ", " + std::to_string((dedicated_memory + (u64{1} << 29)) >> 30) + " GB";
  }
  if (!e.summary.empty()) e.summary += ": Auto up to " + std::to_string(e.auto_limit ? e.auto_limit : 8) + "x";
  return e;
}

void apply_preset(Preset preset, Settings* settings, const PcEstimate& pc) {
  apply_preset(preset, settings);
  if ((preset == Preset::Recommended || preset == Preset::SteamDeck) && pc.score)
    settings->auto_resolution_limit = pc.auto_limit;
}

std::string adapt_to_pc(Settings* s, const PcEstimate& pc) {
  if (pc.id.empty() || s->adapted_to == pc.mark) return {};
  const bool unknown_before = s->adapted_to.empty();  // settings from before 1.2
  const bool deck_before = s->adapted_to == "Steam Deck";
  const u32 old_limit = s->auto_resolution_limit;
  std::string said;
  if (pc.steam_deck ? !deck_before : deck_before) {
    // Another kind of machine (a folder copied from a PC to a Steam Deck or
    // back, or from before 1.2 to a Steam Deck): this machine's preset, all
    // of it. Nothing of the other machine's settings is kept, and the
    // message names only this one.
    apply_preset(machine_preset(pc), s, pc);
    said = pc.steam_deck ? "Steam Deck detected: the Steam Deck preset is set."
                         : "This PC (" + pc.id + "): the Recommended preset is set, Auto up to " +
                               std::to_string(s->auto_resolution_limit ? s->auto_resolution_limit : 8) + "x.";
  } else {
    // Another graphics card in a PC (or the same one, adapted by an earlier
    // estimate, or settings from before 1.2): the player's settings stay,
    // Auto's limit becomes this card's.
    if (pc.score) {
      u32 limit = pc.auto_limit;
      // Lowered here by the game itself (missed frames): kept, when lower.
      if (unknown_before && old_limit && (!limit || old_limit < limit)) limit = old_limit;
      s->auto_resolution_limit = limit;
    }
    std::string changed;
    if (pc.score && s->internal_resolution && pc.auto_limit && s->internal_resolution > pc.auto_limit) {
      changed = "resolution " + std::to_string(s->internal_resolution) + "x -> Auto";
      s->internal_resolution = 0;
    }
    if (s->auto_resolution_limit != old_limit)
      changed += std::string(changed.empty() ? "" : ", ") + "Auto up to " +
                 std::to_string(s->auto_resolution_limit ? s->auto_resolution_limit : 8) + "x";
    if (!changed.empty()) said = "Graphics card " + pc.id + ": " + changed + ".";
  }
  s->adapted_to = pc.mark;
  return said;
}

}  // namespace app
