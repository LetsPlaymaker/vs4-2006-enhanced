// SPDX-License-Identifier: GPL-3.0-or-later
#include "adpcm.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace vs4_adpcm {
namespace {

using u8 = std::uint8_t;
using u32 = std::uint32_t;
using s16 = std::int16_t;

s16 clamp16(int v) { return static_cast<s16>(std::clamp(v, -32768, 32767)); }

// One .adp sample (the GameCube's stream decoder): `q` the frame's byte
// (filter << 4 | shift), the history at 6 more bits.
s16 adp_sample(int nibble, int q, int& hist1, int& hist2) {
  int hist = 0;
  switch ((q >> 4) & 3) {
    case 1: hist = hist1 * 0x3C; break;
    case 2: hist = hist1 * 0x73 - hist2 * 0x34; break;
    case 3: hist = hist1 * 0x62 - hist2 * 0x37; break;
    default: break;
  }
  hist = std::clamp((hist + 0x20) >> 6, -0x200000, 0x1FFFFF);
  const int value = ((static_cast<int>(static_cast<s16>(nibble << 12)) >> (q & 0xF)) << 6) + hist;
  hist2 = hist1;
  hist1 = value;
  return clamp16(value >> 6);
}

// ADX's prediction from its high-pass cutoff (500 Hz in the game's files).
constexpr int kCutoff = 500;
void adx_coefficients(u32 cutoff, u32 rate, int* c1, int* c2) {
  const double z = std::cos(2.0 * std::numbers::pi * cutoff / static_cast<double>(rate));
  const double a = std::numbers::sqrt2 - z, b = std::numbers::sqrt2 - 1.0;
  const double c = (a - std::sqrt((a + b) * (a - b))) / b;
  *c1 = static_cast<int>(std::floor(c * 8192.0));
  *c2 = static_cast<int>(std::floor(c * c * -4096.0));
}

constexpr u32 kFrame = 32, kBlock = 18, kDataStart = 0x800;

void put16(std::vector<u8>& v, std::size_t at, u32 x) {
  v[at] = static_cast<u8>(x >> 8);
  v[at + 1] = static_cast<u8>(x);
}
void put32(std::vector<u8>& v, std::size_t at, u32 x) {
  put16(v, at, x >> 16);
  put16(v, at + 2, x & 0xFFFF);
}
u32 get16(const u8* p) { return static_cast<u32>(p[0]) << 8 | p[1]; }
u32 get32(const u8* p) { return get16(p) << 16 | get16(p + 2); }

// One channel's block of 32 samples (`in`, stride 2): the scale that fits
// the largest step, raised while the quantized result clips.
void encode_block(const s16* in, u32 count, int c1, int c2, int& h1, int& h2, u8* out) {
  int best_scale = 1;
  {
    int a = h1, b = h2, largest = 0;
    for (u32 i = 0; i < count; ++i) {
      const int predicted = (c1 * a + c2 * b) >> 12;
      largest = std::max(largest, std::abs(in[2 * i] - predicted));
      b = a;
      a = in[2 * i];
    }
    best_scale = std::max(1, (largest + 6) / 7);
  }
  for (int scale = best_scale;; ++scale) {
    int a = h1, b = h2;
    std::memset(out, 0, kBlock);
    bool fine = true;
    for (u32 i = 0; i < kFrame; ++i) {
      const int target = i < count ? in[2 * i] : 0;
      const int predicted = (c1 * a + c2 * b) >> 12;
      const int step = static_cast<int>(std::lround(static_cast<double>(target - predicted) / scale));
      const int nibble = std::clamp(step, -8, 7);
      const int value = nibble * scale + predicted;
      if (i < count && (value > 32767 + scale || value < -32768 - scale) && scale < 0x7FFF) fine = false;
      const s16 decoded = clamp16(value);
      b = a;
      a = decoded;
      out[2 + i / 2] |= static_cast<u8>((nibble & 0xF) << (i % 2 ? 0 : 4));
    }
    if (fine || scale >= 0x7FFF) {
      out[0] = static_cast<u8>((scale - 1) >> 8);
      out[1] = static_cast<u8>(scale - 1);
      h1 = a;
      h2 = b;
      return;
    }
  }
}

}  // namespace

std::vector<s16> decode_adp(const u8* data, std::size_t size) {
  std::vector<s16> out;
  out.reserve(size / 32 * 28 * 2);
  int l1 = 0, l2 = 0, r1 = 0, r2 = 0;
  for (std::size_t at = 0; at + 32 <= size; at += 32) {
    const u8* f = data + at;
    for (int i = 0; i < 28; ++i) {
      out.push_back(adp_sample(f[4 + i] & 0xF, f[0], l1, l2));
      out.push_back(adp_sample(f[4 + i] >> 4, f[1], r1, r2));
    }
  }
  return out;
}

