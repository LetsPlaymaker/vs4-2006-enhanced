// SPDX-License-Identifier: GPL-3.0-or-later
//
// The player's controls (runtime/input/host.h): reading user/controls.toml,
// changing bindings as the menu does, and writing the file back.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <SDL3/SDL.h>

#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <thread>
#include <chrono>
#include <vector>

#include "input/host.h"
#include "test_temp.h"

namespace fs = std::filesystem;
using input::HostInput;
using Kind = HostInput::DeviceKind;

namespace {

fs::path temp_file(const char* name) {
  static const fs::path dir = vs4e_test::temp_dir("controls");
  fs::remove(dir / name);
  return dir / name;
}

std::size_t control(const char* name, HostInput::ControlSet set = HostInput::ControlSet::Wheel) {
  HostInput list;
  list.set_control_set(set);
  for (std::size_t c = 0; c < list.control_count(); ++c)
    if (std::string(list.control_name(c)) == name) return c;
  FAIL("no control " << name);
  return 0;
}

using Names = std::vector<std::string>;

}  // namespace

TEST_CASE("the defaults are written the first time and read back") {
  const fs::path path = temp_file("defaults.toml");
  HostInput in;
  std::string error;
  REQUIRE_MESSAGE(in.load(path.string(), &error), error);
  CHECK(fs::exists(path));
  CHECK(in.bindings(Kind::Keyboard, control("gas")) == Names{"Up", "W"});
  CHECK(in.bindings(Kind::Gamepad, control("steer")) == Names{"leftx"});
  CHECK(in.bindings(Kind::Joystick, control("steer")) == Names{"axis0"});
}

TEST_CASE("performance overlay defaults survive an older controls file without recording actions") {
  const fs::path path = temp_file("old-performance.toml");
  std::ofstream(path) << "[keyboard]\ngas = [\"W\"]\n";
  HostInput in;
  std::string error;
  REQUIRE(in.load(path.string(), &error));
  CHECK(in.bindings(Kind::Keyboard, control("profile_overlay")) == Names{"F7"});
  for (std::size_t c = 0; c < in.control_count(); ++c) {
    CHECK(std::string(in.control_name(c)) != "profile_toggle");
    CHECK(std::string(in.control_name(c)) != "profile_mark");
    CHECK(std::string(in.control_name(c)) != "profile_capture");
  }
  SDL_Event e{};
  e.type = SDL_EVENT_KEY_DOWN;
  e.key.scancode = SDL_SCANCODE_F7;
  in.handle_event(e);
  CHECK(in.take_profiler_actions() == HostInput::kProfilerOverlay);
  CHECK(in.take_profiler_actions() == 0);
  e.key.repeat = true;
  in.handle_event(e);
  CHECK(in.take_profiler_actions() == 0);
  e.key.repeat = false;
  for (const auto key : {SDL_SCANCODE_F8, SDL_SCANCODE_F9, SDL_SCANCODE_F10}) {
    e.key.scancode = key;
    in.handle_event(e);
    CHECK(in.take_profiler_actions() == 0);
  }
}

