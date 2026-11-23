// SPDX-License-Identifier: GPL-3.0-or-later

#include "voices.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "disc/disc.h"
#include "disc_files.h"
#include "new_teams.h"
#include "os/utf8.h"
#include "ppc/memory.h"
#include "rev_a.h"

namespace vs4_voices {

namespace {

using gekko::u16;
using gekko::u32;
using gekko::u64;
using gekko::u8;

using Bytes = std::vector<u8>;

constexpr int kNewCount = static_cast<int>(sizeof(vs4_teams::kNewTeams) / sizeof(vs4_teams::kNewTeams[0]));
constexpr int kFirstEntry = 0x50;            // the new calls' entries in groups 06 and 07, in both packs
constexpr u16 kGroupCalls[2] = {0xA906, 0xA907};
constexpr u32 kCallsSlot = 0x730000;         // the audio memory a pack's samples may take (8028F1B8)
constexpr u32 kTableSlot = 0x20000;          // and its table (8028F178)

// The new teams' names as Virtua Striker 2002 calls them (its sounds'
// names, vs3.h: SFX<name>_basic_macro).
constexpr std::pair<const char*, const char*> kCalls[] = {
    {"bol", "bolivia"}, {"hon", "honduras"}, {"per", "peru"},     {"mar", "morocco"}, {"tha", "thailand"},
    {"tah", "tahiti"},  {"tga", "tonga"},    {"lbr", "liberia"}, {"qat", "qatar"},
    {"uae", "uae"}};

// The new teams' calls in Virtua Striker 4 (Rev A) (rev_a.h): its English
// pack's group 06 entries (its own teams, the first of their two calls).
constexpr std::pair<const char*, u32> kRevACalls[] = {
    {"uae", 0x05}, {"qat", 0x07}, {"kuw", 0x08}, {"tga", 0x0B}, {"per", 0x13},
    {"hon", 0x19}, {"mar", 0x1C}, {"wal", 0x3B}, {"hun", 0x3D}};

std::array<std::array<u32, 2>, kNewCount> g_calls{};

u16 be16(const Bytes& b, std::size_t at) { return static_cast<u16>(b[at] << 8 | b[at + 1]); }
u32 be32(const Bytes& b, std::size_t at) {
  return u32{b[at]} << 24 | u32{b[at + 1]} << 16 | u32{b[at + 2]} << 8 | b[at + 3];
}
void put16(Bytes& b, std::size_t at, u32 v) {
  b[at] = static_cast<u8>(v >> 8);
  b[at + 1] = static_cast<u8>(v);
}
void put32(Bytes& b, std::size_t at, u32 v) {
  for (int k = 0; k < 4; ++k) b[at + k] = static_cast<u8>(v >> (24 - 8 * k));
}
void pad_to(Bytes& b, std::size_t align) { b.resize((b.size() + align - 1) / align * align, 0); }

// A sample of Virtua Striker 2002 (MusyX): its ADPCM frames and coefficients.
struct Sample {
  Bytes frames;  // 8 bytes per 14 samples
  u32 count = 0;  // samples
  u32 rate = 0;
  u8 coefs[32] = {};
};

// Virtua Striker 2002's sounds (sound/SE/vs3.*: MusyX): by name, through the
// project's sound list (name -> macro), the macros (their StartSample
// command, 0x10) and the sample directory.
std::map<std::string, Sample> read_calls(const disc::Image& img, const std::string& dir) {
  std::map<std::string, Sample> out;
  Bytes h, proj, pool, sdir, samp;
  if (!img.read_file(dir + "vs3.h", &h) || !img.read_file(dir + "vs3.proj", &proj) ||
      !img.read_file(dir + "vs3.pool", &pool) || !img.read_file(dir + "vs3.sdir", &sdir) ||
      !img.read_file(dir + "vs3.samp", &samp))
    return out;
  // #define SFX<name>_basic_macro <number>
  std::map<std::string, u32> numbers;
  const std::string text(h.begin(), h.end());
  for (std::size_t at = 0; (at = text.find("SFX", at)) != std::string::npos;) {
    const std::size_t end = text.find("_basic_macro", at);
    const std::size_t line = text.find('\n', at);
    if (end == std::string::npos || end > line) {
      at += 3;
      continue;
    }
    const std::string name = text.substr(at + 3, end - at - 3);
    numbers[name] = static_cast<u32>(std::strtoul(text.c_str() + end + 12, nullptr, 10));
    at = end;
  }
  // The project's sounds: number, macro, ff 0a 7f 40 3c 00.
  std::map<u32, u32> macro_of;
  static const u8 kTail[6] = {0xFF, 0x0A, 0x7F, 0x40, 0x3C, 0x00};
  for (std::size_t at = 0; at + 10 <= proj.size(); at += 2)
    if (std::memcmp(proj.data() + at + 4, kTail, 6) == 0) macro_of.emplace(be16(proj, at), be16(proj, at + 2));
  // The macros: size, number, then 8-byte commands.
  std::map<u32, u32> sample_of;
  for (std::size_t at = pool.size() >= 4 ? be32(pool, 0) : 0; at + 8 <= pool.size();) {
    const u32 size = be32(pool, at);
    if (size < 8 || at + size > pool.size()) break;
    const u32 macro = be16(pool, at + 4);
    for (std::size_t c = at + 8; c + 8 <= at + size; c += 8)
      if ((be32(pool, c) & 0xFF) == 0x10) {
        sample_of.emplace(macro, (be32(pool, c) >> 8) & 0xFFFF);
        break;
      }
    at += size;
  }
  for (const auto& [code, name] : kCalls) {
    const auto n = numbers.find(name);
    if (n == numbers.end()) continue;
    const auto m = macro_of.find(n->second);
    if (m == macro_of.end()) continue;
    const auto s = sample_of.find(m->second);
    if (s == sample_of.end()) continue;
    for (std::size_t e = 0; e + 32 <= sdir.size() && be16(sdir, e) != 0xFFFF; e += 32) {
      if (be16(sdir, e) != s->second) continue;
      const u32 offset = be32(sdir, e + 4), rate = be16(sdir, e + 14), count = be32(sdir, e + 16) & 0xFFFFFF,
                format = be32(sdir, e + 16) >> 24, info = be32(sdir, e + 28);
      const u32 bytes = (count + 13) / 14 * 8;
      if (format != 0 || count == 0 || rate != 22050 || offset + bytes > samp.size() || info + 40 > sdir.size()) break;
      Sample& smp = out[code];
      smp.frames.assign(samp.begin() + offset, samp.begin() + offset + bytes);
      smp.count = count;
      smp.rate = rate;
      std::memcpy(smp.coefs, sdir.data() + info + 8, 32);
      break;
    }
  }
  return out;
}

// Calls made of this game's own words (the English pack's calls, group 06;
// the Italian pack gets the same): pieces of its countries' names, each
// read at a rate (> 1: higher), faded in and out, faded into the piece
// before or after a pause; the first pieces ("stretched") then slowed down
// as a whole without changing their pitch (WSOLA).
struct Piece {
  u32 entry;               // the call (group 06's entry: a country's)
  u32 from_ms, to_ms;      // to_ms 0: to its end
  float rate = 1.0f;
  u32 join_ms = 0;         // faded into the piece before; 0: after it
  u32 pause_ms = 0;        // silence before it (join_ms 0)
  u32 fade_in_ms = 0;
  u32 fade_out_ms = 0;
  float gain = 1.0f;
  bool stretched = true;
};
struct Recipe {
  const char* code;
  std::vector<Piece> pieces;
  double slower = 1.0;  // the stretched pieces' length times this
};
constexpr u32 kKorea = 0x01, kHongKong = 0x05, kItaly = 0x23, kNetherlands = 0x1C,
              kNorway = 0x32, kBulgaria = 0x34, kTogo = 0x39, kVenezuela = 0x3E;
constexpr u32 kEgypt = 0x1A, kAustria = 0x2C;  // unused: no team's numbers name them
// "t" after a pause: the start of Togo, softer.
Piece t_after(u32 pause_ms) { return {kTogo, 0, 20, 1.0f, 0, pause_ms, 0, 8, 0.6f, false}; }
const Recipe kRecipes[] = {
    // Hungary: "Hong" (Hong Kong), "-gari" (Bulgaria, without its "a"), the
    // falling "-ee" at the end of Italy, 14 % higher to meet the "i"'s pitch.
    {"hun",
     {{kHongKong, 0, 285}, {kBulgaria, 200, 560, 1.0f, 10}, {kItaly, 330, 0, 1.14f, 20, 0, 0, 150}}},
    // Wales: "wail" of Vene-zue-la, the "s" at the end of Netherlands.
    {"wal", {{kVenezuela, 360, 650, 1.0f, 0, 0, 15}, {kNetherlands, 630, 790, 1.0f, 15, 0, 0, 40}}, 1.35},
    // Kuwait: "Ko" (Korea), "-way" (Norway), "t".
    {"kuw",
     {{kKorea, 0, 130}, {kNorway, 335, 480, 1.0f, 20, 0, 0, 30}, t_after(68)},
     1.35},
    // Egypt and Austria: the game's own calls, which no team uses.
    {"egy", {{kEgypt, 0, 0, 1.0f, 0, 0, 0, 0, 1.0f, false}}},
    {"aut", {{kAustria, 0, 0, 1.0f, 0, 0, 0, 0, 1.0f, false}}},
};
constexpr u32 kRate = 22050;
u32 samples_of(u32 ms) { return static_cast<u32>(static_cast<u64>(ms) * kRate / 1000); }

// A call of a pack: entry `n` of a group's list, its tone, its sample.
std::optional<Sample> pack_call(const Bytes& tbl, const Bytes& bin, u16 group, u32 n) {
  if (tbl.size() < 0x80 || std::memcmp(tbl.data(), "gcaxDTPK", 8) != 0) return std::nullopt;
  auto section = [&](int k) { return be32(tbl, 0x58 + 4 * k); };
  const u32 groups = section(3), tones = section(4), samples = section(8);
  if (groups + 4 > tbl.size() || tones + 0x30 > tbl.size() || samples + 4 > tbl.size()) return std::nullopt;
  for (u32 g = 0; g <= tbl[groups]; ++g) {
    const u32 slot = groups + 4 + g * 4;
    if (slot + 4 > tbl.size() || be16(tbl, slot) != group) continue;
    const u32 list = groups + be16(tbl, slot + 2);
    if (list + 8 + n * 4 > tbl.size() || n > tbl[list]) return std::nullopt;
    const u32 e = groups + be32(tbl, list + 4 + n * 4);
    if (e + 6 > tbl.size()) return std::nullopt;
    const u32 tone = (tbl[e + 4] & 0x7Fu) * 128 + tbl[e + 2];
    if (tone > be16(tbl, tones + 0x10) || tones + 0x30 + tone * 0x40 + 4 > tbl.size()) return std::nullopt;
    const u32 index = be16(tbl, tones + 0x30 + tone * 0x40 + 2) - 0x100u;
    if (index > be32(tbl, samples) || samples + 4 + (index + 1) * 0x44 > tbl.size()) return std::nullopt;
    const u32 at = samples + 4 + index * 0x44, start = be32(tbl, at), nibbles = be32(tbl, at + 8);
    Sample out;
    out.count = nibbles / 16 * 14 + (nibbles % 16 > 2 ? nibbles % 16 - 2 : 0);
    out.rate = be16(tbl, at + 0x3C);
    const u32 bytes = (out.count + 13) / 14 * 8;
    if (out.count == 0 || start + bytes > bin.size() || out.rate != 22050) return std::nullopt;
    out.frames.assign(bin.begin() + start, bin.begin() + start + bytes);
    std::memcpy(out.coefs, tbl.data() + at + 0x0C, 32);
    return out;
  }
  return std::nullopt;
}

int coef(const u8* coefs, int k) { return static_cast<std::int16_t>(coefs[2 * k] << 8 | coefs[2 * k + 1]); }

int decode_one(int nibble, int scale, int c1, int c2, int h1, int h2) {
  return std::clamp((nibble * (1 << scale) * 2048 + 1024 + c1 * h1 + c2 * h2) >> 11, -32768, 32767);
}

std::vector<float> decode(const Sample& s) {
  std::vector<float> out;
  out.reserve(s.count);
  int h1 = 0, h2 = 0;
  for (std::size_t f = 0; f * 8 + 8 <= s.frames.size() && out.size() < s.count; ++f) {
    const u8* p = s.frames.data() + f * 8;
    const int c1 = coef(s.coefs, 2 * (p[0] >> 4 & 7)), c2 = coef(s.coefs, 2 * (p[0] >> 4 & 7) + 1);
    for (int i = 0; i < 14 && out.size() < s.count; ++i) {
      int n = i % 2 ? p[1 + i / 2] & 15 : p[1 + i / 2] >> 4;
      if (n >= 8) n -= 16;
      const int v = decode_one(n, p[0] & 15, c1, c2, h1, h2);
      out.push_back(static_cast<float>(v));
      h2 = h1;
      h1 = v;
    }
  }
  return out;
}

// DSP-ADPCM of `pcm` with `coefs`: per frame of 14 samples, the predictor
// and the scale that come closest.
Sample encode(const std::vector<float>& pcm, const u8* coefs) {
  Sample out;
  out.count = static_cast<u32>(pcm.size());
  out.rate = 22050;
  std::memcpy(out.coefs, coefs, 32);
  int h1 = 0, h2 = 0;
  for (std::size_t at = 0; at < pcm.size(); at += 14) {
    double best = -1;
    u8 frame[8] = {};
    int best_h1 = 0, best_h2 = 0;
    for (int pred = 0; pred < 8; ++pred)
      for (int scale = 0; scale < 12; ++scale) {
        const int c1 = coef(coefs, 2 * pred), c2 = coef(coefs, 2 * pred + 1);
        int a = h1, b = h2;
        double error = 0;
        u8 f[8] = {static_cast<u8>(pred << 4 | scale)};
        for (std::size_t i = 0; i < 14; ++i) {
          const double x = at + i < pcm.size() ? pcm[at + i] : 0.0;
          const double guess = (c1 * a + c2 * b) / 2048.0;
          const int n = std::clamp(static_cast<int>(std::lround((x - guess) / (1 << scale))), -8, 7);
          const int v = decode_one(n, scale, c1, c2, a, b);
          error += (x - v) * (x - v);
          f[1 + i / 2] |= static_cast<u8>(i % 2 ? n & 15 : (n & 15) << 4);
          b = a;
          a = v;
        }
        if (best < 0 || error < best) best = error, std::memcpy(frame, f, 8), best_h1 = a, best_h2 = b;
      }
    out.frames.insert(out.frames.end(), frame, frame + 8);
    h1 = best_h1;
    h2 = best_h2;
  }
  return out;
}

// Slower by `factor` with the same pitch: WSOLA, 30 ms windows at half
// their length apart, each taken where it best continues the one before
// (within 10 ms of where it would be).
std::vector<float> slow_down(const std::vector<float>& x, double factor) {
  constexpr int kN = 662, kHop = kN / 2, kTolerance = 220;
  std::vector<float> win(kN);
  for (int i = 0; i < kN; ++i) win[static_cast<std::size_t>(i)] = static_cast<float>(0.5 - 0.5 * std::cos(2 * 3.141592653589793 * i / kN));
  const int off = kN + kTolerance;
  std::vector<float> pad(static_cast<std::size_t>(off) + x.size() + 2 * kN + kTolerance, 0.0f);
  std::copy(x.begin(), x.end(), pad.begin() + off);
  const int count = static_cast<int>(std::ceil(static_cast<double>(x.size()) * factor / kHop)) + 1;
  std::vector<double> out(static_cast<std::size_t>(count) * kHop + kN, 0.0), norm(out.size(), 0.0);
  int prev = -1;
  for (int k = 0; k < count; ++k) {
    const int nominal = off + static_cast<int>(std::nearbyint(k * (kHop / factor)));
    int pos = nominal;
    if (prev >= 0) {
      const float* want = pad.data() + prev + kHop;
      double want_energy = 0;
      for (int i = 0; i < kN; ++i) want_energy += static_cast<double>(want[i]) * want[i];
      double best = -1e300;
      for (int d = -kTolerance; d <= kTolerance; ++d) {
        const float* seg = pad.data() + nominal + d;
        double dot = 0, energy = 0;
        for (int i = 0; i < kN; ++i) dot += static_cast<double>(seg[i]) * want[i], energy += static_cast<double>(seg[i]) * seg[i];
        const double c = dot / (std::sqrt(energy * want_energy) + 1e-9);
        if (c > best) best = c, pos = nominal + d;
      }
    }
    for (int i = 0; i < kN; ++i) {
      out[static_cast<std::size_t>(k * kHop + i)] += pad[static_cast<std::size_t>(pos + i)] * win[static_cast<std::size_t>(i)];
      norm[static_cast<std::size_t>(k * kHop + i)] += win[static_cast<std::size_t>(i)];
    }
    prev = pos;
  }
  std::vector<float> result(static_cast<std::size_t>(std::nearbyint(static_cast<double>(x.size()) * factor)));
  for (std::size_t i = 0; i < result.size(); ++i) result[i] = static_cast<float>(out[i] / std::max(norm[i], 1e-3));
  return result;
}

std::optional<Sample> made_call(const Bytes& tbl, const Bytes& bin, const Recipe& recipe) {
  std::vector<float> pcm;
  std::optional<Sample> last;
  bool stretched = false;
  for (const Piece& piece : recipe.pieces) {
    if (!piece.stretched && !stretched) {
      if (recipe.slower != 1.0) pcm = slow_down(pcm, recipe.slower);
      stretched = true;
    }
    last = pack_call(tbl, bin, kGroupCalls[0], piece.entry);
    if (!last) return std::nullopt;
    const std::vector<float> all = decode(*last);
    const u32 from = samples_of(piece.from_ms);
    const u32 to = piece.to_ms ? std::min<u32>(samples_of(piece.to_ms), static_cast<u32>(all.size())) : static_cast<u32>(all.size());
    if (to < from + 2) return std::nullopt;
    // From..to, read at `rate` (linear between the samples).
    std::vector<float> part;
    if (piece.rate == 1.0f) {
      part.assign(all.begin() + from, all.begin() + to);
    } else {
      const double span = to - from - 1;
      for (u32 k = 0; k * static_cast<double>(piece.rate) < span; ++k) {
        const double t = k * static_cast<double>(piece.rate);
        const u32 i = from + static_cast<u32>(t);
        const float f = static_cast<float>(t - static_cast<u32>(t));
        part.push_back(all[i] * (1 - f) + all[i + 1] * f);
      }
    }
    std::size_t n = std::min<std::size_t>(samples_of(piece.fade_in_ms), part.size());
    for (std::size_t i = 0; i < n; ++i) part[i] *= n > 1 ? static_cast<float>(i) / static_cast<float>(n - 1) : 0.0f;
    n = std::min<std::size_t>(samples_of(piece.fade_out_ms), part.size());
    for (std::size_t i = 0; i < n; ++i) {
      const float r = n > 1 ? 1 - static_cast<float>(i) / static_cast<float>(n - 1) : 0.0f;
      part[part.size() - n + i] *= r * r;
    }
    for (float& v : part) v *= piece.gain;
    pcm.insert(pcm.end(), samples_of(piece.pause_ms), 0.0f);
    n = std::min<std::size_t>({samples_of(piece.join_ms), pcm.size(), part.size()});
    for (std::size_t i = 0; i < n; ++i) {
      const float r = n > 1 ? static_cast<float>(i) / static_cast<float>(n - 1) : 1.0f;
      float& into = pcm[pcm.size() - n + i];
      into = into * (1 - r) + part[i] * r;
    }
    pcm.insert(pcm.end(), part.begin() + static_cast<std::ptrdiff_t>(n), part.end());
  }
  if (!stretched && recipe.slower != 1.0) pcm = slow_down(pcm, recipe.slower);
  return encode(pcm, last->coefs);
}

// Virtua Striker 2002 beside this game's image (.iso, .gcm or .ciso): its
// sounds' folder.
std::optional<std::pair<std::string, std::string>> find_vs2002(const disc::Image& disc) {
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path own = os::utf8_path(disc.path());
  for (const auto& entry : fs::directory_iterator(own.parent_path(), ec)) {
    if (!entry.is_regular_file(ec) || fs::equivalent(entry.path(), own, ec)) continue;
    std::string ext = os::utf8(entry.path().extension());
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext != ".iso" && ext != ".gcm" && ext != ".ciso") continue;
    disc::Image img;
    const std::string path = os::utf8(entry.path());
    if (!img.open(path, nullptr) || img.game_id().compare(0, 3, "GVS") != 0) continue;
    for (const char* dir : {"vs3us/sound/SE/", "vs3/sound/SE/", "vs3eu/sound/SE/", "vs3jp/sound/SE/"}) {
      u64 offset;
      u32 size;
      if (img.find_file(std::string(dir) + "vs3.sdir", &offset, &size)) return std::make_pair(path, std::string(dir));
    }
  }
  return std::nullopt;
}

// The pack with the calls added: entries kFirstEntry + i of groups 06 and
// 07 for new team i. False if the table is not as expected.
bool add_calls(Bytes& tbl, Bytes& bin, const std::array<const Sample*, kNewCount>& calls) {
  if (tbl.size() < 0x80 || std::memcmp(tbl.data(), "gcaxDTPK", 8) != 0 || bin.size() < 0x20 ||
      std::memcmp(bin.data(), "gcaxPCMD", 8) != 0)
    return false;
  auto section = [&](int k) { return be32(tbl, 0x58 + 4 * k); };
  const u32 groups = section(3), tones = section(4), samples = section(8);
  if (groups + 4 > tbl.size() || tones + 0x30 > tbl.size() || samples + 4 > tbl.size()) return false;
  const u32 tone_count = be16(tbl, tones + 0x10) + 1u, sample_count = be32(tbl, samples) + 1u;
  const u32 tones_end = tones + 0x30 + tone_count * 0x40, samples_end = samples + 4 + sample_count * 0x44;
  if (tones_end > tbl.size() || samples_end > tbl.size() || samples_end < tones_end) return false;
  // Groups 06 and 07.
  const u32 group_count = tbl[groups] + 1u;
  u32 group_at[2] = {}, group_slot[2] = {};
  for (u32 g = 0; g < group_count; ++g) {
    const u32 slot = groups + 4 + g * 4;
    if (slot + 4 > tbl.size()) return false;
    for (int k = 0; k < 2; ++k)
      if (be16(tbl, slot) == kGroupCalls[k]) group_at[k] = groups + be16(tbl, slot + 2), group_slot[k] = slot;
  }
  if (!group_at[0] || !group_at[1]) return false;

  Bytes out(tbl.begin(), tbl.begin() + samples_end);
  const u32 first_sample = sample_count, first_tone = tone_count;
  // The samples, after the pack's (each at a multiple of 32), described as
  // the pack's first one is.
  u32 added = 0;
  std::array<int, kNewCount> tone_of{};
  tone_of.fill(-1);
  for (int i = 0; i < kNewCount; ++i) {
    const Sample* s = calls[static_cast<std::size_t>(i)];
    if (!s) continue;
    pad_to(bin, 32);
    const u32 start = static_cast<u32>(bin.size());
    bin.insert(bin.end(), s->frames.begin(), s->frames.end());
    // A sample may not end at a frame's start: the DSP's end address (start
    // + nibbles) would then be a frame's first or second nibble, which it
    // never stops at (it plays on through the audio memory). The game's own
    // samples never end so; one that would (Rev A's Wales: 1066 whole
    // frames) loses its last sample.
    const u32 count = s->count % 14 ? s->count : s->count - 1;
    const u32 nibbles = count / 14 * 16 + count % 14 + 2;
    Bytes e(tbl.begin() + samples + 4, tbl.begin() + samples + 4 + 0x44);
    put32(e, 0x00, start);
    put32(e, 0x04, 2);
    put32(e, 0x08, nibbles);
    std::memcpy(e.data() + 0x0C, s->coefs, 32);
    put16(e, 0x2C, 0);
    put16(e, 0x2E, s->frames[0]);
    for (u32 k = 0x30; k < 0x3A; k += 2) put16(e, k, 0);
    put16(e, 0x3A, 0x0200);
    put16(e, 0x3C, s->rate);
    put16(e, 0x3E, 0);
    put32(e, 0x40, nibbles / 2);
    out.insert(out.end(), e.begin(), e.end());
    tone_of[static_cast<std::size_t>(i)] = static_cast<int>(first_tone + added);
    ++added;
  }
  if (!added) return false;
  put32(out, samples, first_sample + added - 1);
  pad_to(bin, 32);
  put32(bin, 0x0C, static_cast<u32>(bin.size() - 0x20));
  if (bin.size() + 0x20 > kCallsSlot) return false;

  // Groups 06 and 07, moved after the samples (a group's offset has 16
  // bits) with entries up to kFirstEntry + the new teams: their own, entry 0
  // again (never asked for) up to the new ones.
  for (int k = 0; k < 2; ++k) {
    const u32 old = group_at[k], old_count = tbl[old] + 1u, count = kFirstEntry + kNewCount;
    if (old_count > kFirstEntry) return false;
    pad_to(out, 4);
    const u32 at = static_cast<u32>(out.size());
    if (at - groups > 0xFFFF) return false;
    out.resize(at + 4 + count * 4, 0);
    out[at] = static_cast<u8>(count - 1);
    for (u32 n = 0; n < count; ++n) {
      const u32 entry = static_cast<u32>(out.size());
      put32(out, at + 4 + n * 4, entry - groups);
      const u32 from = groups + be32(tbl, old + 4 + (n < old_count ? n : 0) * 4);
      Bytes e(tbl.begin() + from, tbl.begin() + from + 6);
      const int i = static_cast<int>(n) - kFirstEntry;
      if (i >= 0 && tone_of[static_cast<std::size_t>(i)] >= 0) {
        const u32 tone = static_cast<u32>(tone_of[static_cast<std::size_t>(i)]);
        e[2] = static_cast<u8>(tone & 0x7F);
        e[4] = static_cast<u8>(0x80 | tone >> 7);
      }
      out.insert(out.end(), e.begin(), e.end());
    }
    put16(out, group_slot[k] + 2, at - groups);
  }
  // The tones, moved to the end with the new ones after the pack's.
  pad_to(out, 32);
  const u32 new_tones = static_cast<u32>(out.size());
  out.insert(out.end(), tbl.begin() + tones, tbl.begin() + tones_end);
  const u32 template_tone = tones + 0x30;  // the first call's tone (group 06's entry 0 is tone 0)
  for (u32 k = 0; k < added; ++k) {
    Bytes t(tbl.begin() + template_tone, tbl.begin() + template_tone + 0x40);
    t[0] = static_cast<u8>(first_tone + k);
    put16(t, 2, 0x100 + first_sample + k);
    out.insert(out.end(), t.begin(), t.end());
  }
  put16(out, new_tones + 0x10, first_tone + added - 1);
  put32(out, 0x58 + 4 * 4, new_tones);

  pad_to(out, 32);
  put32(out, 0x0C, static_cast<u32>(out.size() - 0x20));
  if (out.size() + 0x20 > kTableSlot) return false;
  tbl = std::move(out);
  return true;
}

}  // namespace

