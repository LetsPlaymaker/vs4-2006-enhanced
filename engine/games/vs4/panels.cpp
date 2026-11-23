// SPDX-License-Identifier: GPL-3.0-or-later

#include "panels.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "disc/disc.h"
#include "disc_files.h"
#include "flags_data.h"
#include "ppc/memory.h"

namespace vs4_panels {

namespace {

using gekko::u16;
using gekko::u32;
using gekko::u8;

constexpr int kSize = 128;            // a panel: 128x128, RGB5A3
constexpr u32 kPixels = 0x40;         // in its file (TXBN), after the header

struct Rgba {
  u8 r = 0, g = 0, b = 0, a = 0;
};

struct Picture {
  int w = 0, h = 0;
  std::vector<Rgba> px;
  Rgba& at(int x, int y) { return px[static_cast<std::size_t>(y * w + x)]; }
  const Rgba& at(int x, int y) const { return px[static_cast<std::size_t>(y * w + x)]; }
};

// RGB5A3 in 4x4 tiles.
std::size_t texel(int w, int x, int y) {
  const int tile = (y / 4) * (w / 4) + (x / 4);
  return static_cast<std::size_t>(tile * 16 + (y % 4) * 4 + (x % 4));
}

// A TXBN file of one RGB5A3 picture of `size` x `size` (0: any).
bool decode(const std::vector<u8>& file, Picture* out, int size = kSize) {
  if (file.size() < kPixels || std::memcmp(file.data(), "TXBN", 4) != 0) return false;
  const int w = static_cast<int>(ppc::load_be<u32>(file.data() + 0x24));
  const int h = static_cast<int>(ppc::load_be<u32>(file.data() + 0x28));
  if ((size && (w != size || h != size)) || ppc::load_be<u32>(file.data() + 0x2C) != 5 || w % 4 || h % 4 ||
      file.size() < kPixels + static_cast<std::size_t>(w * h * 2))
    return false;
  out->w = w;
  out->h = h;
  out->px.assign(static_cast<std::size_t>(w * h), {});
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const u16 v = ppc::load_be<u16>(file.data() + kPixels + texel(w, x, y) * 2);
      Rgba& p = out->at(x, y);
      if (v & 0x8000) {
        p = {static_cast<u8>(((v >> 10) & 31) * 255 / 31), static_cast<u8>(((v >> 5) & 31) * 255 / 31),
             static_cast<u8>((v & 31) * 255 / 31), 255};
      } else {
        p = {static_cast<u8>(((v >> 8) & 15) * 17), static_cast<u8>(((v >> 4) & 15) * 17), static_cast<u8>((v & 15) * 17),
             static_cast<u8>(((v >> 12) & 7) * 255 / 7)};
      }
    }
  return true;
}

void encode(const Picture& p, std::vector<u8>* file) {
  for (int y = 0; y < p.h; ++y)
    for (int x = 0; x < p.w; ++x) {
      const Rgba& c = p.at(x, y);
      u16 v;
      if (c.a >= 0xE0) {
        v = static_cast<u16>(0x8000 | ((c.r >> 3) << 10) | ((c.g >> 3) << 5) | (c.b >> 3));
      } else {
        v = static_cast<u16>(((c.a >> 5) << 12) | ((c.r >> 4) << 8) | ((c.g >> 4) << 4) | (c.b >> 4));
      }
      ppc::store_be<u16>(file->data() + kPixels + texel(p.w, x, y) * 2, v);
    }
}

bool white(const Rgba& p) { return p.r > 200 && p.g > 200 && p.b > 200 && p.a > 128; }

// ---- The lettering ----------------------------------------------------------

// The name's place: rows 2-25 (capitals 7-20), from x 4; the banner's border
// is rows 0-1 and columns 0-1.
constexpr int kTextTop = 2, kTextBottom = 26, kTextLeft = 4;

struct Glyph {
  int w = 0;
  std::vector<u8> on;  // w x 26, row by row
};
using Font = std::map<char, Glyph>;

Font cut_font(const disc::Image& disc) {
  std::vector<u8> countries;
  if (!disc.read_file("excel/country_data.tbb", &countries)) return {};
  std::map<char, std::map<std::vector<u8>, std::pair<int, int>>> seen;  // char -> shape -> (count, width)
  for (int t = 0; t < 64; ++t) {
    const std::size_t rec = 0x40 + static_cast<std::size_t>(t) * 0x6F;
    if (rec + 0x6F > countries.size()) break;
    const std::string name(reinterpret_cast<const char*>(countries.data() + rec),
                           strnlen(reinterpret_cast<const char*>(countries.data() + rec), 0x16));
    const std::string code(reinterpret_cast<const char*>(countries.data() + rec + 0x31), 3);
    std::vector<u8> file;
    if (!disc.read_file("bmp/cdata_" + code + "_1P.txb", &file) && !disc.read_file("bmp/cdata_" + code + "_1p.txb", &file))
      continue;
    Picture p;
    if (!decode(file, &p)) continue;
    std::vector<std::pair<int, int>> runs;
    for (int x = 3; x < kSize;) {
      auto ink = [&](int c) {
        for (int y = kTextTop; y < kTextBottom; ++y)
          if (white(p.at(c, y))) return true;
        return false;
      };
      if (!ink(x)) {
        ++x;
        continue;
      }
      const int s = x;
      while (x < kSize && ink(x)) ++x;
      runs.emplace_back(s, x);
    }
    std::string letters;
    for (char c : name)
      if (c != ' ') letters += c;
    if (runs.size() != letters.size()) continue;  // letters that touch, or a name cut off
    for (std::size_t i = 0; i < runs.size(); ++i) {
      const int w = runs[i].second - runs[i].first;
      std::vector<u8> shape(static_cast<std::size_t>(w) * kTextBottom);
      for (int y = kTextTop; y < kTextBottom; ++y)
        for (int x = 0; x < w; ++x) shape[static_cast<std::size_t>(y * w + x)] = white(p.at(runs[i].first + x, y));
      auto& e = seen[letters[i]][shape];
      ++e.first;
      e.second = w;
    }
  }
  Font font;
  for (auto& [c, shapes] : seen) {
    auto best = std::max_element(shapes.begin(), shapes.end(),
                                 [](const auto& a, const auto& b) { return a.second.first < b.second.first; });
    font[c] = {best->second.second, best->first};
  }
  return font;
}

Glyph from_rows(const std::vector<const char*>& rows) {
  Glyph g;
  g.w = static_cast<int>(std::strlen(rows[0]));
  g.on.assign(static_cast<std::size_t>(g.w) * kTextBottom, 0);
  for (std::size_t r = 0; r < rows.size(); ++r)
    for (int x = 0; x < g.w; ++x) g.on[(7 + r) * static_cast<std::size_t>(g.w) + x] = rows[r][x] == '#';
  return g;
}

// Capitals no country of the game begins with.
void complete(Font* f) {
  if (!f->count('O'))
    (*f)['O'] = from_rows({"..####..", ".######.", "########", "###..###", "###..###", "###..###", "###..###",
                           "###..###", "###..###", "###..###", "###..###", "########", ".######.", "..####.."});
  if (!f->count('Q'))
    (*f)['Q'] = from_rows({"..####...", ".######..", "########.", "###..###.", "###..###.", "###..###.", "###..###.",
                           "###..###.", "###..###.", "###.####.", "###..###.", "########.", ".########", "..####.##"});
  if (!f->count('W') && f->count('M')) {
    Glyph w = (*f)['M'];
    for (int y = 0; y < 7; ++y)  // rows 7-20 upside down
      for (int x = 0; x < w.w; ++x)
        std::swap(w.on[static_cast<std::size_t>((7 + y) * w.w + x)], w.on[static_cast<std::size_t>((20 - y) * w.w + x)]);
    (*f)['W'] = w;
  }
}

// ---- The flags ----------------------------------------------------------------

// The flag into the panel at (x0, y0), w x h (32x24 or 18x12: flags_data.h); with
// `lit`, in the light of `light` there (a white flag's brightness, its folds).
void put_flag(Picture& p, const Picture& light, const std::string& code, int x0, int y0, int w, int h, bool lit) {
  const char* pixels = nullptr;
  for (const FlagPixels& f : kFlags)
    if (code == f.code) pixels = w == 32 && h == 24 ? f.big : w == 18 && h == 12 ? f.small : nullptr;
  if (!pixels) return;
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      Rgba& d = p.at(x0 + x, y0 + y);
      const Rgba& l = light.at(x0 + x, y0 + y);
      const int s = lit ? std::max({l.r, l.g, l.b}) : 255;
      const auto* c = reinterpret_cast<const u8*>(pixels) + (y * w + x) * 3;
      d = {static_cast<u8>(c[0] * s / 255), static_cast<u8>(c[1] * s / 255), static_cast<u8>(c[2] * s / 255),
           lit ? d.a : static_cast<u8>(255)};
    }
}