TEST_CASE("changed bindings survive saving") {
  const fs::path path = temp_file("changed.toml");
  std::ofstream(path) << "[keyboard]\ngas = [\"Left Shift\"]\n[joystick]\ngas = [\"-axis2\"]\nbrake = [\"axis1+\", \"hat0up\"]\n";
  HostInput in;
  std::string error;
  REQUIRE_MESSAGE(in.load(path.string(), &error), error);
  CHECK(in.bindings(Kind::Keyboard, control("gas")) == Names{"Left Shift"});
  CHECK(in.bindings(Kind::Keyboard, control("brake")) == Names{"Down", "S"});  // not in the file: the default
  CHECK(in.bindings(Kind::Joystick, control("brake")) == Names{"axis1+", "hat0up"});

  // Remove one, add a key and a joystick axis the way the menu does.
  in.remove_binding(Kind::Joystick, control("brake"), 0);
  in.start_capture(Kind::Keyboard, control("item"));
  CHECK(in.capturing());
  SDL_Event e{};
  e.type = SDL_EVENT_KEY_DOWN;
  e.key.scancode = SDL_SCANCODE_Q;
  CHECK(in.capture_event(e));
  CHECK_FALSE(in.capturing());
  in.start_capture(Kind::Joystick, control("gas"));
  e = {};
  e.type = SDL_EVENT_JOYSTICK_AXIS_MOTION;
  e.jaxis.axis = 3;
  e.jaxis.value = 5000;  // too small a move
  CHECK(in.capture_event(e));
  CHECK(in.capturing());
  e.jaxis.value = 30000;  // an axis resting in the middle, moved up: half of it
  CHECK(in.capture_event(e));
  CHECK_FALSE(in.capturing());
  // Esc cancels.
  in.start_capture(Kind::Keyboard, control("coin"));
  e = {};
  e.type = SDL_EVENT_KEY_DOWN;
  e.key.scancode = SDL_SCANCODE_ESCAPE;
  CHECK(in.capture_event(e));
  CHECK_FALSE(in.capturing());
  in.set_force_feedback(0.5f);
  CHECK_FALSE(in.background_input());
  in.set_background_input(true);

  REQUIRE_MESSAGE(in.save(&error), error);
  HostInput again;
  REQUIRE_MESSAGE(again.load(path.string(), &error), error);
  CHECK(again.bindings(Kind::Keyboard, control("gas")) == Names{"Left Shift"});
  CHECK(again.bindings(Kind::Keyboard, control("item")) == Names{"Space", "J", "Q"});
  CHECK(again.bindings(Kind::Keyboard, control("coin")) == Names{"5", "C"});
  CHECK(again.bindings(Kind::Joystick, control("gas")) == Names{"-axis2", "axis3+"});
  CHECK(again.bindings(Kind::Joystick, control("brake")) == Names{"hat0up"});
  CHECK(again.force_feedback() == doctest::Approx(0.5f));
  CHECK(again.background_input());

  // The comments at the top are kept.
  std::ifstream f(path);
  std::string first;
  std::getline(f, first);
  CHECK(first.rfind("# VS4 v.2006 Enhanced controls", 0) == 0);
}

TEST_CASE("a bad entry costs only itself, and a broken file is kept aside") {
  const fs::path path = temp_file("bad.toml");
  // An input name it does not know, and nan, which TOML allows.
  std::ofstream(path) << "[keyboard]\ngas = [\"Left Shift\", \"NoSuchKey\"]\n[gamepad]\ndeadzone = nan\n"
                         "[force_feedback]\nstrength = nan\n";
  HostInput in;
  std::string error;
  CHECK(in.load(path.string(), &error));
  CHECK(error.find("NoSuchKey") != std::string::npos);
  CHECK(in.bindings(Kind::Keyboard, control("gas")) == Names{"Left Shift"});
  CHECK(in.deadzone(Kind::Gamepad) == doctest::Approx(0.12f));  // the default's, not nan
  CHECK(in.force_feedback() == doctest::Approx(1.0f));
  in.set_deadzone(Kind::Gamepad, std::numeric_limits<float>::quiet_NaN());
  CHECK(in.deadzone(Kind::Gamepad) == in.deadzone(Kind::Gamepad));  // not NaN

  // A key SDL has no name for is not bound: capture keeps waiting.
  in.start_capture(Kind::Keyboard, control("item"));
  SDL_Event e{};
  e.type = SDL_EVENT_KEY_DOWN;
  e.key.scancode = SDL_SCANCODE_UNKNOWN;
  CHECK(in.capture_event(e));
  CHECK(in.capturing());

  // A file that cannot be parsed is kept as .bad, and the defaults are used.
  const fs::path broken = temp_file("broken.toml");
  fs::remove(fs::path(broken.string() + ".bad"));
  std::ofstream(broken) << "[keyboard\ngas = ";
  HostInput again;
  CHECK_FALSE(again.load(broken.string(), &error));
  CHECK(fs::exists(fs::path(broken.string() + ".bad")));
  CHECK(again.bindings(Kind::Keyboard, control("gas")) == Names{"Up", "W"});
}

// ---- Pedals (an SDL virtual joystick) ----

