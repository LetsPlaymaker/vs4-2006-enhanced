// SPDX-License-Identifier: GPL-3.0-or-later
//
// Nicer menus (v1.1): the main menu and the league's screens are the
// developers' plain ones, white text on black (league.h). Here they get a
// picture behind them and dark, see-through panels behind their text, and
// their top row (a title, a table's headings) in yellow; the text stays the
// game's own. The league's screens get a heading in the picture's orange band:
// "LEAGUE", "TEAM SELECT", "TABLE".
//
// The pictures: the main menu the floodlit stadium of the match-up screen
// (bmp/versus_stage.txb); the league's team choice and table Virtua Striker
// 2002's league background (vs3us/bmp/bmp_league.tpl, its picture 1) when
// that game's image lies beside this one, else the stadium too.
//
// How: the game draws its 2D pictures and text from a queue of sprites
// (fn_801058C4 queues one, 0x58 bytes; fn_80105214 draws them, the one
// with the greatest +0xC first, and empties the queue), text being one kind
// of sprite (flag 0x00400000). A sprite of flag 0x00800000 draws a picture
// from memory (+0x40 its GX format, +0x44/+0x46 its width and height, +0x48
// its address).
#pragma once

#include "gekko/types.h"
#include "ppc/context.h"

namespace disc {
class Image;
}

namespace vs4_menus {

// The spare memory this needs, after the shirts' and the teams'.
// (Its last 0x20000 bytes the SCENARIOS' flags, menus.cpp kBigFlagsAt.)
inline constexpr gekko::u32 kSpareMemory = (1u << 20) + 0x20000;
// In it, 0x1000 bytes for the league's texts (league.h), guest address
// (menus.cpp: ours begin after the game's 24 MiB, the shirts' 8 and the
// teams' 1; the pictures take up to 0x61000).
inline constexpr gekko::u32 kLeagueText = 0x80000000u + 0x01800000u + (8u << 20) + (1u << 20) + 0x80000;
// After ours, the match's two face heaps (patches.cpp), larger than the
// game's own so that a complete squad's every player has his face.
inline constexpr gekko::u32 kFaceMemory = 3u << 20;
inline constexpr gekko::u32 kFaceHeaps = 0x80000000u + 0x01800000u + (8u << 20) + (1u << 20) + kSpareMemory;
// After them, kRandomMemory bytes for RANDOM SELECTION's screens' texts
// (random_menu.h; Game::spare_memory counts them).
inline constexpr gekko::u32 kRandomMemory = 0x8000;
inline constexpr gekko::u32 kRandomText = kFaceHeaps + kFaceMemory;
// After the league's, 0x800 bytes for the stadiums' names and capacities from the
// names file (names.h).
inline constexpr gekko::u32 kStadiumText = kLeagueText + 0x1000;
// After them, 0x400 bytes for the SEGA CUP's list (league.h).
inline constexpr gekko::u32 kSegaText = kStadiumText + 0x800;
// After the league's fixtures' texts (to kLeagueText + 0x4400), 0x100 bytes
// for the match clock's football time (patches.cpp).
inline constexpr gekko::u32 kClockText = kLeagueText + 0x4400;
// After it, 0x100 bytes for the suspensions after a red card (patches.cpp).
inline constexpr gekko::u32 kSuspensions = kClockText + 0x100;
// At kLeagueText + 0x8000, 0x30000 bytes: the instant replay's 30 seconds,
// its ring and the same laid out for the replay (patches.cpp).
inline constexpr gekko::u32 kReplayRing = kLeagueText + 0x8000;

// At start-up: the pictures read from the disc (and Virtua Striker 2002's).
void prepare(gekko::u8* base, const disc::Image& disc);

// Before the game's update of a frame (fn_80051D18), from guest code: on a
// screen made nicer the picture and the panels are drawn at once (queued,
// and the queue drawn: fn_80105214), so that all the game draws then, at
// once (the league's lines, its cursor's cell, its text) or queued (the
// main menu's text), comes over them.
void before_update(::ppc::Context& ctx, gekko::u8* base);

// A line of text is drawn (fn_800882F8): true if it is in the top row of a
// screen made nicer (it is then drawn yellow).
bool heading(const gekko::u8* base);
// The whole picture black (queued with the 2D pictures).
void cover(::ppc::Context& ctx, gekko::u8* base, int opacity);  // 1-7
// The arcade's bracket (screen 24, fn_8017D3A4 has drawn it): the new
// teams' flags over the game's (it has none for them: Latvia's showed).
void bracket_flags(::ppc::Context& ctx, gekko::u8* base);

}  // namespace vs4_menus
