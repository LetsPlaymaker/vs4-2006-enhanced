// SPDX-License-Identifier: GPL-3.0-or-later

#include "installer.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <chrono>
#include <thread>
#if defined(__x86_64__) || defined(_M_X64)
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#endif

#include "analysis.h"
#include "app/paths.h"
#include "codegen.h"
#include "config.h"
#include "disc/disc.h"
#include "disc/sha1.h"
#include "dol.h"
#include "fetch.h"
#include "os/atomic_file.h"
#include "process.h"
#include "sha256.h"
#include "symbols.h"

#define TOML_EXCEPTIONS 0
#include <toml.hpp>

namespace installer {

namespace {

using os::utf8;

// The last part of a program's output, for an error message.
std::string tail(const std::string& output, std::size_t max = 600) {
  return output.size() <= max ? output : "..." + output.substr(output.size() - max);
}

std::vector<std::string> strings(const toml::node* node) {
  std::vector<std::string> out;
  if (const toml::array* a = node ? node->as_array() : nullptr)
    for (const toml::node& n : *a)
      if (auto s = n.value<std::string>()) out.push_back(*s);
  return out;
}

bool parse_file(const fs::path& path, toml::table* table, std::string* error) {
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    if (error) *error = "cannot read " + utf8(path);
    return false;
  }
  const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  toml::parse_result parsed = toml::parse(text);
  if (!parsed) {
    if (error) *error = utf8(path) + ": " + std::string(parsed.error().description());
    return false;
  }
  *table = std::move(parsed).table();
  return true;
}

bool works(const std::string& cxx) { return run_process({cxx, "--version"}).exit_code == 0; }

// Whether `cxx` is GCC 12 or Clang 16 or later (Apple's Clang counts by its
// own numbers and is not checked): compiles a probe.
bool new_enough(const Package& package, const std::string& cxx) {
  const fs::path probe = package.home / "build" / "compiler-probe.cpp";
  const std::string text =
      "#if !defined(__apple_build_version__) && defined(__clang__) && __clang_major__ < 16\n#error Clang 16\n"
      "#elif !defined(__clang__) && defined(__GNUC__) && __GNUC__ < 12\n#error GCC 12\n#endif\n";
  if (!os::write_file_atomically(utf8(probe), text.data(), text.size())) return true;  // cannot tell
  const bool ok = run_process({cxx, "-std=c++20", "-fsyntax-only", utf8(probe)}).exit_code == 0;
  std::error_code ec;
  fs::remove(probe, ec);
  return ok;
}

#ifdef _WIN32
// The copies of curl and tar that come with Windows 10 and later (tar is
// bsdtar, which reads zip files).
std::string system_tool(const char* name) {
  const char* root = std::getenv("SystemRoot");
  return std::string(root ? root : "C:\\Windows") + "\\System32\\" + name + ".exe";
}
#else
std::string system_tool(const char* name) { return name; }
#endif

// Whether the compiler is fetched without curl.exe and tar.exe. On Windows it
// is, unless asked otherwise (VS4E_SYSTEM_FETCH=1, and only if Windows has
// them; Proton/Wine on the Steam Deck has neither): the built-in download and
// unzip report how far they are, which tar does not, and on a slow disk (a USB
// hard disk) the unpacking alone can take many minutes.
bool builtin_fetch() {
#ifdef _WIN32
  const char* system = std::getenv("VS4E_SYSTEM_FETCH");
  if (!system || !*system || *system == '0') return true;
  std::error_code ec;
  return !fs::exists(os::utf8_path(system_tool("curl")), ec) || !fs::exists(os::utf8_path(system_tool("tar")), ec);
#else
  return false;
#endif
}

}  // namespace

