// SPDX-License-Identifier: GPL-3.0-or-later
#include "music.h"

#include <chrono>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "adpcm.h"
#include "disc/disc.h"
#include "disc_files.h"
#include "ppc/memory.h"
#include "vs2002.h"

namespace vs4_music {
namespace {

// Virtua Striker 2002's streams play at 48 kHz (their sound ends at about
// 16 kHz of 24: at 32 kHz it would end at 10).
constexpr std::uint32_t kAdpRate = 48000;

struct Piece {
  const char* from;                // in Virtua Striker 2002's sound/BGM/
  std::vector<const char*> to;     // this game's sound/BGM/ files
};

const std::vector<Piece>& pieces() {
  static const std::vector<Piece> kPieces = {
      {"OutGame/sel_lp.adp", {"select_2006.adx"}},
      {"InGame/hilight2.adp",
       {"highlight.adx", "highlight_1st.adx", "highlight_qualify.adx", "highlight_quarter.adx",
        "highlight_semifinal.adx", "highlight_final.adx", "highlight_vs.adx"}},
      {"InGame/win.adp", {"1st_victory.adx", "qualify_victory.adx", "quarter_victory.adx", "semi_final_victory.adx"}},
      {"InGame/lose4.adp", {"you_lose.adx"}},
      {"OutGame/adv.adp", {"advertize.adx"}},
  };
  return kPieces;
}

// Whether this game's piece loops (its header: version 4, +0x24).
bool loops(const disc::Image& disc, const std::string& path) {
  std::uint64_t offset = 0;
  std::uint32_t size = 0;
  if (!disc.find_file(path, &offset, &size) || size < 0x40) return true;
  std::uint8_t head[0x40];
  if (!disc.read(offset, head, sizeof head)) return true;
  const std::uint32_t start = (static_cast<std::uint32_t>(head[2]) << 8 | head[3]) + 4;
  if (head[0x12] != 4 || start < 0x38) return false;
  return head[0x24] | head[0x25] | head[0x26] | head[0x27];
}

// The half time by the score (use_2002_half_time).
struct HalfTime {
  gekko::u32 entry = 0;            // half_time.adx's in the game's file table
  gekko::u32 offset[4] = {}, size[4] = {};  // half_w1, half_w2, half_l1, half_l2
  int sign = 2;                    // the score's last (-1, 0, 1; 2 none yet)
  bool in_break = false;           // the half time's (or the match end's) screens are on
} g_half;

constexpr gekko::u32 kR13 = 0x80684B40, kMatch = kR13 - 0xC10;
// The match's state (PMD_*): 15 to 18 the half time's and the match end's
// screens, while the half time's music may play.
constexpr gekko::u32 kPlayState = kR13 - 0xCE8, kBreakFirst = 15, kBreakLast = 18;

std::vector<gekko::u8> read_adx(const disc::Image& vs2002, const std::string& root, const char* from, bool loop) {
  std::vector<gekko::u8> adp;
  if (!vs2002.read_file(root + "sound/BGM/" + from, &adp)) return {};
  const std::vector<std::int16_t> pcm = vs4_adpcm::decode_adp(adp.data(), adp.size());
  return vs4_adpcm::encode_adx(pcm, kAdpRate, loop);
}

}  // namespace

bool use_2002_half_time(gekko::u8* base, const disc::Image& disc) {
  std::string root;
  const std::string path = vs4_vs2002::find_music(disc.path(), &root);
  if (path.empty()) return false;
  disc::Image vs2002;
  if (!vs2002.open(path, nullptr)) return false;
  const std::string target = "sound/BGM/half_time.adx";
  g_half.entry = vs4_disc_files::entry(base, disc, target);
  if (!g_half.entry) return false;
  const bool loop = loops(disc, target);
  int done = 0;
  for (int i = 0; i < 4; ++i) {
    static constexpr const char* kFrom[] = {"InGame/half_w1.adp", "InGame/half_w2.adp", "InGame/half_l1.adp",
                                            "InGame/half_l2.adp"};
    std::vector<gekko::u8> adx = read_adx(vs2002, root, kFrom[i], loop);
    if (adx.empty()) continue;
    g_half.size[i] = static_cast<gekko::u32>(adx.size());
    g_half.offset[i] = vs4_disc_files::add(disc, std::move(adx));
    if (g_half.offset[i]) ++done;
  }
  if (done < 4) g_half.entry = 0;  // all four or the game's own
  std::fprintf(stderr, "[vs4] half time's music of 2002 by the score: %d of 4 pieces\n", done);
  return true;
}

void on_frame(gekko::u8* base) {
  if (!g_half.entry) return;
  const gekko::u32 match = ppc::load_be<gekko::u32>(base + kMatch);
  if (!match) return;
  // Not while the piece may play; after it, drawn anew (the next match's
  // half time, level again, gets any of the four again).
  const gekko::u32 state = ppc::load_be<gekko::u32>(base + kPlayState);
  if (state >= kBreakFirst && state <= kBreakLast) {
    g_half.in_break = true;
    return;
  }
  if (g_half.in_break) {
    g_half.in_break = false;
    g_half.sign = 2;
  }
  // The person's side: the one played by a person (+0x48, +0x60: 1), else the left.
  const bool left = ppc::load_be<gekko::u32>(base + match + 0x48) == 1;
  const bool right = ppc::load_be<gekko::u32>(base + match + 0x60) == 1;
  const int side = right && !left ? 1 : 0;
  const int goals[2] = {ppc::load_be<gekko::s16>(base + match + 0x1E), ppc::load_be<gekko::s16>(base + match + 0x36)};
  const int diff = goals[side] - goals[side ^ 1];
  const int sign = diff > 0 ? 1 : diff < 0 ? -1 : 0;
  if (sign == g_half.sign) return;
  g_half.sign = sign;
  static std::mt19937 random{std::random_device{}()};
  const int first = sign > 0 ? 0 : sign < 0 ? 2 : 0, count = sign == 0 ? 4 : 2;
  const int piece = first + std::uniform_int_distribution<int>(0, count - 1)(random);
  vs4_disc_files::point(base, g_half.entry, g_half.offset[piece], g_half.size[piece]);
  static constexpr const char* kNames[] = {"half_w1", "half_w2", "half_l1", "half_l2"};
  std::fprintf(stderr, "[vs4] half time's music: %s (%d:%d)\n", kNames[piece], goals[side], goals[side ^ 1]);
}

bool use_2002(gekko::u8* base, const disc::Image& disc) {
  std::string root;
  const std::string path = vs4_vs2002::find_music(disc.path(), &root);
  if (path.empty()) return false;
  disc::Image vs2002;
  if (!vs2002.open(path, nullptr)) return false;
  const auto began = std::chrono::steady_clock::now();
  int done = 0, wanted = 0;
  for (const Piece& piece : pieces()) {
    wanted += static_cast<int>(piece.to.size());
    std::vector<gekko::u8> adp;
    if (!vs2002.read_file(root + "sound/BGM/" + piece.from, &adp)) {
      std::fprintf(stderr, "[vs4] music of 2002: %s not on its disc\n", piece.from);
      continue;
    }
    const std::vector<std::int16_t> pcm = vs4_adpcm::decode_adp(adp.data(), adp.size());
    std::vector<gekko::u8> looped, once;
    for (const char* to : piece.to) {
      const std::string target = std::string("sound/BGM/") + to;
      const bool loop = loops(disc, target);
      std::vector<gekko::u8>& adx = loop ? looped : once;
      if (adx.empty()) adx = vs4_adpcm::encode_adx(pcm, kAdpRate, loop);
      if (vs4_disc_files::replace(base, disc, target, adx)) ++done;
    }
  }
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
  std::fprintf(stderr, "[vs4] music of 2002: %d of %d pieces (%.0f ms)\n", done, wanted, ms);
  return true;
}

}  // namespace vs4_music