void put_name(Picture& p, const Font& font, const std::string& name) {
  const Rgba banner = p.at(100, 10);
  for (int y = kTextTop; y < kTextBottom; ++y)
    for (int x = 2; x < kSize; ++x) p.at(x, y) = banner;
  int x = kTextLeft;
  for (char ch : name) {
    if (ch == ' ') {
      x += 4;
      continue;
    }
    const auto it = font.find(ch);
    if (it == font.end()) {
      x += 6;
      continue;
    }
    const Glyph& g = it->second;
    for (int y = 0; y < kTextBottom; ++y)
      for (int i = 0; i < g.w; ++i)
        if (g.on[static_cast<std::size_t>(y * g.w + i)] && x + i < kSize) p.at(x + i, y) = {255, 255, 255, 255};
    x += g.w + 1;
  }
}

}  // namespace

std::vector<std::array<std::string, 2>> make(u8* memory, const disc::Image& disc, const std::vector<Team>& teams) {
  std::vector<std::array<std::string, 2>> files(teams.size());
  Font font = cut_font(disc);
  complete(&font);
  std::vector<u8> empty[2];
  Picture base[2];
  if (font.size() < 40 || !disc.read_file("bmp/cdata_1p.txb", &empty[0]) || !disc.read_file("bmp/cdata_2p.txb", &empty[1]) ||
      !decode(empty[0], &base[0]) || !decode(empty[1], &base[1])) {
    std::fprintf(stderr, "[vs4] teams: the select panels could not be made (%zu letters)\n", font.size());
    return files;
  }
  // Files the game never reads, at least a panel's size: the faces of an older version.
  std::vector<std::string> spare;
  for (const char* t : {"jpn", "ita", "bra", "arg", "ger", "eng", "ned", "fra", "esp", "cze", "por", "ukr", "swe", "rus",
                        "nga", "rsa", "cmr", "ang", "tun", "kor", "irn", "mex", "usa", "jam", "par", "uru", "den", "cro",
                        "bel", "ksa", "col", "hkg", "chn", "uzb", "civ", "aus", "nzl"})
    for (const char* ext : {".gma", ".tpl"}) spare.push_back(std::string("rob/rb_kao/rb_kao_") + t + ext);
  std::size_t next = 0, originals = 0;
  for (std::size_t i = 0; i < teams.size(); ++i) {
    for (int k = 0; k < 2; ++k) {
      std::vector<u8> file = teams[i].original[static_cast<std::size_t>(k)];
      if (file.size() != empty[k].size()) {
        Picture p = base[k];
        put_name(p, font, teams[i].label);
        // The light of the 1P panel's flags for both: the "empty" panels are
        // Japan's (1P: a red disc, nearly as bright as the white) and Korea's
        // (2P: its black bars and circle would show through a new flag).
        put_flag(p, base[0], teams[i].code, 45, 33, 32, 24, true);
        put_flag(p, base[0], teams[i].code, 81, 35, 32, 24, false);
        put_flag(p, base[0], teams[i].code, 2, 66, 18, 12, true);
        file = empty[k];
        encode(p, &file);
      } else {
        ++originals;
      }
      gekko::u64 offset = 0;
      u32 size = 0;
      while (next < spare.size() && !(disc.find_file(spare[next], &offset, &size) && size >= file.size())) ++next;
      if (next == spare.size()) {
        std::fprintf(stderr, "[vs4] teams: no file left to hold a panel\n");
        return files;
      }
      if (!vs4_disc_files::replace(memory, disc, spare[next], std::move(file))) {
        std::fprintf(stderr, "[vs4] teams: a panel could not be laid over %s\n", spare[next].c_str());
        return files;
      }
      files[i][static_cast<std::size_t>(k)] = spare[next++];
    }
  }
  std::fprintf(stderr, "[vs4] teams: %zu select panels made (lettering of %zu letters), %zu original\n",
               teams.size() * 2 - originals, font.size(), originals);
  return files;
}

