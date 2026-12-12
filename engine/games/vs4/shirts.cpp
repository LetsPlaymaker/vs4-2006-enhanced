// SPDX-License-Identifier: GPL-3.0-or-later

#include "shirts.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "disc/disc.h"
#include "names.h"
#include "ppc/memory.h"

namespace vs4_shirts {

namespace {

using gekko::u16;
using gekko::u32;
using gekko::u64;
using gekko::u8;

constexpr int kW = 256, kH = 128;              // a shirt's picture
constexpr u32 kPictureSize = kW * kH * 2;      // RGB565, its first level
constexpr int kLevels = 9;                     // 256x128 down to 1x1: the GPU reads as many as the texture has
constexpr u32 kSlotSize = 128 << 10;           // a copy with its levels (87 KiB)
constexpr u32 kSpareBase = 0x01800000;         // physical: after the game's 24 MiB
constexpr int kSlots = static_cast<int>(kSpareMemory / kSlotSize);
constexpr float kCentreX = 75.5f;              // the name's centre on every shirt
constexpr int kMaxNameWidth = 98;              // pixels
constexpr int kMasterScale = 4;                // letters are kept at 4x their height
constexpr u32 kTeamCopies = 0x8067EFB4;        // the two sides' copies of their teams' records
constexpr u32 kTeamCopySize = 33 * 0x4C;

// The countries' names as their shirts have them ('|' between two lines).
constexpr std::pair<const char*, const char*> kCountries[] = {
    {"ang", "ANGOLA"}, {"arg", "ARGENTINA"}, {"aus", "AUSTRALIA"}, {"aut", "AUSTRIA"}, {"bel", "BELGIUM"},
    {"bhr", "BAHRAIN"}, {"bih", "BOSNIA|-HERZ."}, {"bol", "BOLIVIA"}, {"bra", "BRASIL"}, {"bul", "BULGARIA"},
    {"chi", "CHILE"}, {"chn", "CHINA"}, {"civ", "COTE|D'IVOIRE"}, {"cmr", "CAMEROON"}, {"col", "COLOMBIA"},
    {"crc", "COSTA|RICA"}, {"cro", "CROATIA"}, {"cze", "CZECH"}, {"den", "DENMARK"}, {"ecu", "ECUADOR"},
    {"egy", "EGYPT"}, {"eng", "ENGLAND"}, {"esp", "ESPANA"}, {"fij", "FIJI"}, {"fin", "FINLAND"},
    {"fra", "FRANCE"}, {"ger", "GERMANY"}, {"gha", "GHANA"}, {"gre", "GREECE"}, {"gua", "GUATEMALA"},
    {"hkg", "HONGKONG"}, {"hon", "HONDURAS"}, {"hun", "HUNGARY"}, {"irl", "IRELAND"}, {"irn", "IRAN"},
    {"isr", "ISRAEL"}, {"ita", "ITALIA"}, {"jam", "JAMAICA"}, {"jpn", "JAPAN"}, {"kor", "KOREA"},
    {"ksa", "SAUDI|ARABIA"}, {"kuw", "KUWAIT"}, {"lbr", "LIBERIA"}, {"lva", "LATVIA"}, {"mar", "MOROCCO"},
    {"mex", "MEXICO"}, {"ned", "HOLLAND"}, {"nga", "NIGERIA"}, {"nor", "NORWAY"}, {"nzl", "NEWZEALAND"},
    {"par", "PARAGUAY"}, {"per", "PERU"}, {"pol", "POLAND"}, {"por", "PORTUGAL"}, {"qat", "QATAR"},
    {"rou", "ROMANIA"}, {"rsa", "SOUTHAFRICA"}, {"rus", "RUSSIA"}, {"sco", "SCOTLAND"}, {"sen", "SENEGAL"},
    {"sol", "SOLOMON"}, {"sui", "SWITZERLAND"}, {"svk", "SLOVAKIA"}, {"svn", "SLOVENIA"}, {"swe", "SWEDEN"},
    {"tah", "TAHITI"}, {"tga", "TONGA"}, {"tha", "THAILAND"}, {"tog", "TOGO"}, {"tri", "TRINIDAD"},
    {"tun", "TUNISIA"}, {"tur", "TURKEY"}, {"uae", "UAE"}, {"ukr", "UKRAINE"}, {"uru", "URUGUAY"},
    {"usa", "USA"}, {"uzb", "UZBEKISTAN"}, {"ven", "VENEZUELA"}, {"wal", "WALES"}, {"yug", "YUGOSLAVIA"},
};

// ---------------------------------------------------------------- pictures

// A single-channel map (alpha, luminance), rows of `w`.
struct Map {
  int w = 0, h = 0;
  std::vector<float> v;
  Map() = default;
  Map(int w_, int h_, float fill = 0) : w(w_), h(h_), v(static_cast<std::size_t>(w_) * h_, fill) {}
  float& at(int y, int x) { return v[static_cast<std::size_t>(y) * w + x]; }
  float at(int y, int x) const { return v[static_cast<std::size_t>(y) * w + x]; }
};

struct Rgb {
  float r = 0, g = 0, b = 0;
};

// A shirt's picture as floats (0..255).
struct Picture {
  std::vector<Rgb> px = std::vector<Rgb>(kW * kH);
  Rgb& at(int y, int x) { return px[static_cast<std::size_t>(y) * kW + x]; }
  const Rgb& at(int y, int x) const { return px[static_cast<std::size_t>(y) * kW + x]; }
};

float diff(const Rgb& a, const Rgb& b) { return std::fabs(a.r - b.r) + std::fabs(a.g - b.g) + std::fabs(a.b - b.b); }

// RGB565 in 4x4 tiles, big-endian.
void decode(const u8* src, Picture* out) {
  std::size_t i = 0;
  for (int ty = 0; ty < kH; ty += 4)
    for (int tx = 0; tx < kW; tx += 4)
      for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x, i += 2) {
          const u32 v = (static_cast<u32>(src[i]) << 8) | src[i + 1];
          out->at(ty + y, tx + x) = {static_cast<float>(((v >> 11) & 31) * 255 / 31),
                                     static_cast<float>(((v >> 5) & 63) * 255 / 63),
                                     static_cast<float>((v & 31) * 255 / 31)};
        }
}

// One level (w x h, rows of w), in 4x4 tiles (a level under 4 texels wide or
// high fills its one tile's row or column with its last texel). Returns the
// bytes written.
u32 encode_level(const std::vector<Rgb>& px, int w, int h, u8* dst) {
  auto q = [](float c, int top) {
    return static_cast<u32>(std::clamp(static_cast<int>(std::lround(c * top / 255.0f)), 0, top));
  };
  std::size_t i = 0;
  for (int ty = 0; ty < h; ty += 4)
    for (int tx = 0; tx < w; tx += 4)
      for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x, i += 2) {
          const Rgb& p = px[static_cast<std::size_t>(std::min(ty + y, h - 1)) * w + std::min(tx + x, w - 1)];
          const u32 v = (q(p.r, 31) << 11) | (q(p.g, 63) << 5) | q(p.b, 31);
          dst[i] = static_cast<u8>(v >> 8);
          dst[i + 1] = static_cast<u8>(v);
        }
  return static_cast<u32>(i);
}

