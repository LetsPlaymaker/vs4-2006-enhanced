// SPDX-License-Identifier: GPL-3.0-or-later
//
// The installer (tools/installer): reading a package's package.toml, from this
// release and from older ones, downloading the compiler, and checking that the
// package's folder can be written to.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "installer/fetch.h"
#include "installer/installer.h"
#include "miniz.h"
#include "test_temp.h"

namespace fs = std::filesystem;

namespace {

void write(const fs::path& path, const std::string& text) {
  fs::create_directories(path.parent_path());
  std::ofstream(path, std::ios::binary) << text;
}

std::string read(const fs::path& path) {
  std::ifstream f(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// A package folder with one game, whose package.toml's [build] ends with `build`.
fs::path package(const char* test, const std::string& build) {
  const fs::path home = vs4e_test::temp_dir(test);
  write(home / "sdk" / "package.toml",
        "version = \"1.0.0\"\ngames = [\"vs4\"]\n\n[build]\ncxx = [\"c++\", \"g++\", \"clang++\"]\n"
        "link_group = true\n" + build);
  write(home / "sdk" / "games" / "vs4" / "game.toml",
        "id = \"GVSJ8P\"\ntitle = \"Virtua Striker 4 Ver.2006\"\nexecutable = \"vs4e-game\"\n");
  return home;
}

using Socket = decltype(::socket(0, 0, 0));

void close_socket(Socket s) {
#ifdef _WIN32
  ::closesocket(s);
#else
  ::close(s);
#endif
}

// A web server on this computer that sends the whole of `body` for every
// request, as a server or a proxy that ignores requests to resume does.
class Server {
 public:
  explicit Server(std::string body) : body_(std::move(body)) {
#ifdef _WIN32
    WSADATA data;
    WSAStartup(MAKEWORD(2, 2), &data);
#endif
    listener_ = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof(a);
    REQUIRE(::bind(listener_, reinterpret_cast<const sockaddr*>(&a), sizeof(a)) == 0);
    REQUIRE(::getsockname(listener_, reinterpret_cast<sockaddr*>(&a), &size) == 0);
    REQUIRE(::listen(listener_, 4) == 0);
    port_ = ntohs(a.sin_port);
    thread_ = std::thread([this] { serve(); });
  }
  ~Server() {
    stop_ = true;
    thread_.join();
    close_socket(listener_);
  }

  std::string url() const { return "http://127.0.0.1:" + std::to_string(port_) + "/compiler.zip"; }
  std::vector<std::string> requests() {
    std::lock_guard<std::mutex> lock(mutex_);
    return requests_;
  }

 private:
  void serve() {
    while (!stop_) {
      fd_set readable;
      FD_ZERO(&readable);
      FD_SET(listener_, &readable);
      timeval wait{0, 20000};
      if (::select(static_cast<int>(listener_) + 1, &readable, nullptr, nullptr, &wait) <= 0) continue;
      const Socket s = ::accept(listener_, nullptr, nullptr);
      std::string request;
      char buffer[1024];
      while (request.find("\r\n\r\n") == std::string::npos) {
        const auto n = ::recv(s, buffer, static_cast<int>(sizeof(buffer)), 0);
        if (n <= 0) break;
        request.append(buffer, static_cast<std::size_t>(n));
      }
      {
        std::lock_guard<std::mutex> lock(mutex_);
        requests_.push_back(request);
      }
      const std::string response = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body_.size()) +
                                   "\r\nConnection: close\r\n\r\n" + body_;
      ::send(s, response.data(), static_cast<int>(response.size()), 0);
      close_socket(s);
    }
  }

  std::string body_;
  Socket listener_;
  unsigned short port_ = 0;
  std::atomic<bool> stop_{false};
  std::mutex mutex_;
  std::vector<std::string> requests_;
  std::thread thread_;
};

// A package that downloads its compiler from `url`, with an interrupted
// download of it: one byte.
installer::Package downloading(const char* test, const std::string& url) {
  installer::Package p;
  p.home = vs4e_test::temp_dir(test);
  p.sdk = p.home / "sdk";
  p.toolchain_url = url;
  p.toolchain_sha256 = "none";
  p.toolchain_dir = "compiler";
  p.toolchain_cxx = "c++";
  write(p.home / "toolchain" / "compiler.zip", "x");
  return p;
}

const installer::Reporter kQuiet{[](const std::string&) {}, [](double) {}};

}  // namespace

TEST_CASE("a package from 1.0.0, which lists no sources, builds 1.0.0's") {
  installer::Package p;
  std::string error;
  REQUIRE(installer::load_package(package("sources_1_0_0", ""), &p, &error));
  CHECK(p.common_sources == std::vector<std::string>{"main.cpp", "arcade.cpp", "cabinet.cpp", "camera_use.cpp",
                                                     "game_log.cpp", "sdk_hle.cpp"});
  CHECK(p.game_sources == std::vector<std::string>{"patches.cpp", "status.cpp"});
  REQUIRE(p.games.size() == 1);
  CHECK(p.games[0].id == "GVSJ8P");
}

TEST_CASE("a package's lists of sources are the ones built") {
  installer::Package p;
  std::string error;
  REQUIRE(installer::load_package(
      package("sources_listed", "common_sources = [\"main.cpp\", \"new.cpp\"]\ngame_sources = [\"patches.cpp\"]\n"),
      &p, &error));
  CHECK(p.common_sources == std::vector<std::string>{"main.cpp", "new.cpp"});
  CHECK(p.game_sources == std::vector<std::string>{"patches.cpp"});
}

TEST_CASE("a package with an empty list of sources is refused") {
  for (const char* build : {"common_sources = []\n", "game_sources = []\n",
                            "common_sources = [\"main.cpp\"]\ngame_sources = []\n"}) {
    CAPTURE(build);
    installer::Package p;
    std::string error;
    CHECK_FALSE(installer::load_package(package("sources_empty", build), &p, &error));
    CHECK(error.ends_with("package.toml: no game sources listed"));
  }
}

TEST_CASE("a game with its own sources.toml builds its own sources") {
  const fs::path home = package("sources_per_game", "");
  write(home / "sdk" / "games" / "vs4" / "sources.toml",
        "common_sources = [\"sdk_hle.cpp\"]\ngame_sources = [\"main.cpp\", \"patches.cpp\"]\n");
  installer::Package p;
  std::string error;
  REQUIRE_MESSAGE(installer::load_package(home, &p, &error), error);
  REQUIRE(p.games.size() == 1);
  CHECK(p.games[0].common_sources == std::vector<std::string>{"sdk_hle.cpp"});
  CHECK(p.games[0].game_sources == std::vector<std::string>{"main.cpp", "patches.cpp"});
  CHECK(p.game_sources == std::vector<std::string>{"patches.cpp", "status.cpp"});  // the others'

  write(home / "sdk" / "games" / "vs4" / "sources.toml", "common_sources = [\"sdk_hle.cpp\"]\n");
  CHECK_FALSE(installer::load_package(home, &p, &error));
  CHECK(error.ends_with("sources.toml: no game sources listed"));
}

TEST_CASE("a game built as a library is checked by the file next to it") {
  const fs::path home =
      package("game_library", "executable_suffix = \".exe\"\ngame_library = true\nlibrary_suffix = \".dll\"\n");
  installer::Package p;
  std::string error;
  REQUIRE_MESSAGE(installer::load_package(home, &p, &error), error);
  REQUIRE(p.game_library);
  p.cpu.clear();  // as on a processor without AVX2 (load_package looks at this PC's)
  const installer::GameInfo& game = p.games[0];
  CHECK(installer::game_path(p, game) == home / "build" / "game" / "vs4e-game.dll");
  CHECK(installer::version_line(p, game) == "VS4 v.2006 Enhanced 1.0.0: Virtua Striker 4 Ver.2006 (GVSJ8P)");
  CHECK(installer::why_build(p, game) == "it is not built yet");

  write(home / "build" / "game" / "vs4e-game.dll", "x");
  CHECK(installer::why_build(p, game) == "it is not built completely (vs4e-game.dll)");
  write(home / "build" / "game" / "vs4e-game.dll.version", "VS4 v.2006 Enhanced 1.0.0: Virtua Striker 4 Ver.2006 (GVSJ8P)\n");
  CHECK(installer::why_build(p, game).empty());
  CHECK(installer::built_version(p, game) == "VS4 v.2006 Enhanced 1.0.0: Virtua Striker 4 Ver.2006 (GVSJ8P)");
  // Built for a processor level this PC hasn't (or not for the one it has).
  write(home / "build" / "game" / "vs4e-game.dll.version",
        "VS4 v.2006 Enhanced 1.0.0: Virtua Striker 4 Ver.2006 (GVSJ8P), cpu x86-64-v3\n");
  CHECK(installer::why_build(p, game) == "it was built for another processor (x86-64-v3)");
  p.cpu = "x86-64-v3";
  CHECK(installer::version_line(p, game) == "VS4 v.2006 Enhanced 1.0.0: Virtua Striker 4 Ver.2006 (GVSJ8P), cpu x86-64-v3");
  CHECK(installer::why_build(p, game).empty());
  write(home / "build" / "game" / "vs4e-game.dll.version", "VS4 v.2006 Enhanced 1.0.0: Virtua Striker 4 Ver.2006 (GVSJ8P)\n");
  CHECK(installer::why_build(p, game) == "it was built without this processor's AVX2 and FMA");
  p.cpu.clear();
  write(home / "build" / "game" / "vs4e-game.dll.version", "VS4 v.2006 Enhanced 0.9.0: Virtua Striker 4 Ver.2006 (GVSJ8P)\n");
  CHECK(installer::why_build(p, game) == "it was built by VS4 v.2006 Enhanced 0.9.0, and this is VS4 v.2006 Enhanced 1.0.0");

  // Without it, the games are programs of their own.
  installer::Package programs;
  REQUIRE(installer::load_package(package("game_programs", "executable_suffix = \".exe\"\n"), &programs, &error));
  CHECK_FALSE(programs.game_library);
  CHECK(installer::game_path(programs, programs.games[0]).filename() == "vs4e-game.exe");
}

// Windows' curl.exe and tar.exe, which Windows uses only when asked to (the
// built-in download and unzip are the default there).
struct SystemFetch {
#ifdef _WIN32
  SystemFetch() { _putenv_s("VS4E_SYSTEM_FETCH", "1"); }
  ~SystemFetch() { _putenv_s("VS4E_SYSTEM_FETCH", ""); }
#endif
};

TEST_CASE("a compiler download that cannot be resumed starts again from the beginning") {
  SystemFetch system_fetch;
  // "abc", whose SHA-256 the error names: all of it came down.
  Server server("abc");
  const installer::Package p = downloading("download_restarted", server.url());
  std::string cxx, error;
  CHECK_FALSE(installer::find_compiler(p, "", kQuiet, &cxx, &error));
  CHECK(error == "the download's SHA-256 is ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad, "
                 "expected none");
  const std::vector<std::string> requests = server.requests();
  REQUIRE(requests.size() == 2);
  CHECK(requests[0].find("Range: bytes=1-") != std::string::npos);
  CHECK(requests[1].find("Range:") == std::string::npos);
}

TEST_CASE("a compiler download that fails otherwise is kept, to be resumed") {
  SystemFetch system_fetch;
  std::string url;
  {
    Server server("abc");
    url = server.url();
  }
  // Nothing listens there now.
  const installer::Package p = downloading("download_kept", url);
  std::string cxx, error;
  CHECK_FALSE(installer::find_compiler(p, "", kQuiet, &cxx, &error));
  CHECK(error.starts_with("cannot download " + url));
  CHECK(read(p.home / "toolchain" / "compiler.zip") == "x");
}

#ifndef _WIN32
TEST_CASE("a new package in a folder the player cannot write to says so") {
  // Program Files, say: no build/ yet, and none can be made there. The
  // reason is the permission, not the missing build/.
  const fs::path home = vs4e_test::temp_dir("read_only_package");
  fs::permissions(home, fs::perms::owner_read | fs::perms::owner_exec, fs::perm_options::replace);
  // Root can write there anyway: then there is no reason to check.
  const bool writable = ::access(home.c_str(), W_OK) == 0;
  std::string error;
  if (!writable) CHECK_FALSE(installer::check_writable(home, &error));
  fs::permissions(home, fs::perms::owner_all, fs::perm_options::replace);
  if (writable) {
    MESSAGE("not checked: this user can write to a read-only folder");
    return;
  }
  CHECK(error.find("(" + std::generic_category().message(EACCES) + ")") != std::string::npos);
  CHECK(error.find(std::generic_category().message(ENOENT)) == std::string::npos);
}
#endif

TEST_CASE("exclude patterns match as tar's do") {
  CHECK(installer::matches_pattern("*/python/*", "llvm-mingw/python/lib/x.py"));
  CHECK(installer::matches_pattern("*/aarch64-w64-mingw32/*", "llvm-mingw/aarch64-w64-mingw32/lib/a/b.a"));
  CHECK_FALSE(installer::matches_pattern("*/python/*", "llvm-mingw/bin/python3.dll"));
  CHECK_FALSE(installer::matches_pattern("*/python/*", "python/x"));
  CHECK(installer::matches_pattern("a?c", "abc"));
  CHECK(installer::matches_pattern("*", ""));
}

TEST_CASE("the built-in unpacking leaves out excluded entries and refuses paths outside its folder") {
  const fs::path dir = vs4e_test::temp_dir("builtin_unzip");
  const fs::path archive = dir / "t.zip";
  {
    mz_zip_archive zip{};
    REQUIRE(mz_zip_writer_init_file(&zip, (dir / "t.zip").string().c_str(), 0));
    REQUIRE(mz_zip_writer_add_mem(&zip, "c/", nullptr, 0, MZ_DEFAULT_COMPRESSION));
    const std::string text(5000, 'x');
    REQUIRE(mz_zip_writer_add_mem(&zip, "c/bin/clang.exe", text.data(), text.size(), MZ_DEFAULT_COMPRESSION));
    REQUIRE(mz_zip_writer_add_mem(&zip, "c/python/x.py", "p", 1, MZ_DEFAULT_COMPRESSION));
    REQUIRE(mz_zip_writer_finalize_archive(&zip));
    REQUIRE(mz_zip_writer_end(&zip));
  }
  std::string error;
  std::vector<double> seen;
  REQUIRE_MESSAGE(
      installer::unzip_file(archive, dir / "out", {"*/python/*"}, [&](double f) { seen.push_back(f); }, &error), error);
  REQUIRE(seen.size() >= 3);
  const double last = seen.back();
  // By the bytes unpacked, the left-out ones not counted: all of them once
  // clang.exe is written, and never going back.
  CHECK(seen[seen.size() - 2] == 1.0);
  CHECK(std::is_sorted(seen.begin(), seen.end()));
  CHECK(read(dir / "out" / "c" / "bin" / "clang.exe") == std::string(5000, 'x'));
  CHECK_FALSE(fs::exists(dir / "out" / "c" / "python"));
  CHECK(last == 1.0);

  {
    mz_zip_archive zip{};
    REQUIRE(mz_zip_writer_init_file(&zip, (dir / "bad.zip").string().c_str(), 0));
    REQUIRE(mz_zip_writer_add_mem(&zip, "../evil.txt", "e", 1, MZ_DEFAULT_COMPRESSION));
    REQUIRE(mz_zip_writer_finalize_archive(&zip));
    REQUIRE(mz_zip_writer_end(&zip));
  }
  CHECK_FALSE(installer::unzip_file(dir / "bad.zip", dir / "out2", {}, nullptr, &error));
  CHECK(error.find("outside") != std::string::npos);
  CHECK_FALSE(fs::exists(dir / "evil.txt"));
}

#ifdef _WIN32
// The installer downloads by itself: by default, and on Proton/Wine, which
// has no curl.exe or tar.exe.
TEST_CASE("the built-in download takes the whole file when the server does not resume") {
  Server server("abc");
  const installer::Package p = downloading("builtin_download_restarted", server.url());
  std::string cxx, error;
  CHECK_FALSE(installer::find_compiler(p, "", kQuiet, &cxx, &error));
  CHECK(error == "the download's SHA-256 is ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad, "
                 "expected none");
  const std::vector<std::string> requests = server.requests();
  REQUIRE(requests.size() == 1);
  CHECK(requests[0].find("Range: bytes=1-") != std::string::npos);
}

TEST_CASE("a built-in download that fails is kept, to be resumed") {
  std::string url;
  {
    Server server("abc");
    url = server.url();
  }
  const installer::Package p = downloading("builtin_download_kept", url);
  std::string cxx, error;
  CHECK_FALSE(installer::find_compiler(p, "", kQuiet, &cxx, &error));
  CHECK(error.starts_with("cannot download " + url));
  CHECK(read(p.home / "toolchain" / "compiler.zip") == "x");
}
#endif
