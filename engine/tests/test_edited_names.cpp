// SPDX-License-Identifier: GPL-3.0-or-later
//
// Virtua Striker 4's "Edited data" file (runtime/app/edited_names.h): which
// names it gives, and which it leaves out with a warning.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "app/edited_names.h"

using app::parse_edited_names;

TEST_CASE("names by team and player") {
  const app::EditedNames n = parse_edited_names(
      "[team.49]\n"
      "0 = \"K.Navas\"\n"
      "9 = \"P.Wanchope\"\n"
      "[team.0]\n"
      "16 = \"Seiichiro Maki\"\n");
  CHECK(n.warnings.empty());
  REQUIRE(n.names.size() == 3);
  bool navas = false, wanchope = false, maki = false;
  for (const app::EditedName& e : n.names) {
    navas |= e.team == 49 && e.index == 0 && e.name == "K.Navas";
    wanchope |= e.team == 49 && e.index == 9 && e.name == "P.Wanchope";
    maki |= e.team == 0 && e.index == 16 && e.name == "Seiichiro Maki";
  }
  CHECK(navas);
  CHECK(wanchope);
  CHECK(maki);
}

TEST_CASE("a name that does not fit is left out, never cut short") {
  const app::EditedNames n = parse_edited_names(
      "[team.0]\n"
      "0 = \"Yoshikatsu Kawaguchi\"\n"  // 20 characters
      "1 = \"Seiichiro Makiyama\"\n");  // 18
  REQUIRE(n.names.size() == 1);
  CHECK(n.names[0].index == 1);
  REQUIRE(n.warnings.size() == 1);
  CHECK(n.warnings[0].find("20 characters") != std::string::npos);
}

TEST_CASE("Latin-1's letters become the game's bytes; others are reported") {
  const app::EditedNames n = parse_edited_names(
      "[team.4]\n"
      "0 = \"Jens Lehmann\"\n"
      "1 = \"Philipp L\xC3\xA4hm\"\n"  // a with umlaut, in UTF-8
      "[team.56]\n"
      "0 = \"\xC5\x81ukasz Fabia\xC5\x84ski\"\n"  // L with stroke, n with acute: not Latin-1
      "1 = \"Jerzy {Dudek}\"\n");
  REQUIRE(n.names.size() == 2);
  bool lahm = false;
  for (const app::EditedName& e : n.names) lahm |= e.name == "Philipp L\xE4hm";  // Latin-1
  CHECK(lahm);
  REQUIRE(n.warnings.size() == 2);
  CHECK(n.warnings[0].find("cannot show") != std::string::npos);
}

TEST_CASE("the length counts the game's characters, not UTF-8's bytes") {
  // 19 characters, 23 bytes in UTF-8.
  const app::EditedNames n =
      parse_edited_names("[team.4]\n0 = \"\xC3\x84\xC3\x96\xC3\x9C\xC3\x9F abcdefghijklmn\"\n");
  REQUIRE(n.names.size() == 1);
  CHECK(n.names[0].name.size() == 19);
}

TEST_CASE("teams, players and values out of range") {
  const app::EditedNames n = parse_edited_names(
      "[team.64]\n0 = \"Referee\"\n"   // the referees: not a team
      "[team.x]\n0 = \"X\"\n"
      "[team.1]\n29 = \"Coach\"\n"     // past the players
      "-1 = \"Minus\"\n"
      "3 = 7\n"
      "4 = \"\"\n");
  CHECK(n.names.empty());
  CHECK(n.warnings.size() == 6);
}

TEST_CASE("a file that is not TOML gives no names and says why") {
  const app::EditedNames n = parse_edited_names("[team.1\n0 = \"A\"\n");
  CHECK(n.names.empty());
  REQUIRE(n.warnings.size() == 1);
  CHECK(n.warnings[0].find("line") == 0);
}

