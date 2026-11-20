// SPDX-License-Identifier: GPL-3.0-or-later
//
// The update check: when the launcher's window opens (and "Check for updates"
// is on, user/launcher.toml), it asks GitHub in the background for the
// newest release of the project's repository and compares its version with
// this one's. It sends nothing but that request (Windows' own curl), and
// downloads nothing: the launcher shows the new version and opens its page.
#pragma once

#include <memory>
#include <mutex>
#include <string>

namespace vs4e {

class UpdateCheck {
 public:
  enum class State { Off, Checking, UpToDate, Newer, Failed };

  // Starts a check (again); the answer comes later (state()).
  void start();
  // Forgets the answer (the check was switched off).
  void stop();

  State state() const;
  // The newest version ("1.1"), its page, and why the check failed.
  std::string latest() const;
  std::string page() const;
  std::string problem() const;

  // Whether version `a` ("1.10", "v1.2.3") is newer than `b`.
  static bool newer(const std::string& a, const std::string& b);

 private:
  struct Answer {
    std::mutex mutex;
    State state = State::Off;
    std::string latest, page, problem;
  };
  // Shared with the thread asking, which nothing waits for: the launcher
  // can close (or the game start) while it does.
  std::shared_ptr<Answer> answer_ = std::make_shared<Answer>();
};

}  // namespace vs4e