// The picture and its smaller levels (each the average of 2x2 of the one
// before), one after the other as the GPU reads a texture's mipmaps: far
// away the game draws the shirt from those.
void encode(const Picture& in, u8* dst) {
  std::vector<Rgb> level = in.px;
  int w = kW, h = kH;
  for (int l = 0; l < kLevels; ++l) {
    dst += encode_level(level, w, h, dst);
    const int nw = std::max(w / 2, 1), nh = std::max(h / 2, 1);
    std::vector<Rgb> next(static_cast<std::size_t>(nw) * nh);
    for (int y = 0; y < nh; ++y)
      for (int x = 0; x < nw; ++x) {
        Rgb sum;
        for (int dy = 0; dy < 2; ++dy)
          for (int dx = 0; dx < 2; ++dx) {
            const Rgb& p = level[static_cast<std::size_t>(std::min(2 * y + dy, h - 1)) * w + std::min(2 * x + dx, w - 1)];
            sum.r += p.r, sum.g += p.g, sum.b += p.b;
          }
        next[static_cast<std::size_t>(y) * nw + x] = {sum.r / 4, sum.g / 4, sum.b / 4};
      }
    level.swap(next);
    w = nw, h = nh;
  }
}

// Resampled to nw x nh with a triangle filter that widens when shrinking.
Map resample(const Map& in, int nw, int nh) {
  auto pass = [](const std::vector<float>& src, int len, int lines, int nlen, bool rows) {
    // rows: resample along x of each of `lines` rows of `len`; else along y
    std::vector<float> out(static_cast<std::size_t>(nlen) * lines, 0.0f);
    const float scale = static_cast<float>(len) / nlen;
    const float support = std::max(1.0f, scale);
    for (int j = 0; j < nlen; ++j) {
      const float centre = (j + 0.5f) * scale;
      const int lo = std::max(0, static_cast<int>(std::floor(centre - support)));
      const int hi = std::min(len - 1, static_cast<int>(std::ceil(centre + support)));
      float wsum = 0;
      std::vector<std::pair<int, float>> taps;
      for (int k = lo; k <= hi; ++k) {
        const float w = std::max(0.0f, 1.0f - std::fabs((k + 0.5f - centre) / support));
        if (w > 0) taps.emplace_back(k, w), wsum += w;
      }
      for (int l = 0; l < lines; ++l) {
        float acc = 0;
        for (auto [k, w] : taps) acc += w * (rows ? src[static_cast<std::size_t>(l) * len + k] : src[static_cast<std::size_t>(k) * lines + l]);
        (rows ? out[static_cast<std::size_t>(l) * nlen + j] : out[static_cast<std::size_t>(j) * lines + l]) = wsum > 0 ? acc / wsum : 0;
      }
    }
    return out;
  };
  Map out(nw, nh);
  if (in.w == 0 || in.h == 0 || nw <= 0 || nh <= 0) return out;
  const std::vector<float> wide = pass(in.v, in.w, in.h, nw, true);
  out.v = pass(wide, in.h, nw, nh, false);
  return out;
}

Map dilate(const Map& m) {
  Map g = m;
  for (int y = 0; y < m.h; ++y)
    for (int x = 0; x < m.w; ++x) {
      float v = m.at(y, x);
      if (y > 0) v = std::max(v, m.at(y - 1, x));
      if (y + 1 < m.h) v = std::max(v, m.at(y + 1, x));
      if (x > 0) v = std::max(v, m.at(y, x - 1));
      if (x + 1 < m.w) v = std::max(v, m.at(y, x + 1));
      g.at(y, x) = v;
    }
  return g;
}

