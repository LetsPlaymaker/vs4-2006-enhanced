// SPDX-License-Identifier: GPL-3.0-or-later
#include "scenario.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <bit>
#include <map>
#include <regex>
#include <string>
#include <utility>

#include "menus.h"
#include "os/utf8.h"
#include "ppc/memory.h"
#include "ppc_recomp_shared.h"

namespace vs4_scenario {

namespace {

using gekko::s32;
using gekko::u16;
using gekko::u32;
using gekko::u8;

constexpr u32 kR13 = 0x80684B40;
constexpr u32 kMode = kR13 - 0xD00, kNextMode = kR13 - 0xCF8, kScreen = kR13 - 0xCF4;
constexpr u32 kStartMenu = 7, kLeague = 10;
constexpr u32 kLeagueTopScreen = 38, kTeamChoiceScreen = 39, kTableScreen = 40, kGameScreen = 43, kEndScreen = 44;
constexpr u32 kScreenTimer = kR13 - 0xCD8;
constexpr u32 kFrameCount = kR13 - 0xCC4, kTableShown = 0x17C;
// The league's record: +0x178 its places (0x68 each; +4 the choice's
// pointer, +8 0 a person 1 the COM, +0x10 the team, +0x40 the COM's kind 3,
// +0x44 its level, +0x48 its name "COM LEVEL n").
constexpr u32 kLeagueRecord = kR13 - 0x428;
constexpr u32 kPlaces = 0x178, kPlaceSize = 0x68, kPlaceChoice = 4, kPlaceCom = 8, kPlaceTeam = 0x10;
constexpr u32 kPlaceAiKind = 0x40, kPlaceAiLevel = 0x44, kPlaceAiName = 0x48, kAiCom = 3;
constexpr u32 kCountries = kR13 - 0x360, kCountrySize = 0x6F, kCountryName = 0x16;
constexpr u32 kPressed = 0x8047D298;  // a player's buttons pressed, 0x14 apart; +8, +0xA the lever's
constexpr u16 kDown = 0x4, kUp = 0x8;
constexpr u16 kPass = 0x200 | 0x100, kShot = 0x400;

// The match.
constexpr u32 kPlayState = kR13 - 0xCE8, kPlayRequest = kR13 - 0xCE0, kNoRequest = 0x22;
constexpr u32 kCircleState = 1, kVersusState = 2, kKickOffState = 3, kBallOutState = 6, kCornerState = 9, kFreeKickState = 10,
              kPenaltyState = 11, kGoalState = 13, kInPlayState = 4;
constexpr u32 kFlags = kR13 - 0xBBC;  // 0x20000 the second half
constexpr u32 kSecondHalf = 0x20000, kHalfTurning = 0x8000;
constexpr u32 kHalfLeft = kR13 - 0xCB8;
constexpr u32 kStateTimer = kR13 - 0xCD4;  // a state's own timer
constexpr u32 kMatch = kR13 - 0xC10;  // +0x11 its kind, +0x13 its phase; a side's goals +0x1E, +0x20 (0x18 apart)
constexpr u32 kSide = 0x18, kGoals = 0x1E, kGoalsToo = 0x20, kKind = 0x11, kPhase = 0x13;
constexpr u8 kSecondHalfPhase = 3;
constexpr u32 kSettings = kR13 - 0xE40;  // +8 + the match's kind: its TIME SET
constexpr u32 kMatchTimes = 0x80247B5C;  // a half's frames for each TIME SET (the match length applied)
// The match's block: +0x68 the side on the ball, +0x6C the other; the second
// half's (the latter half's end, fn_80070F58) at +0x16D, +0x16C.
constexpr u32 kBlock = kR13 - 0xE38;
// The ball: its out record +0x78C (1 out), +0x78D the side that touched it
// last, +0x78E that player, +0x790 a word, +0x794 where it went out (x, y,
// z), +0x7A0 1 a set piece decided (the set piece's record's +0).
constexpr u32 kBall = kR13 - 0xED8;
// The set piece's record: +0 its state (7 a throw-in, 8 a goal kick, 9 a
// corner, 10 a free kick), +4 the side taking it, +5 the other, +8 x, +0x10 z.
constexpr u32 kPiece = kR13 - 0x850;
constexpr float kGoalLineX = 52.386f, kCornerZ = 33.05f;

constexpr const char* kYellow = "/bcffe028/";
constexpr const char* kWhite = "/bcffffff/";
constexpr const char* kGrey = "/bc909090/";
constexpr const char* kGreenText = "/bc50e650/";
constexpr const char* kRedText = "/bcff5a46/";
constexpr const char* kGoldText = "/bcffc832/";
constexpr const char* kBronzeText = "/bcd08a4a/";
constexpr const char* kSilverText = "/bca8b8cc/";
constexpr const char* kMedalText = "/bcffd700/";

// How play goes on at the minute: a kick-off (after a goal: the side that
// conceded), or a set piece for the person's side (you) or the COM's.
enum class Start { kick_off_you, kick_off_com, corner_you, corner_com, free_kick_you, free_kick_com, penalty_you, penalty_com };

// A goal of a scenario (three each: all reached, 100 %): a win, and with it
// the final score exactly, and each of the person's goals by one player.
struct Goal {
  const char* text = nullptr;
  bool exact = false;            // the final score exactly (you, com)
  int you = 0, com = 0;
  const char* scorer = nullptr;  // each goal of the person's side by him (as is_player names him)
  bool any = false;              // (or one of them at least)
};

// A player of the bench on the pitch from the start, for one of the eleven
// (as is_player names them).
struct Sub {
  const char* in = nullptr;
  const char* out = nullptr;
  int side = 0;  // 0 the person's, 1 the COM's
};

struct Scenario {
  const char* title;
  const char* when;
  const char* story[3];
  int you, com;  // the teams (the game's numbers)
  int stars;     // its difficulty, 1-5
  int minute;    // of the second half's 46-89
  int goals_you, goals_com;
  Start start;
  int corner_z;  // a corner's (a free kick's) side of the pitch: 1 or -1
  int com_level; // 0-4
  const char* start_text;
  int sent_off_you = 0, sent_off_com = 0;  // players a side is short of (red cards before the minute)
  const char* sent_off_name = nullptr;     // the COM's first sent off (as is_player names him), else the game's place
  const char* sent_off_name_you = nullptr; // the person's
  float free_kick_distance = 22.0f;        // a free kick's from the goal line (m)
  Goal goals[3] = {};
  // The opening's close-ups (no walk-on): a player of each side, the person's
  // first (a part of his name as the records have it), as the announcer
  // calls the teams.
  const char* intro[2] = {nullptr, nullptr};
  // The match-ups: the round the announcer calls (a final: "Final"; else
  // "Special match"; the stadium's name not called), the stadium's box (its
  // name in the screen's letters, no accents; capacity, spectators).
  bool final = false;
  const char* stadium = nullptr;
  int capacity = 0, spectators = 0;
  // The set piece's taker (a part of his name as the records have it; the
  // game's own choice if none or not on the pitch: the corners' and the
  // penalty's).
  const char* taker = nullptr;
  // (The players on the pitch at the minute, as near as the squads have
  // them: v1.5 round 24.)
  Sub subs[12] = {};
};

constexpr int kItaly = 1, kGermany = 4, kPoland = 56, kSpain = 8, kEcuador = 44;
constexpr int kGreece = 40, kPortugal = 10, kFrance = 7, kEngland = 5, kCzech = 9, kNetherlands = 6, kBrazil = 2, kAustralia = 38,
              kJapan = 0, kArgentina = 3, kIvoryCoast = 37, kCameroon = 17, kEgypt = 83, kSenegal = 54, kUruguay = 26, kTurkey = 57;

const Scenario kScenarios[] = {
    {.title = "EURO 2004 FINAL",
     .when = "Lisbon, 4 July 2004",
     .story = {"The hosts Portugal against underdogs Greece.", "57 minutes played, no goals yet.", "Greece win a corner..."},
     .you = kGreece,
     .com = kPortugal,
     .stars = 3,
     .minute = 57,
     .goals_you = 0,
     .goals_com = 0,
     .start = Start::corner_you,
     .corner_z = 1,
     .com_level = 3,
     .start_text = "Corner for Greece",
     .goals = {{"Win the match."}, {"Win 1:0.", true, 1, 0}, {"Charisteas scores the only goal.", true, 1, 0, "CHARISTEAS"}},
     .intro = {"CHARISTEAS", "FIGO"},
     .final = true,
     .stadium = "ESTADIO DO SL BENFICA",
     .capacity = 62865,
     .spectators = 62865,
     .taker = "BASINAS",
     .subs = {{"DELLAS#20", "KYRGIAKOS#2"}, {"KAPSIS#16", "GOUMAS#3"}, {"FYSSAS#21", "KARAGOUNIS#8"}, {"MANICHE#17", "TIAGO#6", 1}}},
    // (Round 24: the stars and the COM's level provisional, the person's to
    // set; the spectators of 11, 12 and 14 not known: the stadium full.)
    {.title = "EURO 2004 GROUP B",
     .when = "Lisbon, 13 June 2004",
     .story = {"The holders France against England.", "Lampard's header has England 1-0 up.", "Late on, France win a free kick..."},
     .you = kFrance,
     .com = kEngland,
     .stars = 4,
     .minute = 84,
     .goals_you = 0,
     .goals_com = 1,
     .start = Start::free_kick_you,
     .corner_z = 1,
     .com_level = 3,
     .start_text = "Free kick for France",
     .free_kick_distance = 24.0f,
     .goals = {{"Win the match."}, {"Win 2:1.", true, 2, 1}, {"Zidane scores both goals.", true, 2, 1, "ZIDANE#8"}},
     .intro = {"ZIDANE#8", "LAMPARD#8"},
     .stadium = "ESTADIO DO SL BENFICA",
     .capacity = 62865,
     .spectators = 62487,
     .taker = "ZIDANE#8",
     .subs = {{"WILTORD#15", "MALOUDA#7"}, {"CAMPBELL#12", "FERDINAND#3", 1}, {"KING#17", "TERRY#4", 1}, {"HARGREAVES#13", "J. COLE#5", 1}}},
    {.title = "EURO 2004 GROUP D",
     .when = "Aveiro, 19 June 2004",
     .story = {"The Netherlands were 2-0 up after 19 minutes.", "Koller and Baros have made it 2-2.", "Heitinga is sent off: free kick..."},
     .you = kCzech,
     .com = kNetherlands,
     .stars = 3,
     .minute = 75,
     .goals_you = 2,
     .goals_com = 2,
     .start = Start::free_kick_you,
     .corner_z = -1,
     .com_level = 3,
     .start_text = "Free kick for the Czechs",
     .sent_off_com = 1,
     .sent_off_name = "HEITINGA#3",
     .free_kick_distance = 26.0f,
     .goals = {{"Win the match."}, {"Win 3:2.", true, 3, 2}, {"Smicer scores the winner.", true, 3, 2, "SMICER#22"}},
     .intro = {"NEDVED#7", "NISTELROOY#9"},
     .stadium = "ESTADIO MUNICIPAL DE AVEIRO",
     .capacity = 32830,
     .spectators = 29935,
     .taker = "NEDVED#7",
     .subs = {{"JIRANEK#12", "GRYGERA#3"}, {"SMICER#22", "GALASEK#6"}, {"HEINZ#15", "KOLLER#9"}, {"BOUMA#19", "OOIJER#1", 1}, {"SEEDORF#27", "SNEIJDER#7", 1}}},
    {.title = "WORLD CUP 2006 QF",
     .when = "Frankfurt, 1 July 2006",
     .story = {"France against the world champions Brazil.", "56 minutes played, no goals yet.", "France win a free kick on the left..."},
     .you = kFrance,
     .com = kBrazil,
     .stars = 3,
     .minute = 56,
     .goals_you = 0,
     .goals_com = 0,
     .start = Start::free_kick_you,
     .corner_z = -1,
     .com_level = 3,
     .start_text = "Free kick for France",
     .free_kick_distance = 30.0f,
     .goals = {{"Win the match."}, {"Win 1:0.", true, 1, 0}, {"Henry scores the only goal.", true, 1, 0, "HENRY#9"}},
     .intro = {"ZIDANE#8", "RONALDINHO#7"},
     .stadium = "WALDSTADION FRANKFURT",
     .capacity = 48000,
     .spectators = 48000,
     .taker = "ZIDANE#8",
     .subs = {{"JUAN#17", "ROQUE#2", 1}, {"GILBERTO SILVA#14", "EMERSON#6", 1}, {"PERNAMBUCANO#13", "ROBINHO#9", 1}, {"RONALDO#15", "ADRIANO#10", 1}}},
    {.title = "WORLD CUP 2006",
     .when = "Kaiserslautern, 12 June 2006",
     .story = {"Australia's first World Cup match in 32 years.", "Nakamura has Japan 1-0 up.", "Australia win a corner..."},
     .you = kAustralia,
     .com = kJapan,
     .stars = 4,
     .minute = 80,
     .goals_you = 0,
     .goals_com = 1,
     .start = Start::corner_you,
     .corner_z = 1,
     .com_level = 3,
     .start_text = "Corner for Australia",
     .goals = {{"Win the match."}, {"Win 3:1.", true, 3, 1}, {"Cahill scores all your goals.", false, 0, 0, "CAHILL#6"}},
     .intro = {"CAHILL#6", "NAKAMURA#6"},
     .stadium = "FRITZ WALTER STADION",
     .capacity = 46000,
     .spectators = 46000,
     .subs = {{"SCHWARZER#11", "KALAC#0"}, {"CHIPPERFIELD#14", "POPOVIC#1"}, {"GRELLA#17", "VIDMAR#3"}, {"CULINA#18", "SKOKO#5"}, {"KEWELL#13", "BRESCIANO#7"}}},
    {.title = "FRIENDLY 2005",
     .when = "Geneva, 12 November 2005",
     .story = {"England against Argentina in Switzerland.", "Samuel has put Argentina 2-1 ahead.", "England win a corner..."},
     .you = kEngland,
     .com = kArgentina,
     .stars = 3,
     .minute = 80,
     .goals_you = 1,
     .goals_com = 2,
     .start = Start::corner_you,
     .corner_z = 1,
     .com_level = 3,
     .start_text = "Corner for England",
     .goals = {{"Win the match."}, {"Win 3:2.", true, 3, 2}, {"Owen scores both goals.", true, 3, 2, "OWEN#10"}},
     .intro = {"OWEN#10", "RIQUELME#8"},
     .stadium = "STADE DE GENEVE",
     .capacity = 30084,
     .spectators = 29000,
     .taker = "BECKHAM#7",
     .subs = {{"YOUNG#20", "NEVILLE#1"}, {"BRIDGE#18", "COLE#2"}, {"SAMUEL#12", "AYALA#1", 1}, {"RODRIGUEZ#23", "MASCHERANO#5", 1}}},
    {.title = "WC QUALIFIER 2005",
     .when = "Abidjan, 4 September 2005",
     .story = {"First place in the group at stake.", "Webo twice, Drogba twice: 2-2.", "Cameroon win a corner..."},
     .you = kCameroon,
     .com = kIvoryCoast,
     .stars = 3,
     .minute = 80,
     .goals_you = 2,
     .goals_com = 2,
     .start = Start::corner_you,
     .corner_z = -1,
     .com_level = 3,
     .start_text = "Corner for Cameroon",
     .goals = {{"Win the match."}, {"Win 3:2.", true, 3, 2}, {"Webo scores the winner.", true, 3, 2, "WEBO#10"}},
     .intro = {"WEBO#10", "DROGBA#10"},
     .stadium = "STADE HOUPHOUET BOIGNY",
     .capacity = 35000,
     .spectators = 35000,
     .taker = "GEREMI#22",
     .subs = {{"GEREMI#22", "FEUTCHINE#5"}, {"MAKOUN#23", "WOME#3"}, {"DJEMBA#14", "OLEMBE#7"}, {"DOUALA#15", "NDIEFI#9"}, {"GNANHOUAN#16", "TIZIE#0", 1}, {"MEITE#12", "EBOUE#3", 1}, {"FAE#14", "Y. TOURE#6", 1}, {"DOMORAUD#19", "AKALE#7", 1}, {"TIENE#22", "YAPI#8", 1}, {"DINDANE#15", "KONE#9", 1}}},
    {.title = "WC QUALIFIER 2005",
     .when = "Yaounde, 8 October 2005",
     .story = {"A win sends Cameroon to the World Cup.", "Egypt have equalised late: 1-1.", "Penalty for Cameroon in the last minute..."},
     .you = kCameroon,
     .com = kEgypt,
     .stars = 2,
     .minute = 89,
     .goals_you = 1,
     .goals_com = 1,
     .start = Start::penalty_you,
     .corner_z = 1,
     .com_level = 3,
     .start_text = "Penalty for Cameroon",
     .goals = {{"Win the match."}, {"Win 2:1.", true, 2, 1}, {"Wome scores the penalty.", true, 2, 1, "WOME#3"}},
     .intro = {"WOME#3", "ZAKI"},
     .stadium = "STADE AHMADOU AHIDJO",
     .capacity = 40000,
     .spectators = 40000,
     .taker = "WOME#3",
     .subs = {{"ANGBWA#12", "ATOUBA#2"}, {"MAKOUN#23", "FEUTCHINE#5"}, {"T. EL SAYED", "I. SAID", 1}, {"ZIDAN", "ABOUTRIKA", 1}, {"ABD RABOU", "MOSTAFA", 1}, {"ZAKI", "MIDO", 1}}},
    {.title = "AFRICA CUP 2006 SF",
     .when = "Cairo, 7 February 2006",
     .story = {"The hosts Egypt against Senegal.", "Niang has made it 1-1.", "Zaki comes on, corner for Egypt..."},
     .you = kEgypt,
     .com = kSenegal,
     .stars = 3,
     .minute = 80,
     .goals_you = 1,
     .goals_com = 1,
     .start = Start::corner_you,
     .corner_z = 1,
     .com_level = 3,
     .start_text = "Corner for Egypt",
     .goals = {{"Win the match."}, {"Win 2:1.", true, 2, 1}, {"Zaki scores the winner.", true, 2, 1, "ZAKI"}},
     .intro = {"ZAKI", "NIANG#9"},
     .stadium = "CAIRO INTERNATIONAL",
     .capacity = 74100,
     .spectators = 74100,
     .subs = {{"ABDELWAHAB", "FATHY"}, {"BARAKAT", "MOSTAFA"}, {"ZAKI", "MIDO"}, {"KAMARA#15", "CAMARA#8", 1}}},
    {.title = "WC PLAY-OFF 2005",
     .when = "Sydney, 16 November 2005",
     .story = {"Uruguay won the first leg 1-0.", "Second half, still 0-0 in Sydney.", "Australia kick off..."},
     .you = kAustralia,
     .com = kUruguay,
     .stars = 2,
     .minute = 46,
     .goals_you = 0,
     .goals_com = 0,
     .start = Start::kick_off_you,
     .corner_z = 1,
     .com_level = 3,
     .start_text = "Kick-off for Australia",
     .goals = {{"Win the match."}, {"Win 1:0.", true, 1, 0}, {"Bresciano scores the only goal.", true, 1, 0, "BRESCIANO#7"}},
     .intro = {"BRESCIANO#7", "RECOBA#7"},
     .stadium = "TELSTRA STADIUM",
     .capacity = 83500,
     .spectators = 82698,
     .subs = {{"SCHWARZER#11", "KALAC#0"}, {"KEWELL#13", "POPOVIC#1"}, {"CHIPPERFIELD#14", "MOORE#2"}, {"CULINA#18", "SKOKO#5"}, {"GRELLA#17", "ALOISI#10"}, {"DIOGO#12", "ZALAYETA#8", 1}, {"REGUEIRO#24", "FORLAN#9", 1}}},
    {.title = "EURO 2008 GROUP A",
     .when = "Geneva, 15 June 2008",
     .story = {"The winner reaches the quarter-finals.", "Koller and Plasil: 2-0 for the Czechs.", "Turkey kick off..."},
     .you = kTurkey,
     .com = kCzech,
     .stars = 4,
     .minute = 70,
     .goals_you = 0,
     .goals_com = 2,
     .start = Start::kick_off_you,
     .corner_z = 1,
     .com_level = 3,
     .start_text = "Kick-off for Turkey",
     .goals = {{"Win the match."}, {"Win 3:2.", true, 3, 2}, {"Nihat scores all your goals.", false, 0, 0, "KAHVECI#10"}},
     .intro = {"KAHVECI#10", "KOLLER#9"},
     .stadium = "STADE DE GENEVE",
     .capacity = 30084,
     .spectators = 29016,
     .subs = {{"DEMIREL#11", "RECBER#0"}, {"SANLI#15", "SUKUR#9"}, {"POLAK#20", "POBORSKY#5", 1}, {"JAROLIM#21", "NEDVED#7", 1}, {"PLASIL#13", "ROSICKY#8", 1}, {"SIONKO#14", "BAROS#10", 1}}},
    {.title = "AFRICA CUP 2008 FINAL",
     .when = "Accra, 10 February 2008",
     .story = {"Egypt defend their title against Cameroon.", "70 minutes played, no goals yet.", "Corner for Egypt..."},
     .you = kEgypt,
     .com = kCameroon,
     .stars = 3,
     .minute = 70,
     .goals_you = 0,
     .goals_com = 0,
     .start = Start::corner_you,
     .corner_z = 1,
     .com_level = 3,
     .start_text = "Corner for Egypt",
     .goals = {{"Win the match."}, {"Win 1:0.", true, 1, 0}, {"Aboutrika scores the only goal.", true, 1, 0, "ABOUTRIKA"}},
     .intro = {"ABOUTRIKA", "ETO'O#8"},
     .final = true,
     .stadium = "OHENE DJAN STADIUM",
     .capacity = 40000,
     .spectators = 35500,
     .subs = {{"H. SAID", "I. SAID"}, {"MOAWAD", "MOSTAFA"}, {"ABD RABOU", "SHAWKY"}, {"ZAKI", "MIDO"}, {"ZIDAN", "MOTEAB"}, {"KAMENI#11", "HAMIDOU#0", 1}, {"TCHATO#17", "SONG#1", 1}, {"GEREMI#22", "FEUTCHINE#5", 1}, {"MBAMI#26", "NDIEFI#9", 1}}},
    {.title = "WORLD CUP 2006 R16",
     .when = "Kaiserslautern, 26 June 2006",
     .story = {"Italy against Australia in the last 16.", "Materazzi sent off, 0-0 in stoppage time.", "Grosso is brought down: penalty!"},
     .you = kItaly,
     .com = kAustralia,
     .stars = 2,
     .minute = 89,
     .goals_you = 0,
     .goals_com = 0,
     .start = Start::penalty_you,
     .corner_z = 1,
     .com_level = 3,
     .start_text = "Penalty for Italy",
     .sent_off_you = 1,
     .sent_off_name_you = "MATERAZZI#12",
     .goals = {{"Win the match."}, {"Win 1:0.", true, 1, 0}, {"Totti scores the penalty.", true, 1, 0, "TOTTI#8"}},
     .intro = {"TOTTI#8", "SCHWARZER#11"},
     .stadium = "FRITZ WALTER STADION",
     .capacity = 46000,
     .spectators = 46000,
     .taker = "TOTTI#8",
     .subs = {{"MATERAZZI#12", "NESTA#2"}, {"GROSSO#14", "ZACCARDO#4"}, {"BARZAGLI#17", "VIERI#9"}, {"IAQUINTA#26", "GILARDINO#10"}, {"SCHWARZER#11", "KALAC#0", 1}, {"CHIPPERFIELD#14", "POPOVIC#1", 1}, {"GRELLA#17", "VIDMAR#3", 1}, {"CULINA#18", "SKOKO#5", 1}, {"WILKSHIRE#20", "EMERTON#8", 1}}},
    {.title = "WORLD CUP 2006",
     .when = "Dortmund, 14 June 2006",
     .story = {"The hosts Germany against Poland.", "Sobolewski sent off, still 0-0.", "Free kick for Germany..."},
     .you = kGermany,
     .com = kPoland,
     .stars = 3,
     .minute = 76,
     .goals_you = 0,
     .goals_com = 0,
     .start = Start::free_kick_you,
     .corner_z = 1,
     .com_level = 3,
     .start_text = "Free kick for Germany",
     .sent_off_com = 1,
     .sent_off_name = "SOBOLEWSKI#6",
     .free_kick_distance = 28.0f,
     .goals = {{"Win the match."}, {"Win 1:0.", true, 1, 0}, {"Neuville scores the only goal.", true, 1, 0, "NEUVILLE#23"}},
     .intro = {"NEUVILLE#23", "BORUC#11"},
     .stadium = "WESTFALENSTADION",
     .capacity = 65000,
     .spectators = 65000,
     .taker = "BALLACK#8",
     .subs = {{"ODONKOR#20", "FRIEDRICH#1"}, {"NEUVILLE#23", "PODOLSKI#9"}, {"BORUC#11", "DUDEK#0", 1}, {"BOSACKI#17", "JOP#1", 1}, {"RADOMSKI#13", "LEWANDOWSKI#5", 1}, {"KRZYNOWEK#14", "KOSOWSKI#7", 1}}},
    {.title = "EURO 2004 GROUP A",
     .when = "Porto, 12 June 2004",
     .story = {"The hosts Portugal open the EURO against Greece.", "Karagounis has Greece 1-0 up.", "Penalty for Greece..."},
     .you = kGreece,
     .com = kPortugal,
     .stars = 2,
     .minute = 51,
     .goals_you = 1,
     .goals_com = 0,
     .start = Start::penalty_you,
     .corner_z = 1,
     .com_level = 3,
     .start_text = "Penalty for Greece",
     .goals = {{"Win the match."}, {"Win 2:1.", true, 2, 1}, {"Basinas scores the penalty.", true, 2, 1, "BASINAS#1"}},
     .intro = {"BASINAS#1", "FIGO#7"},
     .stadium = "ESTADIO DO DRAGAO",
     .capacity = 50033,
     .spectators = 48761,
     .taker = "BASINAS#1",
     .subs = {{"FYSSAS#21", "KYRGIAKOS#2"}, {"DELLAS#20", "GOUMAS#3"}, {"KAPSIS#16", "KARAGOUNIS#8"}, {"MANICHE#17", "TIAGO#6", 1}}},
    {.title = "EURO 2004 QF",
     .when = "Lisbon, 25 June 2004",
     .story = {"Greece against the holders France.", "An hour played, no goals yet.", "Greece win a corner..."},
     .you = kGreece,
     .com = kFrance,
     .stars = 3,
     .minute = 63,
     .goals_you = 0,
     .goals_com = 0,
     .start = Start::corner_you,
     .corner_z = 1,
     .com_level = 3,
     .start_text = "Corner for Greece",
     .goals = {{"Win the match."}, {"Win 1:0.", true, 1, 0}, {"Charisteas scores the only goal.", true, 1, 0, "CHARISTEAS#10"}},
     .intro = {"CHARISTEAS#10", "ZIDANE#8"},
     .stadium = "ESTADIO JOSE ALVALADE",
     .capacity = 50095,
     .spectators = 45390,
     .taker = "ZAGORAKIS#4",
     .subs = {{"DELLAS#20", "KYRGIAKOS#2"}, {"KAPSIS#16", "GOUMAS#3"}, {"FYSSAS#21", "GIANNAKOPOULOS#6"}, {"LAKIS#13", "VRYZAS#9"}}},
    {.title = "WORLD CUP 2006 R16",
     .when = "Stuttgart, 25 June 2006",
     .story = {"England against Ecuador in the last 16.", "An hour played, no goals yet.", "Free kick for England, 25 metres out..."},
     .you = kEngland,
     .com = kEcuador,
     .stars = 2,
     .minute = 59,
     .goals_you = 0,
     .goals_com = 0,
     .start = Start::free_kick_you,
     .corner_z = 1,
     .com_level = 3,
     .start_text = "Free kick for England",
     .free_kick_distance = 25.0f,
     .goals = {{"Win the match."}, {"Win 1:0.", true, 1, 0}, {"Beckham scores the only goal.", true, 1, 0, "BECKHAM#7"}},
     .intro = {"BECKHAM#7", "DELGADO#14"},
     .stadium = "GOTTLIEB DAIMLER STADION",
     .capacity = 52000,
     .spectators = 52000,
     .taker = "BECKHAM#7",
     .subs = {{"HARGREAVES#13", "NEVILLE#1"}, {"CARRICK#22", "OWEN#10"}, {"MORA#11", "VILLAFUERTE#0", 1}, {"HURTADO#16", "GUAGUA#1", 1}, {"VALENCIA#20", "AMBROSSI#3", 1}, {"MENDEZ#21", "SARITAMA#7", 1}, {"TENORIO#27", "CAICEDO#9", 1}, {"DELGADO#14", "KAVIEDES#10", 1}}},
    {.title = "EURO 2008 SF",
     .when = "Basel, 25 June 2008",
     .story = {"Germany against Turkey for a place in the final.", "Turkey have just made it 2-2.", "Germany kick off..."},
     .you = kGermany,
     .com = kTurkey,
     .stars = 5,
     .minute = 85,
     .goals_you = 2,
     .goals_com = 2,
     .start = Start::kick_off_you,
     .corner_z = 1,
     .com_level = 3,
     .start_text = "Kick-off for Germany",
     .goals = {{"Win the match."}, {"Win 3:2.", true, 3, 2}, {"Lahm scores the winner.", true, 3, 2, "LAHM#3"}},
     .intro = {"LAHM#3", "RECBER#0"},
     .stadium = "ST. JAKOB-PARK",
     .capacity = 42500,
     .spectators = 39374,
     .subs = {{"HITZLSPERGER#21", "SCHNEIDER#6"}, {"KARADENIZ#13", "SUKUR#9", 1}}},
    {.title = "WORLD CUP 2006 R16",
     .when = "Hanover, 27 June 2006",
     .story = {"Young Spain against Zidane's France.", "Villa and Ribery: 1-1.", "Free kick for France..."},
     .you = kFrance,
     .com = kSpain,
     .stars = 3,
     .minute = 75,
     .goals_you = 1,
     .goals_com = 1,
     .start = Start::free_kick_you,
     .corner_z = -1,
     .com_level = 3,
     .start_text = "Free kick for France",
     .free_kick_distance = 30.0f,
     .goals = {{"Win the match."}, {"Win 3:1.", true, 3, 1}, {"Zidane scores a goal.", false, 0, 0, "ZIDANE#8", true}},
     .intro = {"ZIDANE#8", "TORRES#10"},
     .stadium = "NIEDERSACHSENSTADION",
     .capacity = 43000,
     .spectators = 43000,
     .taker = "ZIDANE#8",
     .subs = {{"GOVOU#26", "MALOUDA#7"}, {"PABLO#16", "JUANITO#1", 1}, {"RAMOS#12", "SALGADO#4", 1}, {"ALONSO#13", "ALBELDA#5", 1}, {"JOAQUIN#21", "VICENTE#7", 1}, {"GARCIA#14", "RAUL#9", 1}}},
};
constexpr int kCount = static_cast<int>(sizeof kScenarios / sizeof kScenarios[0]);

enum class Phase { off, list, starting, playing, result };

bool g_on = false;
Phase g_phase = Phase::off;
int g_cursor = 0;   // the list's
int g_chosen = -1;  // the scenario set up (its places), -1 none
std::map<int, unsigned> g_progress;  // a scenario's number (1 on): its goals reached (bit k the k-th)
std::string g_file;
u32 g_screen_due = 0;
u32 g_screen_before = 0;
u32 g_table_frames = 0;  // since the table came
bool g_after_restart = false;  // the run made anew to play at once
// The match.
int g_step = 0;  // 0 the walk-on, 1 the half turned, 2 under way
struct Result {
  int you = 0, com = 0;
  unsigned reached = 0, before = 0;  // its goals reached in this match, and before it
} g_result;
// The person's side's goals in the match (from the scenario's minute): their
// scorers' names; goals counted, a goal's scorer still to be read (the
// match's +0x8C is his as the goal's state, 13, runs).
std::vector<std::string> g_scorers;
std::vector<int> g_scorer_numbers;  // theirs in the squad (squad_number)
int g_goals_seen[2] = {0, 0}, g_scorers_due[2] = {0, 0};
bool g_intro_done = false;   // the opening's close-ups shown
bool g_cover = false;        // the picture black until the set piece is set up (cover_due)
int g_cover_frames = 0;      // its frames in the set piece's state
int g_cover_fade = 0;        // then its fade's frames left (kCoverFade)
constexpr int kCoverFade = 16;
bool g_skip_walk_on = false; // the walk-on left out: the kick-off's entry as after it (walk_on_skipped)
constexpr int kCoverInto = 3;
bool g_lined_up = false;  // the scenario's line-up made (line_up)
bool g_quick_out = false;
// The state's timer run on this frame (not while the match-ups still show:
// a free kick's foul state is there before them).
u32 g_last_timer = 0;
u32 g_half_left = 0;  // the half's frames left at the scenario's minute
bool g_ticking = false;

bool free_kick(Start start) { return start == Start::free_kick_you || start == Start::free_kick_com; }
// The picture black from the match's very first frame (its camera's comes
// before our first look at the match: cover_due) when a set piece is set up.
void cover_from_start() {
  const Start start = kScenarios[g_chosen].start;
  g_cover = start != Start::kick_off_you && start != Start::kick_off_com;
  g_cover_frames = 0, g_cover_fade = 0;
}    // the scenario's ball out (a corner): its wait cut short

int goal_count(const Scenario& s) {
  int n = 0;
  for (const Goal& g : s.goals) n += g.text ? 1 : 0;
  return n;
}
unsigned all_goals(const Scenario& s) { return (1u << goal_count(s)) - 1u; }
unsigned progress_of(int i) {
  const auto it = g_progress.find(i + 1);
  return it == g_progress.end() ? 0u : it->second & all_goals(kScenarios[i]);
}
int percent_of(int i) {
  const int n = goal_count(kScenarios[i]);
  return n ? std::popcount(progress_of(i)) * 100 / n : 0;
}
// "1/3", in the colour of the goals reached: none white, then bronze,
// silver, gold (all).
std::string goals_text(unsigned reached, int all) {
  const int n = std::popcount(reached);
  const char* colour = n <= 0 ? kWhite : n >= all ? kMedalText : n * 3 >= all * 2 ? kSilverText : kBronzeText;
  return std::string(colour) + std::to_string(n) + "/" + std::to_string(all);
}
int percent_all() {
  int sum = 0;
  for (int i = 0; i < kCount; ++i) sum += percent_of(i);
  return sum / kCount;
}

void save() {
  if (g_file.empty()) return;
  std::string text = "# SCENARIOS: the goals reached in each scenario (s<number> = bits: 1 its first goal, 2 the second, 4 the third).\n";
  for (const auto& [n, bits] : g_progress) text += "s" + std::to_string(n) + " = " + std::to_string(bits) + "\n";
  const std::filesystem::path path = os::utf8_path(g_file), temp = os::utf8_path(g_file + ".new");
  bool written = false;
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    written = out && out.write(text.data(), static_cast<std::streamsize>(text.size())) && out.flush();
  }
  if (written) {
    std::error_code error;
    std::filesystem::rename(temp, path, error);
    if (!error) return;
  }
  std::fprintf(stderr, "[vs4] scenario: progress not saved (%s)\n", g_file.c_str());
}

std::string country_name(const u8* base, int team) {
  const u32 countries = ppc::load_be<u32>(base + kCountries);
  if (!countries || team < 0 || team >= 128) return "?";
  const char* n = reinterpret_cast<const char*>(base + countries + static_cast<u32>(team) * kCountrySize + kCountryName);
  std::string s(n, strnlen(n, 22));
  for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return s;
}

// Whether `name` (a record's: "\ddd" a character) has `part` in it, case
// left aside.
// A player's place in his team's squad (his record's +0x14 >> 2; the
// indexes of names_wm2006.toml), whatever his name (the game's own names,
// edited data off, differ: v1.5 round 24).
int squad_number(const u8* base, u32 record) { return record ? (base[record + 0x14] >> 2) & 0x3F : -1; }

bool contains(std::string name, std::string part) {
  for (char& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  for (char& c : part) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return !part.empty() && name.find(part) != std::string::npos;
}

// The 22 on the pitch (r13-0x998; 0-10 the first side): a player's squad
// place at +0x1630, its record (+8: the name first, 0x14 bytes).
constexpr u32 kPitchPlayers = kR13 - 0x998, kPlayerPlace = 0x1630, kScorerAt = 0x8C;
std::string record_name(const u8* base, u32 record) {
  if (!record) return "";
  return std::string(reinterpret_cast<const char*>(base + record), strnlen(reinterpret_cast<const char*>(base + record), 0x14));
}

// A player as a scenario names him: "NAME#n", n his place in the squad
// (squad_number), or a part of his name only (as the records have it).
// (The new teams, teams.h: their places in the game's order of positions,
// not new_teams.h's; their names always theirs: named only.)
bool is_player(const u8* base, u32 record, const char* spec) {
  if (!record || !spec) return false;
  const std::string s = spec;
  if (const auto hash = s.find('#'); hash != std::string::npos) return squad_number(base, record) == std::atoi(s.c_str() + hash + 1);
  return contains(record_name(base, record), s);
}
u32 pitch_record(const u8* base, u32 slot, u32* info_out = nullptr) {
  const u32 players = ppc::load_be<u32>(base + kPitchPlayers);
  if (!players || slot >= 22) return 0;
  const u32 player = ppc::load_be<u32>(base + players + 4 * slot);
  const u32 info = player ? ppc::load_be<u32>(base + player + kPlayerPlace) : 0;
  if (info_out) *info_out = info;
  return info ? ppc::load_be<u32>(base + info + 8) : 0;
}
// A side's set pieces' takers (fn_800DEB6C chooses them, as each set piece
// is set up): the side's word at r13-0x568, its bytes from +0xC a player's
// number in the team (his record's +0x14 >> 2): +0xD the penalty's, +0xE and
// +0xF the corners' (seen: Greece's 07 07, Seitaridis; +0xC the captain's,
// +0x10 to +0x13 the free kicks', seen in round 24: Karagounis put in all
// four took it). The scenario's put in: the
// player on the pitch whose name has `name`.
constexpr u32 kTakers = kR13 - 0x568;
int taking_side(const Scenario& s) {
  return s.start == Start::corner_com || s.start == Start::free_kick_com || s.start == Start::penalty_com || s.start == Start::kick_off_com;
}
void set_taker(u8* base, int side, Start start, const char* name) {
  const u32 takers = ppc::load_be<u32>(base + kTakers + 4u * static_cast<u32>(side));
  if (!takers) return;
  for (u32 slot = static_cast<u32>(side) * 11; slot < static_cast<u32>(side) * 11 + 11; ++slot) {
    const u32 record = pitch_record(base, slot);
    if (!is_player(base, record, name)) continue;
    const u8 id = static_cast<u8>((base[record + 0x14] >> 2) & 0x3F);
    if (start == Start::corner_you || start == Start::corner_com) base[takers + 0xE] = base[takers + 0xF] = id;
    if (start == Start::penalty_you || start == Start::penalty_com) base[takers + 0xD] = id;
    if (start == Start::free_kick_you || start == Start::free_kick_com) for (u32 i = 0x10; i < 0x14; ++i) base[takers + i] = id;
    return;
  }
  std::fprintf(stderr, "[vs4] scenario: no taker %s on the pitch\n", name);
}

// The goal's scorer (the match block's +0x8C, a place on the pitch).
std::string scorer_name(const u8* base) {
  const u32 block = ppc::load_be<u32>(base + kBlock);
  return block ? record_name(base, pitch_record(base, base[block + kScorerAt])) : "";
}

// The scenario's teams in the league's two places: the person's first.
void put_places(u8* base, const Scenario& s) {
  const u32 league = ppc::load_be<u32>(base + kLeagueRecord);
  const u32 places = league ? ppc::load_be<u32>(base + league + kPlaces) : 0;
  if (!places) return;
  for (u32 k = 0; k < 2; ++k) {
    const u32 p = places + k * kPlaceSize;
    const bool com = k == 1;
    ppc::store_be<u32>(base + p + kPlaceChoice, 0);
    ppc::store_be<u32>(base + p + kPlaceCom, com ? 1 : 0);
    ppc::store_be<u32>(base + p + kPlaceTeam, static_cast<u32>(com ? s.com : s.you));
    ppc::store_be<u32>(base + p + kPlaceAiKind, kAiCom);
    ppc::store_be<u32>(base + p + kPlaceAiLevel, com ? static_cast<u32>(std::clamp(s.com_level, 0, 4)) : 0);
    std::memset(base + p + kPlaceAiName, 0, 0xC);
    if (com) {
      const std::string name = "COM LEVEL " + std::to_string(std::clamp(s.com_level, 0, 4));
      std::memcpy(base + p + kPlaceAiName, name.data(), name.size());
    }
  }
}

// The buttons of both players, taken from the table.
void take_buttons(u8* base, u16* buttons, u16* lever) {
  *buttons = 0, *lever = 0;
  for (u32 p = 0; p < 2; ++p) {
    const u32 at = kPressed + 0x14u * p;
    *buttons |= ppc::load_be<u16>(base + at);
    *lever |= ppc::load_be<u16>(base + at + 8) | ppc::load_be<u16>(base + at + 0xA);
    ppc::store_be<u16>(base + at, 0);
    ppc::store_be<u16>(base + at + 8, 0);
    ppc::store_be<u16>(base + at + 0xA, 0);
  }
}

void hold_table(u8* base) {
  if (const auto t = static_cast<s32>(ppc::load_be<u32>(base + kScreenTimer)); t > 0 && t < 0x7FFF0000)
    ppc::store_be<u32>(base + kScreenTimer, static_cast<u32>(t + 1));
  if (const u32 league = ppc::load_be<u32>(base + kLeagueRecord))
    ppc::store_be<u32>(base + league + kTableShown, ppc::load_be<u32>(base + kFrameCount));
}

// A half's frames as the game times it (8006C37C): the TIME SET of the
// match's kind, or the fifth for kind 2.
s32 half_frames(const u8* base) {
  const u32 match = ppc::load_be<u32>(base + kMatch), settings = ppc::load_be<u32>(base + kSettings);
  if (!match || !settings) return 0;
  const int kind = static_cast<gekko::s8>(base[match + kKind]);
  const int set = kind == 2 ? 5 : static_cast<gekko::s8>(base[settings + 8 + static_cast<u32>(kind)]);
  return static_cast<s32>(ppc::load_be<u32>(base + kMatchTimes + 4u * static_cast<u32>(std::clamp(set, 0, 10))));
}

void store_float(u8* base, u32 at, float f) {
  u32 bits;
  std::memcpy(&bits, &f, 4);
  ppc::store_be<u32>(base + at, bits);
}

// The set piece's states (kPiece +0).
constexpr u32 kCornerPiece = 9, kFreeKickPiece = 10, kPenaltyPiece = 11;
constexpr float kPenaltySpot = 11.0f;

// A set piece for `taker` put in as the game does it after a ball out or a
// replay: the ball's out record (the other side touched it last), the set
// piece's record (its kind, the sides, the spot), then the ball-out state
// (6), whose update sets the players up and asks for the piece's state.
void put_piece(u8* base, u32 kind, int taker, int z_side, float distance) {
  const u32 ball = ppc::load_be<u32>(base + kBall), piece = ppc::load_be<u32>(base + kPiece);
  if (!ball || !piece) return;
  const int other = taker ^ 1;
  // The end the taker attacks: side 0 towards +x in the first half.
  const bool second = ppc::load_be<u32>(base + kFlags) & kSecondHalf;
  const float end = ((taker == 0) != second) ? 1.0f : -1.0f;
  const float z = static_cast<float>(z_side);
  float x = kGoalLineX, spot_z = z * kCornerZ, out_x = kGoalLineX + 0.23f, out_z = z * 12.8f;
  if (kind == kFreeKickPiece) x = out_x = kGoalLineX - distance, spot_z = out_z = z * 6.0f;
  if (kind == kPenaltyPiece) x = out_x = kGoalLineX - kPenaltySpot, spot_z = out_z = 0.0f;
  base[ball + 0x78C] = 1;
  base[ball + 0x78D] = static_cast<u8>(other);
  base[ball + 0x78E] = static_cast<u8>(other * 11 + 4);
  base[ball + 0x78F] = 0xFF;
  ppc::store_be<u32>(base + ball + 0x790, 0x78);
  store_float(base, ball + 0x794, end * out_x);
  store_float(base, ball + 0x798, 0.12f);
  store_float(base, ball + 0x79C, out_z);
  base[ball + 0x7A0] = 1;
  ppc::store_be<u32>(base + piece + 0, kind);
  base[piece + 4] = static_cast<u8>(taker);
  base[piece + 5] = static_cast<u8>(other);
  base[piece + 6] = 0xFE;
  base[piece + 7] = 0;
  store_float(base, piece + 8, end * x);
  store_float(base, piece + 0xC, 0.0f);
  store_float(base, piece + 0x10, spot_z);
  ppc::store_be<u32>(base + kPlayRequest, kBallOutState);
  std::fprintf(stderr, "[vs4] scenario: set piece %u for side %d (x %.1f, z %.1f)\n", kind, taker, end * x, spot_z);
}

// A free kick or a penalty for `taker`: a foul as the game's own (the foul
// state, 5, asked for): the match block's +0x68 the side fouled (its entry
// gives it the set piece), +0x163 the player fouled, no card (+0x166), the
// foul's spot at the set piece's +0x50 (x, y, z: in the penalty area a
// penalty, fn_800EEDC0), the ball put there.
constexpr u32 kFoulState = 5;
void put_foul(u8* base, int taker, float x_from_goal, float z) {
  const u32 block = ppc::load_be<u32>(base + kBlock), piece = ppc::load_be<u32>(base + kPiece),
            ball = ppc::load_be<u32>(base + kBall);
  if (!block || !piece || !ball) return;
  const bool second = ppc::load_be<u32>(base + kFlags) & kSecondHalf;
  const float end = ((taker == 0) != second) ? 1.0f : -1.0f;
  const float x = end * (kGoalLineX - x_from_goal);
  ppc::store_be<u32>(base + block + 0x68, static_cast<u32>(taker));
  ppc::store_be<u32>(base + block + 0x6C, static_cast<u32>(taker ^ 1));
  base[block + 0x161] = static_cast<u8>(taker ^ 1);
  base[block + 0x162] = static_cast<u8>((taker ^ 1) * 11 + 4);
  base[block + 0x163] = static_cast<u8>(taker * 11 + 9);
  base[block + 0x164] = 0;
  base[block + 0x166] = 0;
  store_float(base, piece + 0x50, x);
  store_float(base, piece + 0x54, 0.0f);
  store_float(base, piece + 0x58, z);
  ppc::store_be<u32>(base + kPlayRequest, kFoulState);
  std::fprintf(stderr, "[vs4] scenario: foul on side %d (x %.1f, z %.1f)\n", taker, x, z);
}

// Players sent off before the minute: the game's own sending-off (its card
// routine fn_80073A70, as a foul's end calls it: the match block's +0x161
// the fouling side, +0x162 his slot (side * 11 + n), +0x166 the card, 2 a
// red one): his card, the side's count (+0x75C), its places for ten.
// The scenario's line-up (subs): as the pre-match line-up makes a change
// (patches.cpp swap_rows: the starter's info +1 the newcomer's place in the
// squads' infos, then fn_80190C60 with the side, the starter's place and 1,
// not counted), before the match's first state.
constexpr u32 kSquadInfos = 0x80617478, kSquadSide = 0x21, kOnPitch = 0x80;
int squad_place(const u8* base, int side, const char* name) {
  for (int k = 0; k < static_cast<int>(kSquadSide); ++k) {
    const u32 place = static_cast<u32>(side) * kSquadSide + static_cast<u32>(k);
    const u32 info = ppc::load_be<u32>(base + kSquadInfos + 4 * place);
    if (info && is_player(base, ppc::load_be<u32>(base + info + 8), name)) return static_cast<int>(place);
  }
  return -1;
}
void line_up(::ppc::Context& ctx, u8* base, const Scenario& s) {
  for (const Sub& sub : s.subs) {
    if (!sub.in || !sub.out) continue;
    for (int side = sub.side; side == sub.side; ++side) {
      const int in = squad_place(base, side, sub.in), out = squad_place(base, side, sub.out);
      if (in < 0 || out < 0) continue;
      const u32 info_in = ppc::load_be<u32>(base + kSquadInfos + 4u * static_cast<u32>(in));
      const u32 info_out = ppc::load_be<u32>(base + kSquadInfos + 4u * static_cast<u32>(out));
      if ((base[info_in + 0xC] & kOnPitch) || !(base[info_out + 0xC] & kOnPitch)) break;
      base[info_out + 1] = static_cast<u8>(in);
      const ::ppc::Context saved = ctx;
      ctx.gpr[3] = static_cast<u32>(side);
      ctx.gpr[4] = static_cast<u32>(out);
      ctx.gpr[5] = 1;
      ctx.lr = 0;
      guest::fn_80190C60(ctx, base);
      ctx = saved;
      std::fprintf(stderr, "[vs4] scenario: line-up, %s for %s\n", sub.in, sub.out);
      break;
    }
  }
}

void send_off(::ppc::Context& ctx, u8* base, int side, int count, const char* name = nullptr) {
  const u32 block = ppc::load_be<u32>(base + kBlock);
  if (!block || count <= 0) return;
  int named = -1;
  if (name)
    for (int n = 0; n < 11; ++n)
      if (is_player(base, pitch_record(base, static_cast<u32>(side * 11 + n)), name)) named = n;
  // (the named first, then the starters' last but one onwards, not the
  // goalkeeper)
  std::vector<int> places;
  if (named >= 0) places.push_back(named);
  for (int n = 9; n > 0; --n)
    if (n != named) places.push_back(n);
  for (int k = 0; k < std::min(count, 4); ++k) {
    const int n = places[static_cast<std::size_t>(k)];
    const u8 kept[3] = {base[block + 0x161], base[block + 0x162], base[block + 0x165]};
    base[block + 0x161] = static_cast<u8>(side);
    base[block + 0x162] = static_cast<u8>(side * 11 + n);
    base[block + 0x166] = 2;
    const ::ppc::Context saved = ctx;
    ctx.lr = 0;
    guest::fn_80073A70(ctx, base);
    ctx = saved;
    base[block + 0x161] = kept[0], base[block + 0x162] = kept[1], base[block + 0x165] = kept[2];
    base[block + 0x166] = 0;
    std::fprintf(stderr, "[vs4] scenario: side %d's player %d sent off\n", side, n);
  }
}

// A test of the starts (VS4E_SCN_TEST: corner, corner_com, free_kick,
// free_kick_com, penalty, penalty_com, kick_off_com; ",red" sends one of
// each side off, ",lead" gives the person's side 5 goals: a win).
Scenario tested(Scenario s) {
  const char* v = std::getenv("VS4E_SCN_TEST");
  if (!v || !*v) return s;
  const std::string t = v;
  const std::pair<const char*, Start> kinds[] = {{"corner_com", Start::corner_com}, {"free_kick_com", Start::free_kick_com},
                                                 {"penalty_com", Start::penalty_com}, {"kick_off_com", Start::kick_off_com},
                                                 {"corner", Start::corner_you}, {"free_kick", Start::free_kick_you},
                                                 {"penalty", Start::penalty_you}, {"kick_off", Start::kick_off_you}};
  for (const auto& [name, start] : kinds)
    if (t.rfind(name, 0) == 0) {
      s.start = start;
      break;
    }
  if (t.find(",red") != std::string::npos) s.sent_off_you = s.sent_off_com = 1;
  if (t.find(",lead") != std::string::npos) s.goals_you = 5;
  return s;
}

std::string stars(int n) {
  std::string s;
  for (int i = 0; i < 5; ++i) s += i < n ? "*" : " ";
  return s;
}

// Our texts: a slot of 0x40 bytes each, filled anew each layout (RANDOM
// SELECTION's memory: never both at once).
constexpr u32 kTextSlot = 0x40;
u32 g_next_text = 0;
u32 text(u8* base, const std::string& s) {
  if (g_next_text + kTextSlot > vs4_menus::kRandomMemory) g_next_text = 0;
  const u32 at = vs4_menus::kRandomText + g_next_text;
  g_next_text += kTextSlot;
  std::memset(base + at, 0, kTextSlot);
  std::memcpy(base + at, s.data(), std::min<std::size_t>(s.size(), kTextSlot - 1));
  return at;
}

}  // namespace

void choose(bool on) {
  g_on = on;
  g_phase = Phase::off;  // the list once the league's mode runs (leave() keeps it on till then)
  g_chosen = -1;
  g_screen_due = 0;
  g_after_restart = false;
}

bool on() { return g_on; }

bool active() { return g_on && (g_phase == Phase::starting || g_phase == Phase::playing) && g_chosen >= 0; }

void set_user_dir(const std::string& user_dir) {
  if (!g_file.empty()) return;
  g_file = user_dir + "/scenarios_vs4.toml";
  std::ifstream in(os::utf8_path(g_file), std::ios::binary);
  std::string s;
  while (std::getline(in, s)) {
    // "s<n> = <bits>"; 1.5's first test versions: "cleared = [n, ...]" (a win: the first goal).
    std::smatch m;
    if (std::regex_search(s, m, std::regex(R"(^\s*s(\d+)\s*=\s*(\d+))"))) {
      const int n = std::stoi(m[1].str());
      if (n >= 1 && n <= kCount) g_progress[n] |= static_cast<unsigned>(std::stoul(m[2].str())) & all_goals(kScenarios[n - 1]);
    } else if (s.rfind("cleared", 0) == 0) {
      static const std::regex number(R"(\d+)");
      for (std::sregex_iterator i(s.begin(), s.end(), number), e; i != e; ++i) {
        const int n = std::stoi(i->str());
        if (n >= 1 && n <= kCount) g_progress[n] |= 1u;
      }
    }
  }
}

bool frame(u8* base) {
  if (!g_on) return false;
  if (g_phase == Phase::off) g_phase = Phase::list;
  const u32 screen = ppc::load_be<u32>(base + kScreen);
  const u32 before = g_screen_before;
  g_screen_before = screen;
  if (screen == kTeamChoiceScreen) {
    // Not shown: the scenario's places, on to the table.
    if (before != kTeamChoiceScreen) {
      put_places(base, kScenarios[std::clamp(g_cursor, 0, kCount - 1)]);
      g_screen_due = kTableScreen;
    }
    // Its buttons none meanwhile.
    u16 b, l;
    take_buttons(base, &b, &l);
    return false;
  }
  if (screen == kEndScreen && before == kGameScreen && g_phase == Phase::playing && g_chosen >= 0) {
    // The match's end: its result.
    const u32 match = ppc::load_be<u32>(base + kMatch);
    if (match) {
      g_result.you = static_cast<gekko::s16>(ppc::load_be<u16>(base + match + kGoals));
      g_result.com = static_cast<gekko::s16>(ppc::load_be<u16>(base + match + kSide + kGoals));
    }
    const Scenario& s = kScenarios[g_chosen];
    const bool win = g_result.you > g_result.com;
    g_result.before = progress_of(g_chosen);
    g_result.reached = 0;
    for (int k = 0; k < goal_count(s); ++k) {
      const Goal& g = s.goals[k];
      bool ok = win && (!g.exact || (g_result.you == g.you && g_result.com == g.com));
      if (ok && g.scorer) {
        ok = !g_scorers.empty();
        const std::string spec = g.scorer;
        const auto hash = spec.find('#');
        bool all = true, one = false;
        for (std::size_t n = 0; n < g_scorers.size(); ++n) {
          const bool his = hash != std::string::npos ? g_scorer_numbers[n] == std::atoi(spec.c_str() + hash + 1) : contains(g_scorers[n], spec);
          all = all && his, one = one || his;
        }
        ok = ok && (g.any ? one : all);
      }
      if (ok) g_result.reached |= 1u << k;
    }
    if (g_result.reached & ~g_result.before) {
      g_progress[g_chosen + 1] = g_result.before | g_result.reached;
      save();
    }
    std::string scorers;
    for (const std::string& name : g_scorers) scorers += (scorers.empty() ? "" : ", ") + name;
    std::fprintf(stderr, "[vs4] scenario %d: %d:%d (scorers: %s), goals reached %u (before %u), %d %%\n", g_chosen + 1, g_result.you,
                 g_result.com, scorers.c_str(), g_result.reached, g_result.before, percent_of(g_chosen));
    g_phase = Phase::result;
  }
  if (screen != kTableScreen) return false;
  hold_table(base);
  u16 buttons, lever;
  take_buttons(base, &buttons, &lever);
  // As the result comes, no button for 1.5 s (one pressed to get through the
  // match's end would play it again at once).
  g_table_frames = before == kTableScreen ? g_table_frames + 1 : 0;
  if (g_phase == Phase::result && g_table_frames < 90) buttons = lever = 0;
  switch (g_phase) {
    case Phase::list:
      if (lever & (kUp | kDown)) g_cursor = (g_cursor + ((lever & kDown) ? 1 : kCount - 1)) % kCount;
      if (buttons & kPass) {
        g_chosen = g_cursor;
        put_places(base, kScenarios[g_chosen]);
        g_phase = Phase::starting;
        cover_from_start();
        std::fprintf(stderr, "[vs4] scenario %d: %s\n", g_chosen + 1, kScenarios[g_chosen].title);
      } else if (buttons & kShot) {
        ppc::store_be<u32>(base + kNextMode, kStartMenu);
        std::fprintf(stderr, "[vs4] scenario: back to the main menu\n");
      }
      break;
    case Phase::result:
      // The table is played: a new run first (the league's first screen).
      if (buttons & kPass) {
        g_after_restart = true;
        g_phase = Phase::list;
        g_screen_due = kLeagueTopScreen;
      } else if (buttons & kShot) {
        g_after_restart = false;
        g_phase = Phase::list;
        g_screen_due = kLeagueTopScreen;
      }
      break;
    case Phase::starting:
      return true;
    default:
      break;
  }
  if (g_phase == Phase::list && g_after_restart && g_screen_due == 0) {
    // Played again: at once.
    g_after_restart = false;
    g_chosen = g_cursor;
    put_places(base, kScenarios[g_chosen]);
    g_phase = Phase::starting;
    cover_from_start();
    return true;
  }
  return false;
}

u32 screen_due(u8* base) {
  if (!g_on || !g_screen_due || ppc::load_be<u32>(base + kMode) != kLeague) return 0;
  const u32 s = g_screen_due;
  g_screen_due = 0;
  return s;
}

void leave(u8*) {
  if (g_phase == Phase::off) return;
  g_on = false;
  g_phase = Phase::off;
  g_chosen = -1;
}

void match_frame(::ppc::Context& ctx, u8* base) {
  if (!g_on || g_chosen < 0) return;
  if (ppc::load_be<u32>(base + kScreen) != kGameScreen) return;
  if (g_phase == Phase::starting) {
    g_phase = Phase::playing;
    g_step = 0;
    g_intro_done = false;
    g_lined_up = false;
    g_scorers.clear();
    g_scorer_numbers.clear();
    g_goals_seen[0] = g_goals_seen[1] = 0;
    g_scorers_due[0] = g_scorers_due[1] = 0;
  }
  if (g_phase != Phase::playing) return;
  const Scenario s = tested(kScenarios[g_chosen]);
  const u32 state = ppc::load_be<u32>(base + kPlayState), request = ppc::load_be<u32>(base + kPlayRequest);
  // (VS4E_SCN_TRACE: the match's states and requests as they change, for tests.)
  static const bool trace = std::getenv("VS4E_SCN_TRACE") != nullptr;
  static u32 traced = 0;
  if (trace && (state << 16 | request) != traced) {
    traced = state << 16 | request;
    std::fprintf(stderr, "[scn] state %u req %u frame %u\n", state, request, ppc::load_be<u32>(base + kFrameCount));
  }
  const u32 match = ppc::load_be<u32>(base + kMatch);
  if (!match) return;
  // The walk-on (its circle or the teams' pictures) left out: on to the
  // kick-off at once, its entry as after the walk-on (walk_on_skipped). The
  // teams are called in the opening's close-ups instead (intro_due).
  bool turn = false;
  // The picture black from the match's first frame (cover_due) when a set
  // piece is set up: its kick-off's not seen.
  if (g_step == 0 && kScenarios[g_chosen].start != Start::kick_off_you && kScenarios[g_chosen].start != Start::kick_off_com)
    g_cover = true, g_cover_frames = 0, g_cover_fade = 0;
  if (g_step == 0 && !g_lined_up) line_up(ctx, base, kScenarios[g_chosen]), g_lined_up = true;
  if (g_step == 0 && (request == kCircleState || request == kVersusState) && state != kCircleState && state != kVersusState) {
    ppc::store_be<u32>(base + kPlayRequest, kKickOffState);
    g_skip_walk_on = true;
    // (Its kick-off's picture not shown: a set piece is set up next.)
    turn = true;
    if (const u32 block = ppc::load_be<u32>(base + kBlock))
      if (base[block + 0x16C] == base[block + 0x16D]) base[block + 0x16C] = 0, base[block + 0x16D] = 1;  // (the walk-on's entry sets them)
    std::fprintf(stderr, "[vs4] scenario: no walk-on\n");
  }
  if (g_step == 0 && (turn || (request == kKickOffState && (state == kCircleState || state == kVersusState)))) {
    // The second half: as its start's end (fn_80070F58) turns it.
    u32 flags = ppc::load_be<u32>(base + kFlags);
    flags = (flags & ~kHalfTurning) | kSecondHalf;
    ppc::store_be<u32>(base + kFlags, flags);
    if (const u32 block = ppc::load_be<u32>(base + kBlock)) {
      ppc::store_be<u32>(base + block + 0x68, static_cast<u32>(static_cast<s32>(static_cast<gekko::s8>(base[block + 0x16D]))));
      ppc::store_be<u32>(base + block + 0x6C, static_cast<u32>(static_cast<s32>(static_cast<gekko::s8>(base[block + 0x16C]))));
      // A kick-off: the side the scenario names (+0x68 kicks off).
      if (s.start == Start::kick_off_you || s.start == Start::kick_off_com) {
        const u32 kicker = s.start == Start::kick_off_com ? 1 : 0;
        ppc::store_be<u32>(base + block + 0x68, kicker);
        ppc::store_be<u32>(base + block + 0x6C, kicker ^ 1);
      }
    }
    base[match + kPhase] = kSecondHalfPhase;
    const int goals[2] = {s.goals_you, s.goals_com};
    for (u32 side = 0; side < 2; ++side) {
      ppc::store_be<u16>(base + match + side * kSide + kGoals, static_cast<u16>(goals[side]));
      ppc::store_be<u16>(base + match + side * kSide + kGoalsToo, static_cast<u16>(goals[side]));
    }
    g_step = 1;
    g_goals_seen[0] = s.goals_you, g_goals_seen[1] = s.goals_com;
    std::fprintf(stderr, "[vs4] scenario: second half, %d:%d\n", s.goals_you, s.goals_com);
  } else if (g_step == 1 && state == kKickOffState) {
    // The kick-off's entry has started the half's time: the minute's.
    const s32 half = half_frames(base);
    const int minute = std::clamp(s.minute, 46, 89);
    if (half > 0) ppc::store_be<u32>(base + kHalfLeft, static_cast<u32>(half * (90 - minute) / 45));
    g_half_left = ppc::load_be<u32>(base + kHalfLeft);
    g_step = 2;
    std::fprintf(stderr, "[vs4] scenario: %d', the half's frames left %d of %d\n", minute, half * (90 - minute) / 45, half);
    for (u32 side = 0; side < 2; ++side) {
      std::string names;
      for (u32 slot = side * 11; slot < side * 11 + 11; ++slot) {
        const u32 record = pitch_record(base, slot);
        names += (names.empty() ? "" : ", ") + record_name(base, record) + "#" + std::to_string(squad_number(base, record));
      }
      std::fprintf(stderr, "[vs4] scenario: side %u on the pitch: %s\n", side, names.c_str());
    }
    send_off(ctx, base, 0, s.sent_off_you, s.sent_off_name_you);
    send_off(ctx, base, 1, s.sent_off_com, s.sent_off_name);
    if (request != kNoRequest) return;
    if (s.taker) set_taker(base, taking_side(s), s.start, s.taker);
    switch (s.start) {
      case Start::corner_you: put_piece(base, kCornerPiece, 0, s.corner_z, 0), g_quick_out = true; break;
      case Start::corner_com: put_piece(base, kCornerPiece, 1, s.corner_z, 0), g_quick_out = true; break;
      case Start::free_kick_you: put_foul(base, 0, s.free_kick_distance, 6.0f * static_cast<float>(s.corner_z)), g_quick_out = true; break;
      case Start::free_kick_com: put_foul(base, 1, s.free_kick_distance, 6.0f * static_cast<float>(s.corner_z)), g_quick_out = true; break;
      case Start::penalty_you: put_foul(base, 0, kPenaltySpot, 0.0f), g_quick_out = true; break;
      case Start::penalty_com: put_foul(base, 1, kPenaltySpot, 0.0f), g_quick_out = true; break;
      default: break;  // a kick-off: the side's (below, at the walk-on's end)
    }
  } else if (g_step >= 2) {
    // The cover kept over the set piece's first frames: its fade (from the
    // picture as it begins) from black.
    // (The clock kept while a free kick's foul state waits for the opening.)
    if (g_quick_out && state == kFoulState && free_kick(s.start)) ppc::store_be<u32>(base + kHalfLeft, g_half_left);
    const u32 timer = ppc::load_be<u32>(base + kStateTimer);
    g_ticking = timer != g_last_timer, g_last_timer = timer;
    if (g_cover && (state == kCornerState || state == kFreeKickState || state == kPenaltyState || (state == kFoulState && free_kick(s.start) && g_ticking)) && ++g_cover_frames > kCoverInto)
      g_cover = false, g_cover_fade = kCoverFade;
    else if (!g_cover && g_cover_fade > 0)
      --g_cover_fade;
    // The ball-out state's wait (its entry: 90 frames, the kick-off's scene
    // still shown, round 23 "holprig") cut short: on to the corner's own
    // set-up at once, without its fade (at 1: from the kick-off's picture;
    // ours from black, cover_due, instead).
    // (A free kick's opening in the foul's state, the referee's whistle: its
    // camera in the free kick's state shows the stands, not the player; the
    // foul's state ended once the opening is done.)
    if (g_quick_out && (state == kBallOutState || (state == kFoulState && (!free_kick(s.start) || (g_intro_done && !intro_showing()))))) {
      g_quick_out = false;
      if (static_cast<s32>(ppc::load_be<u32>(base + kStateTimer)) > 0) ppc::store_be<u32>(base + kStateTimer, 0);
    }
    // The opening only before the ball is first in play (a set piece taken
    // at once: none, not at a later kick-off).
    if (state == kInPlayState) g_intro_done = true;
    // The goals' scorers: a goal counted, its scorer read as its state runs.
    for (u32 side = 0; side < 2; ++side) {
      const int goals = static_cast<gekko::s16>(ppc::load_be<u16>(base + match + side * kSide + kGoals));
      if (goals > g_goals_seen[side]) g_scorers_due[side] += goals - g_goals_seen[side], g_goals_seen[side] = goals;
      if (g_scorers_due[side] > 0 && state == kGoalState) {
        const std::string name = scorer_name(base);
        std::fprintf(stderr, "[vs4] scenario: goal for side %u by %s\n", side, name.c_str());
        if (side == 0) {
          g_scorers.push_back(name);
          const u32 block = ppc::load_be<u32>(base + kBlock);
          g_scorer_numbers.push_back(block ? squad_number(base, pitch_record(base, base[block + kScorerAt])) : -1);
        }
        --g_scorers_due[side];
      }
    }
  }
}

// Guest memory for the venue's texts: the end of the menus' text memory (its
// screens' texts are written each frame they are shown; the match-ups are
// not one of them).
constexpr u32 kVenueText = vs4_menus::kRandomText + vs4_menus::kRandomMemory - 0x80;

u32 venue_name(u8* base) {
  if (!active() || !kScenarios[g_chosen].stadium) return 0;
  const std::string name = kScenarios[g_chosen].stadium;
  std::memset(base + kVenueText, 0, 0x40);
  std::memcpy(base + kVenueText, name.data(), std::min<std::size_t>(name.size(), 0x3F));
  return kVenueText;
}
int venue_capacity() { return active() ? kScenarios[g_chosen].capacity : 0; }
int venue_spectators() { return active() ? kScenarios[g_chosen].spectators : 0; }
u32 match_up_call() {
  if (!on() || g_chosen < 0) return 0;
  return kScenarios[g_chosen].final ? 0xA9021200u : 0;  // "Final" (the tournament's)
}

// The scenario's taker put again after the game chooses the side's takers
// (fn_800DEB6C, as a set piece is set up), until the ball is in play.
void takers_chosen(u8* base, int side) {
  if (!active() || g_step < 1 || g_intro_done) return;
  const Scenario& s = kScenarios[g_chosen];
  if (s.taker && side == taking_side(s)) set_taker(base, side, s.start, s.taker);
}

int cover_due(const u8* base) {
  if (!active() || (g_phase == Phase::playing && ppc::load_be<u32>(base + kPlayState) == kInPlayState)) g_cover = false, g_cover_fade = 0;
  if (g_cover) return 7;
  return g_cover_fade > 0 ? (g_cover_fade * 7 + kCoverFade - 1) / kCoverFade : 0;
}

bool walk_on_skipped() { return std::exchange(g_skip_walk_on, false); }

bool intro_due(const u8* base) {
  if (!g_on || g_chosen < 0 || g_phase != Phase::playing || g_step < 2 || g_intro_done) return false;
  const Scenario s = tested(kScenarios[g_chosen]);
  if (!s.intro[0] && !s.intro[1]) return false;
  const u32 state = ppc::load_be<u32>(base + kPlayState), request = ppc::load_be<u32>(base + kPlayRequest);
  // The set piece's (or the kick-off's) state, once its update has set the
  // scene up (a set piece's: its players put in place and the camera at the
  // taker, a fade over its first frames: kIntroAfter of its frames).
  static u32 waited_state = 0, waited = 0;
  const bool foul = state == kFoulState && free_kick(s.start);
  if (request != kNoRequest || (state != kKickOffState && state != kCornerState && state != kPenaltyState && !foul)) {
    waited_state = 0;
    return false;
  }
  if (state != waited_state) waited_state = state, waited = 0;
  constexpr u32 kIntroAfter = 75;
  if (foul && !g_ticking) return false;
  if (state != kKickOffState && ++waited < kIntroAfter) return false;
  g_intro_done = true;
  return true;
}

u32 intro_player(const u8* base, int side, u32* info) {
  if (!active() || side < 0 || side > 1) return 0;
  const char* part = kScenarios[g_chosen].intro[side];
  for (u32 n = 0; part && n < 11; ++n) {
    u32 i = 0;
    const u32 record = pitch_record(base, static_cast<u32>(side) * 11 + n, &i);
    if (is_player(base, record, part)) {
      *info = i;
      return record;
    }
  }
  // Not on the pitch (sent off, another squad): a forward of the side's.
  return pitch_record(base, static_cast<u32>(side) * 11 + 10, info);
}

std::string intro_team(const u8* base, int side) {
  if (!active()) return "";
  const Scenario& s = kScenarios[g_chosen];
  return country_name(base, side ? s.com : s.you);
}

bool no_draw_rules() { return active(); }

std::string caption(const u8* base) {
  if (!active() || g_step > 1) return "";
  const Scenario& s = kScenarios[g_chosen];
  // (At most 47 characters: hint_line's room.)
  std::string line = std::string(s.title) + "   " + std::to_string(s.minute) + "'   " + country_name(base, s.you) + " " +
                     std::to_string(s.goals_you) + ":" + std::to_string(s.goals_com) + " " + country_name(base, s.com);
  if (line.size() > 47) line = std::string(s.title) + "   " + std::to_string(s.minute) + "'   " + std::to_string(s.goals_you) + ":" + std::to_string(s.goals_com);
  return line;
}

const char* heading() { return "SCENARIOS"; }

bool layout(u8* base, std::vector<vs4_random_menu::Cell>* cells, std::vector<vs4_random_menu::Box>* boxes,
            std::vector<vs4_random_menu::Flag>* flags) {
  using vs4_random_menu::kGold;
  using vs4_random_menu::kGreen;
  using vs4_random_menu::kHeadings;
  using vs4_random_menu::kPanel;
  using vs4_random_menu::kShade;
  if (!g_on || (g_phase != Phase::list && g_phase != Phase::result)) return false;
  if (ppc::load_be<u32>(base + kScreen) != kTableScreen) return false;
  if (cells) cells->clear();
  if (boxes) boxes->clear();
  if (flags) flags->clear();
  g_next_text = 0;
  auto cell = [&](int x, int y, int w, int h, const std::string& s, bool lit = false, bool frame = false) {
    if (cells) cells->push_back({x, y, w, h, text(base, s), lit, frame});
  };
  auto box = [&](float x0, float y0, float x1, float y1, vs4_random_menu::Tint t) {
    if (boxes) boxes->push_back({x0, y0, x1, y1, t});
  };
  auto flag = [&](float x0, float y0, float x1, float y1, int team) {
    if (flags && team >= 0) flags->push_back({x0, y0, x1, y1, team});
  };
  const Scenario& s = kScenarios[std::clamp(g_phase == Phase::result && g_chosen >= 0 ? g_chosen : g_cursor, 0, kCount - 1)];
  const std::string you = country_name(base, s.you), com = country_name(base, s.com);

  const int index = static_cast<int>(&s - kScenarios);
  // A scenario's goals, one a row: reached in green, the others white
  // (`fresh`: reached in this match, the first time, "NEW").
  auto goal_rows = [&](int x, int y, int w, int gap, unsigned reached, unsigned fresh) {
    for (int k = 0; k < goal_count(s); ++k) {
      const bool ok = reached & (1u << k);
      cell(x, y + k * gap, w, 22,
           std::string(ok ? kGreenText : kWhite) + (ok ? "+ " : "- ") + s.goals[k].text + ((fresh & (1u << k)) ? std::string(kGoldText) + "  NEW" : ""));
    }
  };

  if (g_phase == Phase::result) {
    box(90, 84, 550, 392, kPanel);
    box(100, 94, 540, 124, kHeadings);
    cell(100, 94, 440, 30, std::string(kYellow) + s.title);
    flag(120, 140, 172, 172, s.you);
    cell(176, 142, 150, 30, std::string(kWhite) + you);
    cell(290, 138, 60, 38, std::string(kWhite) + std::to_string(g_result.you) + " : " + std::to_string(g_result.com));
    cell(350, 142, 120, 30, std::string(kWhite) + com);
    flag(468, 140, 520, 172, s.com);
    const bool win = g_result.you > g_result.com;
    const int reached = std::popcount(g_result.reached), all = goal_count(s);
    if (win) {
      box(100, 188, 540, 230, reached == all ? kGold : kGreen);
      cell(100, 188, 440, 42, std::string(kWhite) + (reached == all ? "SCENARIO CLEARED - ALL GOALS!" : "WON - " + std::to_string(reached) + " OF " + std::to_string(all) + " GOALS"));
    } else {
      box(100, 188, 540, 230, kShade);
      cell(100, 188, 440, 42, std::string(kRedText) + (g_result.you == g_result.com ? "FAILED - A DRAW IS NOT ENOUGH" : "FAILED"));
    }
    goal_rows(120, 244, 400, 26, g_result.before | g_result.reached, g_result.reached & ~g_result.before);
    int reached_all = 0, goals_all = 0;
    for (int i = 0; i < kCount; ++i) reached_all += std::popcount(progress_of(i)), goals_all += goal_count(kScenarios[i]);
    cell(100, 330, 440, 24, std::string(kGrey) + "This scenario: " + goals_text(progress_of(index), goal_count(s)) + std::string(kGrey) +
                                "     All: " + std::to_string(reached_all) + "/" + std::to_string(goals_all));
    box(40, 420, 600, 462, kPanel);
    cell(40, 430, 560, 24, "Pass: play again   Shot: scenarios");
    return true;
  }

  // The list (left: each scenario's goals reached, in %) and the chosen
  // scenario (right).
  // (Eleven rows: more scenarios scroll, the cursor's row kept in the middle.)
  box(14, 70, 300, 404, kPanel);
  constexpr int kRows = 11;
  const int first = std::clamp(g_cursor - kRows / 2, 0, std::max(0, kCount - kRows));
  for (int i = first; i < std::min(kCount, first + kRows); ++i) {
    const Scenario& t = kScenarios[i];
    const int y = 78 + (i - first) * 26;
    const bool cursor = i == g_cursor;
    if ((i - first) % 2 == 1) box(20, static_cast<float>(y), 294, static_cast<float>(y + 24), kShade);
    char number[8];
    std::snprintf(number, sizeof number, "%02d", i + 1);
    cell(20, y, 34, 24, std::string(kYellow) + number);
    cell(54, y, 176, 24, std::string(kWhite) + t.title, cursor, false);
    cell(232, y, 60, 24, goals_text(progress_of(i), goal_count(t)));
  }
  int reached_all = 0, goals_all = 0;
  for (int i = 0; i < kCount; ++i) reached_all += std::popcount(progress_of(i)), goals_all += goal_count(kScenarios[i]);
  cell(20, 376, 274, 22, std::string(kGrey) + "Goals reached: " + std::to_string(reached_all) + "/" + std::to_string(goals_all));
  box(316, 70, 626, 404, kPanel);
  box(322, 76, 620, 102, kHeadings);
  cell(322, 76, 298, 26, std::string(kYellow) + s.title);
  cell(322, 102, 298, 20, std::string(kGrey) + s.when);
  flag(330, 126, 372, 150, s.you);
  cell(376, 124, 150, 28, std::string(kWhite) + you);
  cell(526, 124, 90, 28, std::string(kGrey) + "(you)");
  flag(330, 156, 372, 180, s.com);
  cell(376, 154, 150, 28, std::string(kWhite) + com);
  cell(526, 154, 90, 28, std::string(kGrey) + "(COM)");
  box(322, 186, 620, 212, kShade);
  cell(322, 186, 298, 26,
       std::string(kYellow) + std::to_string(s.minute) + "'   " + kWhite + std::to_string(s.goals_you) + " : " + std::to_string(s.goals_com) +
           "   " + kGreenText + s.start_text);
  for (int k = 0; k < 3; ++k)
    if (s.story[k] && *s.story[k]) cell(322, 216 + k * 21, 298, 21, std::string(kWhite) + s.story[k]);
  box(322, 284, 620, 306, kShade);
  cell(322, 284, 298, 22, std::string(kYellow) + "GOALS   " + goals_text(progress_of(index), goal_count(s)));
  goal_rows(330, 308, 290, 22, progress_of(index), 0);
  cell(322, 376, 298, 22, std::string(kGrey) + "Difficulty  " + std::string(kGoldText) + stars(s.stars));
  box(40, 420, 600, 462, kPanel);
  cell(40, 430, 560, 24, "Lever up/down: scenario   Pass: play   Shot: back");
  return true;
}

}  // namespace vs4_scenario
