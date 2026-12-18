// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/menu.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlgpu3.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string_view>
#include <utility>

#include "app/menu_theme.h"
#include "app/menu_widgets.h"
#include "app/this_pc.h"
#include "os/utf8.h"

namespace app {

namespace w = widgets;
using theme::px;

namespace {

// How long a notice stays: time to read it (about 16 characters a second),
// within these bounds.
constexpr auto kNoticeTime = std::chrono::milliseconds(2500);
constexpr auto kNoticeTimeMax = std::chrono::seconds(15);
constexpr auto kNoticeTimePerChar = std::chrono::milliseconds(60);
constexpr float kNoticeIn = 0.15f, kNoticeOut = 0.2f;  // seconds

constexpr float kFadeIn = 0.15f;  // the menu's, seconds

const char* const kPageNames[] = {"Game", "Gameplay", "Video", "Sound", "Controls", "Linked cabinets", "Performance"};

// The keyboard keys bound to pause, then the gamepad's buttons ("P / Pause /
// Back"; with `first`, "P"), or "" if none.
std::string pause_keys(const MenuModel& m, bool first = false) {
  if (!m.input) return "";
  std::string keys;
  for (std::size_t c = 0; c < m.input->control_count(); ++c) {
    if (std::string_view(m.input->control_name(c)) != "pause") continue;
    for (const auto kind : {input::HostInput::DeviceKind::Keyboard, input::HostInput::DeviceKind::Gamepad})
      for (std::string key : m.input->binding_labels(kind, c)) {
        if (kind == input::HostInput::DeviceKind::Gamepad && key == "back") key = "Back/Share";
        if (keys.empty() || !first) keys += (keys.empty() ? "" : " / ") + key;
      }
  }
  return keys;
}

// The first keyboard (or else gamepad) key bound to one of the profiler's
// controls, for its page and overlay ("F7"), or "" if none.
std::string profiler_key(const MenuModel& m, const char* control) {
  if (!m.input) return "";
  for (const auto kind : {input::HostInput::DeviceKind::Keyboard, input::HostInput::DeviceKind::Gamepad}) {
    for (std::size_t c = m.input->profiler_first(); c < m.input->control_count(); ++c) {
      if (std::string_view(m.input->control_name(c)) != control) continue;
      const std::vector<std::string> labels = m.input->binding_labels(kind, c);
      if (!labels.empty()) return labels.front();
    }
  }
  return "";
}

// Opens a folder (UTF-8) in the system's file manager, making it first if
// needed. The menu shows a button for this rather than the folder's path,
// which would show the player's user name on screen and in screenshots.
bool open_folder(const std::string& folder) {
  std::error_code ec;
  const std::filesystem::path path = std::filesystem::absolute(os::utf8_path(folder), ec);
  if (ec) return false;
  std::filesystem::create_directories(path, ec);
#ifdef _WIN32
  // ShellExecute (SDL_OpenURL on Windows) opens a plain path; a file:// URL
  // with non-ASCII characters is read in the wrong code page.
  const std::string url = os::utf8(path.lexically_normal().make_preferred());
#else
  // A file:// URL, with everything but unreserved characters and '/'
  // percent-encoded (macOS needs a valid URL).
  std::string url = "file://";
  for (const unsigned char c : os::utf8(path.lexically_normal())) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
        c == '.' || c == '~' || c == '/') {
      url += static_cast<char>(c);
    } else {
      char hex[4];
      std::snprintf(hex, sizeof hex, "%%%02X", c);
      url += hex;
    }
  }
#endif
  return SDL_OpenURL(url.c_str());
}

// Whether the last navigation came from a gamepad (the hints show its buttons).
bool using_gamepad() { return GImGui->NavInputSource == ImGuiInputSource_Gamepad; }

// What the first gamepad calls its face buttons: "A" and "B", or "Cross" and "Circle".
struct PadLabels {
  const char* select = "A";
  const char* back = "B";
};

PadLabels pad_labels() {
  // Once a frame: the hints ask more than once.
  static int frame = -1;
  static PadLabels cached;
  if (frame == ImGui::GetFrameCount()) return cached;
  frame = ImGui::GetFrameCount();
  PadLabels& labels = cached;
  labels = PadLabels{};
  int count = 0;
  SDL_JoystickID* ids = SDL_GetGamepads(&count);
  if (ids && count > 0) {
    const SDL_GamepadType type = SDL_GetGamepadTypeForID(ids[0]);
    auto name = [type](SDL_GamepadButton button, const char* fallback) {
      switch (SDL_GetGamepadButtonLabelForType(type, button)) {
        case SDL_GAMEPAD_BUTTON_LABEL_A: return "A";
        case SDL_GAMEPAD_BUTTON_LABEL_B: return "B";
        case SDL_GAMEPAD_BUTTON_LABEL_X: return "X";
        case SDL_GAMEPAD_BUTTON_LABEL_Y: return "Y";
        case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return "Cross";
        case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: return "Circle";
        case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: return "Square";
        case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: return "Triangle";
        default: return fallback;
      }
    };
    labels.select = name(SDL_GAMEPAD_BUTTON_SOUTH, "A");
    labels.back = name(SDL_GAMEPAD_BUTTON_EAST, "B");
  }
  SDL_free(ids);
  return labels;
}

// A rounded panel with a hairline border, behind the current window.
void window_panel(ImU32 fill, float rounding) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetWindowPos(), s = ImGui::GetWindowSize();
  dl->AddRectFilled(p, p + s, ImGui::GetColorU32(fill), rounding);
  dl->AddRect(p, p + s, ImGui::GetColorU32(theme::kLine), rounding, 0, 1.0f);
}

constexpr ImGuiWindowFlags kScreenFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                          ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground;

}  // namespace

Menu::~Menu() {
  if (!initialised_) return;
  ImGui_ImplSDLGPU3_Shutdown();
  ImGui_ImplSDL3_Shutdown();
  ImGui::DestroyContext();
}

bool Menu::init(SDL_Window* window, SDL_GPUDevice* device, u32 format, std::string* error) {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;  // nothing to remember between runs
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad |
                    ImGuiConfigFlags_NoMouseCursorChange;
  io.ConfigNavEscapeClearFocusItem = false;  // Esc goes back a level instead (update())
  if (!ImGui_ImplSDL3_InitForSDLGPU(window)) {
    *error = "could not start the menu (SDL3)";
    ImGui::DestroyContext();
    return false;
  }
  ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_AutoAll, nullptr, 0);  // every pad drives the menu
  ImGui_ImplSDLGPU3_InitInfo info;
  info.Device = device;
  info.ColorTargetFormat = static_cast<SDL_GPUTextureFormat>(format);
  info.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
  if (!ImGui_ImplSDLGPU3_Init(&info)) {
    *error = "could not start the menu (SDL GPU)";
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    return false;
  }
  theme::load_fonts(io);
  window_ = window;
  initialised_ = true;
  return true;
}

void Menu::set_open(bool open) {
  if (open == open_) return;
  open_ = open;
  // The mouse cursor is ImGui's while the menu is open.
  ImGuiIO& io = ImGui::GetIO();
  if (open) io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
  else io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
  if (open) {
    screen_ = Screen::Card;
    confirm_ = Confirm::None;
    open_t_ = 0.0f;
    // Information (the first-run hint) would cover the menu: the player has
    // found it. Problems stay up.
    std::erase_if(notices_, [](const Notice& n) { return n.kind == NoticeKind::Info; });
    focus_window_ = focus_item_ = show_focus_ = true;
  } else {
    if (input_ && input_->capturing()) input_->cancel_capture();
    confirm_ = Confirm::None;
  }
}

bool Menu::handle_event(const SDL_Event& e) {
  if (!initialised_) return false;
  // Esc opens the menu; once it is open it goes back a level (update()).
  // The guide button, or Back + Start held together (input/menu_chord.h),
  // always opens or closes it.
  const bool esc = e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE && !e.key.repeat;
  bool guide = false;
  if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
    const auto button = static_cast<SDL_GamepadButton>(e.gbutton.button);
    guide = button == SDL_GAMEPAD_BUTTON_GUIDE;
    if (button == SDL_GAMEPAD_BUTTON_BACK || button == SDL_GAMEPAD_BUTTON_START) {
      SDL_Gamepad* pad = SDL_GetGamepadFromID(e.gbutton.which);
      const auto other = button == SDL_GAMEPAD_BUTTON_BACK ? SDL_GAMEPAD_BUTTON_START : SDL_GAMEPAD_BUTTON_BACK;
      guide |= pad && SDL_GetGamepadButton(pad, other);
    }
  }
  if (guide || (esc && !open_)) {
    set_open(!open_);
    return true;
  }
  // ImGui sees everything (so it knows which keys are down), but only takes
  // input while the menu is open.
  ImGui_ImplSDL3_ProcessEvent(&e);
  if (!open_) return false;
  switch (e.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP: return true;
    default: return false;
  }
}

void Menu::notify(std::string message, NoticeKind kind) {
  const auto reading = kNoticeTimePerChar * static_cast<int>(std::min<std::size_t>(message.size(), 1000));
  const Clock::time_point now = Clock::now();
  const Clock::time_point until = now + std::clamp<Clock::duration>(reading, kNoticeTime, kNoticeTimeMax);
  // The same message again (a save that keeps failing) stays up once.
  for (Notice& n : notices_) {
    if (n.text == message) {
      n.until = until;
      n.kind = kind;
      return;
    }
  }
  notices_.push_back({std::move(message), kind, now, until});
  if (notices_.size() > 4) notices_.erase(notices_.begin());
}

bool Menu::visible() const {
  return open_ || paused_ || overlay_ || !prompt_.empty() || !notices_.empty() || !hint_bar_.empty();
}

void Menu::apply_scale(float scale) {
  theme::apply_style(ImGui::GetStyle(), scale);
  theme::set_scale(scale);
  scale_ = scale;
}

void Menu::block_gamepad_while_capturing(const MenuModel& m) {
  // While an input is being chosen for a control, and until every button is
  // up again afterwards, the gamepad does not navigate: binding B must not
  // also go back, nor binding A add another binding.
  // (The frame the capture ends on, the bound button is still down but
  // ImGui has not polled it yet: stay blocked until it has.)
  const bool capturing = m.input && m.input->capturing();
  if (capturing || was_capturing_) {
    pad_block_ = true;
  } else if (pad_block_) {
    bool down = false;
    for (int k = ImGuiKey_GamepadStart; k <= ImGuiKey_GamepadRStickDown; ++k) down = down || ImGui::IsKeyDown(static_cast<ImGuiKey>(k));
    if (!down) pad_block_ = false;
  }
  was_capturing_ = capturing;
  ImGuiIO& io = ImGui::GetIO();
  if (pad_block_) io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
  else io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
}

bool Menu::back_pressed() const {
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) return true;
  if (pad_block_) return false;
  const ImGuiIO& io = ImGui::GetIO();
  const ImGuiKey cancel = io.ConfigNavSwapGamepadButtons ? ImGuiKey_GamepadFaceDown : ImGuiKey_GamepadFaceRight;
  return ImGui::IsKeyPressed(cancel, false);
}

