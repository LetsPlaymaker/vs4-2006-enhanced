// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the OS can tell about the graphics card and the display beyond what
// SDL does: free graphics memory, the display's actual refresh, whether it
// can refresh at a variable rate, and changing its refresh rate. Only Windows
// answers; elsewhere these say "unknown" and change nothing.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace os {

// The graphics memory the game may still use, in bytes: the OS's budget for
// the process on the card with the most dedicated memory, less what it uses
// already. 0 if unknown.
std::uint64_t free_graphics_memory();

// A display's mode: its device name (Windows: "\\.\DISPLAY1"), resolution
// and refresh rate in whole Hz.
struct DisplayMode {
  std::string device;
  std::uint32_t width = 0, height = 0, hz = 0;
  bool operator==(const DisplayMode&) const = default;
};

// The current mode of the display that `window` (a native handle: HWND) is
// on, or false.
bool window_display_mode(void* window, DisplayMode* mode);

// The refresh rates the display offers at `mode`'s resolution.
std::vector<std::uint32_t> refresh_rates(const DisplayMode& mode);

// Whether a whole-Hz rate is a multiple of the game's 59.94 or 60 Hz (60,
// 120; 59, 119 as Windows names 59.94 Hz).
bool multiple_of_60(std::uint32_t hz);

// The rate a display at `hz` should run at while the game does (its 59.94 or
// 60 Hz), from the `rates` it offers at that resolution: `hz` itself when that
// is a multiple of 60 already (60, 120; 59, 119 as Windows names 59.94 Hz),
// else 120 Hz, else 60 Hz; `hz` when it offers neither.
std::uint32_t matching_refresh_rate(std::uint32_t hz, const std::vector<std::uint32_t>& rates);

// Switches the display to `mode` until it is switched back (or Windows
// restarts): not saved as the desktop's setting.
bool set_display_mode(const DisplayMode& mode, std::string* error);

// The median time between the display's refreshes over `count` of them, in
// milliseconds, waiting for each (so this takes count refreshes); 0 if
// unknown. With a variable refresh rate it follows the frames presented.
double measure_refresh_interval(void* window, int count);

// Whether the display that `window` is on says (in its EDID) it can refresh
// at a variable rate: FreeSync, HDMI VRR, DisplayID Adaptive-Sync, or a
// refresh range of at least 2:1 up to 100 Hz or more.
bool display_supports_vrr(void* window);

}  // namespace os