// Runs of true in `flags`: [start, end) pairs, joined over gaps of up to max_gap.
std::vector<std::pair<int, int>> runs(const std::vector<bool>& flags, int max_gap = 0) {
  std::vector<std::pair<int, int>> out;
  int start = -1, last = -1;
  for (int i = 0; i < static_cast<int>(flags.size()); ++i) {
    if (!flags[i]) continue;
    if (start < 0) start = i;
    else if (i - last > max_gap + 1) out.emplace_back(start, last + 1), start = i;
    last = i;
  }
  if (start >= 0) out.emplace_back(start, last + 1);
  return out;
}

// ---------------------------------------------------------------- the country's lettering

struct Box {
  int y0, y1, x0, x1;  // rows y0..y1-1, columns x0..x1-1
};

// Where the country's name is: found by its letters' sharp left and right edges.
// Thin stripes down the shirt (Ireland, Uruguay) have such edges in nearly
// every row: their columns do not count when looking for the name's rows,
// and only extend no gap when looking for its width. The width is that of
// both ways (and of the rows found with the stripes), so that no letter is
// left out.
bool find_name(const Picture& p, Box* box) {
  Map lum(kW, kH);
  for (int y = 0; y < kH; ++y)
    for (int x = 0; x < kW; ++x) {
      const Rgb& c = p.at(y, x);
      lum.at(y, x) = 0.299f * c.r + 0.587f * c.g + 0.114f * c.b;
    }
  std::vector<std::vector<bool>> edge(kH, std::vector<bool>(kW, false));
  for (int y = 0; y < kH; ++y)
    for (int x = 1; x < kW; ++x) edge[y][x] = std::fabs(lum.at(y, x) - lum.at(y, x - 1)) > 28;
  constexpr int kRow0 = 10, kRow1 = 56, kHalf = 62;
  std::vector<bool> stripe(kW, false);
  for (int x = 0; x < kW; ++x) {
    int n = 0;
    for (int y = kRow0; y < kRow1; ++y) n += edge[y][x];
    stripe[x] = n > (kRow1 - kRow0) / 2;
  }
  const int core0 = static_cast<int>(kCentreX - 30), core1 = static_cast<int>(kCentreX + 30);
  const int xa = static_cast<int>(kCentreX - kHalf), xb = static_cast<int>(kCentreX + kHalf) + 1;
  // The name's rows: the longest run of rows with many edges in the middle.
  auto find_rows = [&](bool skip_stripes, int* y0, int* y1) {
    std::vector<int> prof(kRow1 - kRow0, 0);
    int top = 0;
    for (int y = kRow0; y < kRow1; ++y) {
      for (int x = core0; x < core1; ++x) prof[y - kRow0] += edge[y][x] && !(skip_stripes && stripe[x]);
      top = std::max(top, prof[y - kRow0]);
    }
    if (top < 6) return false;
    std::vector<bool> rows(prof.size());
    for (std::size_t i = 0; i < prof.size(); ++i) rows[i] = prof[i] >= std::max(6.0f, 0.35f * top);
    std::pair<int, int> best{0, 0};
    for (auto r : runs(rows, 3))
      if (r.second - r.first > best.second - best.first) best = r;
    *y0 = kRow0 + best.first, *y1 = kRow0 + best.second;
    return *y1 - *y0 >= 6;
  };
  // Its columns, in those rows: out from the centre, over gaps of up to 9
  // columns (between letters and words).
  auto find_columns = [&](int y0, int y1, bool skip_stripes, int* lo, int* hi) {
    const int h = y1 - y0;
    std::vector<bool> cols(xb - xa);
    for (int x = xa; x < xb; ++x) {
      int inside = 0, outside = 0;
      for (int y = y0; y < y1; ++y) inside += edge[y][x];
      for (int y = std::max(y0 - h, 0); y < y0; ++y) outside += edge[y][x];
      for (int y = y1; y < std::min(y1 + h, kH); ++y) outside += edge[y][x];
      cols[x - xa] = inside - outside >= 2;
    }
    const int c = static_cast<int>(kCentreX) - xa;
    *lo = c, *hi = c;
    int gap = 0;
    for (int x = c; x >= 0; --x) {
      if (skip_stripes && stripe[xa + x]) continue;
      if (cols[x]) *lo = x, gap = 0;
      else if (++gap > 9) break;
    }
    gap = 0;
    for (int x = c; x < static_cast<int>(cols.size()); ++x) {
      if (skip_stripes && stripe[xa + x]) continue;
      if (cols[x]) *hi = x, gap = 0;
      else if (++gap > 9) break;
    }
  };
  int y0, y1;
  if (!find_rows(true, &y0, &y1)) return false;
  int lo, hi, lo2, hi2;
  find_columns(y0, y1, false, &lo, &hi);
  find_columns(y0, y1, true, &lo2, &hi2);
  lo = std::min(lo, lo2), hi = std::max(hi, hi2);
  int s0, s1;
  if (find_rows(false, &s0, &s1)) {
    find_columns(s0, s1, false, &lo2, &hi2);
    if (hi2 - lo2 >= 8) lo = std::min(lo, lo2), hi = std::max(hi, hi2);
  }
  if (hi - lo < 8) return false;
  *box = {y0 - 1, y1 + 1, xa + lo - 1, xa + hi + 2};
  return true;
}

