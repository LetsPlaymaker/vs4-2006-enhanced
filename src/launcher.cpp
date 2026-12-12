// SPDX-License-Identifier: GPL-3.0-or-later

#include "launcher.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>

#include "app/menu_theme.h"
#include "app/menu_widgets.h"
#include "app/this_pc.h"
#include "os/utf8.h"
#include "rev_a.h"
#include "vs2002.h"

namespace vs4e {

namespace w = app::widgets;
namespace theme = app::theme;
using theme::px;

namespace {

const char* const kPageNames[] = {"Play", "Game", "Gameplay", "Video", "Sound", "Controls", "Names", "Info"};

// The files the game itself reads, in its user folder.
constexpr const char* kSettingsFile = "settings_vs4.toml";
constexpr const char* kControlsFile = "controls_vs4.toml";

}  // namespace

Launcher::Launcher(SDL_Window* window, app::Menu* menu, fs::path home) : window_(window), menu_(menu) {
  package_ok_ = game_.open(home, &package_error_);
  if (package_ok_) {
    game_.ensure_names_file(game_.user_dir());
    load_files();
    options_ = load_launcher_options(game_.user_dir());
    if (options_.check_updates) update_.start();
    // An image put in the ISO folder is offered at once (and looked for
    // again while the window is open: tick()).
    look_in_folders();
  }
  model_.title = VS4E_NAME;
  model_.settings = &settings_;
  model_.input = input_ok_ ? &input_ : nullptr;
  // Everything Virtua Striker 4's own menu offers (games/vs4/main.cpp sets
  // the game's side of each).
  model_.edited_data = model_.camera_distance = model_.ball = model_.time_limits = model_.match_length = true;
  model_.marker_size = model_.best_replays = model_.time_of_day = model_.ball_trail = true;
  model_.button_hints = model_.shirt_names = model_.com_level = model_.draws = model_.stadium = true;
  model_.ad_boards = model_.com_keeper = model_.match_clock = model_.substitutions = true;
  model_.line_up = model_.squads = model_.offside = true;
  model_.player_switch = model_.action_buffer = model_.extra_buttons = true;
  model_.presets = true;
  model_.link_page = false;
  model_.video_info = "chosen by the game when it starts";
}

void Launcher::load_files() {
  std::error_code ec;
  fs::create_directories(game_.user_dir(), ec);
  // As the game does: a first start (no file yet) has the recommended preset.
  settings_path_ = os::utf8(game_.user_dir() / kSettingsFile);
  settings_ = app::Settings{};
  const bool first_start = !fs::exists(os::utf8_path(settings_path_), ec);
  if (first_start) app::apply_first_start_preset(&settings_);
  settings_problem_.clear();
  adapted_.clear();
  if (!app::load_settings(settings_path_, &settings_, &settings_problem_)) {
    settings_problem_ = settings_path_ + ": " + settings_problem_ + ". The game keeps it aside and uses its defaults.";
    saved_settings_ = settings_;
  } else {
    settings_problem_.clear();
    saved_settings_ = settings_;
    // Checked at each start: settings made on another computer (the folder
    // copied, as from a PC to a Steam Deck) are adapted to this one, and
    // saved so (save_files).
    if (!first_start) adapted_ = app::adapt_to_this_pc(&settings_);
    if (settings_.adapted_to != saved_settings_.adapted_to) {
      std::string error;
      app::SettingsParts parts;
      parts.link = false;
      if (app::save_settings(settings_path_, settings_, &error, parts)) saved_settings_ = settings_;
    }
  }

  input_.set_control_set(input::HostInput::ControlSet::Players);
  std::string error;
  input_.load(os::utf8(game_.user_dir() / kControlsFile), &error);
  if (!input_ok_) {
    input_ok_ = input_.init(&error);
  }
}

void Launcher::save_files() {
  if (!package_ok_) return;
  if (settings_ != saved_settings_ && settings_problem_.empty()) {
    std::string error;
    // The file has what the game's menu shows (as the game writes it).
    app::SettingsParts parts;
    parts.link = false;
    if (app::save_settings(settings_path_, settings_, &error, parts)) saved_settings_ = settings_;
    else menu_->notify("Settings not saved: " + error, app::NoticeKind::Problem);
  }
  if (input_ok_) {
    std::string error;
    if (!input_.save(&error) && !error.empty()) menu_->notify("Controls not saved: " + error, app::NoticeKind::Problem);
  }
}

bool Launcher::handle_event(const SDL_Event& e) {
  if (input_ok_) {
    if (input_.capturing() && input_.capture_event(e)) return true;
    input_.handle_event(e);
  }
  return false;
}

void Launcher::look_in_folders() {
  if (game_.image_found() || game_.building() || !chosen_.empty()) return;
  chosen_ = game_.image_in_folders();
  if (chosen_.empty()) return;
  chosen_from_folder_ = true;
  check_chosen();
  // Built already (a folder copied from another computer, or the image moved):
  // the image found takes the remembered one's place, nothing is built again.
  if (chosen_ok_ && game_.why_build().empty() && game_.adopt_image(chosen_)) {
    chosen_.clear();
    chosen_ok_ = false;
    return;
  }
  focus_page_ = true;  // on to building
}

void Launcher::tick() {
  if (input_ok_) input_.poll();
  save_files();
  // "Music" 2005 only with Virtua Striker 4 (Rev A) beside the game's image
  // (games/vs4/rev_a.h), 2002 with Virtua Striker 2002 (vs2002.h): looked for
  // each time the Sound page opens.
  if (page_ != Page::Sound && page_ != Page::Game) {
    sound_checked_ = false;
  } else if (!sound_checked_) {
    sound_checked_ = true;
    model_.music_2005 = !game_.image().empty() && !vs4_rev_a::find(game_.image()).empty();
    model_.ad_boards_2005 = model_.music_2005;
    model_.music_2002 = !game_.image().empty() && !vs4_vs2002::find_music(game_.image()).empty();
  }
  if (package_ok_ && SDL_GetTicks() >= next_scan_ms_) {
    next_scan_ms_ = SDL_GetTicks() + 2000;
    look_in_folders();
  }
  // Optional discs put beside the image while the Play page shows it.
  if (chosen_ok_ && page_ == Page::Play && !game_.building() && SDL_GetTicks() >= next_extras_ms_) look_for_extras();
  {
    std::lock_guard<std::mutex> lock(chosen_mutex_);
    if (chosen_new_) {
      chosen_ = chosen_pending_;
      chosen_new_ = false;
      chosen_from_folder_ = false;
      check_chosen();
      focus_page_ = true;  // on to the next step
    }
  }
  if (!build_handled_ && game_.build_finished() && !game_.building()) {
    build_handled_ = true;
    game_.refresh();
    if (game_.build_ok()) chosen_.clear();
    focus_page_ = true;  // Play, or what to do about the problem
  }
}

void SDLCALL Launcher::on_dialog(void* self, const char* const* files, int) {
  auto* launcher = static_cast<Launcher*>(self);
  std::lock_guard<std::mutex> lock(launcher->chosen_mutex_);
  if (files && files[0]) {
    launcher->chosen_pending_ = files[0];
    launcher->chosen_new_ = true;
  }
}

void Launcher::choose_image() {
  static const SDL_DialogFileFilter kFilters[] = {{"Disc images (.iso, .gcm)", "iso;gcm"}, {"All files", "*"}};
  // It opens in the program's folder (the trailing separator: a folder, no file name).
  dialog_folder_ = os::utf8(fs::path(game_.home()).make_preferred()) + std::string(1, fs::path::preferred_separator);
  SDL_ShowOpenFileDialog(on_dialog, this, window_, kFilters, 2, dialog_folder_.c_str(), false);
}

void Launcher::build(const std::string& image) {
  build_handled_ = false;
  focus_page_ = true;  // Cancel
  game_.start_build(image);
}

void Launcher::play() {
  save_files();
  play_ = true;  // main() closes the window and runs the game
}

void Launcher::problem(const std::string& message) { w::info_box(message.c_str(), true); }

void Launcher::check_chosen() {
  chosen_ok_ = game_.check_image(chosen_, &chosen_message_);
  extra_vs2002_.clear();
  extra_rev_a_.clear();
  if (chosen_ok_) look_for_extras();
}

void Launcher::look_for_extras() {
  next_extras_ms_ = SDL_GetTicks() + 3000;
  extra_rev_a_ = vs4_rev_a::find(chosen_);
  extra_vs2002_ = Game::vs2002_beside(chosen_);
}

void Launcher::draw_discs() {
  const bool vs2002 = !extra_vs2002_.empty(), rev_a = !extra_rev_a_.empty();
  auto disc = [](bool required, bool found, const char* name, const char* what) {
    const std::string status = std::string(required ? "Required" : "Optional") + (found ? " - found:  " : " - not found:  ");
    w::text((status + name).c_str(), theme::kBody, found ? theme::kGreen : theme::kFaint, theme::Weight::Bold);
    w::text_wrapped(what, theme::kSmall, theme::kDim);
    w::gap(4);
  };
  w::section("Your discs", "Optional discs are read from the game image's folder at each start: no new build.");
  disc(true, true, "Virtua Striker 4 Ver.2006 (Export, GVSJ8P)",
       "The game is built from it, the 15 added countries too: their squads, kits, flags and select panels.");
  disc(false, vs2002, "Virtua Striker 2002 (GameCube, USA)",
       "The announcer's calls of 10 new countries, its league background for the league's screens, and its "
       "music (Sound page: Music 2002, Half-time music). As .iso, .gcm or .ciso.");
  disc(false, rev_a, "Virtua Striker 4 of 2005 (Export, Rev A)",
       "The announcer's own calls of 9 new countries, the original select panels, list flags and kit icons of 11, "
       "its title and team select music (Sound page: Music 2005) and its ad boards (Game page: Ad boards 2005). Decrypted, as .iso, .gcm or .bin.");

  // What the game has with these discs (games/vs4/voices.h: Egypt's and
  // Austria's calls are on the game's disc, Hungary's, Wales' and Kuwait's
  // are made of its words; Virtua Striker 2002 has 10, Rev A 9 of them).
  const char* get;
  if (vs2002 && rev_a)
    get = "Everything: the announcer calls all 15 new countries by name (9 with Rev A's own calls, Bolivia, "
          "Liberia, Tahiti and Thailand from Virtua Striker 2002, Austria and Egypt from this game's disc), the "
          "original panels, flags and kit icons of 11 countries, Virtua Striker 2002's league background, and "
          "the music of 2005 and of 2002 to choose.";
  else if (rev_a)
    get = "The announcer calls 11 of the 15 new countries by name (9 with Rev A's own calls, Austria and Egypt "
          "from this game's disc), the original panels, flags and kit icons of 11 countries, and the music of 2005 "
          "to choose. Missing: the calls of Bolivia, Liberia, Tahiti and Thailand, the league background and the "
          "music of 2002 (Virtua Striker 2002).";
  else if (vs2002)
    get = "The announcer calls all 15 new countries by name (10 from Virtua Striker 2002, Austria and Egypt from "
          "this game's disc, Hungary, Wales and Kuwait made of its words), the league gets Virtua Striker "
          "2002's background, and its music is there to choose. Missing: Rev A's own calls, its original panels, "
          "flags and kit icons, and the music of 2005.";
  else
    get = "The game with all 15 new countries. The announcer calls 5 of them by name (Austria and Egypt from this "
          "game's disc, Hungary, Wales and Kuwait made of its words), the other 10 without their name. Missing: "
          "the optional discs' calls, Rev A's original panels, flags and kit icons, the music of 2005 and 2002 and "
          "the league background. Everything plays the same.";
  w::text("If you build now, you get:", theme::kBody, theme::kChalk, theme::Weight::Bold);
  w::text_wrapped(get, theme::kBody, theme::kDim);
}

void Launcher::save_options() {
  std::string error;
  if (!save_launcher_options(game_.user_dir(), options_, &error))
    menu_->notify("Not saved: " + error, app::NoticeKind::Problem);
}

void Launcher::draw_update() {
  if (update_.state() != UpdateCheck::State::Newer) return;
  const std::string heading = "Version " + update_.latest() + " is available";
  w::text(heading.c_str(), theme::kLead, theme::kGreen, theme::Weight::Bold);
  w::text_wrapped("You have " VS4E_VERSION ". Download the new package and unpack it over this folder: your user "
                  "folder (settings, controls, names) stays as it is.",
                  theme::kSmall, theme::kDim);
  w::gap(2);
  if (w::pill_button("Open the download page", w::Kind::Primary)) SDL_OpenURL(update_.page().c_str());
  w::gap(12);
}

void Launcher::frame() {
  const ImGuiIO& io = ImGui::GetIO();
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(io.DisplaySize);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar |
                                 ImGuiWindowFlags_NoScrollWithMouse;
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::kAsphalt);
  if (ImGui::Begin("##launcher", nullptr, flags)) {
    // LB and RB, PgUp and PgDn: the previous and next page.
    const bool pad = (io.ConfigFlags & ImGuiConfigFlags_NavEnableGamepad) != 0;
    const ImGuiID id = ImGui::GetCurrentWindow()->ID;
    ImGui::SetKeyOwner(ImGuiKey_PageUp, id);
    ImGui::SetKeyOwner(ImGuiKey_PageDown, id);
    ImGui::SetKeyOwner(ImGuiKey_GamepadL1, id);
    ImGui::SetKeyOwner(ImGuiKey_GamepadR1, id);
    int step = 0;
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp, false, id) || (pad && ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false, id))) step = -1;
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown, false, id) || (pad && ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false, id))) step = 1;
    if (step != 0 && !(input_ok_ && input_.capturing())) {
      int page = static_cast<int>(page_);
      do page = (page + step + kPageCount) % kPageCount;
      while (!package_ok_ && page != static_cast<int>(Page::Play) && page != static_cast<int>(Page::Info));
      page_ = static_cast<Page>(page);
      focus_page_ = true;
    }

    draw_nav();
    ImGui::SameLine(0, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(36), px(24)));
    ImGui::BeginChild("##page", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    if (focus_page_) ImGui::SetScrollY(0.0f);
    w::text(page_ == Page::Play ? VS4E_NAME : kPageNames[static_cast<int>(page_)], theme::kHeading, theme::kChalk,
            theme::Weight::Bold);
    if (page_ == Page::Play) w::text(VS4E_SUBTITLE, theme::kLead, theme::kDim);
    w::gap(10);
    switch (page_) {
      case Page::Play: page_play(); break;
      case Page::Game: menu_->draw_settings_page(app::Menu::Page::Game, model_); break;
      case Page::Gameplay: menu_->draw_settings_page(app::Menu::Page::Gameplay, model_); break;
      case Page::Video: menu_->draw_settings_page(app::Menu::Page::Video, model_); break;
      case Page::Sound: menu_->draw_settings_page(app::Menu::Page::Sound, model_); break;
      case Page::Controls:
        if (input_ok_) menu_->draw_settings_page(app::Menu::Page::Controls, model_);
        else problem("No controllers could be read on this computer.");
        break;
      case Page::Names: page_names(); break;
      case Page::Info: page_info(); break;
    }
    if (focus_page_) {
      if (ImGui::GetFocusID() == 0 || page_ != Page::Play) ImGui::SetItemDefaultFocus();
      focus_page_ = false;
    }
    w::gap(16);
    ImGui::EndChild();
    ImGui::PopStyleVar();
  }
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(2);
}

