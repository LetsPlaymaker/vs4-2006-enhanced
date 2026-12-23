// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/edited_names.h"

#include "app/settings.h"

#include <algorithm>
#include <charconv>
#include <map>

#define TOML_EXCEPTIONS 0
#include <toml.hpp>

namespace app {

namespace {

bool parse_int(std::string_view s, int* out) {
  const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), *out);
  return ec == std::errc{} && end == s.data() + s.size();
}

// `text` as the game's (fits, known characters) into `out`, or a warning.
bool game_text(const std::string& where, const std::string& text, std::string* out, EditedNames* result) {
  std::string unknown;
  if (!to_game_text(text, out, &unknown)) {
    result->warnings.push_back(where + " \"" + text + "\": characters the game cannot show: \"" + unknown +
                               "\" (the game's name stays)");
    return false;
  }
  if (out->size() > kEditedNameLength) {
    result->warnings.push_back(where + " \"" + text + "\": " + std::to_string(out->size()) +
                               " characters, the game has room for " + std::to_string(kEditedNameLength) +
                               " (the game's name stays)");
    return false;
  }
  return true;
}

// The [stadium.<name>] sections (EditedStadium).
void parse_stadiums(const toml::table& stadiums, EditedNames* result) {
  for (const auto& [key, node] : stadiums) {
    const std::string where = "stadium." + std::string(key.str());
    const auto known = std::find_if(std::begin(kStadiums), std::end(kStadiums),
                                    [&](const char* name) { return *name && key.str() == name; });
    const toml::table* fields = node.as_table();
    if (known == std::end(kStadiums) || !fields) {
      result->warnings.push_back(where + ": not a stadium (st_read, nou_esperanza, sun_light, ... as for \"stadium\" in the settings)");
      continue;
    }
    EditedStadium edited;
    edited.slot = static_cast<int>(known - std::begin(kStadiums));
    for (const auto& [field, value] : *fields) {
      if (field.str() == "name") {
        const auto name = value.value<std::string>();
        std::string unknown, out;
        if (!name || name->empty()) {
          result->warnings.push_back(where + ": name is not a name in quotes");
        } else if (!to_game_text(*name, &out, &unknown)) {
          result->warnings.push_back(where + " \"" + *name + "\": characters the game cannot show: \"" + unknown +
                                     "\" (the game's name stays)");
        } else if (out.size() > kEditedStadiumLength) {
          result->warnings.push_back(where + " \"" + *name + "\": " + std::to_string(out.size()) + " characters, room for " +
                                     std::to_string(kEditedStadiumLength) + " (the game's name stays)");
        } else {
          edited.name = out;
        }
      } else if (field.str() == "capacity") {
        const auto capacity = value.value<int64_t>();
        if (!capacity || *capacity < kEditedCapacityMin || *capacity > kEditedCapacityMax)
          result->warnings.push_back(where + ": capacity is not a number from " + std::to_string(kEditedCapacityMin) + " to " +
                                     std::to_string(kEditedCapacityMax) + " (the game's stays)");
        else
          edited.capacity = static_cast<int>(*capacity);
      } else {
        result->warnings.push_back(where + ": " + std::string(field.str()) + " is not known (name, capacity)");
      }
    }
    if (!edited.name.empty() || edited.capacity >= 0) result->stadiums.push_back(std::move(edited));
  }
}

}  // namespace

bool to_game_text(std::string_view utf8, std::string* out, std::string* unknown) {
  out->clear();
  if (unknown) unknown->clear();
  bool ok = true;
  auto reject = [&](std::string_view c) {
    ok = false;
    if (unknown && unknown->find(c) == std::string::npos) *unknown += c;
  };
  for (std::size_t i = 0; i < utf8.size();) {
    const unsigned char c = static_cast<unsigned char>(utf8[i]);
    std::size_t len = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
    if (i + len > utf8.size()) len = utf8.size() - i;
    const std::string_view ch = utf8.substr(i, len);
    i += len;
    char32_t cp = 0;
    if (len == 1) {
      cp = c;
    } else if (len == 2) {
      cp = (static_cast<char32_t>(c & 0x1F) << 6) | (static_cast<unsigned char>(ch[1]) & 0x3F);
    } else {
      reject(ch);  // beyond Latin-1
      continue;
    }
    if (kEditedNameCharacters.find(static_cast<char>(cp)) != std::string_view::npos && cp < 0x80) {
      *out += static_cast<char>(cp);
    } else if (len == 2 && cp >= 0xC0 && cp <= 0xFF && cp != 0xD7 && cp != 0xF7) {  // Latin-1's letters (not x and /)
      *out += static_cast<char>(cp);
    } else {
      reject(ch);
    }
  }
  return ok;
}

