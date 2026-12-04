// SPDX-License-Identifier: GPL-3.0-or-later
//
// Specialised TEV shaders. The TEV ubershader (shaders/tev.frag) reads what
// to do (the stages, their order, the alpha test, the fog's mode...) from its
// uniforms, every pixel; on the GPU that is most of a frame's cost (at 8x on
// an RTX 3060: 31 fps, with a trivial shader 60). Built with SPEC, the same
// shader takes those values as specialisation constants: for each
// configuration a draw uses (a few hundred in a game), the renderer sets them
// in a copy of its SPIR-V and the driver compiles a pipeline as if they were
// literals, dropping every branch and loop the draw does not take. Until a
// draw's is made (in the background), the ubershader draws it: the same
// source, so the same pixels.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "gx/frame.h"

namespace video {

using namespace gekko;

struct TevConfig {
  // stages[0-15].x/y/z, stages[0-3].w (indirect references), orders[0-7].x,
  // orders[0-7].y, misc.x (genmode), misc.y (alpha test), misc.z bits 20-23
  // (fog mode), misc.w bit 10 (fog range), misc2.w (logic op)
  static constexpr std::size_t kWords = 16 * 3 + 4 + 8 + 8 + 4 + 1;
  u32 words[kWords] = {};
  bool operator==(const TevConfig&) const = default;
  u64 hash() const;
};

// A specialised shader the renderer has (its configuration, and whether
// for the early depth test variant).
struct TevSpecEntry {
  TevConfig config;
  bool early = false;
};

// The configuration of uniforms `u`: unused stages and orders zeroed, so
// that draws that do the same have the same one.
TevConfig tev_config(const gx::PixelUniforms& u);

// "pipeline-key words..." (hex), as games/<game>/tev_configs.txt has them
// (collected with VS4E_COLLECT_TEV=1; made ahead at start-up).
std::string tev_config_line(u32 pipeline_key, const TevConfig& c);
// Reads such a line; false if it is not one (comments, blank lines).
bool parse_tev_config_line(const std::string& line, u32* pipeline_key, TevConfig* c);

// The SPEC shader's SPIR-V (`words` 32-bit words) with its specialisation
// constants (constant_id = index into TevConfig::words) set to `c`'s values;
// empty if it is not such a shader.
std::vector<u32> specialise_tev_spirv(const u32* spirv, std::size_t words, const TevConfig& c);

}  // namespace video
