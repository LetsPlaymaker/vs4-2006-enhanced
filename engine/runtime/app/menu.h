// SPDX-License-Identifier: GPL-3.0-or-later
//
// The in-game menu, drawn over the game with Dear ImGui in the VS4 v.2006 Enhanced
// launcher's look: Esc or a gamepad's guide button opens a card (Resume,
// Settings, Test menu, Quit); Settings is the launcher's settings dialog
// (video, sound, the game, controls, the camera, linked cabinets). It also
// shows short notices ("Screenshot saved") and says when the game is paused.
//
// The game gets no controls while the menu is open, and pauses unless the
// player chose otherwise or it is linked to other cabinets.
#pragma once

#include <chrono>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "app/profiler.h"
#include "app/settings.h"
#include "input/host.h"
#include "triforce/network.h"
#include "video/renderer.h"

struct SDL_Window;
union SDL_Event;

namespace app {

// What the menu shows and changes; the launcher applies the changes.
struct MenuModel {
  const char* title = "";          // the game's
  std::string version;             // "VS4 v.2006 Enhanced 1.0.4 (2cd29b2)"
  Settings* settings = nullptr;    // edited in place
  input::HostInput* input = nullptr;  // null without controls (their page is hidden)
  std::string video_info;          // renderer, internal resolution
  bool linked = false;               // linked to another cabinet: no pausing
  triforce::LinkStatus link;         // what the link to other cabinets sees
  bool restart_needed = false;       // a camera or link setting differs from the running one
  std::function<void()> quit;
  std::function<void()> test_menu;  // restarts into the game's test menu (if it has one)
  bool edited_data = false;         // the game offers "Edited data"
  bool camera_distance = false;     // the game offers "Camera distance"
  bool ball = false;                // the game offers "Ball"
  bool time_limits = false;         // the game offers "Time limits"
  bool match_length = false;        // the game offers "Match length"
  bool time_of_day = false;         // the game offers "Time of day"
  bool marker_size = false;         // the game offers "Player markers size"
  bool best_replays = false;        // the game offers "Goal replay"
  bool ball_trail = false;          // the game offers "Ball trail in replays"
  bool replay_videos = false;       // the game offers the replays' videos
  bool hud = false;                 // the game offers the match display's parts (names, tactics, radar, scoreboard)
  bool button_hints = false;        // the game offers "Button hints"
  bool shirt_names = false;         // the game offers "Names on shirts"
  bool music_2005 = false;          // the game offers "Music" 2005
  bool music_2002 = false;          // the game offers "Music" 2002
  bool ad_boards = false;           // the game offers "Ad boards"
  bool ad_boards_2005 = false;      // ... and 2005's among them
  bool com_level = false;           // the game offers "COM strength"
  bool com_keeper = false;          // the game offers "COM goalkeeper"
  bool match_clock = false;         // the game offers "Match clock"
  bool substitutions = false;       // the game offers "Substitutions"
  bool line_up = false;             // the game offers "Line-up before the match"
  bool player_switch = false;       // the game offers "Player switch"
  bool action_buffer = false;       // the game offers "Pass ahead"
  bool extra_buttons = false;       // the game offers "Extra buttons"
  bool squads = false;              // the game offers "Squads"
  bool offside = false;             // the game offers "Offside"
  bool draws = false;               // the game offers "Draws"
  bool stadium = false;             // the game offers "Stadium"
  bool presets = false;             // the game offers presets (app/presets.h)
  bool link_page = true;            // the cabinet links to others (its page)
  // The card's options of a match (Game::match_options), while one is played.
  bool match = false;
  bool can_change_players = false, change_wished = false, can_replay = false;
  std::function<void()> change_players, instant_replay, quit_match;
  // "Save state" on the card (null: the game has none).
  std::function<void()> save_state;
  // Live performance information, kept in memory only.
  Profiler::LiveStats profile;
  bool overlay = false;
  std::function<void()> toggle_overlay;
};

// A notice's kind: information, or a problem (a save that failed).
enum class NoticeKind { Info, Problem };

class Menu final : public video::Overlay {
 public:
  enum class Page { Game, Gameplay, Video, Sound, Controls, Link, Profiler };

  Menu() = default;
  ~Menu() override;
  Menu(const Menu&) = delete;
  Menu& operator=(const Menu&) = delete;

  // `format` is the window's SDL_GPUTextureFormat.
  bool init(SDL_Window* window, SDL_GPUDevice* device, u32 format, std::string* error);

  bool is_open() const { return open_; }
  void set_open(bool open);

  // Gives an event to the menu. Returns true if the game should not see it
  // (the menu is open, or the event opened or closed it).
  bool handle_event(const SDL_Event& event);

  // Shows a message for a few seconds, a long one for longer.
  void notify(std::string message, NoticeKind kind = NoticeKind::Info);