void prepare(u8* base, const disc::Image& disc) {
  std::map<std::string, Sample> samples;
  const auto found = find_vs2002(disc);
  if (found) {
    disc::Image vs2002;
    if (vs2002.open(found->first, nullptr)) samples = read_calls(vs2002, found->second);
    if (samples.empty()) std::fprintf(stderr, "[vs4] voices: %s has none of the calls\n", found->first.c_str());
  }
  // Where each call comes from; the better source wins: Rev A's (the
  // game's own announcer), then this game's own words, then Virtua Striker 2002's.
  std::map<std::string, int> source;  // 0 Virtua Striker 2002, 1 this game, 2 Rev A
  for (const auto& entry : samples) source[entry.first] = 0;
  Bytes english_tbl, english_bin;
  if (disc.read_file("sound/SE/PACK0.tbl", &english_tbl) && disc.read_file("sound/SE/PACK0.bin", &english_bin))
    for (const Recipe& recipe : kRecipes)
      if (auto made = made_call(english_tbl, english_bin, recipe)) samples[recipe.code] = std::move(*made), source[recipe.code] = 1;
  if (const disc::Image* rev_a = vs4_rev_a::image(disc)) {
    Bytes tbl, bin;
    if (rev_a->read_file("sound/SE/PACK0.tbl", &tbl) && rev_a->read_file("sound/SE/PACK0.bin", &bin))
      for (const auto& [code, entry] : kRevACalls)
        if (auto s = pack_call(tbl, bin, kGroupCalls[0], entry)) samples[code] = std::move(*s), source[code] = 2;
  }
  std::array<const Sample*, kNewCount> calls{};
  int have = 0;
  for (int i = 0; i < kNewCount; ++i) {
    const auto s = samples.find(vs4_teams::kNewTeams[i].code);
    if (s != samples.end()) calls[static_cast<std::size_t>(i)] = &s->second, ++have;
  }
  if (!have) {
    std::fprintf(stderr, "[vs4] voices: the new teams have no calls\n");
    return;
  }
  // Both packs, made bigger: laid past the image's end (disc_files.h).
  bool ok = true;
  for (const char* pack : {"sound/SE/PACK0", "sound/SE/PACK1"}) {
    Bytes tbl, bin;
    const std::string name(pack);
    if (!disc.read_file(name + ".tbl", &tbl) || !disc.read_file(name + ".bin", &bin) || !add_calls(tbl, bin, calls)) {
      std::fprintf(stderr, "[vs4] voices: %s is not as expected, left as it is\n", pack);
      ok = false;
      continue;
    }
    // The samples first: the table is only switched when they are there.
    if (!vs4_disc_files::replace(base, disc, name + ".bin", std::move(bin)) ||
        !vs4_disc_files::replace(base, disc, name + ".tbl", std::move(tbl)))
      ok = false;
  }
  if (!ok) return;  // the call numbers would not be the same in both packs
  for (int i = 0; i < kNewCount; ++i)
    if (calls[static_cast<std::size_t>(i)])
      for (int k = 0; k < 2; ++k)
        g_calls[static_cast<std::size_t>(i)][static_cast<std::size_t>(k)] =
            static_cast<u32>(kGroupCalls[k]) << 16 | static_cast<u32>(kFirstEntry + i) << 8;
  int from[3] = {};
  for (int i = 0; i < kNewCount; ++i)
    if (calls[static_cast<std::size_t>(i)]) ++from[source[vs4_teams::kNewTeams[i].code]];
  std::fprintf(stderr,
               "[vs4] voices: %d new team call(s): %d from Virtua Striker 4 (Rev A), %d from Virtua Striker 2002, %d of "
               "the game's own words\n",
               have, from[2], from[0], from[1]);
}

u32 call(int index, int which) {
  if (index < 0 || index >= kNewCount || which < 0 || which > 1) return 0;
  return g_calls[static_cast<std::size_t>(index)][static_cast<std::size_t>(which)];
}

std::string vs2002_image(const disc::Image& disc, std::string* root) {
  const auto found = find_vs2002(disc);
  if (!found) return {};
  const std::string& sound = found->second;  // e.g. vs3us/sound/SE/
  *root = sound.substr(0, sound.find("sound/"));
  return found->first;
}

}  // namespace vs4_voices
