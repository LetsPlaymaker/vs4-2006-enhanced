// SPDX-License-Identifier: GPL-3.0-or-later

#include "video/tev_config.h"

#include <cstdio>
#include <cstdlib>

namespace video {

u64 TevConfig::hash() const {
  u64 h = 1469598103934665603ull;
  for (u32 w : words) h = (h ^ w) * 1099511628211ull;
  return h;
}

TevConfig tev_config(const gx::PixelUniforms& u) {
  TevConfig c;
  const u32 num_stages = ((u.misc[0] >> 10) & 15) + 1;  // genmode
  std::size_t i = 0;
  for (u32 s = 0; s < 16; ++s)
    for (u32 k = 0; k < 3; ++k) c.words[i++] = s < num_stages ? u.stages[s][k] : 0;
  for (u32 s = 0; s < 4; ++s) c.words[i++] = u.stages[s][3];
  for (u32 o = 0; o < 8; ++o) c.words[i++] = o <= (num_stages - 1) / 2 ? u.orders[o][0] : 0;
  for (u32 o = 0; o < 8; ++o) c.words[i++] = u.orders[o][1];
  c.words[i++] = u.misc[0];
  c.words[i++] = u.misc[1];
  c.words[i++] = u.misc[2] & 0x00F00000u;
  c.words[i++] = u.misc[3] & 0x400u;
  c.words[i++] = u.misc2[3];
  return c;
}

std::string tev_config_line(u32 pipeline_key, const TevConfig& c) {
  std::string line;
  char buf[16];
  std::snprintf(buf, sizeof buf, "%08X", pipeline_key);
  line += buf;
  for (u32 w : c.words) {
    std::snprintf(buf, sizeof buf, " %X", w);
    line += buf;
  }
  return line;
}

bool parse_tev_config_line(const std::string& line, u32* pipeline_key, TevConfig* c) {
  const char* p = line.c_str();
  char* end = nullptr;
  const unsigned long key = std::strtoul(p, &end, 16);
  if (end == p) return false;
  *pipeline_key = static_cast<u32>(key);
  p = end;
  for (u32& w : c->words) {
    const unsigned long v = std::strtoul(p, &end, 16);
    if (end == p) return false;
    w = static_cast<u32>(v);
    p = end;
  }
  return true;
}

std::vector<u32> specialise_tev_spirv(const u32* spirv, std::size_t words, const TevConfig& c) {
  constexpr u32 kMagic = 0x07230203, kOpDecorate = 71, kOpSpecConstant = 50, kDecorationSpecId = 1;
  if (words < 5 || spirv[0] != kMagic) return {};
  std::vector<u32> out(spirv, spirv + words);
  const u32 bound = out[3];
  std::vector<int> spec_id(bound, -1);  // result id -> constant_id
  for (std::size_t at = 5; at < words;) {
    const u32 count = out[at] >> 16, op = out[at] & 0xFFFF;
    if (count == 0 || at + count > words) return {};
    if (op == kOpDecorate && count >= 4 && out[at + 2] == kDecorationSpecId && out[at + 1] < bound)
      spec_id[out[at + 1]] = static_cast<int>(out[at + 3]);
    at += count;
  }
  std::size_t set = 0;
  for (std::size_t at = 5; at < words;) {
    const u32 count = out[at] >> 16, op = out[at] & 0xFFFF;
    if (op == kOpSpecConstant && count == 4 && out[at + 2] < bound) {
      const int id = spec_id[out[at + 2]];
      if (id >= 0 && static_cast<std::size_t>(id) < TevConfig::kWords) {
        out[at + 3] = c.words[id];
        ++set;
      }
    }
    at += count;
  }
  if (set != TevConfig::kWords) return {};
  return out;
}

}  // namespace video
