// SPDX-License-Identifier: GPL-3.0-or-later

#include "play.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include "os/atomic_file.h"
#include "os/utf8.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace vs4e {

namespace {

constexpr const char* kLauncherFile = "launcher.toml";

int tell(const std::string& message, int code) {
  SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, VS4E_NAME, message.c_str(), nullptr);
  return code;
}

// stdout and stderr (the game's messages) into `path`.
void log_to(const fs::path& path, bool append) {
#ifdef _WIN32
  if (!append) std::fclose(_wfopen(path.c_str(), L"wb"));
  _wfreopen(path.c_str(), L"ab", stdout);
  _wfreopen(path.c_str(), L"ab", stderr);
#else
  if (!append) std::fclose(std::fopen(path.c_str(), "wb"));
  std::freopen(path.c_str(), "ab", stdout);
  std::freopen(path.c_str(), "ab", stderr);
#endif
  // Unbuffered: what comes just before a crash is in the file too.
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  std::setvbuf(stderr, nullptr, _IONBF, 0);
}

}  // namespace

int run_game(const Game& game, const std::vector<std::string>& args, bool append_log) {
  // Exit codes as the game's own (3: no image, 7: it could not start).
  if (!game.why_build().empty())
    return tell("The game is not ready to play: " + game.why_build() + ". Start " VS4E_NAME
                " (without --play) to build it.",
                3);
  const fs::path library = installer::game_path(game.package(), game.info());
  // The log goes in the game's data folder: user/, or the one --data-dir
  // (--user-dir) gives.
  fs::path data_dir = game.user_dir();
  for (std::size_t i = 1; i + 1 < args.size(); ++i)
    if (args[i] == "--data-dir" || args[i] == "--user-dir") data_dir = os::utf8_path(args[i + 1]);
  std::error_code ec;
  fs::create_directories(data_dir, ec);
  game.ensure_names_file(data_dir);
  log_to(data_dir / "log.txt", append_log);
  std::fprintf(stderr, "[%s] %s %s: playing %s\n", VS4E_EXECUTABLE, VS4E_NAME, VS4E_VERSION,
               game.game_version().c_str());

  using Run = int (*)(int, char**);
  Run run = nullptr;
#ifdef _WIN32
  const HMODULE module = LoadLibraryW(library.c_str());
  if (!module)
    return tell("The game could not be loaded (" + os::utf8(library) + ", error " + std::to_string(GetLastError()) +
                    "). Build it again on the Play page.",
                7);
  run = reinterpret_cast<Run>(reinterpret_cast<void*>(GetProcAddress(module, "vs4e_game_run")));
#else
  void* module = dlopen(library.c_str(), RTLD_NOW);
  if (!module) return tell("The game could not be loaded: " + std::string(dlerror()), 7);
  run = reinterpret_cast<Run>(dlsym(module, "vs4e_game_run"));
#endif
  if (!run) return tell("The game in " + os::utf8(library) + " cannot be started. Build it again on the Play page.", 7);

  // The game keeps argv for its restarts: the strings stay for good.
  static std::vector<std::string> kept;
  static std::vector<char*> argv;
  kept = args;
  argv.clear();
  for (std::string& a : kept) argv.push_back(a.data());
  argv.push_back(nullptr);
  return run(static_cast<int>(kept.size()), argv.data());  // never comes back
}

LauncherOptions load_launcher_options(const fs::path& user_dir) {
  LauncherOptions options;
  std::ifstream f(user_dir / kLauncherFile, std::ios::binary);
  for (std::string line; std::getline(f, line);) {
    std::string plain;
    for (const char c : line)
      if (c != ' ' && c != '\t' && c != '\r') plain += c;
    if (plain == "start_directly=true") options.start_directly = true;
    if (plain == "check_updates=false") options.check_updates = false;
  }
  return options;
}

bool save_launcher_options(const fs::path& user_dir, const LauncherOptions& options, std::string* error) {
  const std::string text = std::string(
                               "# " VS4E_NAME "'s own settings.\n"
                               "# Start the game at once, without the launcher's window (hold Shift as it starts, or\n"
                               "# start it with --launcher, to see the window).\n"
                               "start_directly = ") +
                           (options.start_directly ? "true" : "false") +
                           "\n"
                           "# Ask GitHub for a newer version when the launcher's window opens (only the\n"
                           "# version's number is fetched; nothing is downloaded or sent).\n"
                           "check_updates = " +
                           (options.check_updates ? "true" : "false") + "\n";
  std::error_code ec;
  fs::create_directories(user_dir, ec);
  return os::write_file_atomically(os::utf8(user_dir / kLauncherFile), text.data(), text.size(), error);
}

}  // namespace vs4e
