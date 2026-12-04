// SPDX-License-Identifier: GPL-3.0-or-later
//
// The installer builds each game on the player's machine from their own disc
// image: it checks the image's main.dol, recompiles it with gekkorecomp,
// compiles the result with a C++ compiler and links it with the prebuilt
// runtime. Nothing derived from a game is part of the package.
//
// The package (see docs/architecture.md):
//   VS4 v.2006 Enhanced[.exe]            the launcher, which uses this library (VS4 v.2006 Enhanced.app on macOS)
//   vs4e-cli[.exe]        this library's command-line program
//   sdk/package.toml        version, compiler and linker settings
//   sdk/include/            the runtime's headers
//   sdk/lib/                the runtime, as static libraries
//   sdk/games/<game>/       game.toml, recomp.toml, config/symbols.txt, patches.cpp
//                           (sources.toml: the game's own lists of sources, if
//                           not the package's)
//   sdk/games/common/       main.cpp and the code the games share
//   toolchain/              the compiler, downloaded on first use (Windows)
//   vs4e-<game>[.exe]     the games, once built
//   build/game/vs4e-<game>.dll (.so, .dylib)
//                           or, in a package whose program runs the games in
//                           its own process (game_library), the games as
//                           libraries, each with <name>.version (what the game
//                           says it is, as --version would)
//   user/                   settings and saves
#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace installer {

namespace fs = std::filesystem;

struct GameInfo {
  fs::path dir;  // sdk/games/<game>
  std::string id, title, dol_sha1, executable;
  // Its hand-written sources, from its sources.toml (Virtua Striker 4); empty:
  // the package's.
  std::vector<std::string> common_sources, game_sources;
};

struct Package {
  fs::path home;  // the package's folder
  fs::path sdk;   // home/sdk
  std::string version;
  std::string commit;  // VS4 v.2006 Enhanced's commit the package was built from, or "" (unknown, or before 1.0.5)
  // A compiler to download on first use (Windows), or none.
  std::string toolchain_url, toolchain_sha256, toolchain_dir, toolchain_cxx;
  std::vector<std::string> toolchain_exclude;  // archive paths not extracted
  // Compilers to look for on PATH (Linux).
  std::vector<std::string> cxx_candidates;
  std::vector<std::string> cxx_flags, link_flags, libs, system_libs;
  std::string executable_suffix;  // ".exe" on Windows
  // The games' hand-written sources: in sdk/games/common/, and in each game's folder.
  std::vector<std::string> common_sources, game_sources;
  bool link_group = true;         // wrap the libraries in --start-group/--end-group (not Apple's linker)
  // The games are built as libraries (with games/common/game_library.cpp's
  // entry), which the package's program runs in its own process.
  bool game_library = false;
  std::string library_suffix;     // ".dll" on Windows
  // The processor level the games are compiled for on this PC: "x86-64-v3"
  // when it has AVX2 and FMA (hardware fused multiply-add for the PowerPC's
  // fmadd family, -7 % game time), else "" (the compiler's default). Set by
  // load_package; VS4E_CPU=baseline (or a -march level) overrides it.
  std::string cpu;
  std::vector<GameInfo> games;    // the main game (GP 2) first
};

// Where the built game is: its program, or its library (Package::game_library).
fs::path game_path(const Package& package, const GameInfo& game);

// What the game built by this package says it is (as its --version does):
// "VS4 v.2006 Enhanced 1.0.4: <title> (<id>), commit 2cd29b2".
std::string version_line(const Package& package, const GameInfo& game);

// "x86-64-v3" when this PC's processor and system run AVX2, FMA and the rest
// of that level, else "".
std::string detect_cpu_level();

// What the built game says it is, or "" if it is not built (or does not start).
std::string built_version(const Package& package, const GameInfo& game);

bool load_package(const fs::path& home, Package* package, std::string* error);

// Progress reports: lines of text, and the fraction of the current step done.
struct Reporter {
  std::function<void(const std::string& line)> line;
  std::function<void(double fraction)> progress;
};

// The C++ compiler to build with: `requested` if given, else the package's
// toolchain (downloaded and unpacked first if needed), else one on PATH.
bool find_compiler(const Package& package, const std::string& requested, const Reporter& report, std::string* cxx,
                   std::string* error);

// The game an image holds, if it is one of the package's: by the ID in its
// header, else (a placeholder header) by its main.dol's SHA-1. Use
// install_game, which checks the SHA-1 in any case, to tell whether it is the
// supported release.
const GameInfo* identify_image(const Package& package, const std::string& image);

// The images found for each game: the ones given, else the one each game was
// built from before (user/images.toml), then those in ISO/ and private/.
// Games without an image are left out.
std::vector<std::pair<const GameInfo*, std::string>> find_images(const Package& package,
                                                                   const std::vector<std::string>& given,
                                                                   const Reporter& report);

// Why `image` is not one of the package's games, for the player: no such
// file, a compressed image (with how to convert it), not a disc image, or
// another game or region (naming the IDs needed).
std::string why_not_supported(const Package& package, const std::string& image);

// Whether the package folder `home` can be written to (the games, their
// compiler, the build and the saves all go there): false with the message to
// show the player, which says where to move it.
bool check_writable(const fs::path& home, std::string* error);

// What to tell a player whose package could not be loaded (`error`, from
// load_package): most often VS4 v.2006 Enhanced was opened from inside its zip.
std::string not_a_package_message(const std::string& error);

// Whether the game is already built by this version of the package (and,
// when the package knows it, from its commit).
bool is_installed(const Package& package, const GameInfo& game);

// Why the game must be built (again), for the player, or "" if it is built
// by this package: not built yet, built by another version or commit of
// VS4 v.2006 Enhanced ("built by VS4 v.2006 Enhanced 1.0.4, commit 2cd29b2; this is 1.0.4, commit
// ca29a44"), or its program does not start.
std::string why_build(const Package& package, const GameInfo& game);

// Whether `image` holds the supported release of `game` (its main.dol's
// SHA-1): if not, `error` says why for the player (another version or region,
// or a damaged or changed image). `dol` gets the main.dol, if given.
bool check_release(const GameInfo& game, const std::string& image, std::string* error,
                   std::vector<unsigned char>* dol = nullptr);

struct BuildOptions {
  unsigned jobs = 0;        // 0: one per CPU thread
  bool keep_build = false;  // keep the generated sources and objects (build/<id>/)
  // Set from another thread to stop the build (the compiler runs that have
  // started still finish); install_game then fails with "cancelled".
  const std::atomic<bool>* cancel = nullptr;
};

// Builds the game from `image` into game_path().
bool install_game(const Package& package, const GameInfo& game, const std::string& image, const std::string& cxx,
                  const BuildOptions& options, const Reporter& report, std::string* error);

}  // namespace installer