// ---- The team select list's flags ---------------------------------------------

Cell atlas_cell(int team) {
  int x, y;
  if (team < 0) {  // the empty one
    x = kEmptyX, y = kEmptyY;
  } else if (team < 64) {
    x = (team % 8) * 20, y = (team / 8) * 16;
  } else {
    const int i = team - 64;
    x = (i % 8) * 20, y = 128 + (i / 8) * 16;
  }
  return {(x + 0.5f) / 256, (y + 1.5f) / 256, (x + 20.5f) / 256, (y + 15.5f) / 256};
}

bool make_list_flags(const disc::Image& disc, const std::vector<Team>& teams, const disc::Image* rev_a) {
  // The atlas: each new flag in a free cell (copied from Japan's: the grey
  // frame, and its white flag's light), and an empty cell.
  std::vector<u8> file;
  Picture atlas;
  gekko::u64 offset = 0;
  u32 size = 0;
  if (!disc.read_file("bmp/country.txb", &file) || !decode(file, &atlas, 256) ||
      !disc.find_file("bmp/country.txb", &offset, &size)) {
    std::fprintf(stderr, "[vs4] teams: the flags' atlas could not be read\n");
    return false;
  }
  // The originals where Rev A had the team (rev_a.h): its atlas, laid out alike.
  Picture old;
  std::vector<u8> old_file;
  const bool have_old = rev_a && rev_a->read_file("bmp/country.txb", &old_file) && decode(old_file, &old, 256);
  int originals = 0;
  for (std::size_t i = 0; i < teams.size(); ++i) {
    const int x0 = static_cast<int>(i % 8) * 20, y0 = 128 + static_cast<int>(i / 8) * 16;
    const int cell = teams[i].original_flag;
    if (have_old && cell >= 0 && cell < 64) {
      for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 20; ++x) atlas.at(x0 + x, y0 + y) = old.at((cell % 8) * 20 + x, (cell / 8) * 16 + y);
      ++originals;
      continue;
    }
    for (int y = 0; y < 16; ++y)
      for (int x = 0; x < 20; ++x) atlas.at(x0 + x, y0 + y) = atlas.at(x, y);
    put_flag(atlas, atlas, teams[i].code, x0 + 1, y0 + 2, 18, 12, true);
  }
  if (originals) std::fprintf(stderr, "[vs4] teams: %d list flags of Virtua Striker 4 (Rev A)\n", originals);
  for (int y = 0; y < 16; ++y)
    for (int x = 0; x < 20; ++x) atlas.at(kEmptyX + x, kEmptyY + y) = {0, 0, 0, 0};
  encode(atlas, &file);
  disc.overlay(offset, std::move(file));

  // The layout: each row's track (one key per tab: the cell to show) shows one
  // cell whatever the tab, the cells set as the tab changes (teams.cpp).
  std::vector<u8> layout;
  if (!disc.read_file("bmp/teamsel.acb", &layout) || !disc.find_file("bmp/teamsel.acb", &offset, &size)) return false;
  // Each track's first key with a cell; before it, keys without one (ff ff ff ff).
  const u32 tracks[2][10] = {
      {0x5EB00, 0x5EB64, 0x5EBC8, 0x5EC2C, 0x5EC90, 0x5ED10, 0x5ED98, 0x5EE24, 0x5EEB8, 0x5EF60},
      {0x5EFCC, 0x5F030, 0x5F094, 0x5F0F8, 0x5F15C, 0x5F1DC, 0x5F264, 0x5F2F0, 0x5F384, 0x5F42C}};
  std::vector<u8> changed = layout;
  for (int player = 0; player < 2; ++player)
    for (int row = 0; row < 10; ++row) {
      u32 at = tracks[player][row];
      while (at >= 8 && ppc::load_be<u32>(changed.data() + at - 8) == 0xFFFFFFFF && changed[at - 2] == 8 && changed[at - 1] == 8)
        at -= 8;
      for (int k = 0; k < 9; ++k, at += 8) {
        if (at + 6 > changed.size()) return false;
        const u16 texture = ppc::load_be<u16>(changed.data() + at), cell = ppc::load_be<u16>(changed.data() + at + 2);
        const bool key = texture == 0x000C && cell >= 170 && cell < 234, blank = texture == 0xFFFF && cell == 0xFFFF;
        if (!key && !blank) {
          std::fprintf(stderr, "[vs4] teams: the select list's layout is not the expected one\n");
          return false;
        }
        ppc::store_be<u16>(changed.data() + at, 0x000C);
        ppc::store_be<u16>(changed.data() + at + 2, static_cast<u16>(list_cell(player, row)));
        if (ppc::load_be<u16>(changed.data() + at + 4) == 0) break;  // the last key
      }
    }
  // Rows 4-9 also hide their flag in tabs that had no team there (a track
  // after the cells': 00 00 00 <1 hidden, 0 shown> <until> 08 08, the last
  // without 08 08): all shown, an empty row's cell is empty.
  for (u32 at = 0x5EC80; at + 8 <= 0x5F480 && at + 8 <= changed.size(); at += 2) {
    if (ppc::load_be<u16>(changed.data() + at) != 0 || changed[at + 2] != 0 || changed[at + 3] > 1 ||
        changed[at + 6] != 8 || changed[at + 7] != 8)
      continue;
    u32 key = at;
    for (int k = 0; k < 9; ++k, key += 8) {
      if (ppc::load_be<u16>(changed.data() + key) != 0 || changed[key + 2] != 0 || changed[key + 3] > 1) break;
      changed[key + 3] = 0;
      if (changed[key + 6] != 8 || changed[key + 7] != 8) break;
    }
    at = key;
  }
  disc.overlay(offset, std::move(changed));
  return true;
}


