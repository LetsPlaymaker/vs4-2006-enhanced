// SPDX-License-Identifier: GPL-3.0-or-later
//
// gx::pipeline_key_for: the host pipeline state for BP registers, in
// particular destination alpha (a constant written as the EFB's alpha), which
// with blending takes two passes (see gx::PipelineKey).

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <array>

#include "gx/frame.h"
#include "gx/regs.h"

using namespace gx;

namespace {

constexpr u32 kTwoPass = PipelineKey::kDstAlphaTwoPass;
constexpr u32 kColorWrite = 1u << 15, kAlphaWrite = 1u << 16;

u32 field(u32 v, u32 shift, u32 n) { return (v >> shift) & ((1u << n) - 1); }

// Virtua Striker 4's text (frame 1800 of its calibration screen): blending
// src alpha / inverse src alpha, colour and alpha updates, depth test always
// without writes, an alpha test that always passes, an RGBA6 EFB, and
// destination alpha 0.
std::array<u32, 256> text_state(u32 constant_alpha) {
  std::array<u32, 256> bp{};
  bp[BP_BLENDMODE] = 0x04BD;
  bp[BP_ZMODE] = 0x0F;
  bp[BP_ZCOMPARE] = 0x41;  // RGBA6_Z24, depth before texturing
  bp[BP_ALPHA_COMPARE] = 0x3F0000;
  bp[BP_CONSTANT_ALPHA] = constant_alpha;
  return bp;
}

}  // namespace

TEST_CASE("without destination alpha the key is as before") {
  const auto bp = text_state(0);
  const u32 k = pipeline_key_for(bp.data()).bits;
  CHECK(k == 0x5F9659);  // src alpha / inverse src alpha on colour and alpha, both written, depth always, early
  CHECK((k & kTwoPass) == 0);
}

TEST_CASE("destination alpha with blending takes two passes") {
  const auto bp = text_state(0x100);  // enabled, constant 0
  const u32 k = pipeline_key_for(bp.data()).bits;
  CHECK((k & kTwoPass) != 0);
  // The colour pass blends as the game asks, with the TEV's alpha...
  CHECK(field(k, 0, 1) == 1);
  CHECK(field(k, 1, 3) == 4);  // src alpha
  CHECK(field(k, 4, 3) == 5);  // inverse src alpha
  CHECK((k & kColorWrite) != 0);
  // ...and leaves the alpha to the second pass.
  CHECK((k & kAlphaWrite) == 0);
  // Depth as before.
  CHECK(field(k, 17, 1) == 1);
  CHECK(field(k, 18, 3) == 7);
  CHECK(field(k, 21, 1) == 0);
  CHECK(k == 0xDE8459);
}

TEST_CASE("destination alpha without blending is one pass writing the constant") {
  auto bp = text_state(0x1FF);
  bp[BP_BLENDMODE] = 0x0018;  // colour and alpha updates, no blending
  const u32 k = pipeline_key_for(bp.data()).bits;
  CHECK((k & kTwoPass) == 0);
  CHECK((k & kAlphaWrite) != 0);
  CHECK(field(k, 7, 3) == 1);   // src alpha factor one (the shader outputs the constant)
  CHECK(field(k, 10, 3) == 0);  // dst alpha factor zero
}

TEST_CASE("destination alpha needs an EFB with alpha") {
  auto bp = text_state(0x100);
  bp[BP_ZCOMPARE] = 0x40;  // RGB8_Z24: no alpha channel
  const u32 k = pipeline_key_for(bp.data()).bits;
  CHECK((k & kTwoPass) == 0);
  CHECK((k & kAlphaWrite) == 0);
}

TEST_CASE("destination alpha needs alpha updates") {
  auto bp = text_state(0x100);
  bp[BP_BLENDMODE] = 0x04AD;  // as the text, without the alpha update
  const u32 k = pipeline_key_for(bp.data()).bits;
  CHECK((k & kTwoPass) == 0);
}
