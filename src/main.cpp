// SPDX-License-Identifier: GPL-3.0-or-later
//
// VS4 v.2006 Enhanced (VS4E_NAME): the one program of the package. Its window
// (SDL3, drawn with Dear ImGui in VS4 v.2006 Enhanced's menu look) sets the game up with
// VS4 v.2006 Enhanced's installer; Play then runs the game it built (a library) in this
// same process (play.h). On the command line it builds the game and checks a
// names file too (tools.h). See kUsage.

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>

#include <cstdio>
#include <string>
#include <vector>

#include "app/menu.h"
#include "app/paths.h"
#include "launcher.h"
#include "os/utf8.h"
#include "play.h"
#include "rev_a.h"
#include "tools.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace {

constexpr const char* kUsage =
    "usage: " VS4E_EXECUTABLE " [--launcher | --play] [GAME OPTIONS]\n"
    "       " VS4E_EXECUTABLE " --build [IMAGE] [--force] [--jobs N]\n"
    "       " VS4E_EXECUTABLE " --check-names FILE [--quiet]\n"
    "       " VS4E_EXECUTABLE " --check-update\n"
    "       " VS4E_EXECUTABLE " --discs IMAGE\n"
    "       " VS4E_EXECUTABLE " --help | --version\n"
    "\n"
    "Without options it opens its window, or starts the game at once when \"Start\n"
    "directly\" is on (Play page) and the game is built. Hold Shift as it starts to\n"
    "get the window anyway.\n"
    "\n"
    "  --launcher           the window, even with \"Start directly\" on\n"
    "  --play               the game at once (it must be built)\n"
    "  --build [IMAGE]      builds the game from the image (else the one it was built\n"
    "                       from, or one in ISO/); --force builds it again\n"
    "  --check-names FILE   checks a names file (names_edited.toml) as the game reads it\n"
    "  --check-update       asks GitHub whether there is a newer version\n"
    "  --discs IMAGE        the optional discs beside the image that the game uses\n"
    "                       (Virtua Striker 2002, Virtua Striker 4 of 2005)\n"
    "\n"
    "Game options, for this start only (with --play, or for the Play button):\n"
    "  --data-dir PATH      the folder for settings, controls, saves and logs (else user/)\n"
    "  --window-mode borderless|fullscreen, --fullscreen, --windowed\n"
    "  --resolution auto|1-8   how sharply the game draws (times 640x528)\n"
    "  --preset recommended|original   that preset's settings\n"
    "  --set KEY=VALUE      any setting of user/settings_vs4.toml, e.g. --set camera_distance=1.5\n"
    "\n"
    "Exit codes: 0 ended normally, 1 another problem, 2 a wrong command line, 3 no\n"
    "disc image or the game is not built, 4 the image is not the supported release,\n"
    "5 the game is already running from this folder, 6 graphics could not start\n"
    "(Vulkan), 7 the game could not start.\n";

int fail(const std::string& message) {
  SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, VS4E_NAME, message.c_str(), nullptr);
  return 1;
}