// ---- The kit icons ------------------------------------------------------------

namespace {

struct Colour {
  float r = 0, g = 0, b = 0;
};

float luma(const Colour& c) { return 0.299f * c.r + 0.587f * c.g + 0.114f * c.b; }

// A picture of a kit file (texture/tex_sw_<code>.tpl: the count, then 16
// bytes a picture: format, offset, width, height; RGB565 (4) or RGB5A3 (5)
// in 4x4 tiles), as colours.
bool kit_picture(const std::vector<u8>& file, int index, int* w, int* h, std::vector<Colour>* out) {
  if (file.size() < 4 || index < 0 || static_cast<u32>(index) >= ppc::load_be<u32>(file.data())) return false;
  const std::size_t e = 4 + static_cast<std::size_t>(index) * 16;
  if (e + 16 > file.size()) return false;
  const u32 format = ppc::load_be<u32>(file.data() + e), offset = ppc::load_be<u32>(file.data() + e + 4);
  *w = ppc::load_be<u16>(file.data() + e + 8);
  *h = ppc::load_be<u16>(file.data() + e + 10);
  if ((format != 4 && format != 5) || *w % 4 || *h % 4 || offset + std::size_t(*w) * *h * 2 > file.size()) return false;
  out->assign(static_cast<std::size_t>(*w * *h), {});
  for (int y = 0; y < *h; ++y)
    for (int x = 0; x < *w; ++x) {
      const u16 v = ppc::load_be<u16>(file.data() + offset + texel(*w, x, y) * 2);
      Colour& c = (*out)[static_cast<std::size_t>(y * *w + x)];
      if (format == 4)
        c = {((v >> 11) & 31) * 255.0f / 31, ((v >> 5) & 63) * 255.0f / 63, (v & 31) * 255.0f / 31};
      else if (v & 0x8000)
        c = {((v >> 10) & 31) * 255.0f / 31, ((v >> 5) & 31) * 255.0f / 31, (v & 31) * 255.0f / 31};
      else
        c = {((v >> 8) & 15) * 17.0f, ((v >> 4) & 15) * 17.0f, (v & 15) * 17.0f};
    }
  return true;
}

// The main colour of cloth and the biggest other one well apart from it (its
// trim; else a darker main colour): 4 clusters, each as its lighter pixels
// (the cloth in the light, not in its folds).
void cloth_colours(const std::vector<Colour>& px, Colour* main, Colour* trim) {
  constexpr int k = 4;
  Colour c[k];
  for (int i = 0; i < k; ++i) c[i] = px[px.size() * static_cast<std::size_t>(2 * i + 1) / (2 * k)];
  std::vector<int> label(px.size());
  auto dist = [](const Colour& a, const Colour& b) {
    return (a.r - b.r) * (a.r - b.r) + (a.g - b.g) * (a.g - b.g) + (a.b - b.b) * (a.b - b.b);
  };
  for (int it = 0; it < 12; ++it) {
    Colour sum[k];
    int n[k] = {};
    for (std::size_t p = 0; p < px.size(); ++p) {
      int best = 0;
      for (int i = 1; i < k; ++i)
        if (dist(px[p], c[i]) < dist(px[p], c[best])) best = i;
      label[p] = best;
      sum[best].r += px[p].r, sum[best].g += px[p].g, sum[best].b += px[p].b, ++n[best];
    }
    for (int i = 0; i < k; ++i)
      if (n[i]) c[i] = {sum[i].r / n[i], sum[i].g / n[i], sum[i].b / n[i]};
  }
  int n[k] = {};
  for (int l : label) ++n[l];
  for (int i = 0; i < k; ++i) {
    std::vector<float> lum;
    for (std::size_t p = 0; p < px.size(); ++p)
      if (label[p] == i) lum.push_back(luma(px[p]));
    if (lum.empty()) continue;
    std::vector<float> sorted = lum;
    std::sort(sorted.begin(), sorted.end());
    const float cut = sorted[static_cast<std::size_t>(0.7 * (sorted.size() - 1))];
    Colour s;
    int m = 0;
    for (std::size_t p = 0; p < px.size(); ++p)
      if (label[p] == i && luma(px[p]) >= cut) s.r += px[p].r, s.g += px[p].g, s.b += px[p].b, ++m;
    if (m) c[i] = {s.r / m, s.g / m, s.b / m};
  }
  int order[k] = {0, 1, 2, 3};
  std::sort(order, order + k, [&](int a, int b) { return n[a] > n[b]; });
  *main = c[order[0]];
  *trim = {main->r * 0.55f, main->g * 0.55f, main->b * 0.55f};
  for (int j = 1; j < k; ++j) {
    const Colour& o = c[order[j]];
    if (n[order[j]] > 0.02 * px.size() && std::fabs(o.r - main->r) + std::fabs(o.g - main->g) + std::fabs(o.b - main->b) > 120) {
      *trim = o;
      break;
    }
  }
}

// White and light grey cloth, lit a little coloured in the kit files: the
// icons' white.
Colour icon_colour(Colour c) {
  const float hi = std::max({c.r, c.g, c.b}), lo = std::min({c.r, c.g, c.b}), l = luma(c);
  if ((hi - lo < 45 && l > 150) || (hi - lo < 75 && l > 160)) return {238, 238, 230};
  return c;
}

// The icon's template: Nigeria's away kit (bmp/teamsel_uni_africa.txb, row 2,
// second): white shirt and shorts, green trim, the flag on the chest.
constexpr int kIcon = 64, kTemplateX = 64, kTemplateY = 128, kHem = 37;  // the shorts from row 37
constexpr int kBadgeX0 = 37, kBadgeX1 = 42, kBadgeY0 = 15, kBadgeY1 = 18;

Picture make_icon(const Picture& sheet, const Colour& shirt, const Colour& trim, const Colour& shorts, const std::string& code) {
  Picture out;
  out.w = out.h = kIcon;
  out.px.assign(kIcon * kIcon, {});
  constexpr float kGreen = 0.299f * 16 + 0.587f * 115 + 0.114f * 0, kBlue = (0.299f * 8 + 0.587f * 32 + 0.114f * 74) * 1.4f;
  for (int y = 0; y < kIcon; ++y)
    for (int x = 0; x < kIcon; ++x) {
      const Rgba& t = sheet.at(kTemplateX + x, kTemplateY + y);
      Rgba& o = out.at(x, y);
      if (t.a < 128) continue;
      o = t;
      const int r = t.r, g = t.g, b = t.b;
      const float l = 0.299f * r + 0.587f * g + 0.114f * b;
      auto paint = [&](const Colour& c, float ref) {
        const float s = std::clamp(l / ref, 0.0f, 1.15f);
        o = {static_cast<u8>(std::clamp(c.r * s, 0.0f, 255.0f)), static_cast<u8>(std::clamp(c.g * s, 0.0f, 255.0f)),
             static_cast<u8>(std::clamp(c.b * s, 0.0f, 255.0f)), 255};
      };
      if (g > r + 20 && g > b + 20) paint(trim, kGreen);
      else if (b > r + 30 && b > g + 20) paint({trim.r * 0.7f, trim.g * 0.7f, trim.b * 0.7f}, kBlue);
      else if (std::max({r, g, b}) - std::min({r, g, b}) < 30 && l >= 70) paint(y < kHem ? shirt : shorts, 238);
    }
  // the flag on the chest: the small one (18x12) in 5x3
  for (const FlagPixels& f : kFlags) {
    if (code != f.code) continue;
    const auto* src = reinterpret_cast<const u8*>(f.small);
    for (int y = kBadgeY0; y < kBadgeY1; ++y)
      for (int x = kBadgeX0; x < kBadgeX1; ++x) {
        const int sx0 = (x - kBadgeX0) * 18 / (kBadgeX1 - kBadgeX0), sx1 = (x - kBadgeX0 + 1) * 18 / (kBadgeX1 - kBadgeX0);
        const int sy0 = (y - kBadgeY0) * 12 / (kBadgeY1 - kBadgeY0), sy1 = (y - kBadgeY0 + 1) * 12 / (kBadgeY1 - kBadgeY0);
        int sum[3] = {}, n = 0;
        for (int sy = sy0; sy < sy1; ++sy)
          for (int sx = sx0; sx < sx1; ++sx, ++n)
            for (int c = 0; c < 3; ++c) sum[c] += src[(sy * 18 + sx) * 3 + c];
        if (n) out.at(x, y) = {static_cast<u8>(sum[0] / n), static_cast<u8>(sum[1] / n), static_cast<u8>(sum[2] / n), 255};
      }
  }
  return out;
}

}  // namespace

