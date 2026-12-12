# Paths and arguments as UTF-8 (os/utf8.h), for the runtime, the recompiler
# and the installer.
add_library(vs4e_utf8 STATIC os/utf8.cpp)
target_include_directories(vs4e_utf8 PUBLIC .)
target_link_libraries(vs4e_utf8 PRIVATE vs4e_warnings)
if(WIN32)
  target_link_libraries(vs4e_utf8 PRIVATE shell32)
endif()

# The CPU core: needed by everything that runs guest code (tests included).
add_library(ppc_runtime STATIC
  ppc/dispatch.cpp
  ppc/fp.cpp
  ppc/hooks.cpp
  ppc/interpreter.cpp
  ppc/memory.cpp
  ppc/module.cpp
  ppc/ops.cpp
  ppc/trace.cpp
)
target_include_directories(ppc_runtime PUBLIC .)
target_link_libraries(ppc_runtime
  PUBLIC gekko_isa vs4e_guest_flags
  PRIVATE vs4e_warnings)

# The emulated machine around the CPU: hardware, OS support, boot, disc.
add_library(vs4e_machine STATIC
  audio/wav.cpp
  disc/disc.cpp
  disc/sha1.cpp
  dsp/accelerator.cpp
  dsp/ax.cpp
  gx/decoder.cpp
  gx/frontend.cpp
  gx/gpu.cpp
  gx/texture.cpp
  gx/transform.cpp
  gx/vertex_loader.cpp
  gx/vertex_stage.cpp
  hw/ai.cpp
  hw/di.cpp
  hw/dsp.cpp
  hw/exi.cpp
  hw/hardware.cpp
  hw/si.cpp
  hw/vi.cpp
  input/script.cpp
  machine.cpp
  save_states.cpp
  os/atomic_file.cpp
  os/boot.cpp
  os/crash.cpp
  os/display.cpp
  os/fast_clock.cpp
  os/notice.cpp
  os/printf.cpp
  os/profiler.cpp
  os/reboot.cpp
  os/thread_priority.cpp
  os/thread_stats.cpp
  os/threads.cpp
  triforce/baseboard.cpp
  triforce/io_ports.cpp
  triforce/jvsio.cpp
  triforce/mediaboard.cpp
  triforce/vs4.cpp
  triforce/network.cpp
)
target_include_directories(vs4e_machine PUBLIC .)

# The boot ROM's fonts (free replacements; see thirdparty/gc-fonts), embedded.
set(font_dir ${PROJECT_SOURCE_DIR}/thirdparty/gc-fonts)
foreach(font western japanese)
  set(out ${CMAKE_CURRENT_BINARY_DIR}/ipl_font_${font}.cpp)
  add_custom_command(
    OUTPUT ${out}
    COMMAND ${CMAKE_COMMAND} -DINPUT=${font_dir}/font_${font}.bin -DOUTPUT=${out} -DNAME=kIplFont_${font}
            -P ${PROJECT_SOURCE_DIR}/cmake/embed.cmake
    DEPENDS ${font_dir}/font_${font}.bin ${PROJECT_SOURCE_DIR}/cmake/embed.cmake
    VERBATIM)
  target_sources(vs4e_machine PRIVATE ${out})
endforeach()
find_package(Threads REQUIRED)
target_link_libraries(vs4e_machine
  PUBLIC ppc_runtime vs4e_utf8 Threads::Threads
  PRIVATE vs4e_warnings)
if(WIN32)
  target_link_libraries(vs4e_machine PRIVATE winmm dbghelp ws2_32 iphlpapi dxgi setupapi powrprof)
else()
  # Shift JIS text from the games (os/printf.h); iconv is part of glibc, and
  # its own library on macOS.
  find_package(Iconv)
  if(Iconv_FOUND)
    target_link_libraries(vs4e_machine PRIVATE Iconv::Iconv)
    target_compile_definitions(vs4e_machine PRIVATE VS4E_HAVE_ICONV)
  endif()
endif()