EditedNames parse_edited_names(std::string_view text) {
  EditedNames result;
  toml::parse_result parsed = toml::parse(text);
  if (!parsed) {
    const toml::source_position pos = parsed.error().source().begin;
    result.warnings.push_back("line " + std::to_string(pos.line) + ": " + std::string(parsed.error().description()) +
                              " (no names used)");
    return result;
  }
  if (const toml::table* stadiums = parsed.table()["stadium"].as_table()) parse_stadiums(*stadiums, &result);
  const toml::table* teams = parsed.table()["team"].as_table();
  if (!teams) return result;
  for (const auto& [team_key, team_node] : *teams) {
    int team = -1;
    const std::string_view team_name = team_key.str();
    if (!parse_int(team_name, &team) || team < 0 || team >= kEditedTeams || !team_node.is_table()) {
      result.warnings.push_back("team." + std::string(team_name) + ": not a team number from 0 to " +
                                std::to_string(kEditedTeams - 1));
      continue;
    }
    for (const auto& [player_key, player_node] : *team_node.as_table()) {
      const std::string where = "team." + std::string(team_name) + " " + std::string(player_key.str());
      int index = -1;
      if (!parse_int(player_key.str(), &index) || index < 0 || index >= kEditedPlayersPerTeam) {
        result.warnings.push_back(where + ": not a player's index from 0 to " + std::to_string(kEditedPlayersPerTeam - 1));
        continue;
      }
      // "name", or { name = "name", shirt = "short name" }.
      std::optional<std::string> name, shirt;
      int face = -1;
      if (const toml::table* fields = player_node.as_table()) {
        name = (*fields)["name"].value<std::string>();
        if (fields->contains("shirt")) {
          shirt = (*fields)["shirt"].value<std::string>();
          if (!shirt) result.warnings.push_back(where + ": shirt is not a name in quotes");
        }
        if (fields->contains("face")) {
          const std::optional<std::int64_t> from = (*fields)["face"].value<std::int64_t>();
          if (from && *from >= 0 && *from < kEditedPlayersPerTeam)
            face = static_cast<int>(*from);
          else
            result.warnings.push_back(where + ": face is not a player's index from 0 to " +
                                      std::to_string(kEditedPlayersPerTeam - 1));
        }
        for (const auto& [field, value] : *fields)
          if (field.str() != "name" && field.str() != "shirt" && field.str() != "face")
            result.warnings.push_back(where + ": " + std::string(field.str()) + " is not known (name, shirt, face)");
      } else {
        name = player_node.value<std::string>();
      }
      if (!name) {
        result.warnings.push_back(where + ": not a name in quotes");
        continue;
      }
      if (name->empty()) {
        result.warnings.push_back(where + ": empty (the game's name stays)");
        continue;
      }
      EditedName edited{team, index, {}, {}, face};
      if (!game_text(where, *name, &edited.name, &result)) continue;
      if (shirt && !shirt->empty() && !game_text(where + " shirt", *shirt, &edited.shirt, &result)) edited.shirt.clear();
      result.names.push_back(std::move(edited));
    }
  }
  return result;
}

namespace {

std::string_view trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
  return s;
}

// "3, 17-28"
std::string ranges(const std::vector<int>& sorted) {
  std::string out;
  for (std::size_t i = 0; i < sorted.size();) {
    std::size_t j = i;
    while (j + 1 < sorted.size() && sorted[j + 1] == sorted[j] + 1) ++j;
    if (!out.empty()) out += ", ";
    out += std::to_string(sorted[i]);
    if (j > i) out += "-" + std::to_string(sorted[j]);
    i = j + 1;
  }
  return out;
}

}  // namespace

EditedNamesCheck check_edited_names(std::string_view text) {
  EditedNamesCheck check;
  check.parsed = parse_edited_names(text);

  // The lines as written: [team.N] headers and "index =" keys (TOML stops at
  // the first key given twice, so these are found here).
  std::map<std::string, int> header_line;              // "team.49" -> its first line
  std::map<std::string, std::map<int, int>> key_line;  // "team.49" -> index -> its first line
  std::string section;
  int line = 0;
  for (std::size_t pos = 0; pos <= text.size();) {
    const std::size_t end = std::min(text.find('\n', pos), text.size());
    std::string_view l = trim(text.substr(pos, end - pos));
    pos = end + 1;
    ++line;
    if (const std::size_t hash = l.find('#'); hash != std::string_view::npos && l.find('"') > hash) l = trim(l.substr(0, hash));
    if (l.empty()) continue;
    if (l.front() == '[') {
      std::string name;
      for (char c : l.substr(1, l.find(']') == std::string_view::npos ? std::string_view::npos : l.find(']') - 1))
        if (c != ' ' && c != '\t') name += c;
      section = name;
      if (const auto [it, added] = header_line.emplace(section, line); !added)
        check.duplicates.push_back("line " + std::to_string(line) + ": [" + section + "] again (first on line " +
                                   std::to_string(it->second) + ")");
      continue;
    }
    const std::size_t eq = l.find('=');
    int index = -1;
    if (section.rfind("team.", 0) != 0 || eq == std::string_view::npos || !parse_int(trim(l.substr(0, eq)), &index)) continue;
    if (const auto [it, added] = key_line[section].emplace(index, line); !added)
      check.duplicates.push_back("line " + std::to_string(line) + ": " + section + " " + std::to_string(index) +
                                 " again (first on line " + std::to_string(it->second) + ")");
  }

  // The places the game leaves empty, for a team in the file.
  auto empty_in_game = [](const std::string& team, int index) {
    for (const EditedEmptyPlaces& e : kEditedEmptyPlaces)
      if (team == "team." + std::to_string(e.team) && index >= e.first && index <= e.last) return true;
    return false;
  };
  for (const auto& [team, keys] : key_line) {
    std::vector<int> missing, empty;
    for (int i = 0; i < kEditedPlayersPerTeam; ++i)
      if (!keys.count(i)) (empty_in_game(team, i) ? empty : missing).push_back(i);
    if (!missing.empty()) check.missing.push_back(team + ": no name for " + ranges(missing));
    if (!empty.empty()) check.empty.push_back(team + ": " + ranges(empty) + " are empty in the game (placeholders)");
  }
  for (const auto& [team, first] : header_line)
    if (!key_line.count(team)) check.missing.push_back(team + ": no names at all");
  return check;
}

}  // namespace app