namespace {

// A virtual joystick with three axes and no buttons (a set of pedals).
struct VirtualPedals {
  SDL_JoystickID id = 0;
  SDL_Joystick* joystick = nullptr;
  VirtualPedals() {
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_UNKNOWN;
    desc.naxes = 3;
    desc.name = "VS4 v.2006 Enhanced test pedals";
    id = SDL_AttachVirtualJoystick(&desc);
    if (id) joystick = SDL_OpenJoystick(id);
  }
  ~VirtualPedals() {
    if (joystick) SDL_CloseJoystick(joystick);
    if (id) SDL_DetachVirtualJoystick(id);
  }
  void set(int axis, Sint16 value) { SDL_SetJoystickVirtualAxis(joystick, axis, value); }
};

void pump(HostInput& in) {
  SDL_UpdateJoysticks();
  SDL_Event e;
  while (SDL_PollEvent(&e)) {
    if (in.capturing() && in.capture_event(e)) continue;
    in.handle_event(e);
  }
}

}  // namespace

TEST_CASE("a pedal reads released until it reports, and binds the right way round") {
  const fs::path path = temp_file("pedals.toml");
  std::ofstream(path) << "[keyboard]\ngas = []\nbrake = []\n[joystick]\ngas = [\"-axis2\"]\n";
  HostInput in;
  std::string error;
  REQUIRE_MESSAGE(in.load(path.string(), &error), error);
  if (!in.init(&error)) {
    MESSAGE("no joystick support here: " << error);
    return;
  }
  VirtualPedals pedals;
  REQUIRE(pedals.joystick);
  pump(in);
  // No report yet: SDL reads 0, half way, but the pedal is released.
  CHECK(in.poll().gas == 0.0f);
  // Released, resting at the top ("-axis2"), then pressed all the way.
  pedals.set(2, 32767);
  pump(in);
  CHECK(in.poll().gas == doctest::Approx(0.0f));
  pedals.set(2, -32768);
  pump(in);
  CHECK(in.poll().gas == doctest::Approx(1.0f));

  // Binding the brake from the menu, on pedals that haven't reported yet:
  // axis 1 rests at the top. Its first report sets where it rests; pressing
  // it then binds the whole axis, turned around.
  VirtualPedals fresh;
  REQUIRE(fresh.joystick);
  pump(in);
  in.start_capture(Kind::Joystick, control("brake"));
  fresh.set(1, 32767);
  pump(in);
  CHECK(in.capturing());  // a first report is not a press
  fresh.set(1, -32768);
  pump(in);
  CHECK_FALSE(in.capturing());
  CHECK(in.bindings(Kind::Joystick, control("brake")) == Names{"-axis1"});
}

// ---- A lever and buttons for each player (Virtua Striker 4) ----

namespace {

using Set = HostInput::ControlSet;

std::size_t player_control(const char* name) { return control(name, Set::Players); }

// A virtual arcade stick: two axes and four buttons.
struct VirtualStick {
  SDL_JoystickID id = 0;
  SDL_Joystick* joystick = nullptr;
  VirtualStick() {
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_ARCADE_STICK;
    desc.naxes = 2;
    desc.nbuttons = 4;
    desc.name = "VS4 v.2006 Enhanced test stick";
    id = SDL_AttachVirtualJoystick(&desc);
    if (id) joystick = SDL_OpenJoystick(id);
  }
  ~VirtualStick() {
    if (joystick) SDL_CloseJoystick(joystick);
    if (id) SDL_DetachVirtualJoystick(id);
  }
  void axis(int axis, Sint16 value) { SDL_SetJoystickVirtualAxis(joystick, axis, value); }
  void button(int button, bool down) { SDL_SetJoystickVirtualButton(joystick, button, down); }
};

// A virtual gamepad as SDL knows one (an Xbox pad through XInput, say).
struct VirtualPad {
  SDL_JoystickID id = 0;
  SDL_Joystick* joystick = nullptr;
  VirtualPad() {
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "VS4 v.2006 Enhanced test pad";
    id = SDL_AttachVirtualJoystick(&desc);
    if (id) joystick = SDL_OpenJoystick(id);
  }
  ~VirtualPad() {
    if (joystick) SDL_CloseJoystick(joystick);
    if (id) SDL_DetachVirtualJoystick(id);
  }
  void button(SDL_GamepadButton b, bool down) { SDL_SetJoystickVirtualButton(joystick, b, down); }
  void axis(SDL_GamepadAxis a, Sint16 value) { SDL_SetJoystickVirtualAxis(joystick, a, value); }
};

// Uses a controller once (its last button, down and up), then waits longer
// than "the same moment".
template <class Device>
void touch(HostInput& in, Device& d) {
  const int last = SDL_GetNumJoystickButtons(d.joystick) - 1;
  SDL_SetJoystickVirtualButton(d.joystick, last, true);
  pump(in);
  in.poll();
  SDL_SetJoystickVirtualButton(d.joystick, last, false);
  pump(in);
  in.poll();
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
}

// Polls for a while (the controls as the last poll read them).
triforce::Controls poll_for(HostInput& in, int ms) {
  triforce::Controls c;
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  do {
    pump(in);
    c = in.poll();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  } while (std::chrono::steady_clock::now() < end);
  return c;
}

}  // namespace

