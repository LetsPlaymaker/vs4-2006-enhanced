// SPDX-License-Identifier: GPL-3.0-or-later

#include "os/display.h"

#include <algorithm>
#include <filesystem>

#include "os/utf8.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi1_4.h>
#include <setupapi.h>
#endif

namespace os {

bool multiple_of_60(std::uint32_t hz) { return hz >= 59 && (hz % 60 == 0 || hz % 60 == 59); }

std::uint32_t matching_refresh_rate(std::uint32_t hz, const std::vector<std::uint32_t>& rates) {
  if (multiple_of_60(hz)) return hz;
  for (std::uint32_t wanted : {120u, 119u, 60u, 59u})
    if (std::find(rates.begin(), rates.end(), wanted) != rates.end()) return wanted;
  return hz;
}

#ifdef _WIN32

namespace {

std::wstring widen(const std::string& s) { return utf8_path(s).wstring(); }

// GUID_DEVINTERFACE_MONITOR (ntddvdeo.h), which MinGW's headers lack.
constexpr GUID kMonitorInterface = {0xe6f07b5f, 0xee97, 0x4a90, {0xb0, 0x76, 0x33, 0xf5, 0x7b, 0xf4, 0xea, 0xa7}};

// The GDI device name of the display `window` is on ("\\.\DISPLAY1").
std::wstring monitor_device(void* window, HMONITOR* monitor_out = nullptr) {
  HMONITOR monitor = MonitorFromWindow(static_cast<HWND>(window), MONITOR_DEFAULTTONEAREST);
  if (monitor_out) *monitor_out = monitor;
  MONITORINFOEXW info{};
  info.cbSize = sizeof(info);
  if (!monitor || !GetMonitorInfoW(monitor, &info)) return {};
  return info.szDevice;
}

// The display's EDID (base block and extensions), from the monitor's device
// key: its device path from the display configuration, matched by the
// GDI device name.
std::vector<unsigned char> edid_of(const std::wstring& device) {
  UINT32 path_count = 0, mode_count = 0;
  if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) != ERROR_SUCCESS) return {};
  std::vector<DISPLAYCONFIG_PATH_INFO> paths(path_count);
  std::vector<DISPLAYCONFIG_MODE_INFO> modes(mode_count);
  if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr) != ERROR_SUCCESS)
    return {};
  std::wstring monitor_path;
  for (UINT32 k = 0; k < path_count && monitor_path.empty(); ++k) {
    DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
    source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
    source.header.size = sizeof(source);
    source.header.adapterId = paths[k].sourceInfo.adapterId;
    source.header.id = paths[k].sourceInfo.id;
    if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS || device != source.viewGdiDeviceName) continue;
    DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
    target.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
    target.header.size = sizeof(target);
    target.header.adapterId = paths[k].targetInfo.adapterId;
    target.header.id = paths[k].targetInfo.id;
    if (DisplayConfigGetDeviceInfo(&target.header) == ERROR_SUCCESS) monitor_path = target.monitorDevicePath;
  }
  if (monitor_path.empty()) return {};
  std::vector<unsigned char> edid;
  HDEVINFO set = SetupDiGetClassDevsW(&kMonitorInterface, nullptr, nullptr, DIGCF_DEVICEINTERFACE);
  if (set == INVALID_HANDLE_VALUE) return {};
  SP_DEVICE_INTERFACE_DATA iface{};
  iface.cbSize = sizeof(iface);
  if (SetupDiOpenDeviceInterfaceW(set, monitor_path.c_str(), 0, &iface)) {
    SP_DEVINFO_DATA info{};
    info.cbSize = sizeof(info);
    if (SetupDiGetDeviceInterfaceDetailW(set, &iface, nullptr, 0, nullptr, &info) || GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
      HKEY key = SetupDiOpenDevRegKey(set, &info, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
      if (key != INVALID_HANDLE_VALUE) {
        DWORD size = 0;
        if (RegQueryValueExW(key, L"EDID", nullptr, nullptr, nullptr, &size) == ERROR_SUCCESS && size >= 128) {
          edid.resize(size);
          if (RegQueryValueExW(key, L"EDID", nullptr, nullptr, edid.data(), &size) != ERROR_SUCCESS) edid.clear();
        }
        RegCloseKey(key);
      }
    }
  }
  SetupDiDestroyDeviceInfoList(set);
  return edid;
}

}  // namespace