bool load_package(const fs::path& home, Package* package, std::string* error) {
  Package p;
  p.home = home;
  p.sdk = home / "sdk";
  toml::table t;
  if (!parse_file(p.sdk / "package.toml", &t, error)) return false;
  p.version = t["version"].value_or(std::string());
  p.commit = t["commit"].value_or(std::string());
  const auto tc = t["toolchain"];
  p.toolchain_url = tc["url"].value_or(std::string());
  p.toolchain_sha256 = tc["sha256"].value_or(std::string());
  p.toolchain_dir = tc["dir"].value_or(std::string());
  p.toolchain_cxx = tc["cxx"].value_or(std::string());
  p.toolchain_exclude = strings(tc["exclude"].node());
  const auto build = t["build"];
  p.cxx_candidates = strings(build["cxx"].node());
  p.cxx_flags = strings(build["cxx_flags"].node());
  p.link_flags = strings(build["link_flags"].node());
  p.libs = strings(build["libs"].node());
  p.system_libs = strings(build["system_libs"].node());
  p.executable_suffix = build["executable_suffix"].value_or(std::string());
  p.link_group = build["link_group"].value_or(true);
  p.game_library = build["game_library"].value_or(false);
  p.library_suffix = build["library_suffix"].value_or(std::string());
  if (const char* forced = std::getenv("VS4E_CPU"); forced && *forced)
    p.cpu = std::string(forced) == "baseline" ? std::string() : std::string(forced);
  else
    p.cpu = detect_cpu_level();
  // A package from 1.0.0 lists neither: these are its sources.
  const auto common = build["common_sources"];
  const auto own = build["game_sources"];
  p.common_sources = common ? strings(common.node())
                            : std::vector<std::string>{"main.cpp",       "arcade.cpp",   "cabinet.cpp",
                                                       "camera_use.cpp", "game_log.cpp", "sdk_hle.cpp"};
  p.game_sources = own ? strings(own.node()) : std::vector<std::string>{"patches.cpp", "status.cpp"};
  if (p.common_sources.empty() || p.game_sources.empty()) {
    if (error) *error = utf8(p.sdk / "package.toml") + ": no game sources listed";
    return false;
  }
  for (const std::string& dir : strings(t["games"].node())) {
    GameInfo g;
    g.dir = p.sdk / "games" / dir;
    toml::table m;
    if (!parse_file(g.dir / "game.toml", &m, error)) return false;
    g.id = m["id"].value_or(std::string());
    g.title = m["title"].value_or(std::string());
    g.dol_sha1 = m["dol_sha1"].value_or(std::string());
    g.executable = m["executable"].value_or(std::string());
    std::error_code ec;
    if (fs::exists(g.dir / "sources.toml", ec)) {
      toml::table s;
      if (!parse_file(g.dir / "sources.toml", &s, error)) return false;
      g.common_sources = strings(s["common_sources"].node());
      g.game_sources = strings(s["game_sources"].node());
      if (g.common_sources.empty() || g.game_sources.empty()) {
        if (error) *error = utf8(g.dir / "sources.toml") + ": no game sources listed";
        return false;
      }
    }
    p.games.push_back(std::move(g));
  }
  if (p.games.empty()) {
    if (error) *error = utf8(p.sdk / "package.toml") + ": no games";
    return false;
  }
  *package = std::move(p);
  return true;
}