  // Shows that the game is paused (while the menu is closed).
  void set_paused(bool paused) { paused_ = paused; }
  // In the "Paused" card, a second row: the button that saves the game's state (save_states.h).
  void set_save_hint(bool on) { save_hint_ = on; }
  // A question over the game (empty: none), with what the buttons do.
  void set_prompt(std::string question, std::string answers) {
    prompt_ = std::move(question);
    prompt_answers_ = std::move(answers);
  }
  // Under the prompt, a bar filled to `fraction` (0-1; below 0: none).
  void set_progress(float fraction) { progress_ = fraction; }

  // A bar along the picture's foot while the menu is closed (empty: none):
  // pairs of a control and what it does (the instant replay's). `compact`:
  // a small plate at the bottom left instead, only as wide as its pairs
  // (an automatic replay's save key); a pair with no control is text alone.
  void set_hint_bar(std::vector<std::pair<std::string, std::string>> hints, bool compact = false) {
    hint_bar_ = std::move(hints);
    hint_compact_ = compact;
  }

  // Shows the live profiler overlay over the game while the menu is closed.
  void set_profiler_overlay(bool on) { overlay_ = on; }

  // Whether there is anything to draw (the menu, a notice, "Paused", or the
  // profiler's overlay).
  bool visible() const;

  // Lays the menu out for the next presented frame.
  void update(MenuModel& model);

  // For a program of its own around the settings (a game's own launcher),
  // in place of update(): a frame starts, the program draws its windows,
  // with the settings' pages where it wants them, and the frame ends (with
  // the menu's confirmations). Events go to ImGui (ImGui_ImplSDL3_ProcessEvent).
  void begin_frame();
  void stick_as_arrows();
  void draw_settings_page(Page page, MenuModel& model);
  void end_frame(MenuModel& model);

  // video::Overlay
  void prepare(SDL_GPUCommandBuffer* cmd) override;
  void draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass) override;

 private:
  using Clock = std::chrono::steady_clock;
  enum class Screen { Card, Settings, MatchSettings };
  static constexpr int kPageCount = 7;
  enum class Confirm { None, Quit, QuitMatch, TestMenu, RestoreDefaults };
  struct Notice {
    std::string text;
    NoticeKind kind;
    Clock::time_point shown, until;
  };

  void apply_scale(float scale);
  // Keeps a gamepad being bound to a control from driving the menu.
  void block_gamepad_while_capturing(const MenuModel& m);
  bool back_pressed() const;  // Esc or B this frame
  void go_back(MenuModel& m);
  void set_page(Page page, MenuModel& m, bool show_focus);
  void take_focus();  // the last widget drawn gets the focus, if one is due
  void draw_scrims(float alpha);
  void draw_card(MenuModel& m);
  void draw_match_settings(MenuModel& m);
  void hud_rows(Settings& s);
  void draw_settings(MenuModel& m);
  void draw_page(MenuModel& m);
  static bool page_shown(Page page, const MenuModel& m);
  void page_game(MenuModel& m);
  void page_gameplay(MenuModel& m);
  void page_video(MenuModel& m);
  void page_sound(MenuModel& m);
  void page_controls(MenuModel& m);
  void page_link(MenuModel& m);
  void page_profiler(MenuModel& m);
  void draw_confirm(MenuModel& m);
  void draw_hints(bool pages);
  void draw_paused(MenuModel& m);
  void draw_profiler_overlay(MenuModel& m);
  void draw_notices(float lift = 0);  // lift: above the foot's hint bar


  SDL_Window* window_ = nullptr;
  input::HostInput* input_ = nullptr;  // the last model's, to cancel a capture on closing
  bool initialised_ = false;
  bool open_ = false;
  bool paused_ = false;
  bool save_hint_ = false;
  std::string prompt_, prompt_answers_;
  float progress_ = -1;  // under the prompt: a bar (0-1), or none (below 0)
  void draw_prompt();
  float draw_hint_bar();  // how high it reaches from the foot
  std::vector<std::pair<std::string, std::string>> hint_bar_;
  bool hint_compact_ = false;
  bool overlay_ = false;  // the live profiler overlay, while the menu is closed
  bool focus_window_ = false;  // focus the screen's window on its next frame
  bool focus_item_ = false;    // focus the screen's first widget on its next frame
  bool show_focus_ = true;     // ... with its ring showing
  bool scroll_top_ = false;    // the page scrolls back to the top
  bool rendered_ = false;      // ImGui::Render() ran for the next present
  bool popup_was_open_ = false;  // a drop-down list was open last frame (Esc closes it, not the screen)
  bool pad_block_ = false;     // gamepad navigation is off (a capture)
  bool was_capturing_ = false; // an input was being chosen last frame
  int stick_dir_ = 0;          // the left stick held up (-1) or down (1): stick_as_arrows
  float scale_ = 0.0f;         // UI scale in use
  float open_t_ = 0.0f;        // the fade-in, 0 to 1
  Screen screen_ = Screen::Card;
  Page page_ = Page::Game;
  Confirm confirm_ = Confirm::None;
  std::vector<Notice> notices_;
  input::HostInput::DeviceKind controls_kind_ = input::HostInput::DeviceKind::Keyboard;
  std::size_t capture_control_ = 0;  // the control an input is being chosen for
};

}  // namespace app