std::uint64_t free_graphics_memory() {
  IDXGIFactory1* factory = nullptr;
  if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return 0;
  // The card with the most dedicated memory: the one Vulkan picks on a
  // machine with a discrete and an integrated one.
  IDXGIAdapter1* best = nullptr;
  SIZE_T best_memory = 0;
  IDXGIAdapter1* adapter = nullptr;
  for (UINT k = 0; factory->EnumAdapters1(k, &adapter) != DXGI_ERROR_NOT_FOUND; ++k) {
    DXGI_ADAPTER_DESC1 desc{};
    adapter->GetDesc1(&desc);
    if (!(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && desc.DedicatedVideoMemory > best_memory) {
      if (best) best->Release();
      best = adapter;
      best_memory = desc.DedicatedVideoMemory;
    } else {
      adapter->Release();
    }
  }
  factory->Release();
  if (!best) return 0;
  std::uint64_t free = 0;
  IDXGIAdapter3* adapter3 = nullptr;
  if (SUCCEEDED(best->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&adapter3)))) {
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)) && info.Budget > info.CurrentUsage)
      free = info.Budget - info.CurrentUsage;
    adapter3->Release();
  }
  best->Release();
  return free;
}

std::string graphics_card_name() {
  IDXGIFactory1* factory = nullptr;
  if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return {};
  std::wstring name;
  SIZE_T best_memory = 0;
  IDXGIAdapter1* adapter = nullptr;
  for (UINT k = 0; factory->EnumAdapters1(k, &adapter) != DXGI_ERROR_NOT_FOUND; ++k) {
    DXGI_ADAPTER_DESC1 desc{};
    adapter->GetDesc1(&desc);
    if (!(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && (name.empty() || desc.DedicatedVideoMemory > best_memory)) {
      name = desc.Description;
      best_memory = desc.DedicatedVideoMemory;
    }
    adapter->Release();
  }
  factory->Release();
  return utf8(std::filesystem::path(name));
}

GraphicsCard graphics_card() {
  GraphicsCard card;
  IDXGIFactory1* factory = nullptr;
  if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return card;
  bool found = false;
  IDXGIAdapter1* adapter = nullptr;
  for (UINT k = 0; factory->EnumAdapters1(k, &adapter) != DXGI_ERROR_NOT_FOUND; ++k) {
    DXGI_ADAPTER_DESC1 desc{};
    adapter->GetDesc1(&desc);
    if (!(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && (!found || desc.DedicatedVideoMemory > card.dedicated_memory)) {
      found = true;
      card.name = utf8(std::filesystem::path(std::wstring(desc.Description)));
      card.vendor = desc.VendorId;
      card.dedicated_memory = desc.DedicatedVideoMemory;
      // Built into the processor: little or no memory of its own (it shares
      // the system's), Intel's other than Arc.
      card.integrated = desc.DedicatedVideoMemory < (std::uint64_t{512} << 20) ||
                        (desc.VendorId == 0x8086 && card.name.find("Arc") == std::string::npos);
    }
    adapter->Release();
  }
  factory->Release();
  return card;
}

bool under_wine() {
  static const bool wine = [] {
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    return ntdll && GetProcAddress(ntdll, "wine_get_version") != nullptr;
  }();
  return wine;
}

bool steam_deck() {
  static const bool deck = [] {
    wchar_t value[64] = {};
    if (GetEnvironmentVariableW(L"SteamDeck", value, 64) && value[0] == L'1') return true;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\BIOS", L"SystemProductName",
                     RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS) {
      const std::wstring product = value;
      if (product == L"Jupiter" || product == L"Galileo") return true;
    }
    return false;
  }();
  return deck;
}

bool window_display_mode(void* window, DisplayMode* mode) {
  const std::wstring device = monitor_device(window);
  DEVMODEW dm{};
  dm.dmSize = sizeof(dm);
  if (device.empty() || !EnumDisplaySettingsW(device.c_str(), ENUM_CURRENT_SETTINGS, &dm)) return false;
  mode->device = utf8(std::filesystem::path(device));
  mode->width = dm.dmPelsWidth;
  mode->height = dm.dmPelsHeight;
  mode->hz = dm.dmDisplayFrequency;
  return true;
}

std::vector<std::uint32_t> refresh_rates(const DisplayMode& mode) {
  std::vector<std::uint32_t> rates;
  const std::wstring device = widen(mode.device);
  DEVMODEW dm{};
  dm.dmSize = sizeof(dm);
  for (DWORD k = 0; EnumDisplaySettingsW(device.c_str(), k, &dm); ++k) {
    if (dm.dmPelsWidth == mode.width && dm.dmPelsHeight == mode.height && dm.dmDisplayFrequency > 1 &&
        std::find(rates.begin(), rates.end(), dm.dmDisplayFrequency) == rates.end())
      rates.push_back(dm.dmDisplayFrequency);
  }
  std::sort(rates.begin(), rates.end());
  return rates;
}

bool set_display_mode(const DisplayMode& mode, std::string* error) {
  const std::wstring device = widen(mode.device);
  DEVMODEW dm{};
  dm.dmSize = sizeof(dm);
  dm.dmPelsWidth = mode.width;
  dm.dmPelsHeight = mode.height;
  dm.dmDisplayFrequency = mode.hz;
  dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
  const LONG result = ChangeDisplaySettingsExW(device.c_str(), &dm, nullptr, 0, nullptr);
  if (result == DISP_CHANGE_SUCCESSFUL) return true;
  if (error) *error = "the display did not take the mode (" + std::to_string(result) + ")";
  return false;
}

double measure_refresh_interval(void* window, int count) {
  HMONITOR monitor = nullptr;
  monitor_device(window, &monitor);
  IDXGIFactory1* factory = nullptr;
  if (!monitor || FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return 0;
  IDXGIOutput* output = nullptr;
  IDXGIAdapter1* adapter = nullptr;
  for (UINT a = 0; !output && factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a) {
    IDXGIOutput* o = nullptr;
    for (UINT k = 0; !output && adapter->EnumOutputs(k, &o) != DXGI_ERROR_NOT_FOUND; ++k) {
      DXGI_OUTPUT_DESC desc{};
      if (SUCCEEDED(o->GetDesc(&desc)) && desc.Monitor == monitor) output = o;
      else o->Release();
    }
    adapter->Release();
  }
  factory->Release();
  if (!output) return 0;
  std::vector<double> intervals;
  LARGE_INTEGER frequency, last, now;
  QueryPerformanceFrequency(&frequency);
  if (SUCCEEDED(output->WaitForVBlank())) {
    QueryPerformanceCounter(&last);
    for (int k = 0; k < count && SUCCEEDED(output->WaitForVBlank()); ++k) {
      QueryPerformanceCounter(&now);
      intervals.push_back(static_cast<double>(now.QuadPart - last.QuadPart) * 1000.0 / static_cast<double>(frequency.QuadPart));
      last = now;
    }
  }
  output->Release();
  if (intervals.empty()) return 0;
  std::nth_element(intervals.begin(), intervals.begin() + intervals.size() / 2, intervals.end());
  return intervals[intervals.size() / 2];
}

bool display_supports_vrr(void* window) {
  const std::vector<unsigned char> edid = edid_of(monitor_device(window));
  if (edid.size() < 128) return false;
  // The base block's range limits (descriptor 0xFD): its vertical rates.
  for (int d = 54; d <= 108; d += 18) {
    const unsigned char* p = &edid[d];
    if (p[0] == 0 && p[1] == 0 && p[3] == 0xFD) {
      const unsigned min_hz = p[5] + ((p[4] & 1) ? 255 : 0), max_hz = p[6] + ((p[4] & 2) ? 255 : 0);
      if (max_hz >= 100 && min_hz > 0 && max_hz >= 2 * min_hz) return true;
    }
  }
  for (std::size_t e = 128; e + 128 <= edid.size(); e += 128) {
    const unsigned char* x = &edid[e];
    if (x[0] == 0x02) {  // CTA-861: vendor-specific data blocks
      const std::size_t end = std::min<std::size_t>(x[2], 127);
      for (std::size_t b = 4; b < end;) {
        const unsigned tag = x[b] >> 5, len = x[b] & 31u;
        if (tag == 3 && len >= 3 && b + len < 128) {
          const unsigned oui = x[b + 1] | (x[b + 2] << 8) | (x[b + 3] << 16);
          if (oui == 0x00001A) return true;                                          // AMD FreeSync
          if (oui == 0xC45DD8 && len >= 10 && (x[b + 10] & 0x3F) != 0) return true;  // HDMI Forum: VRRmin
        }
        b += 1 + len;
      }
    } else if (x[0] == 0x70) {  // DisplayID: the Adaptive-Sync block (0x2B)
      const std::size_t end = std::min<std::size_t>(5 + x[2], 127);
      for (std::size_t b = 5; b + 3 <= end;) {
        if (x[b] == 0x2B) return true;
        if (x[b] == 0) break;
        b += 3 + x[b + 2];
      }
    }
  }
  return false;
}

#else

std::uint64_t free_graphics_memory() { return 0; }
std::string graphics_card_name() { return {}; }
GraphicsCard graphics_card() { return {}; }
bool under_wine() { return false; }
bool steam_deck() { return false; }
bool window_display_mode(void*, DisplayMode*) { return false; }
std::vector<std::uint32_t> refresh_rates(const DisplayMode&) { return {}; }
bool set_display_mode(const DisplayMode&, std::string* error) {
  if (error) *error = "not supported here";
  return false;
}
double measure_refresh_interval(void*, int) { return 0; }
bool display_supports_vrr(void*) { return false; }

#endif

}  // namespace os
