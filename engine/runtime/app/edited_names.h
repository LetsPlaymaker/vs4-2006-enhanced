// SPDX-License-Identifier: GPL-3.0-or-later
//
// "Edited data" for Virtua Striker 4: the player's own names for the game's
// players, from a file in the user folder (names_edited.toml), put over the
// game's at run time. The file is the player's: VS4 v.2006 Enhanced ships only an empty
// example (games/vs4/names_edited.example.toml).
//
//   [team.49]            # the team's number (0-63, as in the game's tables)
//   0 = "K.Navas"        # a player's index in the team (0-28) = the name
//   9 = { name = "P.Wanchope", shirt = "WANCHOPE" }
//   0 = { name = "J. Lehmann", shirt = "LEHMANN", face = 11 }
//
// "shirt" (optional) is a short name for the back of the shirt. The game has
// no lettering there (its shirts carry the country's name): it is read and
// checked by the same rules, for later, and not used yet.
// "face" (optional) is the index of a player of the same team whose head
// (face, hair, skin) this player gets in place of his own, as the game has
// it: e.g. Germany's 0 and 11 swapped (each names the other).
//
// A name has room for 19 characters. The game's lettering (the line-up and the
// match's name caption alike) has the printable ASCII characters
// (kEditedNameCharacters) and Latin-1's letters (A with grave to y with
// diaeresis; seen: the German umlauts and sharp s, e with acute, grave,
// circumflex and diaeresis, c with cedilla, n with tilde): the file is UTF-8,
// the game's table Latin-1. A name that is longer or has other characters is
// left out with a warning: never cut short.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace app {

inline constexpr int kEditedTeams = 64;          // the national teams (65th: the referees)
inline constexpr int kEditedPlayersPerTeam = 29;  // then placeholders and the coach
inline constexpr std::size_t kEditedNameLength = 19;
// Places the game leaves empty: placeholders ("Dummy", no position, no number)
// where a team has fewer players. Only Japan (team 0) has them: 16 players.
struct EditedEmptyPlaces {
  int team, first, last;
};
inline constexpr EditedEmptyPlaces kEditedEmptyPlaces[] = {{0, 16, 28}};
// Seen in the game's lettering; the printable ones not tried there (" \ ^ ` { | })
// are left out.
inline constexpr std::string_view kEditedNameCharacters =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 .'-!?/()&+,:;#@[]_*%$~=<>";

struct EditedName {
  int team = 0, index = 0;
  std::string name;   // as the game stores it (checked: fits, known characters)
  std::string shirt;  // the same, or empty (not given, or left out with a warning)
  int face = -1;      // the head of this index of the team (as the game has it), or -1: his own
};

// A stadium's own name and capacity (Virtua Striker 4), from a section
//   [stadium.rose_brick]        # the stadium as in the settings (kStadiums)
//   name = "Rose Brick Park"    # its name (kEditedStadiumLength, as a name)
//   capacity = 25000            # its places (kEditedCapacity)
// Either may be left out (the game's stays).
inline constexpr std::size_t kEditedStadiumLength = 30;
inline constexpr int kEditedCapacityMin = 100, kEditedCapacityMax = 200000;
struct EditedStadium {
  int slot = 0;       // its load slot (kStadiums' index)
  std::string name;   // as the game stores it, or empty
  int capacity = -1;  // or -1
};

struct EditedNames {
  std::vector<EditedName> names;
  std::vector<EditedStadium> stadiums;
  std::vector<std::string> warnings;  // one line each: what was left out and why
};

// A name in UTF-8 as the game's table holds it (Latin-1), or false with the
// characters it cannot show in `unknown`.
bool to_game_text(std::string_view utf8, std::string* out, std::string* unknown);

// Reads the file's text. A file that is not valid TOML gives no names and
// one warning.
EditedNames parse_edited_names(std::string_view text);

// The file checked without the game (tools/check_names): parse_edited_names's
// warnings, keys given twice (with their lines; TOML rejects the whole file
// for them), and the players each team in the file leaves out (not the
// places the game leaves empty, kEditedEmptyPlaces: those are named apart).
struct EditedNamesCheck {
  EditedNames parsed;
  std::vector<std::string> duplicates;  // "line 12: team.49 9 again (first on line 4)"
  std::vector<std::string> missing;     // "team.49: no name for 3, 17-28"
  std::vector<std::string> empty;       // "team.0: 16-28 are empty in the game (placeholders)"
};
EditedNamesCheck check_edited_names(std::string_view text);

}  // namespace app
