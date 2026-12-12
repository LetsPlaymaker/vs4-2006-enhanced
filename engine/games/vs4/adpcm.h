// SPDX-License-Identifier: GPL-3.0-or-later
//
// The music's two sound formats: the GameCube's streamed ADPCM (.adp, which
// Virtua Striker 2002 plays from its disc) read, and CRI's ADX (.adx, which
// Virtua Striker 4 plays) read and written, both 4-bit stereo.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace vs4_adpcm {

// .adp: no header, frames of 32 bytes (byte 0 the left channel's filter and
// shift, byte 1 the right's, then 28 bytes of a nibble each: low left, high
// right) of 28 samples. Gives the samples interleaved (left, right).
std::vector<std::int16_t> decode_adp(const std::uint8_t* data, std::size_t size);

// .adx (type 3, 18-byte blocks of 32 samples, version 4 header as the
// game's): from interleaved stereo samples at `rate`; looped from
// `loop_start` (a sample) to the end if `loop`. The data begins 0x800 into
// the file so that a loop from its start lies on a sector, as the game's.
std::vector<std::uint8_t> encode_adx(const std::vector<std::int16_t>& stereo, std::uint32_t rate, bool loop,
                                     std::uint32_t loop_start = 0);

struct Adx {
  std::uint32_t rate = 0, channels = 0, samples = 0;
  bool loop = false;
  std::uint32_t loop_start = 0, loop_end = 0;
  std::vector<std::int16_t> pcm;  // interleaved
};
// Reads an .adx as encode_adx writes it (and the game's): false if it is not one.
bool decode_adx(const std::uint8_t* data, std::size_t size, Adx* out);

}  // namespace vs4_adpcm
