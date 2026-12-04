// SPDX-License-Identifier: GPL-3.0-or-later

#include "fetch.h"

#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <fstream>
#include <memory>

#include "miniz.h"
#include "os/utf8.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#endif

namespace installer {

bool matches_pattern(const std::string& pattern, const std::string& path) {
  // Iterative glob with backtracking to the last '*'.
  std::size_t p = 0, s = 0, star = std::string::npos, mark = 0;
  while (s < path.size()) {
    if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == path[s])) {
      ++p;
      ++s;
    } else if (p < pattern.size() && pattern[p] == '*') {
      star = p++;
      mark = s;
    } else if (star != std::string::npos) {
      p = star + 1;
      s = ++mark;
    } else {
      return false;
    }
  }
  while (p < pattern.size() && pattern[p] == '*') ++p;
  return p == pattern.size();
}

#ifdef _WIN32

namespace {

struct Handle {
  HINTERNET h = nullptr;
  ~Handle() {
    if (h) WinHttpCloseHandle(h);
  }
};

std::string last_error(const char* what) {
  const DWORD code = GetLastError();
  char text[256] = {};
  FormatMessageA(FORMAT_MESSAGE_FROM_HMODULE | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                 GetModuleHandleA("winhttp.dll"), code, 0, text, sizeof text, nullptr);
  std::string message = text;
  while (!message.empty() && (message.back() == '\n' || message.back() == '\r' || message.back() == ' '))
    message.pop_back();
  return std::string(what) + " failed (" + std::to_string(code) + (message.empty() ? "" : ": " + message) + ")";
}

// One attempt. kind: 0 done, 1 worth retrying (network), 2 give up.
int attempt(const std::string& url, const fs::path& file, const std::function<void(double)>& progress,
            std::string* error) {
  const std::wstring wide = os::utf8_path(url).wstring();
  URL_COMPONENTS parts{};
  parts.dwStructSize = sizeof parts;
  wchar_t host[256] = {}, path[4096] = {};
  parts.lpszHostName = host;
  parts.dwHostNameLength = 256;
  parts.lpszUrlPath = path;
  parts.dwUrlPathLength = 4096;
  if (!WinHttpCrackUrl(wide.c_str(), 0, 0, &parts)) {
    *error = last_error("reading the address");
    return 2;
  }
  Handle session;
  // Automatic proxy (Windows 8.1 and later); Wine may not know it.
  session.h = WinHttpOpen(L"VS4E-installer", 4 /* WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY */, WINHTTP_NO_PROXY_NAME,
                          WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session.h)
    session.h = WinHttpOpen(L"VS4E-installer", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session.h) {
    *error = last_error("WinHttpOpen");
    return 2;
  }
  WinHttpSetTimeouts(session.h, 30000, 30000, 30000, 60000);
  Handle connection;
  connection.h = WinHttpConnect(session.h, host, parts.nPort, 0);
  if (!connection.h) {
    *error = last_error("connecting to the server");
    return 1;
  }
  Handle request;
  request.h = WinHttpOpenRequest(connection.h, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                 parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
  if (!request.h) {
    *error = last_error("WinHttpOpenRequest");
    return 2;
  }
  std::error_code ec;
  std::uintmax_t have = fs::exists(file, ec) ? fs::file_size(file, ec) : 0;
  if (ec) have = 0;
  std::wstring range;
  if (have > 0) range = L"Range: bytes=" + std::to_wstring(have) + L"-";
  if (!WinHttpSendRequest(request.h, range.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : range.c_str(),
                          range.empty() ? 0 : static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
      !WinHttpReceiveResponse(request.h, nullptr)) {
    *error = last_error("the download");
    return 1;
  }
  DWORD status = 0, size = sizeof status;
  WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                      &status, &size, WINHTTP_NO_HEADER_INDEX);
  if (status == 416) {  // the part already there is all of it, or wrong: start again
    fs::remove(file, ec);
    *error = "the server refused to resume";
    return 1;
  }
  if (status != 200 && status != 206) {
    *error = "the server answered HTTP " + std::to_string(status);
    return status >= 500 ? 1 : 2;
  }
  if (status == 200) have = 0;  // the server sends the whole file
  wchar_t length_text[32] = {};
  DWORD length_size = sizeof length_text;
  unsigned long long total = 0;
  if (WinHttpQueryHeaders(request.h, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, length_text,
                          &length_size, WINHTTP_NO_HEADER_INDEX))
    total = std::wcstoull(length_text, nullptr, 10) + have;
  std::ofstream out(file, std::ios::binary | (have > 0 ? std::ios::app : std::ios::trunc));
  if (!out) {
    *error = "cannot write " + os::utf8(file);
    return 2;
  }
  std::vector<char> buffer(1 << 16);
  unsigned long long done = have;
  for (;;) {
    DWORD got = 0;
    if (!WinHttpReadData(request.h, buffer.data(), static_cast<DWORD>(buffer.size()), &got)) {
      *error = last_error("the download");
      return 1;
    }
    if (got == 0) break;
    out.write(buffer.data(), got);
    if (!out) {
      *error = "cannot write " + os::utf8(file) + " (is the disk full?)";
      return 2;
    }
    done += got;
    if (total > 0 && progress) progress(static_cast<double>(done) / static_cast<double>(total));
  }
  if (total > 0 && done < total) {
    *error = "the download stopped early";
    return 1;
  }
  return 0;
}

}  // namespace

bool download_file(const std::string& url, const fs::path& file, const std::function<void(double)>& progress,
                   std::string* error) {
  std::string why;
  for (int i = 0; i < 4; ++i) {
    const int kind = attempt(url, file, progress, &why);
    if (kind == 0) return true;
    if (kind == 2) break;
    if (i < 3) Sleep(1000u << i);
  }
  if (error) *error = why;
  return false;
}

#else

bool download_file(const std::string&, const fs::path&, const std::function<void(double)>&, std::string* error) {
  if (error) *error = "downloading is only built in on Windows";
  return false;
}

#endif

bool unzip_file(const fs::path& archive, const fs::path& into, const std::vector<std::string>& exclude,
                const std::function<void(double)>& progress, std::string* error) {
#ifdef _WIN32
  FILE* f = _wfopen(archive.c_str(), L"rb");
#else
  FILE* f = std::fopen(archive.c_str(), "rb");
#endif
  if (!f) {
    if (error) *error = "cannot read " + os::utf8(archive);
    return false;
  }
  std::unique_ptr<FILE, int (*)(FILE*)> closer(f, std::fclose);
  mz_zip_archive zip{};
  if (!mz_zip_reader_init_cfile(&zip, f, 0, 0)) {
    if (error) *error = "not a zip file: " + os::utf8(archive);
    return false;
  }
  struct Ender {
    mz_zip_archive* z;
    ~Ender() { mz_zip_reader_end(z); }
  } ender{&zip};
  // First the entries to unpack and their size, so that the progress goes by
  // the bytes written: on a slow disk a big file takes a while by itself.
  struct Entry {
    mz_uint index;
    std::string name;
  };
  std::vector<Entry> entries;
  unsigned long long total = 0;
  const mz_uint count = mz_zip_reader_get_num_files(&zip);
  for (mz_uint i = 0; i < count; ++i) {
    mz_zip_archive_file_stat st;
    if (!mz_zip_reader_file_stat(&zip, i, &st)) {
      if (error) *error = "damaged zip file: " + os::utf8(archive);
      return false;
    }
    std::string name = st.m_filename;
    for (char& c : name)
      if (c == '\\') c = '/';
    bool skip = false;
    for (const std::string& e : exclude) skip = skip || matches_pattern(e, name);
    if (skip) continue;
    total += st.m_uncomp_size;
    entries.push_back({i, std::move(name)});
  }
  struct Sink {
    std::ofstream out;
    unsigned long long* done;
    unsigned long long total;
    const std::function<void(double)>* progress;
  };
  unsigned long long done = 0;
  if (progress) progress(0.0);
  for (const Entry& entry : entries) {
    const mz_uint i = entry.index;
    const std::string& name = entry.name;
    const fs::path relative = os::utf8_path(name).lexically_normal();
    if (relative.is_absolute() || relative.has_root_name() || (!relative.empty() && *relative.begin() == "..")) {
      if (error) *error = "the zip file holds a path outside its folder: " + name;
      return false;
    }
    const fs::path target = into / relative;
    std::error_code ec;
    if (mz_zip_reader_is_file_a_directory(&zip, i)) {
      fs::create_directories(target, ec);
      continue;
    }
    fs::create_directories(target.parent_path(), ec);
    Sink sink{std::ofstream(target, std::ios::binary | std::ios::trunc), &done, total, &progress};
    if (!sink.out) {
      if (error) *error = "cannot write " + os::utf8(target);
      return false;
    }
    auto write = [](void* opaque, mz_uint64, const void* data, size_t n) -> size_t {
      auto* s = static_cast<Sink*>(opaque);
      s->out.write(static_cast<const char*>(data), static_cast<std::streamsize>(n));
      if (!s->out) return 0;
      *s->done += n;
      if (*s->progress && s->total > 0) (*s->progress)(static_cast<double>(*s->done) / static_cast<double>(s->total));
      return n;
    };
    if (!mz_zip_reader_extract_to_callback(&zip, i, write, &sink, 0) || !sink.out.flush()) {
      if (error) *error = "cannot unpack " + name + " (is the disk full?)";
      return false;
    }
  }
  if (progress) progress(1.0);
  return true;
}

}  // namespace installer