bool find_compiler(const Package& package, const std::string& requested, const Reporter& report, std::string* cxx,
                   std::string* error) {
  if (!requested.empty()) {
    if (works(requested)) {
      *cxx = requested;
      return true;
    }
    if (error) *error = "cannot run the compiler " + requested;
    return false;
  }
  if (!package.toolchain_url.empty()) {
    const fs::path dir = package.home / "toolchain";
    const fs::path compiler = dir / package.toolchain_dir / package.toolchain_cxx;
    std::error_code ec;
    if (!fs::exists(compiler, ec)) {
      // curl and tar run inside the toolchain folder with relative names:
      // Windows' tar reads its arguments in the system's code page, so a
      // package folder named with other characters would not reach it.
      // A folder it cannot write to (Program Files) would otherwise show up
      // as a failed download, blamed on the internet connection.
      if (!check_writable(package.home, error)) return false;
      fs::create_directories(dir, ec);
      // Named after the toolchain, so a download interrupted for one version
      // is never resumed with another's bytes.
      const std::string archive_name = package.toolchain_dir + ".zip";
      const fs::path archive = dir / archive_name;
      report.line("Downloading the compiler (once, about 190 MB): " + package.toolchain_url);
      const bool builtin = builtin_fetch();
      std::string download_error;
      bool downloaded = false;
      if (!builtin) {
        // -C - resumes a download that was interrupted.
        const std::vector<std::string> curl = {system_tool("curl"), "-fL", "--retry", "3", "-C", "-",
                                               "-o", archive_name, package.toolchain_url};
        ProcessResult download = run_process(curl, utf8(dir));
        if (download.exit_code == 33) {
          // 33: the server, or a proxy on the way, ignored the request to resume
          // (and would every time): download it again from the beginning.
          fs::remove(archive, ec);
          download = run_process(curl, utf8(dir));
        }
        downloaded = download.exit_code == 0;
        // curl.exe that does not start: the built-in download instead.
        if (download.exit_code == -1) downloaded = download_file(package.toolchain_url, archive, report.progress, &download_error);
        else if (!downloaded) download_error = tail(download.output);
      } else {
        downloaded = download_file(package.toolchain_url, archive, report.progress, &download_error);
#ifdef _WIN32
        // A network the built-in download cannot get through (a proxy it does
        // not know) may still let Windows' curl.exe through.
        if (!downloaded && fs::exists(os::utf8_path(system_tool("curl")), ec)) {
          report.line("Trying the download again with Windows' curl");
          const ProcessResult again = run_process(
              {system_tool("curl"), "-fL", "--retry", "3", "-C", "-", "-o", archive_name, package.toolchain_url},
              utf8(dir));
          downloaded = again.exit_code == 0;
          if (!downloaded && again.exit_code != -1) download_error += "\n" + tail(again.output);
        }
#endif
      }
      if (!downloaded) {
        if (error)
          *error = "cannot download " + package.toolchain_url + " (check the internet connection and run VS4 v.2006 Enhanced again):\n" +
                   download_error;
        return false;
      }
      report.line("Checking the download");
      const std::string sha = sha256_file(utf8(archive));
      if (sha != package.toolchain_sha256) {
        fs::remove(archive, ec);
        if (error) *error = "the download's SHA-256 is " + sha + ", expected " + package.toolchain_sha256;
        return false;
      }
      // Unpacked into a folder of its own first, and moved into place only
      // when complete: an interrupted unpack is never taken for a compiler.
      report.line("Unpacking the compiler");
      const fs::path unpacking = dir / "unpacking";
      fs::remove_all(unpacking, ec);
      fs::create_directories(unpacking, ec);
      bool unpacked = false;
      std::string why;
      if (!builtin) {
        std::vector<std::string> tar = {system_tool("tar"), "-xf", archive_name, "-C", "unpacking"};
        for (const std::string& e : package.toolchain_exclude) tar.insert(tar.end(), {"--exclude", e});
        const ProcessResult r = run_process(tar, utf8(dir));
        unpacked = r.exit_code == 0;
        if (!unpacked) why = tail(r.output);
        if (r.exit_code == -1) {  // tar.exe that does not start
          fs::remove_all(unpacking, ec);
          fs::create_directories(unpacking, ec);
          unpacked = unzip_file(archive, unpacking, package.toolchain_exclude, report.progress, &why);
        }
      } else {
        unpacked = unzip_file(archive, unpacking, package.toolchain_exclude, report.progress, &why);
      }
      if (unpacked) {
        fs::remove_all(dir / package.toolchain_dir, ec);
        // A virus scanner looking at the new files can hold the folder for a
        // moment, which makes Windows refuse to move it: try for a while.
        for (int attempt = 0; attempt < 40; ++attempt) {
          fs::rename(unpacking / package.toolchain_dir, dir / package.toolchain_dir, ec);
          if (!ec) break;
          std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
        if (ec) why = "cannot move it into place: " + ec.message();
      }
      fs::remove_all(unpacking, ec);
      if (!fs::exists(compiler, ec)) {
        // The download is kept (checked): the next run only unpacks again.
        if (error) *error = "cannot unpack the compiler into " + utf8(dir) + ":\n" + why;
        return false;
      }
      fs::remove(archive, ec);
    }
    *cxx = utf8(compiler);
    return true;
  }
  std::string too_old;
  for (const std::string& c : package.cxx_candidates) {
    if (!works(c)) continue;
    if (!new_enough(package, c)) {
      if (too_old.empty()) too_old = c;
      continue;
    }
    *cxx = c;
    return true;
  }
  if (error) {
    *error = "no C++ compiler found (tried";
    for (const std::string& c : package.cxx_candidates) *error += " " + c;
#ifdef __APPLE__
    *error += "). Install Apple's command line tools: xcode-select --install";
#else
    *error += "). Install GCC 12 or later, or Clang 16 or later: on Ubuntu 22.04, sudo apt install g++-12; on "
              "newer systems, sudo apt install g++.";
    if (!too_old.empty()) *error += " (" + too_old + " is too old.)";
#endif
  }
  return false;
}

namespace {

// Letters and digits only, in lower case: "Virtua Striker 4 Ver.2006" and the
// disc header's "VirtuaStriker4" compare.
std::string plain(const std::string& name) {
  std::string out;
  for (const unsigned char c : name)
    if (std::isalnum(c)) out += static_cast<char>(std::tolower(c));
  return out;
}

// The supported game the image is another release of, going by the name in
// its disc header (another version or region of it), or null.
const GameInfo* same_game(const Package& package, const disc::Image& img) {
  char header[0x40] = {};
  if (!img.read(0x20, header, sizeof(header) - 1)) return nullptr;
  const std::string name = plain(header);
  if (name.size() < 6) return nullptr;
  // The same name first (one game's name may begin another's).
  for (const GameInfo& g : package.games)
    if (plain(g.title) == name) return &g;
  for (const GameInfo& g : package.games) {
    const std::string title = plain(g.title);
    if (title.rfind(name, 0) == 0 || name.rfind(title, 0) == 0) return &g;
  }
  return nullptr;
}

}  // namespace

const GameInfo* identify_image(const Package& package, const std::string& image) {
  disc::Image img;
  if (!img.open(image, nullptr)) return nullptr;
  // By its ID and executable (an older release can have the same ID).
  const std::string sha1 = disc::dol_sha1(img);
  for (const GameInfo& g : package.games)
    if (g.id == img.game_id() && (g.dol_sha1.empty() || g.dol_sha1 == sha1)) return &g;
  // A placeholder header (some converted dumps say "RELSAB"): go by the executable.
  for (const GameInfo& g : package.games)
    if (!sha1.empty() && g.dol_sha1 == sha1) return &g;
  return nullptr;
}

bool check_writable(const fs::path& home, std::string* error) {
  const fs::path test = home / "build" / "write-test";
  std::string why;
  if (os::write_file_atomically(utf8(test), "ok", 2, &why)) {
    std::error_code ec;
    fs::remove(test, ec);
    return true;
  }
  // The folder once, in the system's style; the reason without the file's path.
  fs::path shown = home.lexically_normal();
  shown.make_preferred();
  if (const auto colon = why.rfind(": "); why.rfind("cannot write ", 0) == 0 && colon != std::string::npos)
    why = why.substr(colon + 2);
  while (!why.empty() && (why.back() == '.' || why.back() == ' ')) why.pop_back();  // the system's full stop
  if (error)
    *error = "VS4 v.2006 Enhanced cannot write to its folder, " + utf8(shown) + " (" + why +
             "). Move the VS4 v.2006 Enhanced folder somewhere you can write to, such as your Documents folder (not Program "
             "Files), and open it again.";
  return false;
}

std::string not_a_package_message(const std::string& error) {
  return error +
         "\n\nVS4 v.2006 Enhanced must be run from its unpacked package folder: unpack the whole VS4 v.2006 Enhanced archive first (on "
         "Windows, right-click the zip and choose Extract All), then run VS4 v.2006 Enhanced from the folder it makes.";
}

std::string why_not_supported(const Package& package, const std::string& image) {
  std::error_code ec;
  const fs::path path = os::utf8_path(image);
  if (!fs::is_regular_file(path, ec)) return "no such file; skipped";
  std::string ext = utf8(path.extension());
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
  if (ext == ".rvz" || ext == ".gcz" || ext == ".wia" || ext == ".wbfs")
    return "a compressed image; convert it to .iso with Dolphin (see ISO/README.txt)";
  disc::Image img;
  if (!img.open(image, nullptr)) return "not a GameCube or Triforce disc image; skipped";
  // Virtua Striker 2002 (GameCube): VS4 takes the announcer's calls of its
  // new teams from it, from beside its own image (games/vs4/voices.h).
  {
    gekko::u64 offset;
    gekko::u32 size;
    if (img.game_id().rfind("GVS", 0) == 0 && img.find_file("vs3us/sound/SE/vs3.sdir", &offset, &size))
      return "Virtua Striker 2002: the announcer's calls of the new teams come from it (nothing to build)";
    // Virtua Striker 4 of 2005 (Rev A, decrypted): the same ID as Ver.2006's;
    // calls, select panels and music of 2005 (games/vs4/rev_a.h).
    if (img.game_id() == "GVSJ8P" && img.find_file("aramdata/aramdata.bin", &offset, &size) &&
        !img.find_file("excel/personal_data.tbb", &offset, &size))
      return "Virtua Striker 4 (2005, Rev A): the new teams' calls and select panels and the music of 2005 come "
             "from it (nothing to build)";
  }
  if (const GameInfo* g = same_game(package, img))
    return "it is " + img.game_id() + ", another release of " + g->title + " than VS4 v.2006 Enhanced supports (" + g->id +
           "); skipped";
  std::string supported;
  for (const GameInfo& g : package.games) supported += (supported.empty() ? "" : ", ") + g.title + " (" + g.id + ")";
  return "its game is " + img.game_id() + ", which VS4 v.2006 Enhanced doesn't support (it supports " + supported + "); skipped";
}

std::vector<std::pair<const GameInfo*, std::string>> find_images(const Package& package,
                                                                   const std::vector<std::string>& given,
                                                                   const Reporter& report) {
  std::vector<std::pair<const GameInfo*, std::string>> found;
  auto have = [&](const GameInfo* g) {
    return std::any_of(found.begin(), found.end(), [&](const auto& f) { return f.first == g; });
  };
  if (!given.empty()) {
    for (const std::string& name : given) {
      // Remembered as an absolute path: the game may be started from anywhere.
      std::error_code ec;
      const fs::path absolute = fs::absolute(os::utf8_path(name), ec);
      const std::string image = ec ? name : utf8(absolute.lexically_normal());
      const GameInfo* g = identify_image(package, image);
      if (!g) report.line(image + ": " + why_not_supported(package, image));
      else if (!have(g)) found.emplace_back(g, image);
    }
    return found;
  }
  const fs::path user_dir = package.home / "user";
  for (const GameInfo& g : package.games) {
    const std::string image = app::remembered_image(user_dir, g.id);
    std::error_code ec;
    if (!image.empty() && fs::is_regular_file(os::utf8_path(image), ec) && identify_image(package, image) == &g)
      found.emplace_back(&g, image);
  }
  for (const char* folder : {"ISO", "private"}) {
    std::error_code ec;
    const fs::path dir = package.home / folder;
    if (!fs::is_directory(dir, ec)) continue;
    // Never throws: an unreadable folder in there is skipped.
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
      std::string ext = utf8(it->path().extension());
      std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
      const std::string image = utf8(it->path());
      const std::string name = utf8(it->path().filename());
      const bool compressed = ext == ".rvz" || ext == ".gcz" || ext == ".wia" || ext == ".ciso" || ext == ".wbfs";
      if (ext == ".bin") {  // a disc image named .bin (Virtua Striker 4 of 2005): only if it is one
        disc::Image img;
        if (!img.open(image, nullptr)) continue;
      } else if (ext != ".iso" && ext != ".gcm" && !compressed) {
        continue;
      }
      if (const GameInfo* g = identify_image(package, image)) {
        if (!have(g)) found.emplace_back(g, image);
      } else {
        report.line(name + ": " + why_not_supported(package, image));
      }
    }
  }
  // The package's order: the main game first.
  std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  return found;
}