// The cloth without the lettering: its pixels filled from the cloth around
// them (vertical neighbours count three times, so that stripes and folds,
// which run down the shirt, go on through it).
Picture clean(const Picture& p, const Box& b) {
  constexpr int kPad = 2, kIterations = 400;
  const int Y0 = std::max(b.y0 - kPad, 1), Y1 = std::min(b.y1 + kPad, kH - 1);
  const int X0 = std::max(b.x0 - kPad, 1), X1 = std::min(b.x1 + kPad, kW - 1);
  Picture out = p;
  const int rows = Y1 - Y0, cols = X1 - X0;
  std::vector<bool> mask(static_cast<std::size_t>(rows) * cols, false);
  std::vector<Rgb> guess(mask.size());
  for (int y = Y0; y < Y1; ++y)
    for (int x = X0; x < X1; ++x) {
      const float t = static_cast<float>(y - (Y0 - 1)) / static_cast<float>(Y1 - (Y0 - 1));
      const Rgb& a = p.at(Y0 - 1, x);
      const Rgb& c = p.at(Y1, x);
      const Rgb g{a.r * (1 - t) + c.r * t, a.g * (1 - t) + c.g * t, a.b * (1 - t) + c.b * t};
      guess[static_cast<std::size_t>(y - Y0) * cols + (x - X0)] = g;
      mask[static_cast<std::size_t>(y - Y0) * cols + (x - X0)] = diff(p.at(y, x), g) > 30;
    }
  std::vector<bool> grown = mask;
  for (int y = 0; y < rows; ++y)
    for (int x = 0; x < cols; ++x) {
      if (!mask[static_cast<std::size_t>(y) * cols + x]) continue;
      if (y > 0) grown[static_cast<std::size_t>(y - 1) * cols + x] = true;
      if (y + 1 < rows) grown[static_cast<std::size_t>(y + 1) * cols + x] = true;
      if (x > 0) grown[static_cast<std::size_t>(y) * cols + x - 1] = true;
      if (x + 1 < cols) grown[static_cast<std::size_t>(y) * cols + x + 1] = true;
    }
  for (int y = 0; y < rows; ++y)
    for (int x = 0; x < cols; ++x)
      if (grown[static_cast<std::size_t>(y) * cols + x]) out.at(Y0 + y, X0 + x) = guess[static_cast<std::size_t>(y) * cols + x];
  // the area with a border of one pixel, worked on by itself
  constexpr float kV = 3, kHz = 1;
  const int aw = cols + 2, ah = rows + 2;
  std::vector<Rgb> area(static_cast<std::size_t>(aw) * ah), next;
  for (int y = 0; y < ah; ++y)
    for (int x = 0; x < aw; ++x) area[static_cast<std::size_t>(y) * aw + x] = out.at(Y0 - 1 + y, X0 - 1 + x);
  for (int it = 0; it < kIterations; ++it) {
    next = area;
    for (int y = 0; y < rows; ++y)
      for (int x = 0; x < cols; ++x) {
        if (!grown[static_cast<std::size_t>(y) * cols + x]) continue;
        const std::size_t i = static_cast<std::size_t>(y + 1) * aw + (x + 1);
        const Rgb& u = area[i - aw];
        const Rgb& d = area[i + aw];
        const Rgb& l = area[i - 1];
        const Rgb& r = area[i + 1];
        constexpr float n = 2 * kV + 2 * kHz;
        next[i] = {(kV * (u.r + d.r) + kHz * (l.r + r.r)) / n, (kV * (u.g + d.g) + kHz * (l.g + r.g)) / n,
                   (kV * (u.b + d.b) + kHz * (l.b + r.b)) / n};
      }
    area.swap(next);
  }
  for (int y = 0; y < rows; ++y)
    for (int x = 0; x < cols; ++x) out.at(Y0 + y, X0 + x) = area[static_cast<std::size_t>(y + 1) * aw + (x + 1)];
  return out;
}

float median(std::vector<float> v) {
  if (v.empty()) return 0;
  std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
  return v[v.size() / 2];
}

Rgb median(const std::vector<Rgb>& v) {
  std::vector<float> r, g, b;
  for (const Rgb& c : v) r.push_back(c.r), g.push_back(c.g), b.push_back(c.b);
  return {median(r), median(g), median(b)};
}

// The lettering inside the box: how much of its fill colour each pixel has.
struct Ink {
  Map alpha;
  Rgb fill;
};

