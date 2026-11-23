// SPDX-License-Identifier: GPL-3.0-or-later

#include "stadium.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "disc/disc.h"
#include "disc_files.h"
#include "flags_data.h"
#include "ppc/memory.h"

namespace vs4_stadium {

namespace {

using gekko::u16;
using gekko::u32;
using gekko::u8;

struct Rgb {
  float r = 0, g = 0, b = 0;
};

struct Picture {
  int w = 0, h = 0;
  std::vector<Rgb> px;
  Rgb& at(int x, int y) { return px[static_cast<std::size_t>(y * w + x)]; }
  const Rgb& at(int x, int y) const { return px[static_cast<std::size_t>(y * w + x)]; }
};

// A TPL of the game (as amusement vision's): the count, then 16 bytes an
// entry (format, offset, width, height (16 bits each), mipmaps, 0x1234).
constexpr u32 kCMPR = 14;
struct Entry {
  u32 format = 0, offset = 0;
  u16 w = 0, h = 0, mips = 0;
};

bool entries(const std::vector<u8>& file, std::vector<Entry>* out) {
  if (file.size() < 4) return false;
  const u32 n = ppc::load_be<u32>(file.data());
  if (n == 0 || n > 16 || file.size() < 4 + n * 16) return false;
  for (u32 i = 0; i < n; ++i) {
    const u8* e = file.data() + 4 + i * 16;
    out->push_back({ppc::load_be<u32>(e), ppc::load_be<u32>(e + 4), ppc::load_be<u16>(e + 8), ppc::load_be<u16>(e + 10),
                    ppc::load_be<u16>(e + 12)});
  }
  return true;
}

// A CMPR level's bytes: 8x8 tiles of four 4x4 blocks, 8 bytes each.
u32 level_size(int w, int h) { return static_cast<u32>((w + 7) / 8 * 8 * ((h + 7) / 8 * 8) / 2); }

u32 picture_size(int w, int h, int mips) {
  u32 n = 0;
  for (int m = 0; m < mips; ++m) n += level_size(std::max(w >> m, 1), std::max(h >> m, 1));
  return n;
}

Rgb from565(u16 v) {
  return {static_cast<float>(((v >> 11) & 31) * 255 / 31), static_cast<float>(((v >> 5) & 63) * 255 / 63),
          static_cast<float>((v & 31) * 255 / 31)};
}

u16 to565(const Rgb& c) {
  auto q = [](float v, int max) { return static_cast<u16>(std::clamp(static_cast<int>(v * max / 255.0f + 0.5f), 0, max)); };
  return static_cast<u16>((q(c.r, 31) << 11) | (q(c.g, 63) << 5) | q(c.b, 31));
}

void palette(u16 c0, u16 c1, Rgb out[4]) {
  out[0] = from565(c0);
  out[1] = from565(c1);
  if (c0 > c1) {
    out[2] = {(2 * out[0].r + out[1].r) / 3, (2 * out[0].g + out[1].g) / 3, (2 * out[0].b + out[1].b) / 3};
    out[3] = {(out[0].r + 2 * out[1].r) / 3, (out[0].g + 2 * out[1].g) / 3, (out[0].b + 2 * out[1].b) / 3};
  } else {
    out[2] = {(out[0].r + out[1].r) / 2, (out[0].g + out[1].g) / 2, (out[0].b + out[1].b) / 2};
    out[3] = {};
  }
}

// Level 0 of a CMPR picture.
Picture decode(const u8* data, int w, int h) {
  Picture p{w, h, std::vector<Rgb>(static_cast<std::size_t>(w * h))};
  const u8* b = data;
  for (int ty = 0; ty < h; ty += 8)
    for (int tx = 0; tx < w; tx += 8)
      for (int s = 0; s < 4; ++s, b += 8) {
        Rgb pal[4];
        palette(ppc::load_be<u16>(b), ppc::load_be<u16>(b + 2), pal);
        const u32 bits = ppc::load_be<u32>(b + 4);
        for (int y = 0; y < 4; ++y)
          for (int x = 0; x < 4; ++x) {
            const int px = tx + (s & 1) * 4 + x, py = ty + (s >> 1) * 4 + y;
            if (px < w && py < h) p.at(px, py) = pal[(bits >> (30 - 2 * (y * 4 + x))) & 3];
          }
      }
  return p;
}

float distance(const Rgb& a, const Rgb& b) {
  const float dr = a.r - b.r, dg = a.g - b.g, db = a.b - b.b;
  return dr * dr * 0.299f + dg * dg * 0.587f + db * db * 0.114f;
}

// One 4x4 block: the two colours furthest apart as the ends (four colours).
void encode_block(const Rgb in[16], u8 out[8]) {
  int a = 0, b = 0;
  float far = -1;
  for (int i = 0; i < 16; ++i)
    for (int j = i + 1; j < 16; ++j)
      if (const float d = distance(in[i], in[j]); d > far) far = d, a = i, b = j;
  u16 c0 = to565(in[a]), c1 = to565(in[b]);
  if (c0 < c1) std::swap(c0, c1);
  Rgb pal[4];
  palette(c0, c1, pal);
  // Equal ends (one colour): three colours and a transparent one, never used.
  const int colours = c0 > c1 ? 4 : 3;
  u32 bits = 0;
  for (int i = 0; i < 16; ++i) {
    int best = 0;
    for (int k = 1; k < colours; ++k)
      if (distance(in[i], pal[k]) < distance(in[i], pal[best])) best = k;
    bits |= static_cast<u32>(best) << (30 - 2 * i);
  }
  ppc::store_be<u16>(out, c0);
  ppc::store_be<u16>(out + 2, c1);
  ppc::store_be<u32>(out + 4, bits);
}

void encode_level(const Picture& p, std::vector<u8>* out) {
  for (int ty = 0; ty < std::max(p.h, 1); ty += 8)
    for (int tx = 0; tx < std::max(p.w, 1); tx += 8)
      for (int s = 0; s < 4; ++s) {
        Rgb block[16];
        for (int y = 0; y < 4; ++y)
          for (int x = 0; x < 4; ++x)
            block[y * 4 + x] = p.at(std::min(tx + (s & 1) * 4 + x, p.w - 1), std::min(ty + (s >> 1) * 4 + y, p.h - 1));
        u8 b[8];
        encode_block(block, b);
        out->insert(out->end(), b, b + 8);
      }
}

Picture half(const Picture& p) {
  Picture o{std::max(p.w / 2, 1), std::max(p.h / 2, 1), {}};
  o.px.resize(static_cast<std::size_t>(o.w * o.h));
  for (int y = 0; y < o.h; ++y)
    for (int x = 0; x < o.w; ++x) {
      Rgb s;
      int n = 0;
      for (int dy = 0; dy < 2; ++dy)
        for (int dx = 0; dx < 2; ++dx) {
          const int sx = std::min(x * 2 + dx, p.w - 1), sy = std::min(y * 2 + dy, p.h - 1);
          s.r += p.at(sx, sy).r, s.g += p.at(sx, sy).g, s.b += p.at(sx, sy).b, ++n;
        }
      o.at(x, y) = {s.r / n, s.g / n, s.b / n};
    }
  return o;
}

// The flag (32x24, RGB) at w x h, bilinear.
Picture flag_picture(const char* big, int w, int h) {
  const auto* src = reinterpret_cast<const u8*>(big);
  Picture p{w, h, std::vector<Rgb>(static_cast<std::size_t>(w * h))};
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const float fx = std::clamp((x + 0.5f) * 32 / w - 0.5f, 0.0f, 31.0f), fy = std::clamp((y + 0.5f) * 24 / h - 0.5f, 0.0f, 23.0f);
      const int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy), x1 = std::min(x0 + 1, 31), y1 = std::min(y0 + 1, 23);
      const float ax = fx - x0, ay = fy - y0;
      Rgb c;
      float* out[3] = {&c.r, &c.g, &c.b};
      for (int k = 0; k < 3; ++k) {
        auto v = [&](int sx, int sy) { return static_cast<float>(src[(sy * 32 + sx) * 3 + k]); };
        *out[k] = (v(x0, y0) * (1 - ax) + v(x1, y0) * ax) * (1 - ay) + (v(x0, y1) * (1 - ax) + v(x1, y1) * ax) * ay;
      }
      p.at(x, y) = c;
    }
  return p;
}

}  // namespace

