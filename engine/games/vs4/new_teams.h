// SPDX-License-Identifier: GPL-3.0-or-later
//
// The new teams (teams.h): the countries with kits on the disc but no team in
// the game, with squads of about 2006 (the game's time). Names written as in
// the names file of "Edited data" (initials, family name: "R. Giggs"; at most
// 19 characters, no accents); 29 players each, by position, the best first.
// From the squads of the 2004 Asian Cup, the 2006 Africa Cup of Nations, the
// 2004 OFC Nations Cup, the 2004 Copa America and the 2005 Gold Cup
// (Wikipedia) and the players of 2004-07 at national-football-teams.com.
// Shirt numbers: those of these tournament squads; the rest a best guess by
// position (goalkeepers 1, 12, 23). Wales, Austria, Hungary, Tonga and
// Liberia have no source with numbers (Giggs: 11).
#pragma once

#include <array>

namespace vs4_teams {

enum Position { G = 0, D = 1, M = 2, F = 3 };  // as the game's records have it

struct Player {
  const char* name;
  Position pos;
  unsigned char number;  // 1-30 (some teams' number files have no 31, 32)
};

struct NewTeam {
  const char* code;      // lower case, as the files are named
  const char* name;      // English, at most 21 characters
  const char* japanese;  // Shift-JIS
  const char* label;     // the name on the select panel (at most about 120 pixels)
  unsigned char confederation;  // 0 UEFA, 1 CAF, 2 AFC, 3 CONCACAF, 4 CONMEBOL, 5 OFC
  unsigned char tab;            // 0 N.&C.AMERICA ... 7 OCEANIA
  int donor;       // a team of the game with a kit file laid out the same: its strengths
  std::array<Player, 29> players;
};

// Numbered from 72 on, in this order.
inline const NewTeam kNewTeams[] = {
    {"bol", "Bolivia", "\x83\x7B\x83\x8A\x83\x72\x83\x41", "Bolivia", 4, 1, 45,
     {{
       {"C. Arias", G, 1}, {"R. Raldes", D, 16}, {"S. Jauregui", D, 3}, {"L. Alvarez", D, 4},
       {"M. Hoyos", D, 2}, {"L. Gutierrez", M, 10}, {"J. C. Baldivieso", M, 8}, {"L. Cristaldo", M, 7},
       {"G. Mojica", M, 6}, {"J. Botero", F, 20}, {"J. A. Castillo", F, 9}, {"S. Galarza", G, 13},
       {"O. Sanchez", D, 14}, {"J. Vaca", M, 18}, {"R. Garcia", M, 11}, {"J. C. Arce", F, 17},
       {"L. Fernandez", G, 21}, {"D. Vaca", D, 22}, {"E. Parada", D, 24}, {"R. Arana", D, 5},
       {"P. Colque", D, 25}, {"E. Zenteno", D, 26}, {"G. Galindo", M, 19}, {"W. Flores", M, 12},
       {"L. Pizarro", M, 15}, {"D. Pachi", M, 27}, {"C. Angulo", M, 28}, {"M. Coimbra", F, 29},
       {"L. Mendez", F, 30}}}},
    {"hon", "Honduras", "\x83\x7A\x83\x93\x83\x57\x83\x85\x83\x89\x83\x58", "Honduras", 3, 0, 49,
     {{
       {"N. Valladares", G, 12}, {"S. Caballero", D, 4}, {"M. Figueroa", D, 3}, {"V. Bernardez", D, 2},
       {"I. Guerrero", D, 5}, {"A. Guevara", M, 7}, {"W. Palacios", M, 8}, {"J. C. de Leon", M, 14},
       {"D. Turcios", M, 19}, {"D. Suazo", F, 18}, {"W. Velasquez", F, 10}, {"V. Coello", G, 1},
       {"S. Mendoza", D, 15}, {"H. Thomas", M, 20}, {"E. Martinez", M, 16}, {"W. Martinez", F, 17},
       {"D. Morales", G, 23}, {"M. Sabillon", D, 22}, {"M. Palacios", D, 24}, {"E. Vallecillo", D, 21},
       {"J. Izaguirre", D, 6}, {"F. Ulloa", D, 25}, {"B. Garcia", M, 26}, {"J. Claros", M, 27},
       {"M. Berrios", M, 13}, {"M. Nunez", F, 11}, {"J. Palacios", F, 28}, {"F. Ramirez", F, 9},
       {"M. Chavez", F, 29}}}},
    {"per", "Peru", "\x83\x79\x83\x8B\x81\x5B", "Peru", 4, 1, 44,
     {{
       {"L. Butron", G, 21}, {"S. Acasiete", D, 2}, {"W. Vilchez", D, 6}, {"M. Villalta", D, 9},
       {"J. Soto", D, 4}, {"N. Solano", M, 7}, {"J. Jayo", M, 8}, {"R. Palacios", M, 10},
       {"J. Vargas", M, 18}, {"C. Pizarro", F, 14}, {"P. Guerrero", F, 11}, {"J. Flores", G, 1},
       {"A. Rodriguez", D, 19}, {"J. C. La Rosa", M, 13}, {"C. Lobaton", M, 20}, {"J. Farfan", F, 17},
       {"E. Delgado", G, 12}, {"M. Hidalgo", D, 5}, {"M. Rebosio", D, 3}, {"J. Galliquio", D, 22},
       {"G. Salas", D, 15}, {"J. Huaman", D, 24}, {"L. Guadalupe", D, 25}, {"R. Torres", M, 26},
       {"P. de la Haza", M, 27}, {"J. C. Bazalar", M, 28}, {"A. Mendoza", F, 16}, {"P. Alva", F, 29},
       {"M. Mostto", F, 30}}}},
    {"mar", "Morocco", "\x83\x82\x83\x8D\x83\x62\x83\x52", "Morocco", 1, 2, 19,
     {{
       {"T. El Jarmouni", G, 1}, {"T. El Karkouri", D, 5}, {"N. Naybet", D, 6}, {"A. Ouaddou", D, 4},
       {"W. Regragui", D, 2}, {"Y. Safri", M, 15}, {"H. Kharja", M, 13}, {"Y. Chippo", M, 18},
       {"M. El Yaagoubi", M, 11}, {"M. Chamakh", F, 17}, {"Y. Hadji", F, 20}, {"N. Lamyaghri", G, 22},
       {"B. El Kaddouri", D, 21}, {"H. Abdessadek", M, 14}, {"M. Madihi", M, 10}, {"J. Zairi", F, 7},
       {"M. Chadili", G, 12}, {"N. Kacemi", D, 3}, {"E. Ouchla", D, 8}, {"A. Erbati", D, 16},
       {"J. Alioui", D, 24}, {"M. Boussoufa", M, 25}, {"A. Boussaboun", F, 9}, {"H. Aboucherouane", F, 19},
       {"M. Armoumen", F, 23}, {"Y. Mokhtari", F, 26}, {"S. Alloudi", F, 27}, {"N. Baha", F, 28},
       {"A. Benjelloun", F, 29}}}},
    {"wal", "Wales", "\x83\x45\x83\x46\x81\x5B\x83\x8B\x83\x59", "Wales", 0, 3, 46,
     {{
       {"P. Jones", G, 1}, {"D. Gabbidon", D, 2}, {"J. Collins", D, 3}, {"M. Delaney", D, 4},
       {"S. Ricketts", D, 5}, {"R. Giggs", M, 11}, {"S. Davies", M, 8}, {"C. Robinson", M, 6},
       {"J. Koumas", M, 7}, {"R. Earnshaw", F, 9}, {"J. Hartson", F, 10}, {"D. Coyne", G, 12},
       {"R. Page", D, 13}, {"C. Fletcher", M, 14}, {"J. Ledley", M, 15}, {"C. Bellamy", F, 19},
       {"J. Brown", G, 23}, {"R. Edwards", D, 16}, {"S. Evans", D, 17}, {"G. Roberts", D, 18},
       {"D. Collins", D, 20}, {"L. Nyatanga", D, 21}, {"R. Duffy", D, 22}, {"D. Vaughan", M, 24},
       {"G. Bale", M, 25}, {"D. Cotterill", M, 26}, {"P. Parry", M, 27}, {"C. Davies", F, 28},
       {"C. Llewellyn", F, 29}}}},
    {"kuw", "Kuwait", "\x83\x4E\x83\x45\x83\x46\x81\x5B\x83\x67", "Kuwait", 2, 6, 63,
     {{
       {"N. Al Khaldi", G, 22}, {"N. Al Shammari", D, 5}, {"Y. Al Taher", D, 2}, {"M. Neda", D, 13},
       {"A. Al Namash", D, 11}, {"W. Ali", M, 15}, {"J. Al Ateeqi", M, 18}, {"N. Al Mutairi", M, 23},
       {"M. Jarragh", M, 6}, {"B. Abdullah", F, 9}, {"B. Al Mutawa", F, 17}, {"S. Kankoune", G, 1},
       {"K. Al Shammari", D, 16}, {"S. Al Buraiki", M, 8}, {"N. Al Humaidan", M, 7}, {"K. Al Salamah", F, 10},
       {"K. Al Fadhli", G, 12}, {"A. Asel", D, 4}, {"F. Al Fadhli", D, 3}, {"A. Al Eidan", D, 21},
       {"N. Al Hajeri", D, 24}, {"M. Al Sulaili", D, 25}, {"A. Mussa", M, 20}, {"S. Al Hendi", M, 27},
       {"F. Al Hamad", F, 14}, {"F. Laheeb", F, 28}, {"H. Seraj", F, 19}, {"A. Ajab", F, 29},
       {"H. Al Harbi", F, 26}}}},
    {"tha", "Thailand", "\x83\x5E\x83\x43", "Thailand", 2, 6, 35,
     {{
       {"K. Rawangpa", G, 1}, {"N. Siriwong", D, 3}, {"J. Jitsawad", D, 24}, {"C. Promrut", D, 6},
       {"S. Sukha", D, 2}, {"D. Thonglao", M, 19}, {"N. Surasiang", M, 12}, {"S. Nuchnum", M, 10},
       {"T. Chaiman", M, 8}, {"K. Senamuang", F, 9}, {"S. Chaikamdee", F, 14}, {"S.Hathairattanakool", G, 18},
       {"N. Phanrit", D, 28}, {"N. Vachiraban", M, 7}, {"P. Choeichiu", M, 27}, {"S. Suksomkit", F, 23},
       {"N. Taweekul", G, 13}, {"P. Phoruendee", D, 4}, {"T. Keelalay", D, 25}, {"K. Saiwaeo", D, 5},
       {"P. Thiabma", D, 15}, {"W. Surinsirirat", D, 26}, {"S. Komsilp", D, 30}, {"R. Viwatchaichok", M, 29},
       {"S. Joemdee", M, 16}, {"J. Bunkham", M, 17}, {"I. Singthong", M, 21}, {"T. Winothai", F, 11},
       {"P. Thonkanya", F, 20}}}},
    {"tah", "Tahiti", "\x83\x5E\x83\x71\x83\x60", "Tahiti", 5, 7, 43,
     {{
       {"X. Samin", G, 20}, {"A. Tchen", D, 2}, {"I. Kautai", D, 4}, {"H. Tong Sang", D, 6},
       {"J. Li Waut", D, 5}, {"S. Garcia", M, 7}, {"B. Mataitai", M, 8}, {"F. Teuiria", M, 12},
       {"L. Marmouyet", M, 15}, {"F. Tagawa", F, 16}, {"A. Temataua", F, 10}, {"D. Tapeta", G, 19},
       {"P. Kugogne", D, 3}, {"T. Auraa", M, 21}, {"T. Senechal", M, 22}, {"G. Wajoka", F, 9},
       {"S. Tien Wah", G, 1}, {"T. Neuffer", D, 11}, {"V. Simon", D, 13}, {"S. Booene", D, 24},
       {"S. Fatupua-Lecaille", D, 25}, {"V. Maurirere", D, 26}, {"T. Zaveroni", M, 27}, {"A. Terevarua", M, 28},
       {"R. Moretta", F, 14}, {"H. Labaste", F, 17}, {"G. Pitoeff", F, 18}, {"N. Bennett", F, 29},
       {"G. Guyon", F, 30}}}},
    {"tga", "Tonga", "\x83\x67\x83\x93\x83\x4B", "Tonga", 5, 7, 42,
     {{
       {"H. Sa'afi", G, 1}, {"K. Huihahau", D, 2}, {"M. Moeaki", D, 3}, {"K. Uele", D, 4},
       {"S. Mafi", D, 5}, {"K. Papani", M, 8}, {"S. Ma'amaloa", M, 6}, {"S. Moa", M, 7},
       {"M. Uhatahi", M, 10}, {"L. Moala", F, 9}, {"V. Vaitaki", F, 11}, {"S. Tafolo", G, 12},
       {"F. Moeaki", D, 13}, {"M. Tevi", M, 14}, {"M. Fotu", M, 15}, {"A. Tu'akalau", F, 19},
       {"K. Manumu'a", G, 23}, {"F. Feao", D, 16}, {"S. Fotu", D, 17}, {"S. Tu'ifangaloka", D, 18},
       {"I. Leakona", D, 20}, {"K. Uele", D, 21}, {"I. Fonu'a", M, 22}, {"U. Fea'o", M, 24},
       {"P. Palu", M, 25}, {"S. Tovo", M, 26}, {"T. Takai", M, 27}, {"M. Savieti", F, 28},
       {"K. Uhatahi", F, 29}}}},
    {"aut", "Austria", "\x83\x49\x81\x5B\x83\x58\x83\x67\x83\x8A\x83\x41", "Austria", 0, 4, 27,
     {{
       {"J. Macho", G, 1}, {"M. Stranzl", D, 2}, {"E. Pogatetz", D, 3}, {"J. Standfest", D, 4},
       {"P. Scharner", D, 5}, {"A. Ivanschitz", M, 8}, {"R. Aufhauser", M, 6}, {"C. Leitgeb", M, 7},
       {"T. Prager", M, 10}, {"R. Linz", F, 9}, {"S. Kuljic", F, 11}, {"H. Payer", G, 12},
       {"M. Hiden", D, 13}, {"M. Weissenberger", M, 14}, {"J. Ertl", M, 15}, {"M. Janko", F, 19},
       {"A. Manninger", G, 23}, {"F. Feldhofer", D, 16}, {"A. Ibertsberger", D, 17}, {"C. Fuchs", D, 18},
       {"G. Garics", D, 20}, {"R. Gercaliu", D, 21}, {"M. Katzer", D, 22}, {"Z. Junuzovic", M, 24},
       {"Y. Sariyar", M, 25}, {"M. Kiesenebner", M, 26}, {"M. Akagunduz", F, 27}, {"R. Wallner", F, 28},
       {"K. Salmutter", F, 29}}}},
    {"hun", "Hungary", "\x83\x6E\x83\x93\x83\x4B\x83\x8A\x81\x5B", "Hungary", 0, 5, 47,
     {{
       {"G. Kiraly", G, 1}, {"C. Feher", D, 2}, {"R. Juhasz", D, 3}, {"L. Eger", D, 4},
       {"V. Vanczak", D, 5}, {"Z. Gera", M, 8}, {"S. Huszti", M, 6}, {"P. Dardai", M, 7},
       {"B. Toth", M, 10}, {"I. Szabics", F, 9}, {"S. Torghelle", F, 11}, {"M. Fulop", G, 12},
       {"Z. Low", D, 13}, {"B. Molnar", M, 14}, {"P. Halmosi", M, 15}, {"T. Priskin", F, 19},
       {"Z. Vegh", G, 23}, {"A. Komlosi", D, 16}, {"B. Balogh", D, 17}, {"Z. Peto", D, 18},
       {"B. Bodor", D, 20}, {"K. Vadocz", M, 21}, {"A. Horvath", M, 22}, {"L. De Almeida", M, 24},
       {"A. Vass", M, 25}, {"G. Sandor", M, 26}, {"T. Sowunmi", F, 27}, {"P. Rajczi", F, 28},
       {"A. Hrepka", F, 29}}}},
    {"egy", "Egypt", "\x83\x47\x83\x57\x83\x76\x83\x67", "Egypt", 1, 2, 12,
     {{
       {"E. El Hadary", G, 1}, {"W. Gomaa", D, 20}, {"A. Fathy", D, 7}, {"A. El Saqqa", D, 5},
       {"I. Said", D, 4}, {"A. Hassan", M, 17}, {"M. Aboutrika", M, 22}, {"H. Mostafa", M, 6},
       {"M. Shawky", M, 11}, {"Mido", F, 15}, {"E. Moteab", F, 10}, {"A. El Sayed", G, 16},
       {"M. Abdelwahab", D, 3}, {"M. Eno", M, 8}, {"H. Abd Rabou", M, 24}, {"A. Zaki", F, 19},
       {"M. Abdel Monsef", G, 23}, {"A. El Sayed", D, 2}, {"T. El Sayed", D, 13}, {"S. Mohamed", D, 25},
       {"H. Said", D, 26}, {"I. El Shater", D, 27}, {"S. Moawad", D, 28}, {"S. Sabry", M, 18},
       {"A. Eid", M, 21}, {"H. Hassan", F, 9}, {"M. Barakat", F, 12}, {"A. H. Ali", F, 14},
       {"M. Zidan", F, 29}}}},
    {"lbr", "Liberia", "\x83\x8A\x83\x78\x83\x8A\x83\x41", "Liberia", 1, 2, 54,
     {{
       {"S. Swen", G, 1}, {"V. Kpoto", D, 2}, {"S. Barlee", D, 3}, {"G. Dorbor", D, 4},
       {"P. Granue", D, 5}, {"S. Doe", M, 8}, {"P. Garwo", M, 6}, {"R. Teah", M, 7},
       {"J. K. Lomell", M, 10}, {"I. Tondo", F, 9}, {"E. L. Weeks", F, 11}, {"L. Crayton", G, 12},
       {"A. Penie", D, 13}, {"A. Sando", M, 14}, {"C. Dukuly", M, 15}, {"G. Zeo", F, 19},
       {"L. Jackson", G, 23}, {"S. Wesseh", D, 16}, {"G. Gebro", M, 17}, {"O. Makor", M, 18},
       {"J. Menyongar", M, 20}, {"K. Sebwe", M, 21}, {"I. Pupo", M, 22}, {"S. Keita", F, 24},
       {"R. Salue", F, 25}, {"A. Toe", F, 26}, {"A. Laffor", F, 27}, {"E. Wilson", F, 28},
       {"G. Miller", F, 29}}}},
    {"qat", "Qatar", "\x83\x4A\x83\x5E\x81\x5B\x83\x8B", "Qatar", 2, 6, 30,
     {{
       {"Q. Burhan", G, 29}, {"B. Mohammed", D, 30}, {"S. Al Shammari", D, 8}, {"A. Mesbeh", D, 3},
       {"N. Al Khater", D, 6}, {"W. Rizik", M, 2}, {"M. Mohamed", M, 12}, {"K. Ibrahim", M, 18},
       {"T. Al Bloushi", M, 20}, {"S. Soria", F, 11}, {"S. A. Bechir", F, 9}, {"A. Ali", G, 22},
       {"S. Fath", D, 14}, {"E. Jadoua", M, 5}, {"M. Siddiq", M, 4}, {"W. Hamzah", F, 10},
       {"M. Saqr", G, 1}, {"S. Mesbeh", D, 19}, {"I. Al Ghanim", D, 21}, {"A. Koni", D, 24},
       {"M. Mubarak", D, 26}, {"M. Adam", D, 27}, {"A. Musa", M, 7}, {"W. Mohyaden", M, 15},
       {"J. Al Tamimi", M, 17}, {"A. Karim", M, 28}, {"A. Mejbel", F, 13}, {"M. Gholam", F, 16},
       {"J. Jouhar", F, 25}}}},
    {"uae", "United Arab Emirates", "\x83\x41\x83\x89\x83\x75\x8E\xF1\x92\xB7\x8D\x91\x98\x41\x96\x4D", "UAE", 2, 6, 30,
     {{
       {"W. Salem", G, 17}, {"B. Saeed", D, 14}, {"H. Fakher", D, 21}, {"M. Qassim", D, 25},
       {"R. Abdul Rahman", D, 6}, {"S. Khater", M, 24}, {"A. Jumaa", M, 5}, {"N. Mubarak", M, 23},
       {"S. Khamis", M, 7}, {"I. Matar", F, 18}, {"M. Rashid", F, 10}, {"J. Rashed", G, 1},
       {"O. Jesmi", D, 4}, {"R. Yaslam", M, 12}, {"S. Rashed", M, 16}, {"S. Saad", F, 9},
       {"M. Naser", G, 22}, {"K. Ali", D, 19}, {"S. Abdulla", D, 29}, {"F. Masoud", D, 2},
       {"A. Abdulaziz", D, 15}, {"T. Abdul Razzaq", M, 3}, {"A. A. Mohamed", M, 8}, {"S. Ahmed", M, 13},
       {"A. Abbas", M, 20}, {"H. Saeed", M, 11}, {"F. Khalil", F, 26}, {"M. Malallah", F, 28},
       {"S. Al Kas", F, 27}}}},

};

// Each new team's kit colours as the game compares them to avoid a clash
// (country_data +0x37 to +0x4E): +0x37 a flag, +0x38/+0x39 kit 0's shirt
// colour and trim, +0x3A/+0x3B kit 1's, from +0x3C six sets of up to three
// colours (0x0F none) for kit 0's shirt, shorts and socks, then kit 1's,
// +0x4E flags (bit 1 kit 0, bit 0 kit 1). Colours: 0 blue, 1 green, 2 orange,
// 3 red, 4 white, 5 yellow, 6 black, 7 navy. Shirt and shorts are the colours
// of the team's kit pictures on the disc, named as the game names the most
// alike of its own kits; socks, trim and flags from the most alike of its
// kits with that shirt colour. Same order as kNewTeams.
inline const std::array<unsigned char, 24> kKitColours[] = {
  // bol: k0 green/white (socks etc. irl k0); k1 white/green (socks etc. ksa k0)
  {0x00, 0x01, 0x01, 0x04, 0x04, 0x01, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x06, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x01, 0x0F, 0x0F, 0x06, 0x0F, 0x0F, 0x01},
  // hon: k0 blue+black+navy/blue (socks etc. cro k1); k1 white/white (socks etc. nga k1)
  {0x00, 0x00, 0x00, 0x04, 0x04, 0x00, 0x07, 0x06, 0x00, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x03, 0x0F, 0x0F, 0x02},
  // per: k0 white/white (socks etc. gua k0); k1 red/red (socks etc. irn k1)
  {0x00, 0x04, 0x04, 0x03, 0x03, 0x04, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x06, 0x0F, 0x0F, 0x03, 0x0F, 0x0F, 0x03, 0x0F, 0x0F, 0x05, 0x0F, 0x0F, 0x00},
  // mar: k0 red/red (socks etc. irn k1); k1 green/green (socks etc. nga k0)
  {0x00, 0x03, 0x03, 0x01, 0x01, 0x03, 0x0F, 0x0F, 0x03, 0x0F, 0x0F, 0x05, 0x0F, 0x0F, 0x01, 0x0F, 0x0F, 0x01, 0x0F, 0x0F, 0x02, 0x0F, 0x0F, 0x01},
  // wal: k0 red/white (socks etc. sui k0); k1 white/red (socks etc. ned k1)
  {0x00, 0x03, 0x03, 0x04, 0x02, 0x03, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x02, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x03, 0x0F, 0x0F, 0x06, 0x0F, 0x0F, 0x02},
  // kuw: k0 blue+black+navy/white (socks etc. ita k0); k1 white/blue (socks etc. scg k1)
  {0x00, 0x00, 0x00, 0x04, 0x04, 0x00, 0x07, 0x06, 0x04, 0x0F, 0x0F, 0x06, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x00, 0x0F, 0x0F, 0x00, 0x0F, 0x0F, 0x02},
  // tha: k0 red/red (socks etc. bhr k0); k1 blue+black+navy/blue (socks etc. cro k1)
  {0x00, 0x03, 0x03, 0x00, 0x00, 0x03, 0x0F, 0x0F, 0x03, 0x0F, 0x0F, 0x06, 0x0F, 0x0F, 0x00, 0x07, 0x06, 0x00, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x03},
  // tah: k0 white/red (socks etc. ned k1); k1 white/white (socks etc. nga k1)
  {0x00, 0x04, 0x02, 0x04, 0x04, 0x04, 0x0F, 0x0F, 0x03, 0x0F, 0x0F, 0x06, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x03, 0x0F, 0x0F, 0x00},
  // tga: k0 red/white (socks etc. pol k1); k1 white/red (socks etc. pol k0)
  {0x00, 0x03, 0x03, 0x04, 0x04, 0x03, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x02, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x03, 0x0F, 0x0F, 0x06, 0x0F, 0x0F, 0x01},
  // aut: k0 white/black (socks etc. sco k1); k1 red/white (socks etc. pol k1)
  {0x00, 0x04, 0x04, 0x03, 0x03, 0x04, 0x0F, 0x0F, 0x06, 0x0F, 0x0F, 0x06, 0x0F, 0x0F, 0x03, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x02, 0x0F, 0x0F, 0x00},
  // hun: k0 red/white (socks etc. pol k1); k1 white/red (socks etc. ned k1)
  {0x00, 0x03, 0x03, 0x04, 0x02, 0x03, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x02, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x03, 0x0F, 0x0F, 0x06, 0x0F, 0x0F, 0x00},
  // egy: k0 white/black (socks etc. fij k0); k1 red/white (socks etc. eng k1)
  {0x01, 0x04, 0x04, 0x03, 0x03, 0x04, 0x0F, 0x0F, 0x06, 0x0F, 0x0F, 0x02, 0x0F, 0x0F, 0x03, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x00, 0x0F, 0x0F, 0x01},
  // lbr: k0 blue+black+navy/red (socks etc. rus k1); k1 white/blue (socks etc. bih k0)
  {0x00, 0x00, 0x00, 0x04, 0x04, 0x00, 0x07, 0x06, 0x03, 0x0F, 0x0F, 0x05, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x00, 0x0F, 0x0F, 0x06, 0x0F, 0x0F, 0x03},
  // qat: k0 white/white (socks etc. sen k0); k1 red/red (socks etc. rou k1)
  {0x00, 0x04, 0x04, 0x03, 0x03, 0x04, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x05, 0x0F, 0x0F, 0x03, 0x0F, 0x0F, 0x03, 0x0F, 0x0F, 0x00, 0x0F, 0x0F, 0x02},
  // uae: k0 white/white (socks etc. chn k0); k1 red/red (socks etc. irn k1)
  {0x00, 0x04, 0x04, 0x03, 0x03, 0x04, 0x0F, 0x0F, 0x04, 0x0F, 0x0F, 0x00, 0x0F, 0x0F, 0x03, 0x0F, 0x0F, 0x03, 0x0F, 0x0F, 0x05, 0x0F, 0x0F, 0x02},
};

}  // namespace vs4_teams