if(VS4E_BUILD_VIDEO OR VS4E_BUILD_INPUT)
  include(${PROJECT_SOURCE_DIR}/cmake/sdl3.cmake)

  # The player's input devices.
  add_library(vs4e_input STATIC input/host.cpp)
  target_link_libraries(vs4e_input
    PUBLIC vs4e_machine SDL3::SDL3
    PRIVATE tomlplusplus vs4e_warnings)
endif()

if(VS4E_BUILD_VIDEO)
  add_subdirectory(video)

  # Sound output (SDL3).
  add_library(vs4e_audio STATIC audio/host.cpp)
  target_link_libraries(vs4e_audio
    PUBLIC vs4e_machine SDL3::SDL3
    PRIVATE vs4e_warnings)

  # Dear ImGui, for the menu: the pinned release, built with its SDL3 and
  # SDL GPU backends.
  include(FetchContent)
  FetchContent_Declare(imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.92.9b.tar.gz
    URL_HASH SHA256=21d8a0a565e85dce943e375db00812c2f3f0ab21f3f0f7964e364a63422d7f99
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_MakeAvailable(imgui)
  add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlgpu3.cpp)
  target_include_directories(imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
  target_compile_definitions(imgui PUBLIC IMGUI_DEFINE_MATH_OPERATORS)  # ImVec2 arithmetic, for the menu's widgets
  target_link_libraries(imgui PUBLIC SDL3::SDL3)
endif()

# The player's settings (user/settings.toml).
add_library(vs4e_settings STATIC app/paths.cpp app/settings.cpp app/edited_names.cpp app/refresh.cpp app/presets.cpp)
target_link_libraries(vs4e_settings
  PUBLIC vs4e_machine
  PRIVATE tomlplusplus vs4e_warnings)
# Where user/ and the images are: the source tree, or next to the executable
# in an installed package (app/paths.h).
target_compile_definitions(vs4e_settings PRIVATE VS4E_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
if(VS4E_PACKAGE)
  target_compile_definitions(vs4e_settings PRIVATE VS4E_PACKAGE)
endif()

# The launcher the games share: settings, window, sound, controls, menu.
add_library(vs4e_app STATIC app/launcher.cpp app/hang_watch.cpp app/this_pc.cpp)
target_link_libraries(vs4e_app
  PUBLIC vs4e_machine vs4e_settings
  PRIVATE vs4e_warnings)
include(${PROJECT_SOURCE_DIR}/cmake/git_commit.cmake)
vs4e_git_commit(${PROJECT_SOURCE_DIR} vs4e_commit)
target_compile_definitions(vs4e_app PRIVATE VS4E_ENGINE_VERSION="${PROJECT_VERSION}" VS4E_ENGINE_COMMIT="${vs4e_commit}")
if(VS4E_BUILD_VIDEO)
  target_sources(vs4e_app PRIVATE app/menu.cpp app/menu_theme.cpp app/menu_widgets.cpp app/profiler.cpp app/benchmark.cpp)
  target_link_libraries(vs4e_app PUBLIC vs4e_video vs4e_input vs4e_audio imgui)
  target_compile_definitions(vs4e_app PRIVATE VS4E_VIDEO)
  # The menu's typeface (thirdparty/fonts/mplus-rounded-1c), embedded.
  set(menu_font_dir ${PROJECT_SOURCE_DIR}/thirdparty/fonts/mplus-rounded-1c)
  foreach(weight Regular ExtraBold)
    set(out ${CMAKE_CURRENT_BINARY_DIR}/menu_font_${weight}.cpp)
    add_custom_command(
      OUTPUT ${out}
      COMMAND ${CMAKE_COMMAND} -DINPUT=${menu_font_dir}/MPLUSRounded1c-${weight}.ttf -DOUTPUT=${out}
              -DNAME=kMenuFont${weight} -P ${PROJECT_SOURCE_DIR}/cmake/embed.cmake
      DEPENDS ${menu_font_dir}/MPLUSRounded1c-${weight}.ttf ${PROJECT_SOURCE_DIR}/cmake/embed.cmake
      VERBATIM)
    target_sources(vs4e_app PRIVATE ${out})
  endforeach()
endif()