TEST_CASE("a controller that never sends input takes no player's place") {
  const fs::path path = temp_file("players-idle.toml");
  HostInput in;
  in.set_control_set(Set::Players);
  std::string error;
  REQUIRE_MESSAGE(in.load(path.string(), &error), error);
  if (!in.init(&error)) {
    MESSAGE("no joystick support here: " << error);
    return;
  }
  // Connected first, never used (a mapping program's empty virtual pad).
  VirtualPad idle;
  VirtualStick used;
  REQUIRE(idle.joystick);
  REQUIRE(used.joystick);
  used.axis(0, 0);
  used.axis(1, 0);
  pump(in);
  in.poll();
  used.button(0, true);  // short pass
  pump(in);
  triforce::Controls c = in.poll();
  CHECK(c.players[0].short_pass);
  CHECK_FALSE(c.players[1].short_pass);
  used.button(0, false);
  pump(in);
  in.poll();

  // Once the first one is used it is player 1 again (the order they were
  // connected in), the other one player 2.
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  touch(in, idle);
  idle.button(SDL_GAMEPAD_BUTTON_SOUTH, true);  // "a": short pass
  pump(in);
  c = in.poll();
  CHECK(c.players[0].short_pass);
  CHECK_FALSE(c.players[1].short_pass);
  idle.button(SDL_GAMEPAD_BUTTON_SOUTH, false);
  used.button(0, true);
  pump(in);
  c = in.poll();
  CHECK_FALSE(c.players[0].short_pass);
  CHECK(c.players[1].short_pass);
}

TEST_CASE("a pad that Windows shows twice (XInput and DirectInput) is one player") {
  const fs::path path = temp_file("players-mirror.toml");
  HostInput in;
  in.set_control_set(Set::Players);
  std::string error;
  REQUIRE_MESSAGE(in.load(path.string(), &error), error);
  if (!in.init(&error)) {
    MESSAGE("no joystick support here: " << error);
    return;
  }
  // The pad, then the same pad as a plain joystick (connected in either order).
  VirtualStick shadow;
  VirtualPad pad;
  REQUIRE(pad.joystick);
  REQUIRE(shadow.joystick);
  shadow.axis(0, 0);
  shadow.axis(1, 0);
  pump(in);
  in.poll();
  // Every press comes through both, at the same time.
  auto both = [&](bool down) {
    pad.button(SDL_GAMEPAD_BUTTON_SOUTH, down);
    shadow.button(0, down);
  };
  both(true);
  triforce::Controls c = poll_for(in, 300);
  CHECK(c.players[0].short_pass);
  CHECK_FALSE(c.players[1].short_pass);  // not player 2 as well
  both(false);
  poll_for(in, 50);
  pad.axis(SDL_GAMEPAD_AXIS_LEFTX, 32767);
  shadow.axis(0, 32767);
  c = poll_for(in, 300);
  CHECK(c.players[0].lever_x == doctest::Approx(1.0f));
  CHECK(c.players[1].lever_x == 0.0f);
}

