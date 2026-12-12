// SPDX-License-Identifier: GPL-3.0-or-later
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

#include "../games/vs4/adpcm.h"

using vs4_adpcm::Adx;

TEST_CASE("adp: a frame without prediction is its nibbles shifted") {
  std::vector<std::uint8_t> frame(32, 0);
  frame[0] = 0x00;  // left: filter 0, shift 0
  frame[1] = 0x04;  // right: filter 0, shift 4
  frame[4] = 0x71;  // left 1, right 7
  frame[5] = 0x8F;  // left -1, right -8
  const std::vector<std::int16_t> pcm = vs4_adpcm::decode_adp(frame.data(), frame.size());
  REQUIRE(pcm.size() == 56);
  CHECK(pcm[0] == 4096);
  CHECK(pcm[1] == (7 << 12) >> 4);
  CHECK(pcm[2] == -4096);
  CHECK(pcm[3] == (-8 << 12) >> 4);
  CHECK(pcm[4] == 0);
}

TEST_CASE("adx: written and read back close to the samples, loop kept") {
  constexpr std::uint32_t kRate = 48000, kCount = 48000 + 17;
  std::vector<std::int16_t> pcm;
  for (std::uint32_t i = 0; i < kCount; ++i) {
    const double t = static_cast<double>(i) / kRate;
    pcm.push_back(static_cast<std::int16_t>(12000 * std::sin(2 * std::numbers::pi * 440 * t)));
    pcm.push_back(static_cast<std::int16_t>(9000 * std::sin(2 * std::numbers::pi * 660 * t) + 3000 * std::sin(2 * std::numbers::pi * 97 * t)));
  }
  const std::vector<std::uint8_t> adx = vs4_adpcm::encode_adx(pcm, kRate, true, 1000);
  CHECK(adx.size() % 0x800 == 0);
  Adx back;
  REQUIRE(vs4_adpcm::decode_adx(adx.data(), adx.size(), &back));
  CHECK(back.rate == kRate);
  CHECK(back.channels == 2);
  CHECK(back.samples == kCount);
  CHECK(back.loop);
  CHECK(back.loop_start == 992);  // a block's start
  CHECK(back.loop_end == kCount);
  // The loop's start lies on a sector, as in the game's files.
  const std::uint32_t loop_byte = (std::uint32_t{adx[0x2C]} << 24) | (std::uint32_t{adx[0x2D]} << 16) |
                                  (std::uint32_t{adx[0x2E]} << 8) | adx[0x2F];
  CHECK(loop_byte % 0x800 == 0);
  REQUIRE(back.pcm.size() == pcm.size());
  double error = 0, signal = 0;
  for (std::size_t i = 0; i < pcm.size(); ++i) {
    const double d = static_cast<double>(back.pcm[i]) - pcm[i];
    error += d * d;
    signal += static_cast<double>(pcm[i]) * pcm[i];
  }
  const double snr = 10 * std::log10(signal / std::max(error, 1.0));
  MESSAGE("ADX round trip: " << snr << " dB");
  CHECK(snr > 25.0);
}

TEST_CASE("adx: loud samples do not wrap") {
  std::vector<std::int16_t> pcm;
  for (int i = 0; i < 4096; ++i) {
    const std::int16_t v = (i / 7) % 2 ? 32767 : -32768;
    pcm.push_back(v);
    pcm.push_back(static_cast<std::int16_t>(-v - 1));
  }
  const std::vector<std::uint8_t> adx = vs4_adpcm::encode_adx(pcm, 44100, false);
  Adx back;
  REQUIRE(vs4_adpcm::decode_adx(adx.data(), adx.size(), &back));
  CHECK_FALSE(back.loop);
  int wrong_sign = 0;
  for (std::size_t i = 0; i < pcm.size(); ++i)
    if ((pcm[i] > 16000 && back.pcm[i] < -16000) || (pcm[i] < -16000 && back.pcm[i] > 16000)) ++wrong_sign;
  CHECK(wrong_sign < 64);
}