bool ink(const Picture& p, const Picture& cloth, const Box& b, Ink* out) {
  const int w = b.x1 - b.x0, h = b.y1 - b.y0;
  std::vector<float> d(static_cast<std::size_t>(w) * h);
  float top = 0;
  std::vector<float> some;
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const float v = diff(p.at(b.y0 + y, b.x0 + x), cloth.at(b.y0 + y, b.x0 + x));
      d[static_cast<std::size_t>(y) * w + x] = v;
      top = std::max(top, v);
      if (v > 20) some.push_back(v);
    }
  if (top < 40) return false;
  float threshold = top * 0.7f;
  if (some.size() > 10) {
    std::sort(some.begin(), some.end());
    threshold = some[static_cast<std::size_t>(0.7 * (some.size() - 1))];
  }
  std::vector<Rgb> strong;
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x)
      if (d[static_cast<std::size_t>(y) * w + x] >= threshold) strong.push_back(p.at(b.y0 + y, b.x0 + x));
  out->fill = median(strong);
  out->alpha = Map(w, h);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const Rgb& o = p.at(b.y0 + y, b.x0 + x);
      const Rgb& c = cloth.at(b.y0 + y, b.x0 + x);
      const float fr = out->fill.r - c.r, fg = out->fill.g - c.g, fb = out->fill.b - c.b;
      const float t = ((o.r - c.r) * fr + (o.g - c.g) * fg + (o.b - c.b) * fb) / std::max(fr * fr + fg * fg + fb * fb, 1.0f);
      out->alpha.at(y, x) = std::clamp(t, 0.0f, 1.0f);
    }
  return true;
}

// ---------------------------------------------------------------- the letters

struct Font {
  int height = 0;                // of a letter, in shirt pixels
  std::map<char, Map> letters;   // at kMasterScale times
};

Map trim(const Map& g) {
  int r0 = g.h, r1 = -1, c0 = g.w, c1 = -1;
  for (int y = 0; y < g.h; ++y)
    for (int x = 0; x < g.w; ++x)
      if (g.at(y, x) > 0.3f) r0 = std::min(r0, y), r1 = std::max(r1, y), c0 = std::min(c0, x), c1 = std::max(c1, x);
  Map out;
  if (r1 < 0) return out;
  out = Map(c1 - c0 + 1, r1 - r0 + 1);
  for (int y = r0; y <= r1; ++y)
    for (int x = c0; x <= c1; ++x) out.at(y - r0, x - c0) = g.at(y, x);
  return out;
}

// One country's lettering cut into its letters (empty if they do not count up).
std::vector<std::pair<char, Map>> cut(const Map& alpha, const std::string& text) {
  std::vector<std::string> lines(1);
  for (char ch : text) {
    if (ch == '|') lines.emplace_back();
    else if (ch != ' ') lines.back() += ch;
  }
  std::vector<bool> rows(alpha.h, false);
  for (int y = 0; y < alpha.h; ++y)
    for (int x = 0; x < alpha.w; ++x) rows[y] = rows[y] || alpha.at(y, x) > 0.5f;
  std::vector<std::pair<int, int>> line_rows;
  for (auto r : runs(rows))
    if (r.second - r.first >= 4) line_rows.push_back(r);
  std::vector<std::pair<char, Map>> out;
  if (line_rows.size() != lines.size()) return out;
  for (std::size_t l = 0; l < lines.size(); ++l) {
    const auto [ra, rb] = line_rows[l];
    std::vector<bool> cols(alpha.w, false);
    for (int x = 0; x < alpha.w; ++x)
      for (int y = ra; y < rb; ++y) cols[x] = cols[x] || alpha.at(y, x) > 0.45f;
    const auto segs = runs(cols);
    if (segs.size() != lines[l].size()) return {};
    for (std::size_t i = 0; i < segs.size(); ++i) {
      const int ca = std::max(segs[i].first - 1, 0), cb = std::min(segs[i].second + 1, alpha.w);
      Map g(cb - ca, rb - ra);
      for (int y = ra; y < rb; ++y)
        for (int x = ca; x < cb; ++x) g.at(y - ra, x - ca) = alpha.at(y, x);
      Map t = trim(g);
      if (t.w == 0) return {};
      out.emplace_back(lines[l][i], std::move(t));
    }
  }
  return out;
}

bool is_shirt(u32 fmt, u32 w, u32 h) { return fmt == 4 && w == kW && h == kH; }

// All the shirts of a team's file (custom header: count, then 16-byte entries format/offset/width/height).
std::vector<Picture> shirts_of(const std::vector<u8>& file) {
  std::vector<Picture> out;
  auto be32 = [&](std::size_t o) { return o + 4 <= file.size() ? ppc::load_be<u32>(file.data() + o) : 0u; };
  const u32 count = be32(0);
  for (u32 e = 0; e < count && 4 + 16 * (e + 1) <= file.size(); ++e) {
    const u32 fmt = be32(4 + 16 * e), off = be32(8 + 16 * e);
    const u32 w = be32(12 + 16 * e) >> 16, h = be32(12 + 16 * e) & 0xFFFF;
    if (!is_shirt(fmt, w, h) || off + kPictureSize > file.size()) continue;
    out.emplace_back();
    decode(file.data() + off, &out.back());
  }
  return out;
}

