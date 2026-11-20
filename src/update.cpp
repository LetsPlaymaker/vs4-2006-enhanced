// SPDX-License-Identifier: GPL-3.0-or-later

#include "update.h"

#include <algorithm>
#include <cstdlib>
#include <thread>
#include <vector>

#include "installer/process.h"

namespace vs4e {

namespace {

// The program that runs the request: Windows' own curl (Windows 10 and later),
// as the installer's download of the compiler.
std::string curl_path() {
#ifdef _WIN32
  const char* root = std::getenv("SystemRoot");
  return std::string(root ? root : "C:\\Windows") + "\\System32\\curl.exe";
#else
  return "curl";
#endif
}

// The string after "key": in GitHub's answer, or "".
std::string json_string(const std::string& json, const std::string& key) {
  std::size_t at = json.find("\"" + key + "\"");
  if (at == std::string::npos) return {};
  at = json.find(':', at);
  if (at == std::string::npos) return {};
  at = json.find('"', at);
  if (at == std::string::npos) return {};
  const std::size_t end = json.find('"', at + 1);
  if (end == std::string::npos) return {};
  return json.substr(at + 1, end - at - 1);
}

// A tag as the project writes them: "v1.1" and the like, nothing to escape.
bool plain_tag(const std::string& tag) {
  if (tag.empty() || tag.size() > 32) return false;
  for (const char c : tag)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-' ||
          c == '_'))
      return false;
  return true;
}

std::vector<unsigned long> numbers(const std::string& version) {
  std::vector<unsigned long> out;
  std::size_t i = 0;
  while (i < version.size() && !(version[i] >= '0' && version[i] <= '9')) ++i;  // "v"
  while (i < version.size()) {
    unsigned long n = 0;
    bool digits = false;
    while (i < version.size() && version[i] >= '0' && version[i] <= '9') {
      n = n * 10 + static_cast<unsigned long>(version[i] - '0');
      digits = true;
      ++i;
    }
    if (!digits) break;
    out.push_back(n);
    if (i >= version.size() || version[i] != '.') break;
    ++i;
  }
  return out;
}

// What curl's exit code means for the player.
std::string why(int code) {
  switch (code) {
    case 6:
    case 7: return "no connection to GitHub";
    case 22: return "no release found on GitHub";
    case 28: return "GitHub did not answer in time";
    case -1: return "Windows' curl.exe could not be started";
    default: return "curl error " + std::to_string(code);
  }
}

}  // namespace

bool UpdateCheck::newer(const std::string& a, const std::string& b) {
  std::vector<unsigned long> x = numbers(a), y = numbers(b);
  if (x.empty()) return false;
  x.resize(std::max(x.size(), y.size()), 0);
  y.resize(x.size(), 0);
  return x > y;
}

void UpdateCheck::start() {
  // A new answer for this check: one still running for an earlier one fills
  // in its own, which nobody reads any more.
  auto answer = std::make_shared<Answer>();
  answer->state = State::Checking;
  answer_ = answer;
  // VS4E_UPDATE_REPOSITORY=owner/name asks another repository (to try the
  // check out against one that has releases).
  const char* other = std::getenv("VS4E_UPDATE_REPOSITORY");
  const std::string repository = other && *other ? other : VS4E_REPOSITORY;
  std::thread([answer, repository] {
    const std::string api = "https://api.github.com/repos/" + repository + "/releases/latest";
    const installer::ProcessResult r =
        installer::run_process({curl_path(), "-sSfL", "--max-time", "15", "-H", "Accept: application/vnd.github+json",
                                "-H", "User-Agent: " VS4E_EXECUTABLE "/" VS4E_VERSION, api});
    const std::string tag = r.exit_code == 0 ? json_string(r.output, "tag_name") : std::string();
    std::lock_guard<std::mutex> lock(answer->mutex);
    if (r.exit_code != 0) {
      answer->state = State::Failed;
      answer->problem = why(r.exit_code);
    } else if (!plain_tag(tag)) {
      answer->state = State::Failed;
      answer->problem = "GitHub's answer has no version";
    } else {
      answer->latest = tag[0] == 'v' || tag[0] == 'V' ? tag.substr(1) : tag;
      answer->page = "https://github.com/" + repository + "/releases/tag/" + tag;
      answer->state = newer(tag, VS4E_VERSION) ? State::Newer : State::UpToDate;
    }
  }).detach();
}

void UpdateCheck::stop() { answer_ = std::make_shared<Answer>(); }

UpdateCheck::State UpdateCheck::state() const {
  std::lock_guard<std::mutex> lock(answer_->mutex);
  return answer_->state;
}

std::string UpdateCheck::latest() const {
  std::lock_guard<std::mutex> lock(answer_->mutex);
  return answer_->latest;
}

std::string UpdateCheck::page() const {
  std::lock_guard<std::mutex> lock(answer_->mutex);
  return answer_->page;
}

std::string UpdateCheck::problem() const {
  std::lock_guard<std::mutex> lock(answer_->mutex);
  return answer_->problem;
}

}  // namespace vs4e
