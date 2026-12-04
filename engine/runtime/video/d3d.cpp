// SPDX-License-Identifier: GPL-3.0-or-later

#include "video/d3d.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>

#include "os/atomic_file.h"
#include "os/utf8.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3dcompiler.h>
#endif

namespace video {

namespace {

u64 fnv(u64 h, const void* data, std::size_t size) {
  const auto* p = static_cast<const unsigned char*>(data);
  for (std::size_t i = 0; i < size; ++i) h = (h ^ p[i]) * 1099511628211ull;
  return h;
}

}  // namespace

bool compile_hlsl(const std::string& source, const char* profile,
                  const std::vector<std::pair<std::string, std::string>>& defines, const std::string& cache_dir,
                  std::vector<u8>* dxbc, std::string* error) {
#ifdef _WIN32
  // The cache: one file per source, profile and macros.
  u64 h = fnv(1469598103934665603ull, source.data(), source.size());
  h = fnv(h, profile, std::char_traits<char>::length(profile));
  for (const auto& [name, value] : defines) {
    h = fnv(h, name.data(), name.size());
    h = fnv(h, "=", 1);
    h = fnv(h, value.data(), value.size());
    h = fnv(h, ";", 1);
  }
  char file_name[32];
  std::snprintf(file_name, sizeof file_name, "%016llx.dxbc", static_cast<unsigned long long>(h));
  const std::filesystem::path cached = cache_dir.empty() ? std::filesystem::path() : os::utf8_path(cache_dir) / file_name;
  if (!cache_dir.empty()) {
    if (std::FILE* f = os::fopen_utf8(os::utf8(cached), "rb")) {
      dxbc->clear();
      unsigned char buf[16384];
      for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) dxbc->insert(dxbc->end(), buf, buf + n);
      std::fclose(f);
      if (dxbc->size() > 4 && std::memcmp(dxbc->data(), "DXBC", 4) == 0) return true;
    }
  }

  using Compile = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR, UINT,
                                   UINT, ID3DBlob**, ID3DBlob**);
  static Compile compile = [] {
    HMODULE dll = LoadLibraryW(L"d3dcompiler_47.dll");
    return dll ? reinterpret_cast<Compile>(reinterpret_cast<void*>(GetProcAddress(dll, "D3DCompile"))) : nullptr;
  }();
  if (!compile) {
    *error = "d3dcompiler_47.dll is missing";
    return false;
  }
  std::vector<D3D_SHADER_MACRO> macros;
  for (const auto& [name, value] : defines) macros.push_back({name.c_str(), value.c_str()});
  macros.push_back({nullptr, nullptr});
  ID3DBlob* code = nullptr;
  ID3DBlob* messages = nullptr;
  const HRESULT hr = compile(source.data(), source.size(), "vs4e", macros.data(), nullptr, "main", profile,
                             D3DCOMPILE_OPTIMIZATION_LEVEL1, 0, &code, &messages);
  if (FAILED(hr) || !code) {
    *error = messages ? std::string(static_cast<const char*>(messages->GetBufferPointer()), messages->GetBufferSize())
                      : "D3DCompile failed";
    if (messages) messages->Release();
    if (code) code->Release();
    return false;
  }
  if (messages) messages->Release();
  const auto* bytes = static_cast<const u8*>(code->GetBufferPointer());
  dxbc->assign(bytes, bytes + code->GetBufferSize());
  code->Release();
  if (!cache_dir.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(os::utf8_path(cache_dir), ec);
    os::write_file_atomically(os::utf8(cached), reinterpret_cast<const char*>(dxbc->data()), dxbc->size());
  }
  return true;
#else
  (void)source, (void)profile, (void)defines, (void)cache_dir, (void)dxbc;
  *error = "Direct3D is Windows only";
  return false;
#endif
}

}  // namespace video