Font make_font(const disc::Image& disc) {
  std::map<char, std::vector<Map>> samples;
  int kits = 0, used = 0;
  for (const auto& [team, text] : kCountries) {
    std::vector<u8> file;
    if (!disc.read_file(std::string("texture/tex_sw_") + team + ".tpl", &file)) continue;
    for (const Picture& p : shirts_of(file)) {
      ++kits;
      Box b;
      if (!find_name(p, &b)) continue;
      Ink k;
      if (!ink(p, clean(p, b), b, &k)) continue;
      auto letters = cut(k.alpha, text);
      if (letters.empty()) continue;
      ++used;
      for (auto& [ch, g] : letters) samples[ch].push_back(std::move(g));
    }
  }
  Font font;
  std::map<int, int> heights;
  for (const auto& [ch, v] : samples)
    if (std::isalpha(static_cast<unsigned char>(ch)))
      for (const Map& g : v) ++heights[g.h];
  int most = 0;
  for (auto [h, n] : heights)
    if (h >= 12 && n > most) most = n, font.height = h;
  if (!font.height) return font;
  const int H = font.height;
  for (auto& [ch, v] : samples) {
    const bool letter = std::isalpha(static_cast<unsigned char>(ch)) != 0;
    std::vector<const Map*> use;
    for (const Map& g : v)
      if (!letter || std::abs(g.h - H) <= 1) use.push_back(&g);
    if (use.size() < 2)
      for (const Map& g : v) use.push_back(&g);
    std::vector<float> ws, hs;
    for (const Map* g : use) ws.push_back(letter ? g->w * static_cast<float>(H) / g->h : static_cast<float>(g->w)), hs.push_back(static_cast<float>(g->h));
    const int w = std::max(1, static_cast<int>(std::lround(median(ws))));
    const int h = letter ? H : std::max(1, static_cast<int>(median(hs)));
    std::vector<Map> big;
    for (const Map* g : use) big.push_back(resample(*g, w * kMasterScale, h * kMasterScale));
    Map med(w * kMasterScale, h * kMasterScale);
    for (std::size_t i = 0; i < med.v.size(); ++i) {
      std::vector<float> at;
      for (const Map& g : big) at.push_back(g.v[i]);
      med.v[i] = median(at);
    }
    std::vector<float> err;
    for (const Map& g : big) {
      float e = 0;
      for (std::size_t i = 0; i < med.v.size(); ++i) e += std::fabs(g.v[i] - med.v[i]);
      err.push_back(e / static_cast<float>(med.v.size()));
    }
    std::vector<float> sorted = err;
    std::sort(sorted.begin(), sorted.end());
    const float limit = std::max(sorted[static_cast<std::size_t>(0.6 * (sorted.size() - 1))], 0.05f);
    Map mean(med.w, med.h);
    int n = 0;
    for (std::size_t j = 0; j < big.size(); ++j) {
      if (err[j] > limit) continue;
      ++n;
      for (std::size_t i = 0; i < mean.v.size(); ++i) mean.v[i] += big[j].v[i];
    }
    for (float& f : mean.v) f /= static_cast<float>(std::max(n, 1));
    font.letters[ch] = std::move(mean);
  }
  std::fprintf(stderr, "[vs4] names on shirts: lettering from %d of %d shirts, %zu letters, %d pixels high\n", used, kits,
               font.letters.size(), H);
  return font;
}

// ---------------------------------------------------------------- a player's shirt

// The name in the font, h pixels high.
Map lettering(const Font& font, const std::string& name, int h) {
  std::vector<Map> gs;
  for (char ch : name) {
    if (ch == ' ') {
      gs.emplace_back(std::max(2, h / 4), h);
      continue;
    }
    const auto it = font.letters.find(ch);
    if (it == font.letters.end()) continue;
    const Map& g = it->second;
    const int w = std::max(1, static_cast<int>(std::lround(g.w / static_cast<float>(kMasterScale) * h / font.height)));
    if (std::isalpha(static_cast<unsigned char>(ch))) {
      gs.push_back(resample(g, w, h));
    } else {  // . and - on the line, ' at the top
      const int gh = std::max(1, g.h * h / (font.height * kMasterScale));
      const Map r = resample(g, w, gh);
      Map full(w, h);
      const int top = ch == '\'' ? 0 : ch == '.' ? h - gh : (h - gh) / 2;
      for (int y = 0; y < gh && top + y < h; ++y)
        for (int x = 0; x < w; ++x) full.at(top + y, x) = r.at(y, x);
      gs.push_back(std::move(full));
    }
  }
  const int gap = std::max(1, static_cast<int>(std::lround(static_cast<float>(h) / font.height)));
  int w = 0;
  for (const Map& g : gs) w += g.w;
  w += gap * std::max(0, static_cast<int>(gs.size()) - 1);
  Map out(std::max(w, 1), h);
  int x = 0;
  for (const Map& g : gs) {
    for (int y = 0; y < h; ++y)
      for (int i = 0; i < g.w; ++i) out.at(y, x + i) = std::max(out.at(y, x + i), g.at(y, i));
    x += g.w + gap;
  }
  return out;
}