void Menu::go_back(MenuModel& m) {
  if (confirm_ != Confirm::None) {
    confirm_ = Confirm::None;
    return;
  }
  if (screen_ != Screen::Card) {
    if (m.input && m.input->capturing()) m.input->cancel_capture();
    screen_ = Screen::Card;
    focus_window_ = focus_item_ = show_focus_ = true;
    return;
  }
  set_open(false);
}

void Menu::set_page(Page page, MenuModel& m, bool show_focus) {
  if (page == page_) return;
  if (page_ == Page::Controls && m.input && m.input->capturing()) m.input->cancel_capture();
  page_ = page;
  focus_item_ = scroll_top_ = true;
  show_focus_ = show_focus;
}

void Menu::take_focus() {
  if (!focus_item_) return;
  w::focus(w::last_item(), show_focus_);
  focus_item_ = false;
}

// The left stick moves up and down the menu as the d-pad does (ImGui's
// navigation takes the d-pad alone; the stick only scrolls): held past
// half way, the arrow key is held for ImGui, which repeats it as the keys.
void Menu::stick_as_arrows() {
  float y = 0.0f;
  if (open_ && !pad_block_) {
    int count = 0;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
      for (int i = 0; i < count; ++i)
        if (SDL_Gamepad* pad = SDL_GetGamepadFromID(ids[i])) {
          const float v = static_cast<float>(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY)) / 32767.0f;
          if (std::fabs(v) > std::fabs(y)) y = v;
        }
      SDL_free(ids);
    }
  }
  int dir = stick_dir_;
  if (y < -0.6f) dir = -1;
  else if (y > 0.6f) dir = 1;
  else if (std::fabs(y) < 0.35f) dir = 0;
  if (dir == stick_dir_) return;
  ImGuiIO& io = ImGui::GetIO();
  if (stick_dir_ != 0) io.AddKeyEvent(stick_dir_ < 0 ? ImGuiKey_UpArrow : ImGuiKey_DownArrow, false);
  if (dir != 0) io.AddKeyEvent(dir < 0 ? ImGuiKey_UpArrow : ImGuiKey_DownArrow, true);
  stick_dir_ = dir;
}

void Menu::begin_frame() {
  ImGui_ImplSDLGPU3_NewFrame();
  ImGui_ImplSDL3_NewFrame();
  stick_as_arrows();
  const ImGuiIO& io = ImGui::GetIO();
  // The menu grows with the window, like the game's own picture.
  const float scale = std::clamp(io.DisplaySize.y / 720.0f, 0.75f, 4.0f);
  if (std::abs(scale - scale_) > 0.01f) apply_scale(scale);
  theme::set_scale(scale_);
  ImGui::NewFrame();
  // (The stick's arrows are the gamepad's: its button names stay.)
  if (stick_dir_ != 0) GImGui->NavInputSource = ImGuiInputSource_Gamepad;
}

void Menu::draw_settings_page(Page page, MenuModel& m) {
  input_ = m.input;
  block_gamepad_while_capturing(m);
  if (page != page_) set_page(page, m, GImGui->NavCursorVisible);
  draw_page(m);
}

void Menu::end_frame(MenuModel& m) {
  draw_confirm(m);
  draw_notices();
  ImGui::Render();
  rendered_ = true;
}

void Menu::update(MenuModel& m) {
  if (!initialised_) return;
  input_ = m.input;
  block_gamepad_while_capturing(m);
  begin_frame();
  const ImGuiIO& io = ImGui::GetIO();

  // A list left open when the menu closed (the guide button) must not come
  // back with it.
  if (!open_ && ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
    ImGui::ClosePopupToLevel(0, false);
  if (open_) {
    open_t_ = std::min(1.0f, open_t_ + io.DeltaTime / kFadeIn);
    // Esc or B: one level up, unless ImGui just used it to close a list.
    if (back_pressed() && !popup_was_open_) go_back(m);
  }
  float lift = 0;  // the foot the hint bar takes (the notices go above it)
  if (open_) {
    draw_scrims(open_t_);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, open_t_);
    if (screen_ == Screen::Card) draw_card(m);
    else if (screen_ == Screen::MatchSettings) draw_match_settings(m);
    else draw_settings(m);
    draw_confirm(m);
    ImGui::PopStyleVar();
    popup_was_open_ = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) &&
                      confirm_ == Confirm::None;
  } else {
    popup_was_open_ = false;
    if (paused_ && prompt_.empty()) draw_paused(m);
    if (!prompt_.empty()) draw_prompt();
    if (overlay_) draw_profiler_overlay(m);
    if (!hint_bar_.empty()) lift = draw_hint_bar();
  }
  draw_notices(lift);
  ImGui::Render();
  rendered_ = true;
}

// ---- The screens ------------------------------------------------------------------------------

void Menu::draw_scrims(float alpha) {
  const ImVec2 size = ImGui::GetIO().DisplaySize;
  ImDrawList* bg = ImGui::GetBackgroundDrawList();
  bg->AddRectFilled(ImVec2(0, 0), size, theme::alpha(theme::kAsphalt, 0.45f * alpha));
  // Darker towards the bottom, like the launcher's hero pane.
  const ImU32 clear = theme::alpha(theme::kAsphaltDeep, 0.0f), deep = theme::alpha(theme::kAsphaltDeep, 0.85f * alpha);
  bg->AddRectFilledMultiColor(ImVec2(0, size.y * 0.55f), size, clear, clear, deep, deep);
  if (screen_ == Screen::Settings) bg->AddRectFilled(ImVec2(0, 0), size, theme::alpha(theme::kBlack, 0.35f * alpha));
}

// The match display's parts (Settings::hud_*): in the settings and in a
// match's own (MatchSettings), at once.
void Menu::hud_rows(Settings& s) {
  w::row_toggle({"Player names", "The names of the players on the ball along the foot of the picture (with their positions and the NEAR / FAR badge)."}, &s.hud_names);
  w::row_toggle({"Tactics", "Each side's tactics and formations at the foot of the picture."}, &s.hud_tactics);
  w::row_toggle({"Radar", "The little pitch at the foot of the picture with all the players on it."}, &s.hud_radar);
  w::row_toggle({"Scoreboard", "The score and the clock at the top of the picture."}, &s.hud_scoreboard);
  w::row_toggle({"Player markers", "P1, P2 and COM over the players they control, with the arrow under them and the bar beside them."}, &s.hud_markers);
  w::row_toggle({"Power gauge", "The bar over a player's name (L.PASS, SHOOT, ...): a pass's, a cross's or a shot's power as the button is held."}, &s.hud_gauge);
}

// A match's settings (from its options): what takes at once.
void Menu::draw_match_settings(MenuModel& m) {
  const ImGuiIO& io = ImGui::GetIO();
  const float width = std::min(px(560), io.DisplaySize.x - px(48));
  ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0), ImVec2(width, FLT_MAX));
  if (focus_window_) {
    ImGui::SetNextWindowFocus();
    focus_window_ = false;
  }
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(24), px(24)));
  if (ImGui::Begin("##match_settings", nullptr, kScreenFlags | ImGuiWindowFlags_AlwaysAutoResize)) {
    window_panel(theme::alpha(theme::kAsphaltDeep, 0.94f), px(16));
    w::text("Settings", 22, theme::kChalk, theme::Weight::Bold);
    w::text("For this match and the next ones", theme::kBody, theme::kDim);
    w::gap(10);
    if (m.settings) {
      Settings& s = *m.settings;
      if (m.camera_distance) {
        float distance = static_cast<float>(s.camera_distance) / 100.0f;
        if (w::row_slider({"Camera distance", ""}, &distance, 1.0f, kMaxCameraDistance / 100.0f, 0.05f, "%.2f"))
          s.camera_distance = std::clamp(static_cast<int>(std::lround(distance * 20.0f)) * 5, 100, kMaxCameraDistance);
        take_focus();
      }
      if (m.hud) {
        if (!m.camera_distance) take_focus();
        hud_rows(s);
      }
    }
    w::gap(6);
    if (w::big_button("Back", w::Kind::Quiet)) go_back(m);
  }
  ImGui::End();
  ImGui::PopStyleVar();
}

void Menu::draw_card(MenuModel& m) {
  const ImGuiIO& io = ImGui::GetIO();
  const float width = std::min(px(400), io.DisplaySize.x - px(48));
  ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0), ImVec2(width, FLT_MAX));
  if (focus_window_) {
    ImGui::SetNextWindowFocus();
    focus_window_ = false;
  }
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(24), px(24)));
  if (ImGui::Begin("##card", nullptr, kScreenFlags | ImGuiWindowFlags_AlwaysAutoResize)) {
    window_panel(theme::alpha(theme::kAsphaltDeep, 0.94f), px(16));
    w::text(m.title, 22, theme::kChalk, theme::Weight::Bold);
    w::text(m.linked ? "Running: a linked game can't pause" : paused_ ? "Paused" : "Running", theme::kBody, theme::kDim);
    w::gap(10);
    if (w::big_button("Resume", w::Kind::Primary)) set_open(false);
    take_focus();
    // A match's options: they close the menu, the game takes them.
    if (m.match) {
      if (w::big_button(m.change_wished ? "Substitutions: cancel" : "Substitutions", w::Kind::Quiet, m.can_change_players)) {
        if (m.change_players) m.change_players();
        set_open(false);
      }
      if (w::big_button("Instant replay", w::Kind::Quiet, m.can_replay)) {
        if (m.instant_replay) m.instant_replay();
        set_open(false);
      }
    }
    if (m.save_state && w::big_button("Save state")) m.save_state();
    if (m.match && m.quit_match && w::big_button("Abandon match")) confirm_ = Confirm::QuitMatch;
    // In a match, of the settings only what takes at once (MatchSettings:
    // the camera's distance, the match display's parts; the others wait for
    // the next match or start; F2 and the menu outside a match have them all).
    if (m.match) {
      if ((m.camera_distance || m.hud) && m.settings && w::big_button("Settings")) {
        screen_ = Screen::MatchSettings;
        focus_window_ = focus_item_ = true;
        show_focus_ = GImGui->NavCursorVisible;
      }
    } else if (w::big_button("Settings")) {
      screen_ = Screen::Settings;
      focus_window_ = focus_item_ = scroll_top_ = true;
      show_focus_ = GImGui->NavCursorVisible;
    }
    // (Not in a match: there the card keeps to the match. F2 still opens it.)
    if (m.test_menu && !m.match && w::big_button("Test menu")) confirm_ = Confirm::TestMenu;
    // "Quit VS4 v.2006": the game's short name (its title without " Enhanced").
    std::string quit = "Quit";
    if (std::string_view title = m.title; !title.empty()) {
      if (title.ends_with(" Enhanced")) title.remove_suffix(9);
      quit += " " + std::string(title);
    }
    if (w::big_button(quit.c_str())) confirm_ = Confirm::Quit;
    w::gap(6);
    draw_hints(false);
    if (!m.version.empty()) {
      w::gap(4);
      w::text(m.version.c_str(), theme::kSmall, theme::kDim);
    }
  }
  ImGui::End();
  ImGui::PopStyleVar();
}