bool is_installed(const Package& package, const GameInfo& game) { return why_build(package, game).empty(); }

fs::path game_path(const Package& package, const GameInfo& game) {
  if (package.game_library) return package.home / "build" / "game" / (game.executable + package.library_suffix);
  return package.home / (game.executable + package.executable_suffix);
}

std::string version_line(const Package& package, const GameInfo& game) {
  // The commit stays last (why_build and older launchers read it so).
  return "VS4 v.2006 Enhanced " + package.version + ": " + game.title + " (" + game.id + ")" +
         (package.cpu.empty() ? "" : ", cpu " + package.cpu) + (package.commit.empty() ? "" : ", commit " + package.commit);
}

std::string detect_cpu_level() {
#if defined(__x86_64__) || defined(_M_X64)
  auto cpuid = [](unsigned leaf, unsigned sub, unsigned r[4]) {
#if defined(_MSC_VER) && !defined(__clang__)
    int v[4];
    __cpuidex(v, static_cast<int>(leaf), static_cast<int>(sub));
    for (int i = 0; i < 4; ++i) r[i] = static_cast<unsigned>(v[i]);
#else
    __cpuid_count(leaf, sub, r[0], r[1], r[2], r[3]);
#endif
  };
  unsigned r[4];
  cpuid(0, 0, r);
  const unsigned max_leaf = r[0];
  if (max_leaf < 7) return "";
  cpuid(1, 0, r);
  const unsigned ecx1 = r[2];
  const bool fma = ecx1 & (1u << 12), movbe = ecx1 & (1u << 22), osxsave = ecx1 & (1u << 27), avx = ecx1 & (1u << 28),
             f16c = ecx1 & (1u << 29);
  if (!(fma && movbe && osxsave && avx && f16c)) return "";
  // The system saves the YMM registers (XCR0 bits 1 and 2).
  unsigned xcr0;
#if defined(_MSC_VER) && !defined(__clang__)
  xcr0 = static_cast<unsigned>(_xgetbv(0));
#else
  unsigned edx;
  __asm__ volatile("xgetbv" : "=a"(xcr0), "=d"(edx) : "c"(0));
#endif
  if ((xcr0 & 6) != 6) return "";
  cpuid(7, 0, r);
  const unsigned ebx7 = r[1];
  const bool bmi1 = ebx7 & (1u << 3), avx2 = ebx7 & (1u << 5), bmi2 = ebx7 & (1u << 8);
  cpuid(0x80000001u, 0, r);
  const bool lzcnt = r[2] & (1u << 5);
  if (!(bmi1 && avx2 && bmi2 && lzcnt)) return "";
  return "x86-64-v3";
#else
  return "";
#endif
}