TEST_CASE("two players who press first at the same moment are told apart once their inputs differ") {
  const fs::path path = temp_file("players-together.toml");
  HostInput in;
  in.set_control_set(Set::Players);
  std::string error;
  REQUIRE_MESSAGE(in.load(path.string(), &error), error);
  if (!in.init(&error)) {
    MESSAGE("no joystick support here: " << error);
    return;
  }
  VirtualStick first, second;
  REQUIRE(first.joystick);
  REQUIRE(second.joystick);
  for (VirtualStick* s : {&first, &second}) {
    s->axis(0, 0);
    s->axis(1, 0);
  }
  pump(in);
  in.poll();
  first.button(0, true);
  second.button(0, true);
  poll_for(in, 50);
  // Player 2 lets go, player 1 holds on: different.
  second.button(0, false);
  poll_for(in, 200);
  second.button(1, true);  // long pass
  const triforce::Controls c = poll_for(in, 50);
  CHECK(c.players[0].short_pass);
  CHECK(c.players[1].long_pass);
  CHECK_FALSE(c.players[0].long_pass);
}

TEST_CASE("the players' controls have their own defaults, and keep them in their own file") {
  const fs::path path = temp_file("players.toml");
  HostInput in;
  in.set_control_set(Set::Players);
  std::string error;
  REQUIRE_MESSAGE(in.load(path.string(), &error), error);
  CHECK(error.empty());
  CHECK_FALSE(in.steers());
  CHECK(in.bindings(Kind::Keyboard, player_control("p1_short_pass")) == Names{"Z"});
  CHECK(in.bindings(Kind::Keyboard, player_control("p1_start")) == Names{"Return", "1"});
  CHECK(in.bindings(Kind::Keyboard, player_control("p2_up")) == Names{"I"});
  CHECK(in.bindings(Kind::Gamepad, player_control("p2_lever_y")) == Names{"-lefty"});
  // Not the lever stick's click: it gave coins (and their click) by accident.
  CHECK(in.bindings(Kind::Gamepad, player_control("coin")) == Names{"touchpad", "misc1"});
  CHECK(in.bindings(Kind::Joystick, player_control("p1_lever_x")) == Names{"axis0"});
  CHECK(in.control_is_axis(player_control("p1_lever_x")));
  CHECK_FALSE(in.control_is_axis(player_control("p1_left")));
  for (std::size_t c = 0; c < in.control_count(); ++c) CHECK(std::string(in.control_name(c)) != "gas");
  // VS4 v.2006 Enhanced's own controls come last, as for the wheel.
  CHECK(std::string(in.control_name(in.cabinet_control_count() - 1)) == "pause");
  CHECK(std::string(in.control_name(in.profiler_first())) == "profile_overlay");
  SDL_Event e{};
  e.type = SDL_EVENT_KEY_DOWN;
  e.key.scancode = SDL_SCANCODE_F7;
  in.handle_event(e);
  CHECK(in.take_profiler_actions() == HostInput::kProfilerOverlay);

  // A change is saved, and the file has the players' comments, no wheel.
  in.remove_binding(Kind::Keyboard, player_control("p1_shoot"), 0);
  in.start_capture(Kind::Keyboard, player_control("p1_shoot"));
  e.key.scancode = SDL_SCANCODE_V;
  CHECK(in.capture_event(e));
  REQUIRE_MESSAGE(in.save(&error), error);
  HostInput again;
  again.set_control_set(Set::Players);
  REQUIRE_MESSAGE(again.load(path.string(), &error), error);
  CHECK(again.bindings(Kind::Keyboard, player_control("p1_shoot")) == Names{"V"});
  CHECK(again.bindings(Kind::Gamepad, player_control("p1_lever_y")) == Names{"-lefty"});
  std::ifstream f(path);
  const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  CHECK(text.rfind("# VS4 v.2006 Enhanced controls for Virtua Striker 4", 0) == 0);
  CHECK(text.find("[steering]") == std::string::npos);
  CHECK(text.find("[force_feedback]") == std::string::npos);
  CHECK(text.find("p1_lever_x") != std::string::npos);

  // The wheel's controls do not read the players' names: its defaults apply.
  HostInput wheel;
  CHECK(wheel.load(path.string(), &error));
  CHECK(wheel.bindings(Kind::Keyboard, control("gas")) == Names{"Up", "W"});
}