void Menu::draw_hints(bool pages) {
  const bool pad = using_gamepad();
  const PadLabels labels = pad ? pad_labels() : PadLabels{};
  w::key_hint(pad ? labels.select : "Enter", "Select");
  ImGui::SameLine(0, px(14));
  w::key_hint(pad ? labels.back : "Esc", "Back");
  if (pages) {
    ImGui::SameLine(0, px(14));
    w::key_hint(pad ? "LB" : "PgUp", "");
    ImGui::SameLine(0, px(2));
    w::key_hint(pad ? "RB" : "PgDn", "Page");
  }
}

void Menu::draw_settings(MenuModel& m) {
  const ImGuiIO& io = ImGui::GetIO();
  const ImVec2 size(std::min(px(940), io.DisplaySize.x - px(48)), std::min(px(640), io.DisplaySize.y - px(48)));
  ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(size);
  if (focus_window_) {
    ImGui::SetNextWindowFocus();
    focus_window_ = false;
  }
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  const ImGuiWindowFlags flags = kScreenFlags | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
  if (ImGui::Begin("##settings", nullptr, flags)) {
    window_panel(theme::kAsphalt, px(16));
    // LB and RB, PageUp and PageDown: the previous and next page.
    {
      ImGuiContext& g = *GImGui;
      const ImGuiID id = g.CurrentWindow->ID;
      const bool pad = (io.ConfigFlags & ImGuiConfigFlags_NavEnableGamepad) != 0;
      const ImGuiInputFlags repeat = static_cast<int>(ImGuiInputFlags_Repeat) | static_cast<int>(ImGuiInputFlags_RepeatRateDefault);
      ImGui::SetKeyOwner(ImGuiKey_PageUp, id);
      ImGui::SetKeyOwner(ImGuiKey_PageDown, id);
      ImGui::SetKeyOwner(ImGuiKey_GamepadL1, id);
      ImGui::SetKeyOwner(ImGuiKey_GamepadR1, id);
      int step = 0;
      if (ImGui::IsKeyPressed(ImGuiKey_PageUp, repeat, id) || (pad && ImGui::IsKeyPressed(ImGuiKey_GamepadL1, repeat, id))) step = -1;
      if (ImGui::IsKeyPressed(ImGuiKey_PageDown, repeat, id) || (pad && ImGui::IsKeyPressed(ImGuiKey_GamepadR1, repeat, id))) step = 1;
      if (step != 0 && confirm_ == Confirm::None) {
        int page = static_cast<int>(page_);
        do page = (page + step + kPageCount) % kPageCount;
        while (!page_shown(static_cast<Page>(page), m));
        set_page(static_cast<Page>(page), m, true);
      }
    }
    const ImVec2 origin = ImGui::GetWindowPos();
    const float nav_w = px(220);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(origin, origin + ImVec2(nav_w, size.y), ImGui::GetColorU32(theme::kAsphaltDeep), px(16), ImDrawFlags_RoundCornersLeft);

    // The page list.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(18), px(18)));
    ImGui::BeginChild("##pages", ImVec2(nav_w, size.y), ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::Indent(px(10));
    w::text("Settings", theme::kHeading, theme::kChalk, theme::Weight::Bold);
    ImGui::Unindent(px(10));
    w::gap(8);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(px(10), px(4)));
    for (int i = 0; i < kPageCount; ++i) {
      if (!page_shown(static_cast<Page>(i), m)) continue;
      if (w::nav_item(kPageNames[i], static_cast<int>(page_) == i)) set_page(static_cast<Page>(i), m, GImGui->NavCursorVisible);
    }
    ImGui::PopStyleVar();
    // The hints and the note sit at the bottom.
    {
      ImGui::Indent(px(10));
      const char* note = "Settings are shared with the launcher.";
      float note_h;
      {
        theme::push_font(theme::Weight::Regular, theme::kSmall);
        note_h = ImGui::CalcTextSize(note, nullptr, false, ImGui::GetContentRegionAvail().x).y;
        theme::pop_font();
      }
      const float hints_h = px(22) * 2 + px(8);
      const float bottom = ImGui::GetWindowContentRegionMax().y;
      ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), bottom - note_h - px(14) - hints_h));
      const bool pad = using_gamepad();
      const PadLabels labels = pad ? pad_labels() : PadLabels{};
      w::key_hint(pad ? labels.select : "Enter", "Select");
      ImGui::SameLine(0, px(12));
      w::key_hint(pad ? labels.back : "Esc", "Back");
      w::key_hint(pad ? "LB" : "PgUp", "");
      ImGui::SameLine(0, px(2));
      w::key_hint(pad ? "RB" : "PgDn", "Page");
      w::gap(4);
      w::text_wrapped(note, theme::kSmall, theme::kDim);
      ImGui::Unindent(px(10));
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();

    // The page: its name and the way out, then its settings.
    ImGui::SameLine(0, 0);
    ImGui::BeginChild("##right", ImVec2(size.x - nav_w, size.y), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
      ImGui::SetCursorPos(ImVec2(px(36), px(16)));
      w::text(kPageNames[static_cast<int>(page_)], theme::kHeading, theme::kChalk, theme::Weight::Bold);
      // Back and Resume, right-aligned on the same line.
      float back_w, resume_w;
      {
        theme::push_font(theme::Weight::Regular, theme::kBody);
        back_w = std::round(ImGui::CalcTextSize("Back").x + px(32));
        theme::pop_font();
        theme::push_font(theme::Weight::Bold, theme::kBody);
        resume_w = std::round(ImGui::CalcTextSize("Resume").x + px(32));
        theme::pop_font();
      }
      ImGui::SameLine(size.x - nav_w - px(16) - back_w - px(10) - resume_w, 0);
      ImGui::SetCursorPosY(px(16) + (px(26) * 1.3f - px(34)) * 0.5f);
      if (w::pill_button("Back")) go_back(m);
      ImGui::SameLine(0, px(10));
      if (w::pill_button("Resume", w::Kind::Primary)) set_open(false);
    }
    ImGui::SetCursorPos(ImVec2(0, px(16) + px(26) * 1.3f + px(10)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(24), px(8)));
    ImGui::BeginChild("##page", ImVec2(size.x - nav_w - px(8), ImGui::GetContentRegionAvail().y - px(12)), ImGuiChildFlags_AlwaysUseWindowPadding);
    if (scroll_top_) {
      ImGui::SetScrollY(0.0f);
      scroll_top_ = false;
    }
    draw_page(m);
    w::gap(8);
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::EndChild();
  }
  ImGui::End();
  ImGui::PopStyleVar();
}

bool Menu::page_shown(Page page, const MenuModel& m) {
  switch (page) {
    case Page::Controls: return m.input != nullptr;
    case Page::Link: return m.link_page;
    case Page::Profiler: return static_cast<bool>(m.toggle_overlay);
    default: return true;
  }
}

void Menu::draw_page(MenuModel& m) {
  switch (page_) {
    case Page::Game: page_game(m); break;
    case Page::Gameplay: page_gameplay(m); break;
    case Page::Video: page_video(m); break;
    case Page::Sound: page_sound(m); break;
    case Page::Controls:
      if (m.input) page_controls(m);
      break;
    case Page::Link: page_link(m); break;
    case Page::Profiler:
      if (m.toggle_overlay) page_profiler(m);
      break;
  }
}

// ---- The pages --------------------------------------------------------------------------------