bool shift_held() {
#ifdef _WIN32
  return (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
#else
  return false;
#endif
}

// The window, until the player closes it (false) or presses Play (true).
bool run_window(const std::filesystem::path& home, bool* play) {
  // The program's icon is resource 1 (icon.rc).
  SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON, "1");
  SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON_SMALL, "1");
  SDL_SetAppMetadata(VS4E_NAME, VS4E_VERSION, nullptr);
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
    fail(std::string("SDL: ") + SDL_GetError());
    return false;
  }

  const float display_scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
  const int width = static_cast<int>(1120 * (display_scale > 0 ? display_scale : 1.0f));
  const int height = static_cast<int>(720 * (display_scale > 0 ? display_scale : 1.0f));
  SDL_Window* window = SDL_CreateWindow(VS4E_NAME, width, height, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_MAXIMIZED);
  if (!window) {
    fail(std::string("The window could not open: ") + SDL_GetError());
    return false;
  }
  SDL_SetWindowMinimumSize(window, 800, 520);
  // Vulkan, as the game: the game runs in this process after the window,
  // and a Direct3D 12 device before it does not let the process end cleanly.
  SDL_GPUDevice* device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
  if (!device || !SDL_ClaimWindowForGPUDevice(device, window)) {
    fail(std::string(VS4E_NAME " needs a graphics card whose driver has Vulkan (the game draws with it). "
                     "Install the latest driver for your graphics card and start it again.\n\n(") +
         SDL_GetError() + ")");
    return false;
  }
  SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC);

  {
    app::Menu menu;
    std::string error;
    if (!menu.init(window, device, SDL_GetGPUSwapchainTextureFormat(device, window), &error)) {
      fail(error);
      return false;
    }
    menu.set_open(true);  // the mouse cursor is ImGui's
    vs4e::Launcher launcher(window, &menu, home);
    SDL_ShowWindow(window);

    bool running = true;
    while (running) {
      SDL_Event e;
      // Wait for something to happen (a little while, to animate the build's progress).
      if (SDL_WaitEventTimeout(&e, 50)) {
        do {
          if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) running = false;
          if (!launcher.handle_event(e)) ImGui_ImplSDL3_ProcessEvent(&e);
        } while (SDL_PollEvent(&e));
      }
      launcher.tick();
      if (launcher.quit_requested() || launcher.play_requested()) running = false;
      if (SDL_GetWindowFlags(window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) continue;

      menu.begin_frame();
      launcher.frame();
      menu.end_frame(launcher.model());

      SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device);
      if (!cmd) continue;
      SDL_GPUTexture* target = nullptr;
      if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window, &target, nullptr, nullptr)) {
        SDL_CancelGPUCommandBuffer(cmd);
        continue;
      }
      menu.prepare(cmd);
      if (target) {
        SDL_GPUColorTargetInfo info{};
        info.texture = target;
        info.clear_color = SDL_FColor{0x1D / 255.0f, 0x23 / 255.0f, 0x31 / 255.0f, 1.0f};
        info.load_op = SDL_GPU_LOADOP_CLEAR;
        info.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &info, 1, nullptr);
        menu.draw(cmd, pass);
        SDL_EndGPURenderPass(pass);
      }
      SDL_SubmitGPUCommandBuffer(cmd);
    }
    *play = launcher.play_requested();
  }
  // All of it shut down before the game (with its own SDL) starts.
  SDL_WaitForGPUIdle(device);
  SDL_ReleaseWindowFromGPUDevice(device, window);
  SDL_DestroyGPUDevice(device);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  std::filesystem::path home = app::home_dir();
  const std::vector<std::string> args = os::utf8_args(argc, argv);
  // The launcher's own options; the others are the game's (kUsage), which go
  // to it unchanged (and come back with --reboot when it restarts itself).
  std::vector<std::string> game_args = {args.empty() ? std::string(VS4E_EXECUTABLE) : args[0]};
  bool show_window = false, play = false, reboot = false;
  for (std::size_t i = 1; i < args.size(); ++i) {
    const std::string& a = args[i];
    const std::vector<std::string> rest(args.begin() + static_cast<std::ptrdiff_t>(i) + 1, args.end());
    if (a == "--home" && i + 1 < args.size()) {
      home = os::utf8_path(args[++i]);
    } else if (a == "--help" || a == "-h") {
      vs4e::use_console();
      std::printf("%s", kUsage);
      vs4e::end_console();
      return 0;
    } else if (a == "--version") {
      vs4e::use_console();
      vs4e::Game game;
      std::string error;
      std::printf("%s %s (%s)\n", VS4E_NAME, VS4E_VERSION, VS4E_COMMIT);
      if (game.open(home, &error)) std::printf("the game: %s\n", game.game_version().empty() ? "not built" : game.game_version().c_str());
      vs4e::end_console();
      return 0;
    } else if (a == "--build") {
      vs4e::use_console();
      const int code = vs4e::build_command(home, rest);
      vs4e::end_console();
      return code;
    } else if (a == "--check-names") {
      vs4e::use_console();
      const int code = vs4e::check_names_command(rest);
      vs4e::end_console();
      return code;
    } else if (a == "--check-update") {
      vs4e::use_console();
      const int code = vs4e::check_update_command();
      vs4e::end_console();
      return code;
    } else if (a == "--discs") {
      // The optional discs the Play page shows for an image (beside it).
      vs4e::use_console();
      const std::string image = rest.empty() ? std::string() : rest.front();
      if (image.empty()) {
        std::fprintf(stderr, "--discs IMAGE: give the game's disc image\n");
        vs4e::end_console();
        return 2;
      }
      const std::string vs2002 = vs4e::Game::vs2002_beside(image), rev_a = vs4_rev_a::find(image);
      std::printf("Virtua Striker 2002:             %s\n", vs2002.empty() ? "not found" : vs2002.c_str());
      std::printf("Virtua Striker 4 (2005, Rev A):  %s\n", rev_a.empty() ? "not found" : rev_a.c_str());
      vs4e::end_console();
      return 0;
    } else if (a == "--launcher") {
      show_window = true;
    } else if (a == "--play") {
      play = true;
    } else {
      if (a == "--reboot") reboot = true;
      game_args.push_back(a);
    }
  }

  // The graphics driver's shader cache stays in the folder (portable).
  app::keep_driver_cache_in(home / "user");

  vs4e::Game game;
  std::string error;
  const bool package_ok = game.open(home, &error);
  // A restart of the game's own (--reboot) goes straight back into it; so does
  // "Start directly", unless the player wants the window.
  if (package_ok && (play || reboot)) return vs4e::run_game(game, game_args, reboot);
  if (package_ok && !show_window && game.ready() && vs4e::load_launcher_options(game.user_dir()).start_directly && !shift_held())
    return vs4e::run_game(game, game_args, false);

  bool play_now = false;
  if (!run_window(home, &play_now)) return 1;
  if (!play_now) return 0;
  // The game goes on in this process, with the game as the window left it
  // (built since, perhaps). Not in a new process of this program: virus
  // scanners take a program that starts itself again for malware.
  vs4e::Game built;
  if (!built.open(home, &error)) return 1;
  return vs4e::run_game(built, game_args, false);
}