void complete(u8* base, const disc::Image& disc) {
  // The folds: Japan's waving flag (white, its red disc nearly as bright).
  std::vector<u8> japan;
  std::vector<Entry> je;
  if (!disc.read_file("stgtex/stgshr_jpn.tpl", &japan) || !entries(japan, &je) || je.size() < 4 || je[2].format != kCMPR ||
      je[2].w != 128 || je[2].h != 64 || je[2].offset + level_size(128, 64) > japan.size()) {
    std::fprintf(stderr, "[vs4] stadium: Japan's waving flag could not be read, the stadium pictures stay\n");
    return;
  }
  const Picture folds = decode(japan.data() + je[2].offset, 128, 64);
  int made = 0;
  for (const vs4_panels::FlagPixels& f : vs4_panels::kFlags) {
    const std::string path = std::string("stgtex/stgshr_") + f.code + ".tpl";
    std::vector<u8> file;
    std::vector<Entry> e;
    if (!disc.read_file(path, &file) || !entries(file, &e) || e.size() != 4) continue;
    if (e[0].w != 0 || e[2].w != 0) continue;  // complete
    const Entry banner = e[1], board = e[3];
    const u32 banner_size = picture_size(banner.w, banner.h, banner.mips), board_size = picture_size(board.w, board.h, board.mips);
    if (banner.format != kCMPR || board.format != kCMPR || banner.offset + banner_size > file.size() ||
        board.offset + board_size > file.size()) {
      std::fprintf(stderr, "[vs4] stadium: %s not as expected, left\n", path.c_str());
      continue;
    }
    // The waving flag with its mipmaps (7, as the game's).
    Picture flag = flag_picture(f.big, 128, 64);
    for (int y = 0; y < 64; ++y)
      for (int x = 0; x < 128; ++x) {
        const Rgb& l = folds.at(x, y);
        const float s = std::max({l.r, l.g, l.b}) / 255.0f;
        Rgb& c = flag.at(x, y);
        c = {c.r * s, c.g * s, c.b * s};
      }
    std::vector<u8> waving;
    constexpr int kWavingMips = 7;
    for (int m = 0; m < kWavingMips; ++m, flag = half(flag)) encode_level(flag, &waving);
    // The file: header (count, 4 entries) up to 0x60, then the pictures, each
    // at 32 bytes.
    std::vector<u8> out(0x60, 0);
    auto add = [&](const Entry& entry, const u8* data, u32 size, int i) {
      const u32 at = static_cast<u32>(out.size());
      out.insert(out.end(), data, data + size);
      out.resize((out.size() + 31) & ~std::size_t{31}, 0);
      u8* h = out.data() + 4 + i * 16;
      ppc::store_be<u32>(h, entry.format);
      ppc::store_be<u32>(h + 4, at);
      ppc::store_be<u16>(h + 8, entry.w);
      ppc::store_be<u16>(h + 10, entry.h);
      ppc::store_be<u16>(h + 12, entry.mips);
      ppc::store_be<u16>(h + 14, 0x1234);
    };
    ppc::store_be<u32>(out.data(), 4);
    add(banner, file.data() + banner.offset, banner_size, 0);
    add(banner, file.data() + banner.offset, banner_size, 1);
    add({kCMPR, 0, 128, 64, kWavingMips}, waving.data(), static_cast<u32>(waving.size()), 2);
    add(board, file.data() + board.offset, board_size, 3);
    if (vs4_disc_files::replace(base, disc, path, std::move(out))) ++made;
    else std::fprintf(stderr, "[vs4] stadium: %s could not be laid over the disc\n", path.c_str());
  }
  if (made) std::fprintf(stderr, "[vs4] stadium: the pictures of %d new teams completed (banner, waving flag)\n", made);
}

}  // namespace vs4_stadium