void Menu::page_game(MenuModel& m) {
  Settings& s = *m.settings;

  if (m.presets) {
    w::section("Preset");
    // This PC's own (Recommended, or Steam Deck on one), Original, Custom.
    const Preset own = machine_preset(this_pc());
    const std::vector<std::string> presets = {preset_name(own), "Original", "Custom"};
    const Preset current = preset_of(s);
    int preset = current == own ? 0 : current == Preset::Original ? 1 : 2;
    const char* const about =
        own == Preset::SteamDeck
            ? "Steam Deck: widescreen, free play, screens that wait, your players' names, at a resolution that keeps "
              "60 fps on it. Original: as at the cabinet. Changing one of these settings makes it Custom."
            : "Recommended: widescreen, sharp, free play, screens that wait, your players' names. Original: as at the "
              "cabinet. Changing one of these settings makes it Custom.";
    if (w::row_choice({"Preset", about}, &preset, presets))
      apply_preset_here(preset == 0 ? own : preset == 1 ? Preset::Original : Preset::Custom, &s);
    take_focus();
  }

  w::section("Pause");
  w::row_toggle({"Pause while the menu is open",
                 "Pause the game while the in-game menu is open.",
                 !m.linked},
                &s.pause_in_menu);
  w::row_toggle({"Pause when unfocused",
                 "Pause the game when it's in the background.",
                 !m.linked},
                &s.pause_in_background);

  w::section("Arcade");
  w::row_toggle({"Free play", "Enables Free Play mode."}, &s.free_play);
  if (m.edited_data) {
    static const std::vector<std::string> kData = {"Original data", "Edited data"};
    int data = s.edited_data ? 1 : 0;
    if (w::row_choice({"Players' names", "Edited data: the names in names_edited.toml in the user folder (for the next team selection), also the stadiums' names and capacities there."}, &data, kData))
      s.edited_data = data == 1;
  }
  if (m.ball) {
    // In the order of kBalls.
    static const std::vector<std::string> kBallNames = {"Original", "Teamgeist", "F50",       "Telstar", "Telstar (Inv.)",
                                                        "Pelias 2", "Pelias",    "Fevernova", "Roteiro"};
    int ball = std::clamp(s.ball, 0, kBallCount - 1);
    if (w::row_choice({"Ball", "The ball the matches are played with, from the game's next start. Original: the game chooses."}, &ball, kBallNames))
      s.ball = ball;
  }
  if (m.match_length) {
    static const std::vector<std::string> kLengths = {"Original", "1.5\xC3\x97", "2\xC3\x97", "3\xC3\x97", "4\xC3\x97"};  // kMatchLengths
    int length = 0;
    for (int i = 0; i < static_cast<int>(std::size(kMatchLengths)); ++i)
      if (kMatchLengths[i] == s.match_length) length = i;
    if (w::row_choice({"Match length", "How long a match lasts, times the test menu's TIME SET (Original: as set there, 1'30\" a half on a new cabinet). From the next match."}, &length, kLengths))
      s.match_length = kMatchLengths[length];
  }
  if (m.match_clock) {
    static const std::vector<std::string> kClocks = {"Original", "Football"};  // kMatchClocks
    int clock = std::clamp(s.match_clock, 0, 1);
    if (w::row_choice({"Match clock", "The clock at the top. Original: the half's time left, as the game has it (01:30 down to 00:00, then LOSS TIME). Football: a real match's time, however long a half lasts: the first half 00:00 to 45:00, the second 45:00 to 90:00, added time and a golden goal counting on (46:20, 91:05). A goal's time as its minute (21', in added time 45+2'). At once."}, &clock, kClocks))
      s.match_clock = clock;
  }
  if (m.substitutions) {
    static const std::vector<std::string> kSubs = {"Original (3)", "5"};  // kSubstitutions
    int subs = std::clamp(s.substitutions, 0, 1);
    if (w::row_choice({"Substitutions", "How many players each team may bring on in a match: at half time and, after Start, at a stoppage. Original: three, as the game's half time allows them (its CHANGE PLAYERS counts them down). 5: five, at most three of them at a time. Changing the line-up before the kick-off is free. From the next change."}, &subs, kSubs))
      s.substitutions = subs;
  }
  if (m.line_up) {
    static const std::vector<std::string> kLineUpChoices = {"Auto", "With Start"};  // kLineUps
    int line_up = std::clamp(s.line_up, 0, 1);
    if (w::row_choice({"Line-up before the match", "Auto: before every match you play, after the team choice and before the match-up, the LINE UP screen comes: swap starters and substitutes, set formation and tactics; Start when ready. With Start: no such screen; during the walk-on Start opens CHANGE PLAYERS (a line at the bottom says so). Not in a penalty shoot-out alone. From the next match."}, &line_up, kLineUpChoices))
      s.line_up = line_up;
  }
  if (m.squads) {
    static const std::vector<std::string> kSquadChoices = {"Original", "Complete"};  // kSquads
    int squads = std::clamp(s.squads, 0, 1);
    if (w::row_choice({"Squads", "Original: eleven players and five on the bench, as the game has them. Complete: every player of the team's squad on the bench (most teams have 29 players), to bring on or into the starting eleven; CHANGE PLAYERS pages through the bench. The number of substitutions stays. From the next match."}, &squads, kSquadChoices))
      s.squads = squads;
  }
  if (m.draws) {
    static const std::vector<std::string> kDrawChoices = {"Original", "Penalties", "Golden goal + penalties"};  // kDraws
    int draws = std::clamp(s.draws, 0, 2);
    if (w::row_choice({"Draws", "A match level at the end, against the COM or for two players. Golden goal + penalties: extra time, two halves of a third of a half each with a break before each, the first goal wins, then a penalty shoot-out. Penalties: a penalty shoot-out at once. Both always find a winner. Original: as the test menu sets it (a new cabinet: a draw, Continue? against the COM). The league keeps its draws. From the next match."}, &draws, kDrawChoices))
      s.draws = draws;
  }
  if (m.stadium) {
    // Original, Random, then the stadiums by their load slots (kStadiums, 16 left out).
    static const std::vector<std::string> kStadiumNames = {
        "Original",           "Random",
        "St. Read Stadium",   "Estadio Nou Esperanza", "Sun Light Stadium",  "Grand Stadium",
        "Rose Brick Stadium", "Velvet Road Stadium",   "Square Garden",      "Sky Arena",
        "Soleil Ar\xC3\xA8ne", "The Century Stadium",  "Original Stadium 1", "Original Stadium 1 (roof)",
        "Original Stadium 2", "Original Stadium 2 (roof)", "Original Stadium 3", "Original Stadium 3 (roof)",
        "W\xC3\xBCrde Berg Stadion", "Green Park Stadium"};
    static constexpr int kSlots[] = {-1, -2, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 17, 18};
    int choice = 0;
    for (int i = 0; i < static_cast<int>(std::size(kSlots)); ++i)
      if (kSlots[i] == s.stadium) choice = i;
    if (w::row_choice({"Stadium", "Where the matches are played. Original: as the game chooses (by your team and the round). Random: another stadium for each match. Or one stadium for every match. The Original Stadiums are the player card's own stadium in three sizes. From the next match."}, &choice, kStadiumNames))
      s.stadium = kSlots[choice];
  }
  if (m.ad_boards) {
    // kAdBoards; 2005 only with a Rev A image beside the game's.
    static const char* const kNames[] = {"2006", "2005", "2002", "SEGA", "Sonic"};
    std::vector<int> offered = {0};
    if (m.ad_boards_2005 || s.ad_boards == 1) offered.push_back(1);
    for (int b : {2, 3, 4}) offered.push_back(b);
    std::vector<std::string> names;
    for (int b : offered) names.push_back(kNames[b]);
    int chosen = static_cast<int>(std::find(offered.begin(), offered.end(), s.ad_boards) - offered.begin());
    if (chosen >= static_cast<int>(offered.size())) chosen = 0;
    if (w::row_choice({"Ad boards", "The advertising boards round the pitch. 2006: Ver.2006's own. 2005: those of Virtua Striker 4 (2005), from your Rev A image beside the game's. 2002: Virtua Striker 2002's. SEGA: SEGA's alone. Sonic: Sonic Team's, Sonic and Phantasy Star Online. From the next start."}, &chosen, names))
      s.ad_boards = offered[static_cast<std::size_t>(chosen)];
  }
  if (m.time_of_day) {
    static const std::vector<std::string> kTimes = {"Clock", "Day", "Evening", "Night"};  // kTimesOfDay
    int time = std::clamp(s.time_of_day, 0, 3);
    if (w::row_choice({"Time of day", "Day, evening or night for the matches. Clock: the game's own choice, by this computer's clock. From the next match."}, &time, kTimes))
      s.time_of_day = time;
  }
  if (m.best_replays) {
    static const std::vector<std::string> kReplays = {"Original", "Best"};
    int replay = s.best_replays ? 1 : 0;
    if (w::row_choice({"Goal replay", "The replay after a goal. Best: always the game's long one, the goal shown up to three times. Pass or shoot skips it."}, &replay, kReplays))
      s.best_replays = replay == 1;
  }
  if (m.ball_trail)
    w::row_toggle({"Ball trail in replays", "The ball's coloured trail in the replay of the day's best goal. Off: no trail (and no sound with it); the replay is the same otherwise."}, &s.ball_trail);
  if (m.replay_videos)
    w::row_toggle({"Replay videos", "While a replay plays (a goal's, a chance's, the highlights, the instant replay), D-pad down (the cursor key down) saves it as a video with its sound: user\\videos, MP4, 1080p. Off: no video is made."}, &s.replay_videos);
  if (m.hud) hud_rows(s);
  if (m.com_level) {
    static const std::vector<std::string> kLevels = {"Auto", "0", "1", "2", "3", "4"};
    int level = std::clamp(s.com_level, -1, 4) + 1;
    if (w::row_choice({"COM strength", "How well the COM plays in the Arcade Cup. Auto: the game's own, by the test menu's difficulty and the round (stronger from round to round). 0 (weakest) to 4: that level in every match, as the league lets you choose for its COMs. From the next match."}, &level, kLevels))
      s.com_level = level - 1;
  }
  if (m.com_keeper) {
    static const std::vector<std::string> kKeepers = {"Original", "Weak", "Average", "Strong", "Superb"};  // kComKeepers
    int keeper = std::clamp(s.com_keeper, 0, 4);
    if (w::row_choice({"COM goalkeeper", "The COM's goalkeeper, apart from its other players (COM strength steers only those). Original: as the game has him (the best are Strong). Weak, Average, Strong or Superb: his goalkeeping set so in every match, in every mode. From the next match."}, &keeper, kKeepers))
      s.com_keeper = keeper;
  }
  if (m.shirt_names)
    w::row_toggle({"Names on shirts", "Each player's name on his back, in the lettering of his shirt, in place of the country. Off: the country, as the game has it. From the next match."}, &s.shirt_names);
}

void Menu::page_gameplay(MenuModel& m) {
  Settings& s = *m.settings;

  if (m.presets) {
    w::section("Gameplay");
    // Enhanced (Recommended's values for what happens on the pitch),
    // Original (the cabinet's), Custom.
    static const std::vector<std::string> kGameplays = {"Enhanced", "Original", "Custom"};
    const Preset current = gameplay_of(s);
    int gameplay = current == Preset::Recommended ? 0 : current == Preset::Original ? 1 : 2;
    if (w::row_choice({"Gameplay", "What happens on the pitch, all at once. Enhanced: the player switch, Pass ahead, the extra buttons, set pieces that wait for you, a wider camera and smaller markers. Original: as at the cabinet. Changing one of the settings below makes it Custom. The other pages keep theirs."}, &gameplay, kGameplays))
      if (gameplay < 2) apply_gameplay(gameplay == 0 ? Preset::Recommended : Preset::Original, &s);
    take_focus();
  }

  w::section("Controls");
  if (m.player_switch) {
    static const std::vector<std::string> kSwitchChoices = {"Semi-auto (recommended)", "Original (full auto)"};  // kPlayerSwitches
    int change = std::clamp(s.player_switch, 0, 1);
    if (w::row_choice({"Player switch", "Which player you control. Semi-auto: the game still chooses, but keeps your player for a moment instead of switching back and forth (as it does with a pass or a loose ball under way); when someone touches the ball it chooses at once. Original (full auto): the game chooses again every moment, as it always has. With both, Switch player (LB / L1) gives you the player nearest the ball while the other side has it. At once."}, &change, kSwitchChoices))
      s.player_switch = change;
  }
  if (m.action_buffer)
    w::row_toggle({"Pass ahead", "A pass or shot you press while your player is still kicking the ball, or while your pass is on its way (for a first-time pass or shot), is kept for the player the ball goes to, and given to him at the ball (a long ball too). Off: as the game has it, where such a press goes to the player who passed and is lost. At once."}, &s.action_buffer);
  if (m.extra_buttons)
    w::row_toggle({"Extra buttons", "The buttons the cabinet does not have. Switch player (LB / L1): without the ball another player; held with Short pass, a one-two (you run on, the next pass comes back into your run). Y / Triangle with the ball: a through pass into the teammate's run; held, the teammate you face runs first and the pass goes when you let go. Y held without the ball: your goalkeeper comes out. Off: they do nothing, as at the cabinet. Their keys are on the Controls page. At once."}, &s.extra_buttons);
  if (m.time_limits) {
    static const std::vector<std::string> kLimits = {"Original", "Off"};
    int limits = s.time_limits ? 0 : 1;
    if (w::row_choice({"Time limits", "Off: choosing the team, changing players and the half time wait until you confirm. Continue? waits too: Start continues, Long pass or Shoot ends the game. Your throw-ins, goal kicks, corners, free kicks and penalties wait until you take them. A match of the COM against the COM keeps the original timers."}, &limits, kLimits))
      s.time_limits = limits == 0;
  }

  w::section("Rules");
  if (m.offside)
    w::row_toggle({"Offside", "The offside rule, as the game has it: a player in an offside position when the ball is played to him is called offside (a free kick, its replay). Off: the referee never calls it; the players' play stays the same (an offside trap does nothing). At once."}, &s.offside);

  w::section("View");
  if (m.camera_distance) {
    float distance = static_cast<float>(s.camera_distance) / 100.0f;
    if (w::row_slider({"Camera distance", "How much of the pitch the match's side camera shows (1.00: the game's own): its view widens. Set pieces and replays keep theirs."},
                      &distance, 1.0f, kMaxCameraDistance / 100.0f, 0.05f, "%.2f"))
      s.camera_distance = std::clamp(static_cast<int>(std::lround(distance * 20.0f)) * 5, 100, kMaxCameraDistance);
  }
  if (m.marker_size) {
    static const std::vector<std::string> kSizes = {"100%", "75%", "50%", "25%"};  // kMarkerSizes
    int size = 0;
    for (int i = 0; i < static_cast<int>(std::size(kMarkerSizes)); ++i)
      if (kMarkerSizes[i] == s.marker_size) size = i;
    if (w::row_choice({"Player markers size", "The markers over the players (P1, COM and the dash gauge). 100%: the game's."}, &size, kSizes))
      s.marker_size = kMarkerSizes[size];
  }
  if (m.button_hints)
    w::row_toggle({"Button hints", "The panel showing which button does what at a set piece or with the goalkeeper holding the ball. Off: no panel; the seconds left to choose stay, and the buttons work as before."}, &s.button_hints);
}