std::vector<IconPlace> make_icons(u8* base, const disc::Image& disc, const std::vector<IconTeam>& teams,
                                  const disc::Image* rev_a) {
  static const char* const kSheets[8] = {"nam", "sam", "africa", "ea", "eb", "ec", "asia", "oce"};
  std::vector<IconPlace> places(teams.size());
  std::vector<u8> files[8];
  Picture sheets[8];
  for (int s = 0; s < 8; ++s) {
    const std::string name = std::string("bmp/teamsel_uni_") + kSheets[s] + ".txb";
    Picture p;
    if (!disc.read_file(name, &files[s]) || !decode(files[s], &p, 256)) {
      std::fprintf(stderr, "[vs4] teams: the kit icons could not be read\n");
      return places;
    }
    sheets[s].w = 256;
    sheets[s].h = kSheetHeight;
    sheets[s].px.assign(static_cast<std::size_t>(256 * kSheetHeight), {});
    std::copy(p.px.begin(), p.px.end(), sheets[s].px.begin());
  }
  const Picture& templ = sheets[2];
  // Rev A's sheets, for the icons it had (rev_a.h).
  Picture old[8];
  bool have_old[8] = {};
  for (int s = 0; s < 8 && rev_a; ++s) {
    std::vector<u8> file;
    have_old[s] = rev_a->read_file(std::string("bmp/teamsel_uni_") + kSheets[s] + ".txb", &file) && decode(file, &old[s], 256);
  }
  int originals = 0;
  // Where each goes: its tab's sheet, else the first with room (4 a sheet).
  constexpr int kPerSheet = (kSheetHeight - 256) / kIcon * 2;
  int used[8] = {};
  for (std::size_t i = 0; i < teams.size(); ++i) {
    int s = teams[i].tab >= 0 && teams[i].tab < 8 && used[teams[i].tab] < kPerSheet ? teams[i].tab : -1;
    for (int k = 0; k < 8 && s < 0; ++k)
      if (used[k] < kPerSheet) s = k;
    if (s < 0) break;
    const int j = used[s]++;
    places[i] = {s, (j % 2) * 2 * kIcon, 256 + (j / 2) * kIcon};
  }
  for (std::size_t i = 0; i < teams.size(); ++i) {
    if (places[i].sheet < 0) continue;
    const auto& orig = teams[i].original;
    if (orig[0].sheet >= 0 && orig[0].sheet < 8 && have_old[orig[0].sheet] && orig[1].sheet >= 0 && orig[1].sheet < 8 &&
        have_old[orig[1].sheet]) {
      Picture& to = sheets[places[i].sheet];
      for (int kit = 0; kit < 2; ++kit)
        for (int y = 0; y < kIcon; ++y)
          for (int x = 0; x < kIcon; ++x)
            to.at(places[i].x + kit * kIcon + x, places[i].y + y) = old[orig[kit].sheet].at(orig[kit].x + x, orig[kit].y + y);
      ++originals;
      continue;
    }
    std::vector<u8> file;
    if (!disc.read_file("texture/tex_sw_" + teams[i].code + ".tpl", &file)) {
      places[i].sheet = -1;
      continue;
    }
    for (int kit = 0; kit < 2; ++kit) {
      int w, h, sw, sh;
      std::vector<Colour> shirt, shorts;
      if (!kit_picture(file, teams[i].shirt[kit], &w, &h, &shirt) || !kit_picture(file, teams[i].shorts[kit], &sw, &sh, &shorts) ||
          h < 120 || sw < 112 || sh < 112) {
        places[i].sheet = -1;
        break;
      }
      // the shirt below its name, the shorts' middle
      std::vector<Colour> body(shirt.begin() + 48 * w, shirt.begin() + 120 * w), middle;
      for (int y = 16; y < 112; ++y)
        for (int x = 16; x < 112; ++x) middle.push_back(shorts[static_cast<std::size_t>(y * sw + x)]);
      Colour main, trim, pants, unused;
      cloth_colours(body, &main, &trim);
      cloth_colours(middle, &pants, &unused);
      const Picture icon = make_icon(templ, icon_colour(main), icon_colour(trim), icon_colour(pants), teams[i].code);
      Picture& to = sheets[places[i].sheet];
      for (int y = 0; y < kIcon; ++y)
        for (int x = 0; x < kIcon; ++x) to.at(places[i].x + kit * kIcon + x, places[i].y + y) = icon.at(x, y);
    }
  }
  if (originals) std::fprintf(stderr, "[vs4] teams: kit icons of %d teams from Virtua Striker 4 (Rev A)\n", originals);
  // The sheets, all of them taller.
  for (int s = 0; s < 8; ++s) {
    std::vector<u8> file(files[s].begin(), files[s].begin() + kPixels);
    file.resize(kPixels + static_cast<std::size_t>(256 * kSheetHeight * 2), 0);
    ppc::store_be<u32>(file.data() + 0x20, static_cast<u32>(256 * kSheetHeight * 2));
    ppc::store_be<u32>(file.data() + 0x28, static_cast<u32>(kSheetHeight));
    encode(sheets[s], &file);
    if (!vs4_disc_files::replace(base, disc, std::string("bmp/teamsel_uni_") + kSheets[s] + ".txb", std::move(file))) {
      std::fprintf(stderr, "[vs4] teams: the kit icons could not be laid over the disc\n");
      for (auto& p : places) p.sheet = -1;
      return places;
    }
  }
  return places;
}