// The shirt with `name` in place of the country, in its lettering; false if
// its lettering was not found.
bool rename(const Font& font, const Picture& p, const std::string& name, Picture* out) {
  Box b;
  if (!find_name(p, &b)) return false;
  const Picture cloth = clean(p, b);
  Ink k;
  if (!ink(p, cloth, b, &k)) return false;
  const Map& a = k.alpha;
  // its height (tallest line) and lines
  std::vector<bool> rows(a.h, false);
  for (int y = 0; y < a.h; ++y)
    for (int x = 0; x < a.w; ++x) rows[y] = rows[y] || a.at(y, x) > 0.6f;
  int lines = 0, h = 0;
  for (auto r : runs(rows))
    if (r.second - r.first >= 4) ++lines, h = std::max(h, r.second - r.first);
  if (!lines) return false;
  if (h > font.height + 2) h = font.height;  // stripes behind the name
  if (lines > 1) h = std::min(font.height, static_cast<int>(h * 1.3f));
  // outline: around the fill, neither fill nor cloth
  std::vector<Rgb> ring;
  int ring_count = 0;
  float strokes = 0;
  int stroke_count = 0;
  for (int y = 0; y < a.h; ++y) {
    int run = 0;
    for (int x = 0; x <= a.w; ++x) {
      const bool on = x < a.w && a.at(y, x) > 0.6f;
      if (on) {
        ++run;
        continue;
      }
      if (run) strokes += static_cast<float>(run), ++stroke_count, run = 0;
      if (x == a.w) break;
      const bool near = (y > 0 && a.at(y - 1, x) > 0.6f) || (y + 1 < a.h && a.at(y + 1, x) > 0.6f) ||
                        (x > 0 && a.at(y, x - 1) > 0.6f) || (x + 1 < a.w && a.at(y, x + 1) > 0.6f);
      if (!near) continue;
      ++ring_count;
      const Rgb& o = p.at(b.y0 + y, b.x0 + x);
      if (diff(o, cloth.at(b.y0 + y, b.x0 + x)) > 90 && diff(o, k.fill) > 90) ring.push_back(o);
    }
  }
  const bool outlined = ring_count > 20 && ring.size() > 0.45 * ring_count;
  const Rgb outline = outlined ? median(ring) : Rgb{};
  // hollow lettering (only the letters' rims): strokes one pixel wide
  const bool hollow = stroke_count && strokes / static_cast<float>(stroke_count) < 1.9f;

  Map t = lettering(font, name, h);
  if (t.w > kMaxNameWidth) t = resample(t, kMaxNameWidth, h);
  Map canvas(t.w + 2, h + 2);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < t.w; ++x) canvas.at(y + 1, x + 1) = t.at(y, x);
  *out = cloth;
  const int top = static_cast<int>(std::lround((b.y0 + b.y1) / 2.0f - h / 2.0f)) - 1;
  const int left = static_cast<int>(std::lround(kCentreX - t.w / 2.0f)) - 1;
  auto paint = [&](const Map& m, const Rgb& c) {
    for (int y = 0; y < m.h; ++y)
      for (int x = 0; x < m.w; ++x) {
        const int py = top + y, px = left + x;
        if (py < 0 || py >= kH || px < 0 || px >= kW) continue;
        const float al = std::clamp(m.at(y, x), 0.0f, 1.0f);
        Rgb& d = out->at(py, px);
        d = {d.r * (1 - al) + c.r * al, d.g * (1 - al) + c.g * al, d.b * (1 - al) + c.b * al};
      }
  };
  if (hollow) {
    Map rim = dilate(canvas);
    for (std::size_t i = 0; i < rim.v.size(); ++i) rim.v[i] = std::clamp(rim.v[i] - canvas.v[i], 0.0f, 1.0f);
    paint(rim, k.fill);
  } else {
    if (outlined) paint(dilate(canvas), outline);
    paint(canvas, k.fill);
  }
  return true;
}

// What goes on the back for the game's name ("N.Ciccia", "Chambers",
// "Yoshikatsu Kawaguchi"): the name Edited data gives for the back (names.h),
// else the last name in capitals (the game's own names' words in capitals, as
// "ZE ROBERTO"), letters - ' and single spaces only. The
// player's own names are Latin-1 (app::to_game_text): umlauts as AE OE UE,
// ß as SS, other accented letters without their accent.
std::string back_name(const char* game_name) {
  std::string s = vs4_names::shirt_for(game_name);
  if (s.empty()) {
    s.assign(game_name, strnlen(game_name, 20));
    // The game's own names have the surname in capitals ("Roberto AYALA",
    // "ZE ROBERTO", "ROBERTO CARLOS"): its last words in capitals, all of
    // them. Else the last word.
    std::vector<std::string> words;
    std::string w;
    for (char ch : s + " ")
      if (ch == ' ' || ch == '.') {
        if (!w.empty()) words.push_back(w);
        w.clear();
      } else {
        w += ch;
      }
    auto capitals = [](const std::string& word) {
      if (word.size() < 2) return false;
      for (char ch : word)
        if (std::islower(static_cast<unsigned char>(ch)) || static_cast<unsigned char>(ch) >= 0xDF) return false;
      return true;
    };
    std::size_t first = words.size();
    while (first > 0 && capitals(words[first - 1])) --first;
    if (first == words.size()) {
      const std::size_t cut = s.find_last_of(". ");
      if (cut != std::string::npos && cut + 1 < s.size()) s = s.substr(cut + 1);
    } else {
      s.clear();
      for (std::size_t i = first; i < words.size(); ++i) s += (i > first ? " " : "") + words[i];
    }
  }
  // Latin-1 0xC0-0xFF in capitals ('*': none)
  static constexpr const char* kLatin1[64] = {
      "A", "A", "A", "A", "AE", "A", "AE", "C", "E", "E", "E", "E", "I", "I", "I", "I",    // C0
      "D", "N", "O", "O", "O", "O", "OE", "*", "OE", "U", "U", "U", "UE", "Y", "TH", "SS",  // D0
      "A", "A", "A", "A", "AE", "A", "AE", "C", "E", "E", "E", "E", "I", "I", "I", "I",    // E0
      "D", "N", "O", "O", "O", "O", "OE", "*", "OE", "U", "U", "U", "UE", "Y", "TH", "Y",   // F0
  };
  std::string out;
  for (char ch : s) {
    const unsigned char u = static_cast<unsigned char>(ch);
    if (u < 0x80 && std::isalpha(u)) out += static_cast<char>(std::toupper(u));
    else if (ch == '-' || ch == '\'' || (ch == ' ' && !out.empty() && out.back() != ' ')) out += ch;
    else if (u >= 0xC0 && kLatin1[u - 0xC0][0] != '*') out += kLatin1[u - 0xC0];
  }
  return out;
}