void Menu::page_video(MenuModel& m) {
  Settings& s = *m.settings;
  if (w::row_toggle({"Full screen", "F11 or Alt+Enter switches in the game too."}, &s.fullscreen)) {}
  static const std::vector<std::string> kWindowModes = {"Borderless", "Fullscreen"};  // in the order of WindowMode
  int window_mode = static_cast<int>(s.window_mode);
  if (w::row_choice({"Window mode", "How full screen is shown. Borderless: a window over the whole display. Fullscreen: the display to the game, at a refresh rate of its own (120 Hz on a 144 Hz display without FreeSync or G-Sync)."}, &window_mode, kWindowModes))
    s.window_mode = static_cast<WindowMode>(window_mode);
  take_focus();

  static const std::vector<std::string> kAspects = {"Auto", "4:3 (Original)", "16:9 (Widescreen)", "16:10", "21:9 (Ultrawide)"};
  static constexpr AspectRatio kAspectValues[] = {AspectRatio::Auto, AspectRatio::Original, AspectRatio::Wide16x9,
                                                  AspectRatio::Wide16x10, AspectRatio::Wide21x9};
  int aspect = 0;
  for (int i = 0; i < 5; ++i)
    if (kAspectValues[i] == s.aspect) aspect = i;
  if (w::row_choice({"Aspect ratio", "Set the aspect ratio of the game."}, &aspect, kAspects))
    s.aspect = kAspectValues[aspect];

  static_assert(video::Renderer::kMaxScale == 8, "one name per scale");
  std::vector<std::string> resolutions = {
      "Auto", "1\xC3\x97 (Original)", "2\xC3\x97 (720p)", "3\xC3\x97 (1080p)", "4\xC3\x97 (1440p)", "5\xC3\x97", "6\xC3\x97 (4K)", "7\xC3\x97", "8\xC3\x97 (5K)"};
  // Auto's limit on this computer, once measured (the game lowers it when the graphics card does not keep up).
  if (s.auto_resolution_limit) resolutions[0] = "Auto (up to " + std::to_string(s.auto_resolution_limit) + "x here)";
  int resolution = static_cast<int>(std::min<u32>(s.internal_resolution, video::Renderer::kMaxScale));
  if (w::row_choice({"Resolution", "How sharply the game draws, as a multiple of the cabinet's 640\xC3\x97" "528. High levels need a strong graphics card."}, &resolution, resolutions))
    s.internal_resolution = static_cast<u32>(resolution);

  static const std::vector<std::string> kAntialiasing = {"Off", "Supersampling"};
  int aa = s.supersampling ? 1 : 0;
  if (w::row_choice({"Anti-aliasing", "Supersampling: with Resolution on Auto, the game draws at twice the resolution and is averaged down to the window. Smoother edges; needs a strong graphics card."}, &aa, kAntialiasing))
    s.supersampling = aa == 1;
  static const std::vector<std::string> kAnisotropy = {"Off (Original)", "2\xC3\x97", "4\xC3\x97", "8\xC3\x97", "16\xC3\x97"};
  int af = 0;
  while (af < 4 && (1u << (af + 1)) <= s.anisotropy) ++af;
  if (w::row_choice({"Anisotropic filtering", "Sharper textures seen at an angle (the pitch, the boards)."}, &af, kAnisotropy))
    s.anisotropy = 1u << af;

  w::row_toggle({"VSync", "Show each frame at your display's refresh: no tearing. Off: frames are shown at once, a little sooner, with tearing (unless G-Sync or FreeSync is on)."}, &s.vsync);
  static const std::vector<std::string> kPacing = {"Off", "On", "Auto"};  // in the order of Pacing
  int pacing = static_cast<int>(s.even_pacing);
  if (w::row_choice({"Frame pacing", "Syncs frame times to those of the original cabinet: smoother with FreeSync or G-Sync, but adds a slight delay. Auto: on when the display is found to refresh at a variable rate."}, &pacing, kPacing))
    s.even_pacing = static_cast<Pacing>(pacing);
  w::row_toggle({"Match the refresh rate", "Without FreeSync or G-Sync, a display at a rate that is no multiple of 60 Hz (144 Hz) runs at 120 or 60 Hz while the game does, for smooth motion: in the Fullscreen window mode as its own rate, else the desktop's, set back when the game ends."}, &s.match_refresh_rate);
  w::row_text({"Renderer", ""}, m.video_info.c_str());
}

void Menu::page_sound(MenuModel& m) {
  Settings& s = *m.settings;
  float volume = static_cast<float>(s.volume);
  if (w::row_slider({"Volume", ""}, &volume, 0, 100, 1, "%.0f%%")) s.volume = static_cast<int>(std::lround(volume));
  take_focus();
  // Ver.2006's own and those the game offers (and the one chosen, if no longer there).
  std::vector<int> offered = {0};
  if (m.music_2005 || s.music == 1) offered.push_back(1);
  if (m.music_2002 || s.music == 2) offered.push_back(2);
  if (offered.size() > 1) {
    std::vector<std::string> names;
    for (int music : offered) names.push_back(kMusics[music]);
    int chosen = static_cast<int>(std::find(offered.begin(), offered.end(), s.music) - offered.begin());
    if (chosen >= static_cast<int>(offered.size())) chosen = 0;
    if (w::row_choice({"Music", "2006: Ver.2006's own. 2005: the title's and the team select's of Virtua Striker 4 (2005), from your Rev A image beside the game's. 2002: Virtua Striker 2002's, from your image of it beside the game's, in the team select and main menu, the highlights, a win, a loss and the attract (the half time: its own setting below). From the next start."}, &chosen, names))
      s.music = offered[static_cast<std::size_t>(chosen)];
  }
  if (m.music_2002 || s.half_time_music == 1) {
    static const std::vector<std::string> kHalf = {"Original", "2002 (by score)"};
    int half = std::clamp(s.half_time_music, 0, 1);
    if (w::row_choice({"Half-time music", "Original: the game's own. 2002 (by score): Virtua Striker 2002's half-time music, one of its two pieces for a lead or one of its two for a deficit, by your score (a level score: any of the four). From your image of Virtua Striker 2002 beside the game's; from the next start."}, &half, kHalf))
      s.half_time_music = half;
  }
}