// ---- The statistics board's codes --------------------------------------------

namespace {

// bmp/stats.txb's second picture: 256x256 IA4 (alpha in the high nibble), in
// tiles of 8x4, after the file's header and the picture's.
constexpr u32 kStatsPixels = 0x4060;
constexpr int kStatsSize = 256;
constexpr int kCodeW = 30, kCodeH = 10;  // a code's cell; the game's 64 in 4 columns of 16

std::size_t ia4_texel(int x, int y) {
  return static_cast<std::size_t>(((y / 4) * (kStatsSize / 8) + x / 8) * 32 + (y % 4) * 8 + x % 8);
}

// The atlas's codes, column by column (team 0-63).
constexpr const char* kStatsCodes =
    "JPNITABRAARGGERENGNEDFRAESPCZEPORUKRSCGSWERUSNGA"
    "RSACMRANGTUNKORIRNMEXUSAJAMPARURUDENCROBELKSACOL"
    "HKGBHRCHNUZBTOGCIVAUSNZLGRESUIFIJSOLECUVENNORBUL"
    "CHICRCGUNTRISVNFINSENGHAPOLTURSVKROUIRLSCOBIHLVA";

// A letter: its white part, rows 1-7 of the cell (the shadow is drawn from it).
struct Letter {
  int w = 0;
  std::vector<bool> on;  // w x 7
};

// The letters as the game drew them: in each cell the white runs of columns,
// one a letter.
std::map<char, Letter> cut_letters(const std::vector<u8>& file) {
  std::map<char, Letter> letters;
  for (int t = 0; t < 64; ++t) {
    const int x0 = kCodeW * (t / 16), y0 = kCodeH * (t % 16);
    auto white = [&](int x, int y) { return file[kStatsPixels + ia4_texel(x0 + x, y0 + y)] == 0xFF; };
    int k = 0;
    for (int x = 0; x < kCodeW && k < 3;) {
      bool any = false;
      for (int y = 1; y <= 7; ++y) any = any || white(x, y);
      if (!any) {
        ++x;
        continue;
      }
      int w = 0;
      for (bool more = true; more && x + w < kCodeW; ) {
        more = false;
        for (int y = 1; y <= 7; ++y) more = more || white(x + w, y);
        if (more) ++w;
      }
      Letter l{w, std::vector<bool>(static_cast<std::size_t>(w * 7))};
      for (int y = 0; y < 7; ++y)
        for (int c = 0; c < w; ++c) l.on[static_cast<std::size_t>(y * w + c)] = white(x + c, y + 1);
      letters.emplace(kStatsCodes[t * 3 + k], std::move(l));
      ++k;
      x += w;
    }
  }
  // Q and Y the game has none of: drawn alike (O with a tail, V's arms on a stem).
  auto drawn = [](const char* rows, int w) {
    Letter l{w, std::vector<bool>(static_cast<std::size_t>(w * 7))};
    for (int i = 0; i < w * 7; ++i) l.on[static_cast<std::size_t>(i)] = rows[i] == '#';
    return l;
  };
  letters.emplace('Q', drawn("######."
                             "##..##."
                             "##..##."
                             "##..##."
                             "##..##."
                             "##.###."
                             "#######", 7));
  letters.emplace('Y', drawn("##..##"
                             "##..##"
                             "##..##"
                             ".####."
                             "..##.."
                             "..##.."
                             "..##..", 6));
  return letters;
}

}  // namespace