void Launcher::draw_nav() {
  const float nav_w = px(230);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImGui::GetWindowDrawList()->AddRectFilled(origin, origin + ImVec2(nav_w, ImGui::GetIO().DisplaySize.y),
                                            theme::kAsphaltDeep);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(18), px(22)));
  ImGui::BeginChild("##nav", ImVec2(nav_w, 0), ImGuiChildFlags_AlwaysUseWindowPadding,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::Indent(px(10));
  w::text(VS4E_NAME, theme::kTitle, theme::kChalk, theme::Weight::Bold);
  ImGui::Unindent(px(10));
  w::gap(14);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(px(10), px(4)));
  for (int i = 0; i < kPageCount; ++i) {
    const bool usable = package_ok_ || i == static_cast<int>(Page::Play) || i == static_cast<int>(Page::Info);
    if (!usable) continue;
    if (w::nav_item(kPageNames[i], static_cast<int>(page_) == i) && static_cast<int>(page_) != i) {
      if (input_ok_ && input_.capturing()) input_.cancel_capture();
      page_ = static_cast<Page>(i);
      focus_page_ = true;
    }
  }
  ImGui::PopStyleVar();
  // The hints and the version at the bottom.
  const float bottom = ImGui::GetWindowContentRegionMax().y;
  const float update_line = update_.state() == UpdateCheck::State::Newer ? px(18) : 0;
  ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), bottom - px(22) * 3 - px(80) - update_line));
  ImGui::Indent(px(10));
  w::key_hint("LB", "");
  ImGui::SameLine(0, px(2));
  w::key_hint("RB", "Page");
  w::gap(6);
  w::text_wrapped(VS4E_DISCLAIMER, theme::kSmall, theme::kFaint);
  w::gap(6);
  const std::string version = std::string("Version ") + VS4E_VERSION + (*VS4E_COMMIT ? std::string(" (") + VS4E_COMMIT + ")" : "");
  w::text(version.c_str(), theme::kSmall, theme::kDim);
  if (update_.state() == UpdateCheck::State::Newer)
    w::text(("Version " + update_.latest() + " is available").c_str(), theme::kSmall, theme::kGreen);
  ImGui::Unindent(px(10));
  ImGui::EndChild();
  ImGui::PopStyleVar();
}