void Menu::page_controls(MenuModel& m) {
  using Kind = input::HostInput::DeviceKind;
  input::HostInput& in = *m.input;
  // An input chosen for a control taken from another of the player's.
  if (std::string note = in.take_capture_note(); !note.empty()) notify(std::move(note));
  static constexpr std::pair<Kind, const char*> kKinds[] = {
      {Kind::Keyboard, "Keyboard"}, {Kind::Gamepad, "Gamepad"}, {Kind::Joystick, "Wheel and other controllers"}};
  ImGui::Indent(px(12));
  for (auto [kind, name] : kKinds) {
    if (kind == Kind::Joystick && !in.steers()) name = "Arcade sticks and other controllers";
    if (kind != Kind::Keyboard) ImGui::SameLine(0, px(6));
    if (w::device_pill(name, controls_kind_ == kind) && controls_kind_ != kind) {
      controls_kind_ = kind;
      in.cancel_capture();
    }
    if (kind == Kind::Keyboard) take_focus();
  }
  ImGui::Unindent(px(12));
  w::gap(6);
  const Kind kind = controls_kind_;
  // The cabinet's test menu goes by its own two buttons (Virtua Striker 4
  // adds the lever and buttons while it is open: games/vs4/patches.cpp).
  if (!in.steers()) {
    w::text_wrapped("Test menu (F2): the lever up and down (or Service, F1) moves, Test (F2), a short pass or Start "
                    "chooses.",
                    theme::kSmall, theme::kDim);
    // What the extra buttons do together (games/vs4/patches.cpp; the
    // setting Extra buttons, Gameplay page).
    w::text_wrapped("Extra buttons (Gameplay page): with the ball, Through pass plays a through pass (held: the "
                    "teammate runs first, then the pass); Switch player held + Short pass is a one-two (you run on "
                    "after the pass), Switch player held + Through pass a high through pass. Without the ball, "
                    "Switch player changes your player and Through pass held brings your goalkeeper out. Each "
                    "button is on one of a player's controls only: choosing it for another takes it from the one it "
                    "was on.",
                    theme::kSmall, theme::kDim);
  }

  // Cabinets with a lever and buttons for each player (Virtua Striker 4):
  // the whole pad as two football games lay it out, for each player. FIFA
  // style (the defaults): A pass, X long pass (cross), B shoot, Y through
  // pass, LB switch player (and with a pass the one-two, with Y the lofted
  // through pass, as FIFA's modifier), RT sprint, the d-pad tactics. PES
  // style (eFootball's): Cross pass, Circle long pass, Square shoot, Triangle
  // through pass, L1 switch player (L1 + pass, L1 + Triangle as in PES), R1
  // sprint. Custom as soon as any of that player's controls is bound
  // otherwise (v1.4: only the passes and the shot counted, a player bound all
  // new kept "FIFA style"). Choosing one sets all of his. Shown at the top of
  // that player's own controls (below), so that a row is not taken for a
  // pad's.
  const bool layouts = kind == Kind::Gamepad && !in.steers();
  auto player_controls = [&](int player) {
    const std::string p = "p" + std::to_string(player) + "_";
    std::vector<std::size_t> controls;
    for (std::size_t c = 0; c < in.cabinet_control_count(); ++c)
      if (std::string(in.control_name(c)).rfind(p, 0) == 0) controls.push_back(c);
    return controls;
  };
  auto layout_bindings = [&](int layout, int, std::size_t control) {
    return in.layout_bindings(layout == 1 ? input::HostInput::Layout::Pes : input::HostInput::Layout::Fifa, kind, control);
  };
  auto layout_row = [&](int player) {
    const bool ps = in.playstation_pad();
    const std::string help =
        ps ? "FIFA style: Cross pass, Square long pass, Circle shoot, Triangle through pass, L1 switch player "
             "(L1 + pass: one-two, L1 + Triangle: lofted through pass), R2 sprint, the d-pad tactics. PES style: "
             "Cross pass, Circle long pass, Square shoot, Triangle through pass, L1 switch player (the same "
             "with L1), R1 sprint. Choosing one sets all of this player's buttons; change any of them and it "
             "reads Custom."
           : "FIFA style: A pass, X long pass, B shoot, Y through pass, LB switch player (LB + pass: one-two, "
             "LB + Y: lofted through pass), RT sprint, the d-pad tactics. PES style: A pass, B long pass, X "
             "shoot, Y through pass, LB switch player (the same with LB), RB sprint. Choosing one sets all of "
             "this player's buttons; change any of them and it reads Custom.";
    static const std::vector<std::string> names = {"FIFA style", "PES style", "Custom"};
    const std::vector<std::size_t> controls = player_controls(player);
    if (controls.empty()) return;
    int layout = 2;
    for (int i = 0; i < 2 && layout == 2; ++i) {
      bool same = true;
      for (std::size_t c : controls) same = same && in.bindings(kind, c) == layout_bindings(i, player, c);
      if (same) layout = i;
    }
    const std::string label = "P" + std::to_string(player) + " button layout";
    int chosen = layout;
    if (w::row_choice({label.c_str(), help.c_str()}, &chosen, names) && chosen < 2)
      for (std::size_t c : controls) in.set_bindings(kind, c, layout_bindings(chosen, player, c));
  };

  // The cabinet's controls and what drives each.
  const float label_w = px(150), chip_h = px(30);
  auto binding_row = [&](std::size_t control) {
    // Keys cannot hold the wheel half-way: they steer with "steer left/right".
    if (kind == Kind::Keyboard && in.control_is_axis(control)) return;
    ImGui::PushID(static_cast<int>(control));
    const ImVec2 start = ImGui::GetCursorPos();
    {
      theme::push_font(theme::Weight::Regular, theme::kLead);
      const float text_h = ImGui::GetTextLineHeight();
      ImGui::SetCursorPos(ImVec2(start.x + px(12), start.y + std::round((chip_h - text_h) * 0.5f)));
      w::text(in.control_label(control), theme::kLead);
      theme::pop_font();
    }
    const float chips_x = start.x + px(12) + label_w;
    ImGui::SetCursorPos(ImVec2(chips_x, start.y));
    const std::vector<std::string> names = in.binding_labels(kind, control);
    bool first = true;
    auto place = [&](float width) {
      if (!first) {
        ImGui::SameLine(0, px(6));
        if (ImGui::GetContentRegionAvail().x < width) {
          ImGui::NewLine();
          ImGui::SetCursorPosX(chips_x);
        }
      }
      first = false;
    };
    for (std::size_t i = 0; i < names.size(); ++i) {
      ImGui::PushID(static_cast<int>(i));
      place(w::binding_chip_width(names[i].c_str()));
      if (w::binding_chip(names[i].c_str())) in.remove_binding(kind, control, i);
      ImGui::PopID();
    }
    if (in.capturing() && capture_control_ == control) {
      place(px(200));
      w::waiting_chip(kind == Kind::Keyboard                        ? "Press a key"
                      : in.control_is_axis(control) ? "Move a stick or wheel"
                                                    : "Press a button or move a stick");
      ImGui::SameLine(0, px(6));
      if (w::pill_button("Cancel")) in.cancel_capture();
    } else {
      place(px(80));
      if (w::add_chip()) {
        in.start_capture(kind, control);
        capture_control_ = control;
      }
    }
    ImGui::PopID();
  };
  // The controls by player (p1_..., p2_...: a section each, the second
  // controller's are player 2's whichever pad presses), then the cabinet's.
  int section = -1;
  for (std::size_t control = 0; control < in.cabinet_control_count(); ++control) {
    const std::string name = in.control_name(control);
    const int player = name.rfind("p1_", 0) == 0 ? 1 : name.rfind("p2_", 0) == 0 ? 2 : 0;
    if (player != section) {
      if (section >= 0) w::divider();
      section = player;
      if (player)
        w::section(player == 1 ? "Player 1" : "Player 2",
                   player == 1 ? "The first controller to press a button, or these keys."
                               : "The second controller to press a button, or these keys.");
      else
        w::section("Cabinet", "Coins, the test menu and pausing.");
      if (player && layouts) layout_row(player);
    }
    binding_row(control);
  }

  w::divider();
  w::section("Performance", "VS4 v.2006 Enhanced's own: they work while playing, not in the menu.");
  for (std::size_t control = in.profiler_first(); control < in.control_count(); ++control) binding_row(control);

  w::divider();
  if (kind == Kind::Keyboard) {
    float speed = in.steer_speed();
    if (in.steers() && w::row_slider({"Steering speed", "How fast keys turn the wheel. Simulates analogue steering."}, &speed, 0.5f, 10.0f, 0.5f, "%.1f"))
      in.set_steer_speed(speed);
  } else {
    float deadzone = in.deadzone(kind) * 100.0f;
    if (w::row_slider({"Dead zone", "How far a stick or wheel moves before the game reads the input."}, &deadzone, 0, 50, 1, "%.0f%%"))
      in.set_deadzone(kind, deadzone / 100.0f);
    float strength = in.force_feedback() * 100.0f;
    if (in.steers() && w::row_slider({"Force feedback", "Adjusts rumble intensity."}, &strength, 0, 200, 5, "%.0f%%"))
      in.set_force_feedback(strength / 100.0f);
  }
  bool background = in.background_input();
  if (w::row_toggle({"Background input", "Allows the game to be controlled while the window is not in focus."}, &background))
    in.set_background_input(background);
  if (w::row_button({"Bindings", "Every device goes back to VS4 v.2006 Enhanced's defaults."}, "Restore the defaults")) confirm_ = Confirm::RestoreDefaults;
  const std::string file = os::utf8(os::utf8_path(in.path()).filename());
  if (w::row_button({"Controls file", ("Your bindings are kept in " + file + ".").c_str()}, "Open folder"))
    open_folder(os::utf8(os::utf8_path(in.path()).parent_path()));
}


void Menu::page_link(MenuModel& m) {
  Settings& s = *m.settings;
  const triforce::LinkStatus& link = m.link;
  if (m.restart_needed) {
    w::info_box("Changes take effect when the game restarts.");
    w::gap(4);
  }
  static const std::vector<std::string> kNumbers = {"Use Machine Value (test menu)", "1", "2", "3", "4"};
  int cabinet = std::clamp(s.cabinet, 0, 4);
  if (w::row_choice({"Cabinet number", "Give each VS4 v.2006 Enhanced its own number, 1 to 4."}, &cabinet, kNumbers)) s.cabinet = cabinet;
  take_focus();
  w::row_toggle({"Link using LAN", "Automatically links cabinets using copies of VS4 v.2006 Enhanced on your local network."}, &s.lan);

  // Who it sees, with a dot: green linked, blue looking, red trouble.
  std::string linked, found;
  for (int n = 1; n <= 4; ++n) {
    if (link.connected[n]) linked += (linked.empty() ? "" : ", ") + std::to_string(n);
    else if (link.found[n]) found += (found.empty() ? "" : ", ") + std::to_string(n);
  }
  std::string status;
  ImU32 dot = theme::kFaint;
  if (!link.on || link.cabinet == 0) {
    status = "Not linked.";
  } else if (!link.error.empty()) {
    status = link.error;
    dot = theme::kRed;
  } else if (link.clash) {
    status = "Another cabinet is also number " + std::to_string(link.cabinet) + ": give each one its own number.";
    dot = theme::kRed;
  } else if (!linked.empty()) {
    status = "This is cabinet " + std::to_string(link.cabinet) + ", linked with " + linked + ".";
    dot = theme::kGreen;
  } else if (!found.empty()) {
    status = "This is cabinet " + std::to_string(link.cabinet) + ". Found " + found + ", linking...";
    dot = theme::kBlue;
  } else {
    status = "This is cabinet " + std::to_string(link.cabinet) + ", looking for other cabinets " +
             (s.lan ? "on this computer and the local network." : "on this computer.");
    dot = theme::kBlue;
  }
  w::gap(6);
  ImGui::Indent(px(12));
  {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float dot_r = px(5);
    theme::push_font(theme::Weight::Regular, theme::kBody);
    const float line_h = ImGui::GetTextLineHeight();
    theme::pop_font();
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + dot_r, p.y + line_h * 0.5f), dot_r, ImGui::GetColorU32(dot));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + dot_r * 2 + px(8));
    w::text_wrapped(status.c_str(), theme::kBody, theme::kChalk);
  }
  for (const std::string& other : link.incompatible) {
    const std::string line = "VS4 v.2006 Enhanced at " + other + " can't link with this one: run the same version on every cabinet.";
    w::text_wrapped(line.c_str(), theme::kBody, theme::kDim);
  }
  ImGui::Unindent(px(12));
}

// ---- Confirmations ----------------------------------------------------------------------------

// Live information only: no recording, captures or file output.
void Menu::page_profiler(MenuModel& m) {
  const Profiler::LiveStats& p = m.profile;
  char text[256];
  w::section("Live performance");
  std::snprintf(text, sizeof(text), "%.1f fps · game %.1f ms · busy %.1f ms · p99 %.1f ms",
                static_cast<double>(p.fps), static_cast<double>(p.guest_ms), static_cast<double>(p.busy_ms),
                static_cast<double>(p.p99_ms));
  w::row_text({"Frame times", "Recent game frames; busy time excludes idle and renderer waits."}, text);
  std::snprintf(text, sizeof(text), "%llu drops · %llu hitches", static_cast<unsigned long long>(p.drops),
                static_cast<unsigned long long>(p.hitches));
  w::row_text({"Drops", "Retraces without a new frame; hitches are frames much longer than the recent median."}, text);
  if (p.system_cpu >= 0) std::snprintf(text, sizeof(text), "%.0f%%", static_cast<double>(p.system_cpu));
  else std::snprintf(text, sizeof(text), "unavailable");
  w::row_text({"Computer CPU", "The whole computer's CPU use."}, text);
  std::snprintf(text, sizeof(text), "%u textures, %.0f MB · %u pipelines", p.textures, p.texture_mb, p.pipelines);
  w::row_text({"GPU", "Game textures and pipelines in use; texture memory is an estimate."}, text);
  std::snprintf(text, sizeof(text), "%.0f ms queued · %llu underruns", static_cast<double>(p.audio_ms),
                static_cast<unsigned long long>(p.audio_underruns));
  w::row_text({"Sound", "An underrun is a gap in the output queue."}, text);
  if (!p.scene.empty() || !p.course.empty()) {
    const std::string where = p.scene + (p.course.empty() ? "" : " · " + p.course);
    w::row_text({"Scene", ""}, where.c_str());
  }
  w::gap(6);
  take_focus();
  if (m.toggle_overlay) {
    bool overlay = m.overlay;
    std::string help = "Show live information over the game.";
    const std::string key = profiler_key(m, "profile_overlay");
    if (!key.empty()) help += " " + key + " shows and hides it.";
    if (w::row_toggle({"Performance overlay", help.c_str()}, &overlay)) m.toggle_overlay();
  }
}

