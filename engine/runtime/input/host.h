// SPDX-License-Identifier: GPL-3.0-or-later
//
// The player's input devices: the keyboard, game controllers and wheels
// (through SDL3), mapped onto the cabinet's controls, with the cabinet's
// force feedback played back on them.
//
// Bindings come from a TOML file (user/controls.toml), which is written with
// the defaults (see kDefaultConfig in host.cpp) the first time. Every
// connected device works at once.
//
// Which controls there are depends on the cabinet (ControlSet): a driving
// cabinet's wheel and pedals, or a lever and buttons for each player (Virtua Striker 4,
// see kPlayersConfig in host.cpp).
//
// Force feedback: wheels with haptics get the game's centering spring,
// friction and roll (a push to one side); gamepads rumble when it is strong.
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "triforce/io_ports.h"

union SDL_Event;

namespace input {

using namespace gekko;

class HostInput {
 public:
  HostInput();
  ~HostInput();
  HostInput(const HostInput&) = delete;
  HostInput& operator=(const HostInput&) = delete;

  // The cabinet's controls: a wheel and pedals (the default), or a lever and
  // buttons for each player, which fill triforce::Controls::players. Set
  // before load().
  enum class ControlSet { Wheel, Players };
  void set_control_set(ControlSet set);

  // Reads the bindings from `path`, writing the defaults there first if the
  // file does not exist. On error the defaults are used.
  bool load(const std::string& path, std::string* error);

  // Starts SDL's gamepad, joystick and haptic support.
  bool init(std::string* error);

  // Connects and disconnects controllers, and sees the pause keys pressed.
  void handle_event(const SDL_Event& event);

  // Reads the devices. Call about once a frame, on the thread that owns the
  // window.
  triforce::Controls poll();

  // Whether the pause control (VS4 v.2006 Enhanced's own) was pressed since the last call:
  // its keys as handle_event() sees them, its buttons and axes as poll()
  // reads them.
  bool take_pause_press();

  // Live performance overlay, bound like the cabinet's controls.
  enum ProfilerAction : u32 { kProfilerOverlay = 1u << 0 };
  u32 take_profiler_actions();

  // Plays the cabinet's outputs (wheel forces) on the devices.
  void set_outputs(const triforce::Outputs& outputs);

  // ---- Seeing and changing the bindings (the menu) ----

  enum class DeviceKind { Keyboard, Gamepad, Joystick };
  // The cabinet's controls come first (VS4 v.2006 Enhanced's pause last among them), then
  // the profiler's.
  std::size_t control_count() const;
  std::size_t cabinet_control_count() const;
  std::size_t profiler_first() const { return cabinet_control_count(); }
  // A control's name in the file ("gas") and in the menu ("Gas"), or "".
  const char* control_name(std::size_t control) const;
  const char* control_label(std::size_t control) const;
  // Steering and levers take whole axes; the other controls take keys,
  // buttons and half axes (and whole axes as pedals).
  bool control_is_axis(std::size_t control) const;
  // Whether keys turn the wheel gradually (the steering speed applies).
  bool steers() const;

  // A control's inputs on one kind of device, named as in the file.
  std::vector<std::string> bindings(DeviceKind kind, std::size_t control) const;
  // ... and its default inputs (those of the file written the first time).
  std::vector<std::string> default_bindings(DeviceKind kind, std::size_t control) const;
  // Each player's pad as two football games lay it out: FIFA style (the
  // defaults: RT dash) and PES style (B long pass, X shoot, RB dash), for a
  // control (the other devices: the defaults).
  enum class Layout { Fifa, Pes };
  std::vector<std::string> layout_bindings(Layout layout, DeviceKind kind, std::size_t control) const;
  // The same, named for the player: keys as the keyboard's layout prints them
  // (the file keeps the key's place, so "Q" on a QWERTY keyboard shows as "A"
  // on an AZERTY one).
  std::vector<std::string> binding_labels(DeviceKind kind, std::size_t control) const;
  void remove_binding(DeviceKind kind, std::size_t control, std::size_t index);
  // Replaces a control's inputs with these, named as in the file (inputs it
  // does not know are left out).
  void set_bindings(DeviceKind kind, std::size_t control, const std::vector<std::string>& names);
  // The index of the control named `name` ("p1_shoot"), or control_count().
  std::size_t find_control(std::string_view name) const;
  // The first connected gamepad's kind of face buttons, for naming them:
  // PlayStation (Cross, Circle, Square, Triangle), or else Xbox's (A, B, X,
  // Y), positions as SDL names them (a bottom, b right, x left, y top).
  bool playstation_pad() const;
  // Waits for the next input of that kind (a key, a button, a hat, or an
  // axis moved well away from where it was) and adds it to the control.
  // Esc cancels.
  void start_capture(DeviceKind kind, std::size_t control);
  void cancel_capture();
  bool capturing() const;
  // Gives an event to an ongoing capture. Returns true if it used the event
  // (the menu and the game should not see it).
  bool capture_event(const SDL_Event& event);
  // A player's input is on one of his game controls only: one chosen for
  // another is taken from the one it was on. Says which (once), or "".
  std::string take_capture_note();

  float force_feedback() const;  // 0 (off) to 2
  void set_force_feedback(float strength);
  float steer_speed() const;     // full turns per second for keys and buttons
  void set_steer_speed(float speed);
  float deadzone(DeviceKind kind) const;
  void set_deadzone(DeviceKind kind, float deadzone);
  // Reads the controls while the window is in the background too, so that
  // several copies of VS4 v.2006 Enhanced on one computer can be driven at once: gamepads
  // everywhere, the keyboard on Windows.
  bool background_input() const;
  void set_background_input(bool on);
  static bool background_keyboard();  // whether this system reads the keyboard in the background
  void restore_defaults();

  // Writes the bindings back to the file load() read, if they changed.
  bool save(std::string* error);

  // Stops every force and rumble at once: for a process about to end without
  // destructors (a wheel would otherwise keep its last force).
  void stop_outputs();
  const std::string& path() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace input