void Launcher::page_play() {
  draw_update();
  if (!package_ok_) {
    problem(package_error_);
    return;
  }
  if (game_.building() || (game_.build_finished() && !game_.build_ok())) draw_build();
  if (game_.building()) return;
  if (game_.ready()) draw_ready();
  else draw_setup();
}

void Launcher::draw_setup() {
  const bool rebuild = game_.image_found() && !game_.why_build().empty();
  if (rebuild) {
    w::section("The game must be built again");
    w::text_wrapped(("Why: " + game_.why_build() + ". It takes a few minutes, from the same disc image.").c_str(),
                    theme::kBody, theme::kChalk);
    w::gap(8);
    if (w::big_button("Build the game", w::Kind::Primary, true, 320)) build(game_.image());
    if (focus_page_) w::focus(w::last_item(), true);
    w::gap(4);
    if (w::pill_button("Use another disc image")) choose_image();
  } else {
    w::section("Set up the game");
    if (chosen_ok_)
      w::text_wrapped("Built once, on this computer; nothing leaves it. The first time, the compiler is downloaded "
                      "too (about 190 MB).",
                      theme::kSmall, theme::kDim);
    else
      w::text_wrapped(
          "The game is built from your own disc image of Virtua Striker 4 Ver.2006 (the Export release, GVSJ8P), "
          "on this computer, once. Nothing from it leaves your computer. The first time, the compiler is "
          "downloaded too (about 190 MB).",
          theme::kBody, theme::kDim);
    if (!game_.image().empty() && !game_.image_found())
      problem("The disc image the game was built from is no longer at " + game_.image() + ". Choose it again.");
    w::gap(8);
    if (chosen_ok_) {
      found_image();
      return;
    }
    if (w::big_button("Choose your disc image", w::Kind::Primary, true, 320)) choose_image();
    if (focus_page_) w::focus(w::last_item(), true);
    w::gap(4);
    w::text_wrapped("Or put it in the ISO folder next to this program: it is found at once.", theme::kSmall,
                    theme::kDim);
  }
  if (!chosen_.empty()) {
    w::gap(8);
    w::text_wrapped(chosen_.c_str(), theme::kSmall, theme::kDim);
    w::info_box(chosen_message_.c_str(), !chosen_ok_);
    if (chosen_ok_) {
      w::gap(6);
      if (w::big_button("Build the game", w::Kind::Primary, true, 320)) build(chosen_);
      if (focus_page_) w::focus(w::last_item(), true);
    }
  }
}