void Menu::draw_confirm(MenuModel& m) {
  const char* const kId = "##confirm";
  if (confirm_ == Confirm::None) {
    if (ImGui::IsPopupOpen(kId)) {
      // Closed by Esc or B: the popup follows.
      ImGui::SetNextWindowPos(ImVec2(-1000, -1000));
      if (ImGui::BeginPopupModal(kId, nullptr, kScreenFlags | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
      }
    }
    return;
  }
  if (!ImGui::IsPopupOpen(kId)) ImGui::OpenPopup(kId);
  const ImGuiIO& io = ImGui::GetIO();
  const float width = std::min(px(460), io.DisplaySize.x - px(64));
  ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0), ImVec2(width, FLT_MAX));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(24), px(24)));
  if (ImGui::BeginPopupModal(kId, nullptr, kScreenFlags | ImGuiWindowFlags_AlwaysAutoResize)) {
    window_panel(theme::kPanel, px(14));
    const char* heading = "";
    std::string text;
    const char* action = "";
    w::Kind kind = w::Kind::Primary;
    std::string title = m.title;
    switch (confirm_) {
      case Confirm::Quit:
        title = "Quit " + std::string(m.title) + "?";
        heading = title.c_str();
        text = "Your settings are saved. A race in progress ends, and the game closes.";
        action = "Quit";
        kind = w::Kind::Danger;
        break;
      case Confirm::QuitMatch:
        heading = "Abandon the match?";
        text = "The match ends now. Against the COM it counts as lost 0:3; between two players, or the COM against "
               "the COM, it isn't counted.";
        action = "Abandon match";
        kind = w::Kind::Danger;
        break;
      case Confirm::TestMenu:
        heading = "Open the test menu?";
        text = "The game restarts into the operator's menu.";
        if (m.linked) text += " Linked cabinets lose the link.";
        action = "Test menu";
        break;
      case Confirm::RestoreDefaults:
        heading = "Restore the default controls?";
        text = "Every device's bindings go back to VS4 v.2006 Enhanced's defaults.";
        action = "Restore";
        kind = w::Kind::Danger;
        break;
      case Confirm::None: break;
    }
    w::text_wrapped(heading, theme::kTitle, theme::kChalk, theme::Weight::Bold);
    w::gap(4);
    w::text_wrapped(text.c_str(), theme::kBody, theme::kDim);
    w::gap(10);
    float cancel_w, action_w;
    {
      theme::push_font(theme::Weight::Regular, theme::kBody);
      cancel_w = std::round(ImGui::CalcTextSize("Cancel").x + px(32));
      theme::pop_font();
      theme::push_font(theme::Weight::Bold, theme::kBody);
      action_w = std::round(ImGui::CalcTextSize(action).x + px(32));
      theme::pop_font();
    }
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - cancel_w - px(10) - action_w);
    if (w::pill_button("Cancel")) confirm_ = Confirm::None;
    ImGui::SetItemDefaultFocus();
    ImGui::SameLine(0, px(10));
    if (w::pill_button(action, kind)) {
      const Confirm what = confirm_;
      confirm_ = Confirm::None;
      switch (what) {
        case Confirm::Quit:
          if (m.quit) m.quit();
          break;
        case Confirm::QuitMatch:
          if (m.quit_match) m.quit_match();
          set_open(false);
          break;
        case Confirm::TestMenu:
          if (m.test_menu) m.test_menu();
          break;
        case Confirm::RestoreDefaults:
          if (m.input) m.input->restore_defaults();
          break;
        case Confirm::None: break;
      }
    }
    if (confirm_ == Confirm::None) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  ImGui::PopStyleVar();
}

// ---- Over the game ----------------------------------------------------------------------------

void Menu::draw_paused(MenuModel& m) {
  const ImGuiIO& io = ImGui::GetIO();
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  dl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, theme::alpha(theme::kAsphalt, 0.3f));
  // A pill: "Paused", then the keys that resume.
  const std::string keys = pause_keys(m);
  std::vector<std::string> caps;
  for (std::size_t start = 0; start < keys.size();) {
    const std::size_t sep = keys.find(" / ", start);
    caps.push_back(keys.substr(start, sep == std::string::npos ? std::string::npos : sep - start));
    if (sep == std::string::npos) break;
    start = sep + 3;
  }
  const float row = px(56), pad = px(28), gap = px(18);
  // Keycaps with words between them ("or") and after the last.
  auto caps_width = [&](const std::vector<std::string>& list, const char* last, std::vector<ImVec2>* sizes) {
    float w = 0;
    theme::push_font(theme::Weight::Bold, theme::kSmall);
    for (const std::string& cap : list) {
      sizes->push_back(ImGui::CalcTextSize(cap.c_str()) + ImVec2(px(14), px(6)));
      w += sizes->back().x + px(6);
    }
    theme::pop_font();
    theme::push_font(theme::Weight::Regular, theme::kHelp);
    if (!list.empty()) w += (list.size() - 1) * (ImGui::CalcTextSize("or").x + px(6)) + ImGui::CalcTextSize(last).x;
    theme::pop_font();
    return w;
  };
  auto draw_caps = [&](float x, float mid, const std::vector<std::string>& list, const std::vector<ImVec2>& sizes, const char* last) {
    for (std::size_t i = 0; i < list.size(); ++i) {
      const ImVec2 cmin(x, std::round(mid - sizes[i].y * 0.5f));
      dl->AddRectFilled(cmin, cmin + sizes[i], theme::kPanel, px(6));
      dl->AddRect(cmin, cmin + sizes[i], theme::kLine, px(6), 0, 1.0f);
      theme::push_font(theme::Weight::Bold, theme::kSmall);
      const ImVec2 ts = ImGui::CalcTextSize(list[i].c_str());
      dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), cmin + ImVec2(std::round((sizes[i].x - ts.x) * 0.5f), std::round((sizes[i].y - ts.y) * 0.5f)),
                  theme::kChalk, list[i].c_str());
      theme::pop_font();
      x += sizes[i].x + px(6);
      theme::push_font(theme::Weight::Regular, theme::kHelp);
      const char* word = i + 1 < list.size() ? "or" : last;
      const ImVec2 ws = ImGui::CalcTextSize(word);
      dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(x, std::round(mid - ws.y * 0.5f)), theme::kDim, word);
      x += ws.x + px(6);
      theme::pop_font();
    }
  };
  theme::push_font(theme::Weight::Bold, 24);
  const ImVec2 title = ImGui::CalcTextSize("Paused");
  theme::pop_font();
  std::vector<ImVec2> cap_sizes;
  const float keys_w = caps_width(caps, "resumes", &cap_sizes);
  // A second row, inside: the button that saves the state (save_states.h).
  const std::vector<std::string> save_caps = {"Y", "Triangle"};
  std::vector<ImVec2> save_sizes;
  const float save_w = save_hint_ ? caps_width(save_caps, "saves the state", &save_sizes) : 0;
  const float h = save_hint_ ? row * 2 - px(8) : row;
  const float width = std::max(pad * 2 + title.x + (caps.empty() ? 0 : gap * 2 + 1 + keys_w), pad * 2 + save_w);
  const ImVec2 min(std::round((io.DisplaySize.x - width) * 0.5f), std::round((io.DisplaySize.y - h) * 0.5f));
  const ImVec2 max = min + ImVec2(width, h);
  const float rounding = save_hint_ ? px(20) : h * 0.5f;
  dl->AddRectFilled(min, max, theme::alpha(theme::kAsphaltDeep, 0.92f), rounding);
  dl->AddRect(min, max, theme::kLine, rounding, 0, 1.0f);
  float x = min.x + pad;
  theme::push_font(theme::Weight::Bold, 24);
  dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(x, std::round(min.y + (row - title.y) * 0.5f)), theme::kChalk, "Paused");
  theme::pop_font();
  x += title.x;
  if (!caps.empty()) {
    x += gap;
    dl->AddLine(ImVec2(x, min.y + px(16)), ImVec2(x, min.y + row - px(16)), theme::kLine);
    x += gap;
    draw_caps(x, min.y + row * 0.5f, caps, cap_sizes, "resumes");
  }
  if (save_hint_) {
    const float split = min.y + row - px(4);
    dl->AddLine(ImVec2(min.x + pad, split), ImVec2(max.x - pad, split), theme::kLine);
    draw_caps(std::round(min.x + (width - save_w) * 0.5f), std::round((split + max.y) * 0.5f), save_caps, save_sizes, "saves the state");
  }
}

// A question over the game: a card in the middle, the question and what the
// buttons do.
void Menu::draw_prompt() {
  const ImGuiIO& io = ImGui::GetIO();
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  dl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, theme::alpha(theme::kAsphalt, 0.6f));
  theme::push_font(theme::Weight::Bold, 24);
  const ImVec2 q = ImGui::CalcTextSize(prompt_.c_str());
  theme::pop_font();
  theme::push_font(theme::Weight::Regular, theme::kHelp);
  const ImVec2 a = ImGui::CalcTextSize(prompt_answers_.c_str());
  theme::pop_font();
  const float pad = px(28), gap = px(14), bar = progress_ >= 0 ? px(10) : 0;
  const float width = std::max({q.x, a.x, px(360)}) + 2 * pad,
              height = q.y + gap + a.y + 2 * pad + (bar > 0 ? gap + bar : 0);
  const ImVec2 min(std::round((io.DisplaySize.x - width) * 0.5f), std::round((io.DisplaySize.y - height) * 0.5f));
  const ImVec2 max = min + ImVec2(width, height);
  dl->AddRectFilled(min, max, theme::alpha(theme::kAsphaltDeep, 0.95f), px(16));
  dl->AddRect(min, max, theme::kLine, px(16), 0, 1.0f);
  theme::push_font(theme::Weight::Bold, 24);
  dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(std::round(min.x + (width - q.x) * 0.5f), min.y + pad), theme::kChalk,
              prompt_.c_str());
  theme::pop_font();
  theme::push_font(theme::Weight::Regular, theme::kHelp);
  dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(std::round(min.x + (width - a.x) * 0.5f), min.y + pad + q.y + gap),
              theme::kDim, prompt_answers_.c_str());
  theme::pop_font();
  if (bar > 0) {
    const ImVec2 from(min.x + pad, min.y + pad + q.y + gap + a.y + gap), to(max.x - pad, from.y + bar);
    dl->AddRectFilled(from, to, theme::kPanel, bar * 0.5f);
    const float fill = std::clamp(progress_, 0.0f, 1.0f);
    if (fill > 0) dl->AddRectFilled(from, ImVec2(from.x + (to.x - from.x) * fill, to.y), theme::kMarquee, bar * 0.5f);
  }
}

