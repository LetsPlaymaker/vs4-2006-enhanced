# The renderer (SDL3 GPU) and its shaders.

include(FetchContent)

# glslang compiles the GLSL shaders to SPIR-V at build time: an installed
# glslangValidator (e.g. from the Vulkan SDK) if found, else built from the
# pinned release.
find_program(VS4E_GLSLANG NAMES glslangValidator)
if(VS4E_GLSLANG)
  set(glslang_command ${VS4E_GLSLANG})
  set(glslang_depends)
else()
  set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
  set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
  set(ENABLE_SPVREMAPPER OFF CACHE BOOL "" FORCE)
  set(ENABLE_GLSLANG_BINARIES ON CACHE BOOL "" FORCE)
  set(ENABLE_PCH OFF CACHE BOOL "" FORCE)
  set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
  set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
  set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(glslang
    URL https://github.com/KhronosGroup/glslang/archive/refs/tags/16.6.0.tar.gz
    URL_HASH SHA256=9c09b901149c729df745057dafa815278aaa101b84d2b6e14f16a42de52f97f2
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_MakeAvailable(glslang)
  set(glslang_command $<TARGET_FILE:glslang-standalone>)
  set(glslang_depends glslang-standalone)
endif()

# Metal (macOS): the shaders are also converted to the Metal Shading Language
# with SPIRV-Cross, using the resource bindings SDL's Metal backend expects
# (textures, samplers and buffers numbered by their binding).
option(VS4E_METAL_SHADERS "Also build the shaders as Metal Shading Language (SDL's Metal backend)" ${APPLE})
# Direct3D 12 (Windows): the shaders are also converted to HLSL (shader model
# 5.1) with SPIRV-Cross; SDL's register spaces are the SPIR-V descriptor sets.
# The game compiles them with Windows' own d3dcompiler_47.dll (video/d3d.h).
option(VS4E_HLSL_SHADERS "Also build the shaders as HLSL (SDL's Direct3D 12 backend)" ${WIN32})
if(VS4E_METAL_SHADERS OR VS4E_HLSL_SHADERS)
  set(SPIRV_CROSS_CLI ON CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_SKIP_INSTALL ON CACHE BOOL "" FORCE)
  set(SPIRV_CROSS_ENABLE_C_API OFF CACHE BOOL "" FORCE)  # the CLI needs the other backends
  FetchContent_Declare(spirv_cross
    URL https://github.com/KhronosGroup/SPIRV-Cross/archive/refs/tags/vulkan-sdk-1.4.357.0.tar.gz
    URL_HASH SHA256=97c910326afdd44d794ce8561326fa675fd1958b27142f03295403044d639639
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_MakeAvailable(spirv_cross)
endif()

# vs4e_shader(<source> <header name> <array name> [glslang args...])
#
# SPIR-V in <header name>.h as `<array name>`; with VS4E_METAL_SHADERS also
# MSL in <header name>_msl.cpp as `<array name>Msl` (and `<array name>Msl_size`).
set(shader_out ${CMAKE_CURRENT_BINARY_DIR}/shaders)
set(shader_headers)
set(shader_sources)
function(vs4e_shader source name array)
  set(out ${shader_out}/${name}.h)
  add_custom_command(
    OUTPUT ${out}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${shader_out}
    COMMAND ${glslang_command} -V --target-env vulkan1.0 ${ARGN} --vn ${array} -o ${out}
            ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${source}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${source} ${glslang_depends}
    COMMENT "Compiling shader ${name}"
    VERBATIM)
  set(shader_headers ${shader_headers} ${out} PARENT_SCOPE)
  if(VS4E_METAL_SHADERS)
    set(spv ${shader_out}/${name}.spv)
    set(msl ${shader_out}/${name}.metal)
    set(cpp ${shader_out}/${name}_msl.cpp)
    add_custom_command(
      OUTPUT ${cpp}
      COMMAND ${CMAKE_COMMAND} -E make_directory ${shader_out}
      COMMAND ${glslang_command} -V --target-env vulkan1.0 ${ARGN} -o ${spv}
              ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${source}
      COMMAND $<TARGET_FILE:spirv-cross> ${spv} --msl --msl-version 20100 --msl-decoration-binding
              --output ${msl}
      COMMAND ${CMAKE_COMMAND} -DINPUT=${msl} -DOUTPUT=${cpp} -DNAME=${array}Msl
              -P ${PROJECT_SOURCE_DIR}/cmake/embed.cmake
      DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${source} ${glslang_depends} spirv-cross
              ${PROJECT_SOURCE_DIR}/cmake/embed.cmake
      COMMENT "Converting shader ${name} to Metal"
      VERBATIM)
    set(shader_sources ${shader_sources} ${cpp} PARENT_SCOPE)
  endif()
  if(VS4E_HLSL_SHADERS)
    set(spv ${shader_out}/${name}_hlsl.spv)
    set(hlsl ${shader_out}/${name}.hlsl)
    set(cpp ${shader_out}/${name}_hlsl.cpp)
    add_custom_command(
      OUTPUT ${cpp}
      COMMAND ${CMAKE_COMMAND} -E make_directory ${shader_out}
      COMMAND ${glslang_command} -V --target-env vulkan1.0 ${ARGN} -o ${spv}
              ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${source}
      COMMAND $<TARGET_FILE:spirv-cross> ${spv} --hlsl --shader-model 51 --output ${hlsl}
      COMMAND ${CMAKE_COMMAND} -DINPUT=${hlsl} -DOUTPUT=${cpp} -DNAME=${array}Hlsl
              -P ${PROJECT_SOURCE_DIR}/cmake/embed.cmake
      DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${source} ${glslang_depends} spirv-cross
              ${PROJECT_SOURCE_DIR}/cmake/embed.cmake
      COMMENT "Converting shader ${name} to HLSL"
      VERBATIM)
    set(shader_sources ${shader_sources} ${cpp} PARENT_SCOPE)
  endif()
endfunction()

vs4e_shader(tev.vert tev_vert kTevVert)
vs4e_shader(tev.vert tev_vert_compact kTevVertCompact -DCOMPACT)
vs4e_shader(tev.frag tev_frag kTevFrag)
vs4e_shader(tev.frag tev_frag_early kTevFragEarly -DEARLY_Z)
# The same with specialisation constants for what it does (video/tev_config.h).
vs4e_shader(tev.frag tev_frag_spec kTevFragSpec -DSPEC)
vs4e_shader(tev.frag tev_frag_spec_early kTevFragSpecEarly -DSPEC -DEARLY_Z)
vs4e_shader(fullscreen.vert fullscreen_vert kFullscreenVert)
vs4e_shader(copy.frag copy_frag kCopyFrag)
vs4e_shader(color.frag color_frag kColorFrag)
vs4e_shader(blit.frag blit_frag kBlitFrag)
vs4e_shader(present.frag present_frag kPresentFrag)
vs4e_shader(sample.frag sample_frag kSampleFrag)

add_library(vs4e_video STATIC renderer.cpp png.cpp tev_config.cpp d3d.cpp recorder.cpp ${shader_headers} ${shader_sources})
target_include_directories(vs4e_video PRIVATE ${shader_out})
if(VS4E_METAL_SHADERS)
  target_compile_definitions(vs4e_video PRIVATE VS4E_METAL_SHADERS)
endif()
if(VS4E_HLSL_SHADERS)
  target_compile_definitions(vs4e_video PRIVATE VS4E_HLSL_SHADERS)
endif()
target_link_libraries(vs4e_video
  PUBLIC vs4e_machine SDL3::SDL3
  PRIVATE vs4e_warnings)
if(WIN32)
  # The replays' videos (recorder.cpp): Media Foundation's encoders.
  target_link_libraries(vs4e_video PRIVATE mfplat mfreadwrite mfuuid ole32)
endif()