TEST_CASE("a players' file from before Switch player and Keeper out gives Y to the keeper, not Dash") {
  const fs::path path = temp_file("old-players.toml");
  std::ofstream(path) << "[gamepad]\np1_dash = [\"y\", \"rightshoulder\"]\np2_dash = [\"y\"]\np1_shoot = [\"b\"]\n";
  HostInput in;
  in.set_control_set(Set::Players);
  std::string error;
  REQUIRE_MESSAGE(in.load(path.string(), &error), error);
  CHECK(in.bindings(Kind::Gamepad, player_control("p1_dash")) == Names{"rightshoulder"});
  CHECK(in.bindings(Kind::Gamepad, player_control("p2_dash")).empty());
  CHECK(in.bindings(Kind::Gamepad, player_control("p1_keeper_out")) == Names{"y"});
  CHECK(in.bindings(Kind::Gamepad, player_control("p1_switch_player")) == Names{"leftshoulder"});
  CHECK(in.bindings(Kind::Keyboard, player_control("p1_switch_player")) == Names{"A"});
  // Once the file has them, Y stays where the player put it.
  std::ofstream(path) << "[gamepad]\np1_dash = [\"y\"]\np1_keeper_out = []\n";
  HostInput again;
  again.set_control_set(Set::Players);
  REQUIRE(again.load(path.string(), &error));
  CHECK(again.bindings(Kind::Gamepad, player_control("p1_dash")) == Names{"y"});
}

TEST_CASE("the first controller is player 1, the second player 2") {
  const fs::path path = temp_file("players-sticks.toml");
  // The keyboard's defaults (no keys are down here); start on the sticks'
  // fourth button.
  // (Dash off it: one button, one control.)
  std::ofstream(path) << "[joystick]\np1_start = [\"button3\"]\np2_start = [\"button3\"]\np1_dash = [\"button4\"]\n"
                         "p2_dash = [\"button4\"]\n";
  HostInput in;
  in.set_control_set(Set::Players);
  std::string error;
  REQUIRE_MESSAGE(in.load(path.string(), &error), error);
  if (!in.init(&error)) {
    MESSAGE("no joystick support here: " << error);
    return;
  }
  VirtualStick first, second;
  REQUIRE(first.joystick);
  REQUIRE(second.joystick);
  first.axis(0, 0);
  first.axis(1, 0);
  second.axis(0, 0);
  second.axis(1, 0);
  pump(in);
  triforce::Controls c = in.poll();
  CHECK(c.players[0].lever_x == 0.0f);
  CHECK(c.players[1].lever_y == 0.0f);
  // Each is used once, a moment apart (pressed first at the same moment,
  // they would count as one controller until their inputs differ).
  touch(in, first);
  touch(in, second);

  // Player 2's stick: up (an axis that reads up as negative, "-axis1"), and
  // its short pass; player 1's lever to the right.
  second.axis(1, -32768);
  second.button(0, true);
  first.axis(0, 32767);
  pump(in);
  c = in.poll();
  CHECK(c.players[1].lever_y == doctest::Approx(1.0f));
  CHECK(c.players[1].short_pass);
  CHECK(c.players[1].lever_x == 0.0f);
  CHECK(c.players[0].lever_x == doctest::Approx(1.0f));
  CHECK(c.players[0].lever_y == 0.0f);
  CHECK_FALSE(c.players[0].short_pass);

  // Inside the dead zone the lever is centred.
  first.axis(0, 4000);
  pump(in);
  CHECK(in.poll().players[0].lever_x == 0.0f);

  // Player 1's start is the cabinet's start; player 2's is player 2's.
  second.button(0, false);
  second.button(3, true);
  pump(in);
  c = in.poll();
  CHECK_FALSE(c.start);
  CHECK(c.players[1].start);
  second.button(3, false);
  first.button(3, true);
  pump(in);
  c = in.poll();
  CHECK(c.start);
  CHECK_FALSE(c.players[0].start);
  CHECK_FALSE(c.players[1].start);
}