void Launcher::found_image() {
  w::text(chosen_from_folder_ ? "Disc image found in the ISO folder" : "Disc image found", theme::kTitle,
          theme::kGreen, theme::Weight::Bold);
  w::gap(8);
  draw_discs();
  w::gap(8);
  if (w::big_button("Build the game", w::Kind::Primary, true, 320)) build(chosen_);
  if (focus_page_) w::focus(w::last_item(), true);
  w::gap(4);
  if (w::pill_button("Use another disc image")) choose_image();
}

void Launcher::draw_build() {
  if (game_.building()) {
    w::section("Building the game");
    // The bar.
    const float width = std::min(ImGui::GetContentRegionAvail().x, px(560)), height = px(14);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(at, at + ImVec2(width, height), theme::kPanel, height * 0.5f);
    const float done = static_cast<float>(std::clamp(game_.build_progress(), 0.0, 1.0));
    if (done > 0) dl->AddRectFilled(at, at + ImVec2(std::max(height, width * done), height), theme::kMarquee, height * 0.5f);
    ImGui::Dummy(ImVec2(width, height));
    w::gap(6);
    const std::vector<std::string> lines = game_.build_lines();
    const std::size_t from = lines.size() > 6 ? lines.size() - 6 : 0;
    for (std::size_t i = from; i < lines.size(); ++i) w::text_wrapped(lines[i].c_str(), theme::kSmall, theme::kDim);
    w::gap(8);
    if (w::pill_button("Cancel")) game_.cancel_build();
    if (focus_page_) w::focus(w::last_item(), true);
  } else {
    std::string error = game_.build_error();
    problem("The game could not be built: " + error);
    w::gap(8);
  }
}