TEST_CASE("a player as a table: the name and a shirt name") {
  const app::EditedNames n = parse_edited_names(
      "[team.49]\n"
      "0 = { name = \"K.Navas\", shirt = \"NAVAS\" }\n"
      "1 = { name = \"W.Sequeira\" }\n"
      "2 = { name = \"L.Marin\", shirt = \"MAR\xC5\x84N\" }\n"  // n with acute: the shirt is left out, the name kept
      "3 = { shirt = \"NONAME\" }\n"
      "4 = { name = \"R.Gonzalez\", number = 4 }\n");
  REQUIRE(n.names.size() == 4);
  bool navas = false, sequeira = false, marin = false, gonzalez = false;
  for (const app::EditedName& e : n.names) {
    navas |= e.index == 0 && e.name == "K.Navas" && e.shirt == "NAVAS";
    sequeira |= e.index == 1 && e.name == "W.Sequeira" && e.shirt.empty();
    marin |= e.index == 2 && e.name == "L.Marin" && e.shirt.empty();
    gonzalez |= e.index == 4 && e.name == "R.Gonzalez";
  }
  CHECK(navas);
  CHECK(sequeira);
  CHECK(marin);
  CHECK(gonzalez);
  CHECK(n.warnings.size() == 3);  // the shirt's character, no name, an unknown field
}

TEST_CASE("the check finds keys given twice, and who is missing") {
  const app::EditedNamesCheck c = app::check_edited_names(
      "# a comment\n"
      "[team.49]\n"
      "0 = \"K.Navas\"\n"
      "1 = \"W.Sequeira\"  # with a comment\n"
      "0 = \"Again\"\n"
      "[team.1]\n"
      "[team.49]\n");
  REQUIRE(c.duplicates.size() == 2);
  CHECK(c.duplicates[0] == "line 5: team.49 0 again (first on line 3)");
  CHECK(c.duplicates[1] == "line 7: [team.49] again (first on line 2)");
  CHECK(c.parsed.names.empty());  // TOML rejects the whole file
  REQUIRE(c.missing.size() == 2);
  CHECK(c.missing[0] == "team.49: no name for 2-28");
  CHECK(c.missing[1] == "team.1: no names at all");
}

TEST_CASE("the places the game leaves empty are not missing") {
  std::string text = "[team.0]\n";  // Japan: 16 players
  for (int i = 0; i < 16; ++i) text += std::to_string(i) + " = \"P" + std::to_string(i) + "\"\n";
  text += "[team.1]\n0 = \"A\"\n";
  const app::EditedNamesCheck c = app::check_edited_names(text);
  REQUIRE(c.missing.size() == 1);
  CHECK(c.missing[0] == "team.1: no name for 1-28");
  REQUIRE(c.empty.size() == 1);
  CHECK(c.empty[0] == "team.0: 16-28 are empty in the game (placeholders)");
}

TEST_CASE("a complete team has nothing missing") {
  std::string text = "[team.0]\n";
  for (int i = 0; i < app::kEditedPlayersPerTeam; ++i) text += std::to_string(i) + " = \"P" + std::to_string(i) + "\"\n";
  const app::EditedNamesCheck c = app::check_edited_names(text);
  CHECK(c.duplicates.empty());
  CHECK(c.missing.empty());
  CHECK(c.parsed.names.size() == app::kEditedPlayersPerTeam);
}

TEST_CASE("stadiums: a name and a capacity by the settings' names") {
  const app::EditedNames n = parse_edited_names(
      "[stadium.rose_brick]\n"
      "name = \"Rose Brick Park\"\n"
      "capacity = 25000\n"
      "[stadium.sun_light]\n"
      "capacity = 18000\n"
      "[stadium.nowhere]\n"
      "name = \"Nowhere\"\n"
      "[stadium.grand]\n"
      "name = \"A name far too long for the stadium line\"\n"
      "capacity = 5\n");
  REQUIRE(n.stadiums.size() == 2);
  CHECK(n.stadiums[0].slot == 4);
  CHECK(n.stadiums[0].name == "Rose Brick Park");
  CHECK(n.stadiums[0].capacity == 25000);
  CHECK(n.stadiums[1].slot == 2);
  CHECK(n.stadiums[1].name.empty());
  CHECK(n.stadiums[1].capacity == 18000);
  CHECK(n.warnings.size() == 3);  // nowhere; grand's name and capacity
  CHECK(n.names.empty());
}