TEST_CASE("a control's inputs can be set at once (the button layouts)") {
  const fs::path path = temp_file("layout.toml");
  HostInput in;
  in.set_control_set(HostInput::ControlSet::Players);
  std::string error;
  REQUIRE_MESSAGE(in.load(path.string(), &error), error);
  const std::size_t shoot = in.find_control("p2_shoot");
  REQUIRE(shoot < in.control_count());
  CHECK(in.find_control("nothing") == in.control_count());
  CHECK(in.bindings(Kind::Gamepad, shoot) == Names{"b"});  // the default: FIFA style
  in.set_bindings(Kind::Gamepad, shoot, {"x", "not a button"});
  CHECK(in.bindings(Kind::Gamepad, shoot) == Names{"x"});
  REQUIRE_MESSAGE(in.save(&error), error);
  HostInput again;
  again.set_control_set(HostInput::ControlSet::Players);
  REQUIRE_MESSAGE(again.load(path.string(), &error), error);
  CHECK(again.bindings(Kind::Gamepad, again.find_control("p2_shoot")) == Names{"x"});
  CHECK(again.bindings(Kind::Gamepad, again.find_control("p1_shoot")) == Names{"b"});
}

TEST_CASE("each control's defaults are known whatever is bound (the button layouts' Custom)") {
  const fs::path path = temp_file("layout_defaults.toml");
  HostInput in;
  in.set_control_set(HostInput::ControlSet::Players);
  std::string error;
  REQUIRE_MESSAGE(in.load(path.string(), &error), error);
  // Player 2's whole pad bound anew: every control but the passes and the
  // shot differs from the defaults, which stay known.
  for (std::size_t c = 0; c < in.cabinet_control_count(); ++c) {
    const std::string name = in.control_name(c);
    if (name.rfind("p2_", 0) != 0) continue;
    CHECK(in.default_bindings(Kind::Gamepad, c) == in.bindings(Kind::Gamepad, c));
    if (name == "p2_short_pass" || name == "p2_long_pass" || name == "p2_shoot") continue;
    in.set_bindings(Kind::Gamepad, c, {"guide"});
  }
  const std::size_t through = in.find_control("p2_keeper_out"), dash = in.find_control("p2_dash");
  CHECK(in.bindings(Kind::Gamepad, through) == Names{"guide"});
  CHECK(in.default_bindings(Kind::Gamepad, through) == Names{"y"});
  CHECK(in.default_bindings(Kind::Gamepad, dash) == Names{"righttrigger"});  // FIFA style: RT sprint
  CHECK(in.default_bindings(Kind::Gamepad, in.find_control("p1_switch_player")) == Names{"leftshoulder"});
  CHECK(in.default_bindings(Kind::Keyboard, in.find_control("p2_short_pass")) == Names{"B"});
  CHECK(in.default_bindings(Kind::Gamepad, in.control_count()).empty());
  // A pad's inputs named as it prints them (no pad connected: Xbox's names).
  CHECK(in.binding_labels(Kind::Gamepad, in.find_control("p1_dash")) == Names{"RT"});
  CHECK(in.binding_labels(Kind::Gamepad, in.find_control("p1_switch_player")) == Names{"LB"});
  CHECK(in.binding_labels(Kind::Gamepad, in.find_control("p1_lever_x")) == Names{"Left stick L/R"});
  CHECK(in.binding_labels(Kind::Gamepad, in.find_control("p1_tactics_up")) == Names{"D-pad left"});
}

TEST_CASE("a button on two of a player's controls is set anew on loading: the pad's PES style") {
  const fs::path path = temp_file("twice.toml");
  std::ofstream(path) << "[gamepad]\np2_long_pass = [\"b\"]\np2_shoot = [\"b\"]\np2_keeper_out = [\"y\"]\n"
                         "p1_tactics_up = [\"dpleft\"]\np1_menu_left = [\"dpleft\"]\np1_keeper_out = [\"y\"]\n";
  HostInput in;
  in.set_control_set(HostInput::ControlSet::Players);
  std::string error;
  REQUIRE(in.load(path.string(), &error));
  CHECK(error.find("Player 2's gamepad buttons") != std::string::npos);
  CHECK(error.find("Player 1") == std::string::npos);  // the line-up's directions share the d-pad: no fault
  for (std::size_t c = 0; c < in.cabinet_control_count(); ++c)
    if (std::string(in.control_name(c)).rfind("p2_", 0) == 0)
      CHECK(in.bindings(Kind::Gamepad, c) == in.layout_bindings(HostInput::Layout::Pes, Kind::Gamepad, c));
  CHECK(in.bindings(Kind::Gamepad, in.find_control("p2_shoot")) == Names{"x"});
  CHECK(in.bindings(Kind::Gamepad, in.find_control("p2_dash")) == Names{"rightshoulder"});
  CHECK(in.bindings(Kind::Gamepad, in.find_control("p1_shoot")) == Names{"b"});
}

