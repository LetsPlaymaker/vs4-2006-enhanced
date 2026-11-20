// SPDX-License-Identifier: GPL-3.0-or-later

#include "tools.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <thread>

#include "app/edited_names.h"
#include "app/paths.h"
#include "installer/installer.h"
#include "os/utf8.h"
#include "update.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace vs4e {

namespace fs = std::filesystem;

namespace {

bool g_own_console = false;

}  // namespace

void use_console() {
#ifdef _WIN32
  // Output sent to a file or a pipe stays there.
  const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
  if (out && out != INVALID_HANDLE_VALUE && GetFileType(out) != FILE_TYPE_UNKNOWN) return;
  if (!AttachConsole(ATTACH_PARENT_PROCESS)) {
    AllocConsole();
    g_own_console = true;
  }
  std::freopen("CONOUT$", "w", stdout);
  std::freopen("CONOUT$", "w", stderr);
  SetConsoleOutputCP(CP_UTF8);
#endif
}

void end_console() {
  if (!g_own_console) return;
  std::printf("\nPress Enter to close.");
  std::fflush(stdout);
  std::FILE* in = std::fopen("CONIN$", "r");
  if (in) {
    std::fgetc(in);
    std::fclose(in);
  }
}

int build_command(const fs::path& home, const std::vector<std::string>& args) {
  std::vector<std::string> images;
  bool force = false;
  installer::BuildOptions options;
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string& a = args[i];
    if (a == "--force") {
      force = true;
    } else if (a == "--jobs" && i + 1 < args.size()) {
      char* end = nullptr;
      const long n = std::strtol(args[++i].c_str(), &end, 10);
      if (*end != '\0' || n < 1 || n > 256) {
        std::fprintf(stderr, "--jobs %s: give a number from 1 to 256\n", args[i].c_str());
        return 2;
      }
      options.jobs = static_cast<unsigned>(n);
    } else if (!a.empty() && a[0] == '-') {
      std::fprintf(stderr, "--build: unknown option %s (see --help)\n", a.c_str());
      return 2;
    } else {
      images.push_back(a);
    }
  }

  std::string error;
  installer::Package package;
  if (!installer::load_package(home, &package, &error)) {
    std::fprintf(stderr, "%s\n", installer::not_a_package_message(error).c_str());
    return 1;
  }
  const installer::GameInfo& game = package.games.front();
  std::printf("%s %s: building %s\n\n", VS4E_NAME, VS4E_VERSION, game.title.c_str());
  if (!installer::check_writable(package.home, &error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  installer::Reporter report;
  report.line = [](const std::string& s) {
    std::printf("\r%s\n", s.c_str());
    std::fflush(stdout);
  };
  report.progress = [](double f) {
    std::printf("\r  %3d%%", static_cast<int>(f * 100 + 0.5));
    std::fflush(stdout);
  };

  std::string image;
  for (const auto& [g, path] : installer::find_images(package, images, report))
    if (g == &game) image = path;
  if (image.empty()) {
    std::fprintf(stderr, "No disc image of %s (%s) found: give its path, or put it in the ISO folder.\n",
                 game.title.c_str(), game.id.c_str());
    return 3;
  }
  const std::string why = installer::why_build(package, game);
  if (!force && why.empty()) {
    std::printf("Already built by this version (--force builds it again).\n");
    if (app::remembered_image(package.home / "user", game.id) != image) {
      if (!installer::check_release(game, image, &error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 4;
      }
      if (app::remember_image(package.home / "user", game.id, image, &error))
        std::printf("The game will now use %s\n", image.c_str());
      else
        std::fprintf(stderr, "%s\n", error.c_str());
    }
    return 0;
  }
  std::string compiler;
  if (!installer::find_compiler(package, "", report, &compiler, &error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  std::printf("Building: %s.\n", why.empty() ? "again, on request (--force)" : why.c_str());
  if (!installer::install_game(package, game, image, compiler, options, report, &error)) {
    std::fprintf(stderr, "\n%s\n", error.c_str());
    return 1;
  }
  std::printf("\nDone. Start %s to play.\n", VS4E_NAME);
  return 0;
}

int check_names_command(const std::vector<std::string>& args) {
  std::string path;
  bool quiet = false;
  for (const std::string& a : args) {
    if (a == "--quiet") quiet = true;
    else if (path.empty()) path = a;
  }
  if (path.empty()) {
    std::fprintf(stderr, "--check-names FILE [--quiet]: give the names file (names_edited.toml)\n");
    return 2;
  }
  std::ifstream f(os::utf8_path(path), std::ios::binary);
  if (!f) {
    std::fprintf(stderr, "%s: cannot be read\n", path.c_str());
    return 2;
  }
  const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  const app::EditedNamesCheck check = app::check_edited_names(text);
  for (const std::string& d : check.duplicates) std::printf("twice:   %s\n", d.c_str());
  for (const std::string& w : check.parsed.warnings) std::printf("problem: %s\n", w.c_str());
  if (!quiet) {
    for (const std::string& m : check.missing) std::printf("missing: %s\n", m.c_str());
    for (const std::string& e : check.empty) std::printf("empty:   %s\n", e.c_str());
  }
  std::size_t shirts = 0;
  for (const app::EditedName& n : check.parsed.names) shirts += n.shirt.empty() ? 0 : 1;
  std::printf("%s: %zu names usable (%zu with a shirt name), %zu problems, %zu keys twice\n", path.c_str(),
              check.parsed.names.size(), shirts, check.parsed.warnings.size(), check.duplicates.size());
  return check.parsed.warnings.empty() && check.duplicates.empty() ? 0 : 1;
}

int check_update_command() {
  UpdateCheck check;
  check.start();
  while (check.state() == UpdateCheck::State::Checking) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  switch (check.state()) {
    case UpdateCheck::State::Newer:
      std::printf("%s is available (this is %s): %s\n", check.latest().c_str(), VS4E_VERSION, check.page().c_str());
      return 0;
    case UpdateCheck::State::UpToDate:
      std::printf("this is the newest version (%s; GitHub's newest: %s)\n", VS4E_VERSION, check.latest().c_str());
      return 0;
    default:
      std::fprintf(stderr, "could not check: %s\n", check.problem().c_str());
      return 1;
  }
}

}  // namespace vs4e