void Launcher::draw_ready() {
  const app::Preset own = app::machine_preset(app::this_pc());
  w::section("Preset", own == app::Preset::SteamDeck
                           ? "Steam Deck: widescreen, free play, screens that wait, longer matches, your players' names, "
                             "at a resolution that keeps 60 fps on it. Original: as at the cabinet. Custom: your own "
                             "choice (Game and Video pages)."
                           : "Recommended: widescreen, sharp, free play, screens that wait, longer matches, your "
                             "players' names. Original: as at the cabinet. Custom: your own choice (Game and Video "
                             "pages).");
  // What Recommended's (Steam Deck's) Auto resolution goes up to on this PC
  // (estimated from its graphics card; the game lowers it further if frames
  // are missed).
  if (const std::string& pc = app::this_pc().summary; !pc.empty()) {
    w::text_wrapped(("This PC: " + pc + " (" + app::preset_name(own) + ").").c_str(), theme::kSmall, theme::kDim);
    w::gap(4);
  }
  if (!adapted_.empty()) {
    w::info_box(adapted_.c_str(), false);
    w::gap(4);
  }
  // This PC's own preset (Recommended, or Steam Deck on one), Original, Custom.
  const app::Preset shown[] = {own, app::Preset::Original, app::Preset::Custom};
  const app::Preset preset = app::preset_of(settings_);
  const app::Preset current = preset == own || preset == app::Preset::Original ? preset : app::Preset::Custom;
  // The widgets take widths in the menu's units (they scale them).
  const float gap = px(12);
  const float width = std::min((ImGui::GetContentRegionAvail().x - 2 * gap) / 3, px(240)) / theme::scale();
  for (int i = 0; i < 3; ++i) {
    if (i > 0) ImGui::SameLine(0, gap);
    const bool selected = current == shown[i];
    if (w::big_button(app::preset_name(shown[i]), selected ? w::Kind::Primary : w::Kind::Quiet, true, width)) {
      if (shown[i] == app::Preset::Custom) {
        page_ = Page::Game;
        focus_page_ = true;
      } else {
        app::apply_preset_here(shown[i], &settings_);
      }
    }
  }
  w::gap(18);
  if (w::big_button("Play", w::Kind::Primary, true, width * 3 + 24)) play();
  if (focus_page_) w::focus(w::last_item(), true);
  w::gap(6);
  if (w::row_toggle({"Start directly", "Next time the game starts at once, without this window. Hold Shift as it "
                                       "starts to see the window again."},
                    &options_.start_directly))
    save_options();
  w::gap(10);
  w::text_wrapped(("Disc image: " + game_.image()).c_str(), theme::kSmall, theme::kDim);
  if (w::pill_button("Use another disc image")) choose_image();
  if (!chosen_.empty()) {
    w::gap(6);
    w::text_wrapped(chosen_.c_str(), theme::kSmall, theme::kDim);
    w::info_box(chosen_message_.c_str(), !chosen_ok_);
    if (chosen_ok_ && w::pill_button("Build the game from it", w::Kind::Primary)) build(chosen_);
  }
  if (!settings_problem_.empty()) {
    w::gap(8);
    problem(settings_problem_);
  }
}

}  // namespace vs4e