TEST_CASE("every player's control: changed on each device, saved, read back, set back to the defaults") {
  const fs::path path = temp_file("every_player_control.toml");
  HostInput in;
  in.set_control_set(Set::Players);
  std::string error;
  REQUIRE_MESSAGE(in.load(path.string(), &error), error);
  const Kind kinds[] = {Kind::Keyboard, Kind::Gamepad, Kind::Joystick};
  std::vector<std::vector<Names>> defaults;
  for (std::size_t c = 0; c < in.control_count(); ++c) {
    defaults.emplace_back();
    for (const Kind kind : kinds) defaults.back().push_back(in.bindings(kind, c));
  }
  // Each control of the cabinet: one key, one pad input and one stick input,
  // all its own (an axis for the levers, a button else).
  for (std::size_t c = 0; c < in.cabinet_control_count(); ++c) {
    const std::string n = std::to_string(c);
    const bool axis = in.control_is_axis(c);
    // (Keys move the lever by its four directions: the menu has no key for an axis.)
    if (!axis)
      in.set_bindings(Kind::Keyboard, c, {c < 26 ? std::string(1, static_cast<char>('A' + c)) : "F" + std::to_string(c - 25)});
    // (A pad button of its own within each player's block: one button, one control.)
    static const char* const kButtons[] = {"a", "b", "x", "y", "back", "guide", "start", "leftstick", "rightstick", "leftshoulder",
                                           "rightshoulder", "dpup", "dpdown", "dpleft", "dpright", "misc1", "touchpad",
                                           "paddle1", "paddle2", "paddle3"};
    in.set_bindings(Kind::Gamepad, c, {axis ? (c % 2 ? "-righty" : "rightx") : kButtons[c % std::size(kButtons)]});
    in.set_bindings(Kind::Joystick, c, {axis ? "axis" + std::to_string(c % 6) : "button" + n});
    for (const Kind kind : kinds)
      if (kind != Kind::Keyboard || !axis) CHECK_MESSAGE(in.bindings(kind, c).size() == 1, std::string(in.control_name(c)));
  }
  REQUIRE_MESSAGE(in.save(&error), error);
  HostInput again;
  again.set_control_set(Set::Players);
  REQUIRE_MESSAGE(again.load(path.string(), &error), error);
  CHECK_MESSAGE(error.empty(), error);
  for (std::size_t c = 0; c < in.control_count(); ++c)
    for (const Kind kind : kinds) {
      std::string seen;
      for (const std::string& b : again.bindings(kind, c)) seen += b + " ";
      seen += "| set ";
      for (const std::string& b : in.bindings(kind, c)) seen += b + " ";
      CHECK_MESSAGE(again.bindings(kind, c) == in.bindings(kind, c),
                    (std::string(in.control_name(c)) + " kind " + std::to_string(static_cast<int>(kind)) + ": " + seen));
    }

  again.restore_defaults();
  for (std::size_t c = 0; c < again.control_count(); ++c)
    for (std::size_t k = 0; k < std::size(kinds); ++k)
      CHECK_MESSAGE(again.bindings(kinds[k], c) == defaults[c][k], std::string(again.control_name(c)));
  // Every player's control has defaults: the lever on the pad's stick (an
  // axis) and on keys (its four directions), each button on a key and on
  // the pad.
  for (std::size_t c = 0; c < again.cabinet_control_count(); ++c) {
    const std::string name = again.control_name(c);
    if (name.rfind("p1_", 0) != 0 && name.rfind("p2_", 0) != 0) continue;
    const bool direction = name.ends_with("_up") || name.ends_with("_down") || name.ends_with("_left") ||
                           name.ends_with("_right");
    if (!again.control_is_axis(c)) CHECK_MESSAGE(!defaults[c][0].empty(), name);
    if (!direction) CHECK_MESSAGE(!defaults[c][1].empty(), name);
  }
}