// ---------------------------------------------------------------- state

std::mutex g_mutex;
std::atomic<bool> g_on{false};
std::atomic<bool> g_font_ready{false};
std::atomic<u32> g_player{0};
Font g_font;           // set once, before g_font_ready
std::thread g_font_thread;
bool g_font_started = false;

struct Made {
  int slot;  // -1: this shirt's lettering was not found
};
std::unordered_map<std::string, Made> g_made;  // key: picture's address, sample of it, name
int g_next_slot = 0;

std::string key_of(const u8* src, u32 addr, const std::string& name) {
  u64 h = 1469598103934665603ull;
  for (u32 i = 0; i < kPictureSize; i += 64) h = (h ^ src[i]) * 1099511628211ull;
  return std::to_string(addr) + ":" + std::to_string(h) + ":" + name;
}

}  // namespace

void set_on(u8* base, const disc::Image& disc, bool on) {
  (void)base;
  std::lock_guard lock(g_mutex);
  g_on.store(on, std::memory_order_relaxed);
  if (!on || g_font_started) return;
  if (ppc::g_mem1_size < kSpareBase + kSpareMemory) {
    std::fprintf(stderr, "[vs4] names on shirts: no spare memory, the countries stay\n");
    return;
  }
  g_font_started = true;
  g_font_thread = std::thread([&disc] {
    Font f = make_font(disc);
    if (f.letters.size() < 26) {
      std::fprintf(stderr, "[vs4] names on shirts: the lettering's letters were not all found, the countries stay\n");
      return;
    }
    g_font = std::move(f);
    g_font_ready.store(true, std::memory_order_release);
  });
  g_font_thread.detach();
}

void set_player(u32 player) { g_player.store(player, std::memory_order_relaxed); }

u32 image_for(u8* base, u32 texobj) {
  const u32 player = g_player.load(std::memory_order_relaxed);
  if (!player || !g_on.load(std::memory_order_relaxed) || !g_font_ready.load(std::memory_order_acquire)) return 0;
  const u32 image0 = ppc::load_be<u32>(base + texobj + 8);
  const u32 w = (image0 & 0x3FF) + 1, h = ((image0 >> 10) & 0x3FF) + 1, fmt = (image0 >> 20) & 0xF;
  if (!is_shirt(fmt, w, h)) return 0;
  const u32 addr = (ppc::load_be<u32>(base + texobj + 0xC) & 0x1FFFFF) << 5;
  if (addr + kPictureSize > kSpareBase) return 0;
  // the player's record: his info's (+0x1630, set again by a substitution,
  // fn_8018B2A0), else in his side's copy of his team's at his place in it
  // (+4: the place on the pitch, not changed by a substitution)
  const u32 side = ppc::load_be<u32>(base + player + 8), place = ppc::load_be<u32>(base + player + 4);
  const u32 info = ppc::load_be<u32>(base + player + 0x1630);
  const u32 own = info >= 0x80000000u && info < 0x81800000u ? ppc::load_be<u32>(base + info + 8) : 0;
  u32 record = own >= 0x80000000u && own + 0x4C < 0x81800000u ? own : 0;
  if (!record) {
    const u32 copies = ppc::load_be<u32>(base + kTeamCopies);
    if (side > 1 || place >= 33 || !copies) return 0;
    record = copies + side * kTeamCopySize + 8 + place * 0x4C;
  }
  const std::string name = back_name(reinterpret_cast<const char*>(base + record));
  if (name.empty()) return 0;

  const u8* src = base + (ppc::MEM1_CACHED | addr);
  std::lock_guard lock(g_mutex);
  const std::string key = key_of(src, addr, name);
  auto it = g_made.find(key);
  if (it == g_made.end()) {
    Made m{-1};
    Picture p, out;
    decode(src, &p);
    const auto start = std::chrono::steady_clock::now();
    const bool made = rename(g_font, p, name, &out);
    if (g_made.empty())
      std::fprintf(stderr, "[vs4] names on shirts: first shirt (%s) made in %.1f ms\n", name.c_str(),
                   std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    if (made) {
      // the slots are used in turn; one is used again only after all the others (frames long done)
      m.slot = g_next_slot;
      g_next_slot = (g_next_slot + 1) % kSlots;
      for (auto i = g_made.begin(); i != g_made.end();)
        i = i->second.slot == m.slot ? g_made.erase(i) : std::next(i);
      encode(out, base + (ppc::MEM1_CACHED | (kSpareBase + static_cast<u32>(m.slot) * kSlotSize)));
    }
    it = g_made.emplace(key, m).first;
  }
  return it->second.slot < 0 ? 0 : kSpareBase + static_cast<u32>(it->second.slot) * kSlotSize;
}

}  // namespace vs4_shirts