Cell stats_cell(int i) {
  const float x = static_cast<float>(kCodeW * (i % 4)), y = static_cast<float>(kStatsTop + kCodeH * (i / 4));
  return {(x + 0.5f) / kStatsSize, (y + 0.5f) / kStatsSize, (x + kCodeW + 0.5f) / kStatsSize,
          (y + kCodeH + 0.5f) / kStatsSize};
}

bool make_stats_codes(const disc::Image& disc, const std::vector<std::string>& codes) {
  std::vector<u8> file;
  gekko::u64 offset = 0;
  u32 size = 0;
  if (!disc.read_file("bmp/stats.txb", &file) || !disc.find_file("bmp/stats.txb", &offset, &size) ||
      file.size() < kStatsPixels + kStatsSize * kStatsSize || std::memcmp(file.data(), "TXBN", 4) != 0 ||
      ppc::load_be<u32>(file.data() + kStatsPixels - 0x1C) != kStatsSize || ppc::load_be<u32>(file.data() + kStatsPixels - 0x14) != 2) {
    std::fprintf(stderr, "[vs4] teams: the statistics board's codes could not be read\n");
    return false;
  }
  const std::map<char, Letter> letters = cut_letters(file);
  for (std::size_t i = 0; i < codes.size() && i < 4 * ((kStatsSize - kStatsTop) / kCodeH); ++i) {
    const int x0 = kCodeW * static_cast<int>(i % 4), y0 = kStatsTop + kCodeH * static_cast<int>(i / 4);
    std::vector<u8> cell(static_cast<std::size_t>(kCodeW * kCodeH), 0x0F);  // nothing
    // As the game sets them: 2 columns between letters (with their shadow), 1
    // beside a wide one; from x 3, a narrower code in the middle.
    std::vector<const Letter*> word;
    for (char c : codes[i])
      if (letters.count(c)) word.push_back(&letters.at(c));
    int width = 0;
    for (std::size_t k = 0; k < word.size(); ++k) {
      width += word[k]->w + 1;
      if (k + 1 < word.size()) width += (word[k]->w > 6 || word[k + 1]->w > 6) ? 1 : 2;
    }
    int x = 3 + std::max(0, (25 - width) / 2);
    for (std::size_t k = 0; k < word.size(); ++k) {
      const Letter& l = *word[k];
      for (int y = 0; y < 7; ++y)
        for (int c = 0; c < l.w; ++c) {
          if (!l.on[static_cast<std::size_t>(y * l.w + c)]) continue;
          const int px = x + c, py = y + 1;
          if (px >= kCodeW) continue;
          cell[static_cast<std::size_t>(py * kCodeW + px)] = 0xFF;
          if (px + 1 < kCodeW && cell[static_cast<std::size_t>((py + 1) * kCodeW + px + 1)] != 0xFF)
            cell[static_cast<std::size_t>((py + 1) * kCodeW + px + 1)] = 0x90;  // the shadow, below right
        }
      x += l.w + 1 + ((k + 1 < word.size() && (l.w > 6 || word[k + 1]->w > 6)) ? 1 : 2);
    }
    for (int y = 0; y < kCodeH; ++y)
      for (int c = 0; c < kCodeW; ++c) file[kStatsPixels + ia4_texel(x0 + c, y0 + y)] = cell[static_cast<std::size_t>(y * kCodeW + c)];
  }
  disc.overlay(offset, std::move(file));
  return true;
}

}  // namespace vs4_panels