// The live numbers over the game, while it plays: frame times and a graph,
// drops and hitches, and the computer's load.
void Menu::draw_profiler_overlay(MenuModel& m) {
  const Profiler::LiveStats& p = m.profile;
  const ImGuiIO& io = ImGui::GetIO();
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  const float margin = px(14), pad = px(12), graph_h = px(38);
  const float width = std::min(px(336), io.DisplaySize.x - 2 * margin);

  std::string keys;
  auto add_key = [&](const char* control, const char* what) {
    const std::string key = profiler_key(m, control);
    if (!key.empty()) keys += (keys.empty() ? "" : " · ") + key + " " + what;
  };
  add_key("profile_overlay", "hide");
  const bool scene = !p.scene.empty() || !p.course.empty();
  const int lines = 5 + (scene ? 1 : 0) + (keys.empty() ? 0 : 1);
  const float height = pad * 2 + static_cast<float>(lines) * px(18) + graph_h + px(6);

  const ImVec2 min(margin, margin), max(min.x + width, min.y + height);
  dl->AddRectFilled(min, max, theme::alpha(theme::kAsphaltDeep, 0.82f), px(10));
  dl->AddRect(min, max, theme::alpha(theme::kLine, 0.9f), px(10), 0, 1.0f);

  float y = min.y + pad;
  auto line = [&](const char* text, float size, ImU32 colour, theme::Weight weight = theme::Weight::Regular) {
    theme::push_font(weight, size);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(min.x + pad, y), colour, text);
    y += px(18);
    theme::pop_font();
  };

  line("Performance", theme::kBody, theme::kChalk, theme::Weight::Bold);

  char text[200];
  if (p.fps > 0)
    std::snprintf(text, sizeof(text), "%.1f fps · frame %.1f ms · busy %.1f · p99 %.1f", static_cast<double>(p.fps),
                  static_cast<double>(p.guest_ms), static_cast<double>(p.busy_ms), static_cast<double>(p.p99_ms));
  else
    std::snprintf(text, sizeof(text), "frame %.1f ms · busy %.1f ms · p99 %.1f ms", static_cast<double>(p.guest_ms),
                  static_cast<double>(p.busy_ms), static_cast<double>(p.p99_ms));
  line(text, theme::kBody, theme::kChalk);

  // The last frames' game times: a line at 16.7 ms (one frame a retrace).
  {
    const float x = min.x + pad, w = width - 2 * pad;
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + graph_h), theme::alpha(theme::kBlack, 0.35f), px(4));
    float top = 33.4f;
    for (const float v : p.graph) top = std::max(top, v);
    const float unit = graph_h / top;
    const float target = y + graph_h - 16.683f * unit;
    dl->AddLine(ImVec2(x, target), ImVec2(x + w, target), theme::alpha(theme::kGreen, 0.45f), 1.0f);
    if (p.graph.size() > 1) {
      std::vector<ImVec2> points;
      points.reserve(p.graph.size());
      const float dx = w / static_cast<float>(p.graph.size() - 1);
      for (std::size_t i = 0; i < p.graph.size(); ++i)
        points.emplace_back(x + dx * static_cast<float>(i), y + graph_h - std::min(p.graph[i], top) * unit);
      dl->AddPolyline(points.data(), static_cast<int>(points.size()),
                      p.p99_ms > 20.0f ? theme::kMarquee : theme::kBlue, 0, px(1.5f));
    }
    y += graph_h + px(6);
  }

  if (p.system_cpu >= 0)
    std::snprintf(text, sizeof(text), "Drops %llu · hitches %llu · CPU %.0f%%",
                  static_cast<unsigned long long>(p.drops), static_cast<unsigned long long>(p.hitches),
                  static_cast<double>(p.system_cpu));
  else
    std::snprintf(text, sizeof(text), "Drops %llu · hitches %llu",
                  static_cast<unsigned long long>(p.drops), static_cast<unsigned long long>(p.hitches));
  line(text, theme::kBody, theme::kDim);

  std::snprintf(text, sizeof(text), "%u textures (%.0f MB) · %u pipelines · audio %.0f ms", p.textures, p.texture_mb,
                p.pipelines, static_cast<double>(p.audio_ms));
  line(text, theme::kBody, theme::kDim);

  std::snprintf(text, sizeof(text), "%llu audio underruns", static_cast<unsigned long long>(p.audio_underruns));
  line(text, theme::kBody, p.audio_underruns ? theme::kMarquee : theme::kDim);

  if (scene) {
    const std::string where = p.scene + (p.course.empty() ? "" : " · " + p.course);
    line(where.c_str(), theme::kBody, theme::kChalk);
  }
  if (!keys.empty()) line(keys.c_str(), theme::kSmall, theme::kFaint);
}

// Along the foot: each control in a key cap, what it does beside it, the
// pairs side by side and centred (on two lines when the window is narrow).
// Compact (set_hint_bar): a plate as wide as its pairs, at the bottom left
// (the notices then above it), not the whole width. Returns how high it
// reaches from the foot.
float Menu::draw_hint_bar() {
  const ImGuiIO& io = ImGui::GetIO();
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  theme::push_font(theme::Weight::Regular, 15);
  const float key_pad = px(7), key_gap = px(7), pair_gap = px(22), pad_y = px(9), line_gap = px(6);
  const float pad_x = px(14), foot = hint_compact_ ? px(18) : 0.0f;
  const float key_h = ImGui::GetFontSize() + px(6);
  auto key_width = [&](const std::string& key) { return key.empty() ? 0.0f : ImGui::CalcTextSize(key.c_str()).x + 2 * key_pad + key_gap; };
  std::vector<float> widths;
  for (const auto& [key, what] : hint_bar_) widths.push_back(key_width(key) + ImGui::CalcTextSize(what.c_str()).x);
  // The pairs in lines that fit the width.
  const float room = io.DisplaySize.x - px(32) - (hint_compact_ ? 2 * pad_x : 0.0f);
  std::vector<std::pair<std::size_t, float>> lines;  // first pair, width
  for (std::size_t i = 0; i < widths.size(); ++i) {
    if (lines.empty() || lines.back().second + pair_gap + widths[i] > room) lines.push_back({i, widths[i]});
    else lines.back().second += pair_gap + widths[i];
  }
  const float bar_h = static_cast<float>(lines.size()) * key_h + static_cast<float>(lines.size() - 1) * line_gap + 2 * pad_y;
  if (hint_compact_) {
    float widest = 0;
    for (const auto& line : lines) widest = std::max(widest, line.second);
    const float w = widest + 2 * pad_x;
    const ImVec2 min(foot, io.DisplaySize.y - foot - bar_h);
    const ImVec2 max(min.x + w, io.DisplaySize.y - foot);
    dl->AddRectFilled(min, max, theme::alpha(theme::kAsphaltDeep, 0.86f), px(8));
    dl->AddRect(min, max, theme::kLine, px(8), 0, 1.0f);
  } else {
    const ImVec2 bar_min(0, io.DisplaySize.y - bar_h);
    dl->AddRectFilled(bar_min, io.DisplaySize, theme::alpha(theme::kAsphaltDeep, 0.82f));
    dl->AddLine(bar_min, ImVec2(io.DisplaySize.x, bar_min.y), theme::kLine, 1.0f);
  }
  const float top = io.DisplaySize.y - foot - bar_h;
  for (std::size_t l = 0; l < lines.size(); ++l) {
    const std::size_t end = l + 1 < lines.size() ? lines[l + 1].first : hint_bar_.size();
    float x = hint_compact_ ? foot + pad_x : std::round((io.DisplaySize.x - lines[l].second) * 0.5f);
    const float y = top + pad_y + static_cast<float>(l) * (key_h + line_gap);
    for (std::size_t i = lines[l].first; i < end; ++i) {
      const auto& [key, what] = hint_bar_[i];
      if (!key.empty()) {
        const float key_w = ImGui::CalcTextSize(key.c_str()).x + 2 * key_pad;
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + key_w, y + key_h), theme::kPanel, px(5));
        dl->AddRect(ImVec2(x, y), ImVec2(x + key_w, y + key_h), theme::kMarquee, px(5), 0, 1.0f);
        dl->AddText(ImVec2(x + key_pad, y + px(3)), theme::kMarquee, key.c_str());
      }
      dl->AddText(ImVec2(x + key_width(key), y + px(3)), theme::kChalk, what.c_str());
      x += widths[i] + pair_gap;
    }
  }
  theme::pop_font();
  return foot + bar_h;
}

void Menu::draw_notices(float lift) {
  const auto now = Clock::now();
  std::erase_if(notices_, [&](const Notice& n) { return n.until <= now; });
  if (notices_.empty()) return;
  const ImGuiIO& io = ImGui::GetIO();
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  const float margin = px(16), pad_y = px(14), pad_x = px(18), icon = px(20), gap = px(8);
  const float width = std::min(px(440), io.DisplaySize.x - 2 * margin);
  const float text_w = width - 2 * pad_x - icon - px(12);
  theme::push_font(theme::Weight::Regular, 15);
  // Newest at the bottom, the older ones stacked above it.
  float bottom = io.DisplaySize.y - (lift > 0 ? lift + gap : margin);
  for (auto it = notices_.rbegin(); it != notices_.rend(); ++it) {
    const Notice& n = *it;
    const float in = std::min(1.0f, std::chrono::duration<float>(now - n.shown).count() / kNoticeIn);
    const float out = std::min(1.0f, std::chrono::duration<float>(n.until - now).count() / kNoticeOut);
    const float a = std::min(in, out);
    const ImVec2 ts = ImGui::CalcTextSize(n.text.c_str(), nullptr, false, text_w);
    const float h = std::max(ts.y, icon) + 2 * pad_y;
    const ImVec2 min(margin, std::round(bottom - h)), max(margin + width, bottom);
    const bool problem = n.kind == NoticeKind::Problem;
    dl->AddRectFilled(min, max, theme::alpha(theme::kPanel, 0.94f * a), px(12));
    dl->AddRect(min, max, theme::alpha(problem ? theme::kRed : theme::kLine, (problem ? 0.5f : 1.0f) * a), px(12), 0, 1.0f);
    theme::draw_icon(dl, problem ? theme::Icon::Warning : theme::Icon::Info,
                     ImVec2(min.x + pad_x + icon * 0.5f, min.y + pad_y + icon * 0.5f), icon,
                     theme::alpha(problem ? theme::kRed : theme::kBlue, a));
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(min.x + pad_x + icon + px(12), min.y + pad_y),
                theme::alpha(theme::kChalk, a), n.text.c_str(), nullptr, text_w);
    bottom = min.y - gap;
  }
  theme::pop_font();
}

void Menu::prepare(SDL_GPUCommandBuffer* cmd) {
  if (!initialised_ || !rendered_) return;
  ImGui_ImplSDLGPU3_PrepareDrawData(ImGui::GetDrawData(), cmd);
}

void Menu::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass) {
  if (!initialised_ || !rendered_) return;
  ImGui_ImplSDLGPU3_RenderDrawData(ImGui::GetDrawData(), cmd, pass);
  rendered_ = false;
}

}  // namespace app