namespace {

// The file next to a game's library that says what it is.
fs::path version_file(const fs::path& library) { return fs::path(library).concat(".version"); }

}  // namespace

std::string built_version(const Package& package, const GameInfo& game) {
  const fs::path path = game_path(package, game);
  std::error_code ec;
  if (!fs::exists(path, ec)) return "";
  std::string output;
  if (package.game_library) {
    std::ifstream f(version_file(path), std::ios::binary);
    output.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  } else {
    const ProcessResult r = run_process({utf8(path), "--version"});
    if (r.exit_code != 0) return "";
    output = r.output;
  }
  return output.substr(0, output.find_first_of("\r\n"));
}

std::string why_build(const Package& package, const GameInfo& game) {
  const fs::path path = game_path(package, game);
  std::error_code ec;
  if (!fs::exists(path, ec)) return "it is not built yet";
  // "VS4 v.2006 Enhanced 1.0.4: <title> (<id>), commit 2cd29b2" (the commit since 1.0.5).
  std::string line = built_version(package, game);
  if (line.empty())
    return package.game_library ? "it is not built completely (" + utf8(path.filename()) + ")"
                                : "its program does not start (" + utf8(path.filename()) + ")";
  const std::string prefix = "VS4 v.2006 Enhanced " + package.version + ":";
  const std::string built_commit = line.find(", commit ") == std::string::npos
                                       ? std::string()
                                       : line.substr(line.find(", commit ") + 9);
  std::string built_cpu;
  if (const auto at = line.find(", cpu "); at != std::string::npos) {
    built_cpu = line.substr(at + 6);
    built_cpu.resize(std::min(built_cpu.size(), built_cpu.find(',')));
  }
  if (line.rfind(prefix, 0) == 0 && (package.commit.empty() || built_commit == package.commit) && built_cpu != package.cpu) {
    // The same version for another processor (the folder was moved to
    // another PC): a newer level would not start, an older one is slower.
    return built_cpu.empty() ? "it was built without this processor's AVX2 and FMA"
                             : "it was built for another processor (" + built_cpu + ")";
  }
  if (line.rfind(prefix, 0) == 0 && (package.commit.empty() || built_commit == package.commit)) return "";
  auto described = [](std::string version, const std::string& commit) {
    return commit.empty() ? version : version + ", commit " + commit;
  };
  const std::string name = "VS4 v.2006 Enhanced ";
  std::string built =
      line.rfind(name, 0) == 0 ? line.substr(name.size(), line.find(':') - name.size()) : std::string("?");
  return "it was built by VS4 v.2006 Enhanced " + described(built, built_commit) + ", and this is VS4 v.2006 Enhanced " +
         described(package.version, package.commit);
}