std::vector<u8> encode_adx(const std::vector<s16>& stereo, u32 rate, bool loop, u32 loop_start) {
  const u32 samples = static_cast<u32>(stereo.size() / 2);
  const u32 frames = (samples + kFrame - 1) / kFrame;
  if (loop) loop_start = std::min(loop_start / kFrame * kFrame, samples);
  // The data begins where a loop's start lies on a sector (0x800).
  u32 start = kDataStart;
  if (loop) {
    const u32 loop_byte = loop_start / kFrame * kBlock * 2;
    start = kDataStart + ((kDataStart - loop_byte % kDataStart) % kDataStart);
  }
  const u32 data_end = start + frames * kBlock * 2;
  const u32 file_end = (data_end + kBlock + kDataStart - 1) / kDataStart * kDataStart;
  std::vector<u8> v(file_end, 0);
  put16(v, 0, 0x8000);
  put16(v, 2, start - 4);
  v[4] = 3;       // the standard ADX
  v[5] = kBlock;  // block size
  v[6] = 4;       // bits a sample
  v[7] = 2;       // channels
  put32(v, 8, rate);
  put32(v, 0xC, samples);
  put16(v, 0x10, kCutoff);
  v[0x12] = 4;  // version
  v[0x13] = 0;
  if (loop) {
    put32(v, 0x24, 1);
    put32(v, 0x28, loop_start);
    put32(v, 0x2C, start + loop_start / kFrame * kBlock * 2);
    put32(v, 0x30, samples);
    put32(v, 0x34, data_end);
  }
  std::memcpy(v.data() + start - 6, "(c)CRI", 6);
  int c1 = 0, c2 = 0;
  adx_coefficients(kCutoff, rate, &c1, &c2);
  int h[2][2] = {};
  for (u32 frame = 0; frame < frames; ++frame) {
    const u32 first = frame * kFrame, count = std::min(kFrame, samples - first);
    for (u32 ch = 0; ch < 2; ++ch)
      encode_block(stereo.data() + 2 * first + ch, count, c1, c2, h[ch][0], h[ch][1],
                   v.data() + start + (frame * 2 + ch) * kBlock);
  }
  // The end: a block marked 0x8001 (the rest of the sector, padding).
  put16(v, data_end, 0x8001);
  put16(v, data_end + 2, file_end - data_end - 4);
  return v;
}

bool decode_adx(const u8* data, std::size_t size, Adx* out) {
  if (size < 0x20 || get16(data) != 0x8000 || data[4] != 3 || data[6] != 4) return false;
  const u32 start = get16(data + 2) + 4, block = data[5], channels = data[7];
  if (block != kBlock || channels < 1 || channels > 2 || start > size) return false;
  out->rate = get32(data + 8);
  out->samples = get32(data + 0xC);
  out->channels = channels;
  out->loop = false;
  const u32 version = data[0x12];
  const u32 loop_at = version == 4 ? 0x24 : version == 3 ? 0x18 : 0;
  if (loop_at && start >= loop_at + 0x14 && get32(data + loop_at)) {
    out->loop = true;
    out->loop_start = get32(data + loop_at + 4);
    out->loop_end = get32(data + loop_at + 0xC);
  }
  int c1 = 0, c2 = 0;
  adx_coefficients(get16(data + 0x10), out->rate, &c1, &c2);
  out->pcm.assign(static_cast<std::size_t>(out->samples) * channels, 0);
  int h[2][2] = {};
  for (u32 first = 0; first < out->samples; first += kFrame) {
    for (u32 ch = 0; ch < channels; ++ch) {
      const std::size_t at = start + (static_cast<std::size_t>(first / kFrame) * channels + ch) * kBlock;
      if (at + kBlock > size) return false;
      const u8* b = data + at;
      if (get16(b) & 0x8000) return true;  // the end
      const int scale = static_cast<int>(get16(b)) + 1;
      for (u32 i = 0; i < kFrame && first + i < out->samples; ++i) {
        int nibble = (b[2 + i / 2] >> (i % 2 ? 0 : 4)) & 0xF;
        if (nibble >= 8) nibble -= 16;
        const s16 value = clamp16(nibble * scale + ((c1 * h[ch][0] + c2 * h[ch][1]) >> 12));
        h[ch][1] = h[ch][0];
        h[ch][0] = value;
        out->pcm[static_cast<std::size_t>(first + i) * channels + ch] = value;
      }
    }
  }
  return true;
}

}  // namespace vs4_adpcm
