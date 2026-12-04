// SPDX-License-Identifier: GPL-3.0-or-later
//
// Direct3D 12 shaders (Windows): the shaders are built as HLSL too (SPIRV-
// Cross, VS4E_HLSL_SHADERS); the game compiles them to DXBC (shader model
// 5.1, what SDL's Direct3D 12 backend takes) with d3dcompiler_47.dll, which
// comes with Windows 10 and 11, and keeps the results in a folder of the
// user's (a specialised TEV shader takes ~50 ms, the ubershader ~0.5 s).
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "gekko/types.h"

namespace video {

using namespace gekko;

// HLSL `source` (entry point main) for `profile` ("vs_5_1", "ps_5_1") with
// the macros `defines`, as DXBC: from `cache_dir` if compiled before (when
// not empty), else compiled and kept there. False with `error` if it cannot.
bool compile_hlsl(const std::string& source, const char* profile,
                  const std::vector<std::pair<std::string, std::string>>& defines, const std::string& cache_dir,
                  std::vector<u8>* dxbc, std::string* error);

}  // namespace video