bool check_release(const GameInfo& game, const std::string& image, std::string* error, std::vector<unsigned char>* dol) {
  auto fail = [&](const std::string& msg) {
    if (error) *error = msg;
    return false;
  };
  disc::Image img;
  std::string err;
  if (!img.open(image, &err)) return fail(err);
  std::vector<gekko::u8> bytes;
  if (!img.read_dol(&bytes)) return fail(image + ": cannot read its main.dol (the image is incomplete or damaged)");
  const std::string sha1 = disc::to_hex(disc::sha1(bytes.data(), bytes.size()));
  if (sha1 != game.dol_sha1)
    return fail(image + ": its main.dol (SHA-1 " + sha1 + ") is not the supported release of " + game.title +
                " (SHA-1 " + game.dol_sha1 + "): another version or region, or a damaged or changed image");
  if (dol) dol->swap(bytes);
  return true;
}

bool install_game(const Package& package, const GameInfo& game, const std::string& image, const std::string& cxx,
                  const BuildOptions& options, const Reporter& report, std::string* error) {
  auto fail = [&](const std::string& msg) {
    if (error) *error = msg;
    return false;
  };
  auto cancelled = [&] { return options.cancel && options.cancel->load(); };
  const fs::path work = package.home / "build" / game.id;
  std::error_code ec;
  fs::remove_all(work, ec);
  fs::create_directories(work / "obj", ec);

  // 1. The executable, from the image, checked against the supported release.
  report.line("Reading " + image);
  std::vector<gekko::u8> dol;
  if (!check_release(game, image, error, &dol)) return false;
  disc::Image img;
  std::string err;
  if (!img.open(image, &err)) return fail(err);
  if (img.game_id() != game.id)
    report.line("Its header says " + img.game_id() + ", but it holds " + game.id + "'s executable: fine.");
  const fs::path dol_path = work / "main.dol";
  if (!os::write_file_atomically(utf8(dol_path), dol.data(), dol.size())) return fail("cannot write " + utf8(dol_path));

  // 2. Recompile it.
  if (cancelled()) return fail("cancelled");
  report.line("Recompiling " + game.title);
  recomp::Config config;
  if (!config.load(utf8(game.dir / "recomp.toml"), &err)) return fail(err);
  config.dol_path = utf8(dol_path);
  config.symbols_path = utf8(game.dir / "config" / "symbols.txt");
  config.output_directory = utf8(work / "generated");
  recomp::Dol rdol;
  recomp::SymbolFile symbols;
  if (!rdol.load(config.dol_path, &err) || !symbols.load(config.symbols_path, &err)) return fail(err);
  recomp::Program program;
  if (!program.build(rdol, &symbols, config, &err)) return fail(err);
  if (!recomp::generate(program, config.output_directory, nullptr, &err)) return fail(err);
  fs::remove(dol_path, ec);
  if (cancelled()) return fail("cancelled");

  // 3. Compile: the hand-written sources first (quick, so problems show at once),
  // then the generated ones.
  const fs::path common = package.sdk / "games" / "common";
  std::vector<fs::path> sources;
  for (const std::string& s : game.common_sources.empty() ? package.common_sources : game.common_sources)
    sources.push_back(common / s);
  for (const std::string& s : game.game_sources.empty() ? package.game_sources : game.game_sources)
    sources.push_back(game.dir / s);
  if (package.game_library) sources.push_back(common / "game_library.cpp");  // its entry
  std::vector<fs::path> generated;
  for (const auto& entry : fs::directory_iterator(work / "generated"))
    if (entry.path().extension() == ".cpp") generated.push_back(entry.path());
  std::sort(generated.begin(), generated.end());
  sources.insert(sources.end(), generated.begin(), generated.end());

  std::vector<std::string> base = {cxx};
  base.insert(base.end(), package.cxx_flags.begin(), package.cxx_flags.end());
  if (!package.cpu.empty()) base.push_back("-march=" + package.cpu);
  for (const fs::path& inc : {package.sdk / "include", work / "generated", common}) base.push_back("-I" + utf8(inc));
  base.push_back("-DVS4E_GAME_ID=\"" + game.id + "\"");
  base.push_back("-DVS4E_GAME_TITLE=\"" + game.title + "\"");
  base.push_back("-DVS4E_DOL_SHA1=\"" + game.dol_sha1 + "\"");
  // Relative to the package folder, where the game's executable goes, so that
  // the package can be moved: forward slashes, which Windows accepts too.
  const std::u8string symbols_path =
      (game.dir / "config" / "symbols.txt").lexically_relative(package.home).generic_u8string();
  base.push_back("-DVS4E_SYMBOLS=\"" + std::string(symbols_path.begin(), symbols_path.end()) + "\"");
  // Profile-guided optimization: the game's profile, measured in play with
  // the same recompiled code (tools/pgo), lays out its hot paths (+12 % frame
  // rate). Functions changed since then are compiled as without it.
  if (const fs::path profile = game.dir / "pgo.profdata"; fs::exists(profile, ec) && !std::getenv("VS4E_NO_PGO")) {
    base.push_back("-fprofile-instr-use=" + utf8(profile));
    base.push_back("-Wno-profile-instr-unprofiled");
    base.push_back("-Wno-profile-instr-out-of-date");
  }
  std::vector<std::vector<std::string>> commands;
  std::vector<std::string> objects;
  for (std::size_t i = 0; i < sources.size(); ++i) {
    const std::string obj = utf8(work / "obj" / (std::to_string(i) + "_" + utf8(sources[i].stem()) + ".o"));
    std::vector<std::string> c = base;
    c.insert(c.end(), {"-c", utf8(sources[i]), "-o", obj});
    commands.push_back(std::move(c));
    objects.push_back(obj);
  }
  const unsigned jobs = options.jobs ? options.jobs : std::max(1u, std::thread::hardware_concurrency());
  report.line("Compiling " + std::to_string(sources.size()) + " files (" + std::to_string(jobs) + " at a time)");
  std::size_t finished = 0;
  std::string compile_error;
  report.progress(0);
  const bool compiled = run_parallel(commands, jobs, [&](std::size_t i, const ProcessResult& r) {
    ++finished;
    report.progress(static_cast<double>(finished) / commands.size());
    if (r.exit_code != 0) {
      compile_error = utf8(sources[i]) + ":\n" + r.output;
      return false;
    }
    return !cancelled();
  });
  if (cancelled()) return fail("cancelled");
  if (!compiled) return fail("compiling failed: " + compile_error);

#ifdef _WIN32
  // Version information in the game's library, as the launcher has it: what
  // Windows (Properties, Details) and virus scanners see of it. An unsigned
  // library without any is what their guessing ("!ml") likes to flag. With
  // the compiler's own windres; without one the library is built as before.
  if (package.game_library) {
    const fs::path bin = fs::path(os::utf8_path(cxx)).parent_path();
    fs::path windres = bin / "x86_64-w64-mingw32-windres.exe";
    if (!fs::exists(windres, ec)) windres = bin / "windres.exe";
    if (fs::exists(windres, ec)) {
      int v[3] = {0, 0, 0};
      std::sscanf(package.version.c_str(), "%d.%d.%d", &v[0], &v[1], &v[2]);
      const std::string numbers = std::to_string(v[0]) + "," + std::to_string(v[1]) + "," + std::to_string(v[2]) + ",0";
      const std::string file = utf8(game_path(package, game).filename());
      const std::string rc =
          "#include <winver.h>\n"
          "1 VERSIONINFO\nFILEVERSION " + numbers + "\nPRODUCTVERSION " + numbers +
          "\nFILEFLAGSMASK 0x3fL\nFILEFLAGS 0x0L\nFILEOS VOS_NT_WINDOWS32\nFILETYPE VFT_DLL\nFILESUBTYPE 0x0L\n"
          "BEGIN\n  BLOCK \"StringFileInfo\"\n  BEGIN\n    BLOCK \"040904b0\"\n    BEGIN\n"
          "      VALUE \"CompanyName\", \"LetsPlaymaker\"\n"
          "      VALUE \"FileDescription\", \"VS4 v.2006 Enhanced game, built on this computer from your disc image\"\n"
          "      VALUE \"FileVersion\", \"" + package.version + "\"\n"
          "      VALUE \"InternalName\", \"" + game.executable + "\"\n"
          "      VALUE \"LegalCopyright\", \"Copyright (C) 2026 LetsPlaymaker and others, GPL-3.0-or-later\"\n"
          "      VALUE \"OriginalFilename\", \"" + file + "\"\n"
          "      VALUE \"ProductName\", \"VS4 v.2006 Enhanced\"\n"
          "      VALUE \"ProductVersion\", \"" + package.version + "\"\n"
          "    END\n  END\n  BLOCK \"VarFileInfo\"\n  BEGIN\n    VALUE \"Translation\", 0x409, 1200\n  END\nEND\n";
      const fs::path rc_file = work / "version.rc", rc_obj = work / "obj" / "version_rc.o";
      if (os::write_file_atomically(utf8(rc_file), rc.data(), rc.size())) {
        const ProcessResult r = run_process({utf8(windres), "-i", utf8(rc_file), "-o", utf8(rc_obj)});
        if (r.exit_code == 0) objects.push_back(utf8(rc_obj));
        else report.line("(no version information in the game's library: " + tail(r.output, 200) + ")");
      }
    }
  }
#endif

  // 4. Link, to a temporary name first (the game may be running).
  report.line("Linking");
  const fs::path exe = game_path(package, game);
  const fs::path tmp = work / exe.filename();
  std::vector<std::string> link = {cxx};
  link.insert(link.end(), objects.begin(), objects.end());
  link.insert(link.end(), package.link_flags.begin(), package.link_flags.end());
  if (package.game_library) link.push_back("-shared");
  if (package.link_group) link.push_back("-Wl,--start-group");
  for (const std::string& lib : package.libs) link.push_back(utf8(package.sdk / lib));
  if (package.link_group) link.push_back("-Wl,--end-group");
  link.insert(link.end(), package.system_libs.begin(), package.system_libs.end());
  link.insert(link.end(), {"-o", utf8(tmp)});
  if (const ProcessResult r = run_process(link); r.exit_code != 0) return fail("linking failed:\n" + r.output);
  if (package.game_library) {
    // What it is goes next to it last: a library without it is not a build.
    fs::create_directories(exe.parent_path(), ec);
    fs::remove(version_file(exe), ec);
  }
  fs::rename(tmp, exe, ec);
  if (ec) return fail("cannot replace " + utf8(exe) + " (is the game running?): " + ec.message());
  if (package.game_library) {
    const std::string line = version_line(package, game) + "\n";
    if (!os::write_file_atomically(utf8(version_file(exe)), line.data(), line.size()))
      return fail("cannot write " + utf8(version_file(exe)));
  }

  if (!app::remember_image(package.home / "user", game.id, image, &err)) report.line(err);
  if (!options.keep_build) fs::remove_all(work, ec);
  report.line(game.title + " is ready: " + utf8(exe));
  return true;
}

}  // namespace installer
