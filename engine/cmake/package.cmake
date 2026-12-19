# The installer package (VS4E_PACKAGE=ON): `cmake --install` lays it out
# (see tools/installer/installer.h and docs/architecture.md). It holds the
# runtime as static libraries, its headers, the games' own files and the
# installer, which builds each game on the player's machine. Nothing derived
# from a game is in it.

# The compiler the Windows installer downloads on first use. The runtime in
# the package must be built with the same one (see CMakePresets.json).
set(VS4E_LLVM_MINGW_VERSION 20260922)
set(VS4E_LLVM_MINGW_DIR llvm-mingw-${VS4E_LLVM_MINGW_VERSION}-ucrt-x86_64)
set(VS4E_LLVM_MINGW_URL
    https://github.com/mstorsjo/llvm-mingw/releases/download/${VS4E_LLVM_MINGW_VERSION}/${VS4E_LLVM_MINGW_DIR}.zip)
set(VS4E_LLVM_MINGW_SHA256 e3ad77d117a4bea19a7a3b333341824d79a5a371004a10e25b8504e7b3047666)

# The runtime's libraries, in link order.
set(package_libs vs4e_app vs4e_settings vs4e_video vs4e_input vs4e_audio imgui
                 vs4e_machine ppc_runtime gekko_isa vs4e_utf8 SDL3-static)
install(TARGETS ${package_libs} ARCHIVE DESTINATION sdk/lib)
# The installer's command-line program, vs4e-cli (and Virtua Striker 4's
# names check): a package whose program does their work itself leaves them
# out.
option(VS4E_PACKAGE_TOOLS "Put the command-line tools in the package (vs4e-cli, vs4e-check-names)" ON)
if(VS4E_PACKAGE_TOOLS)
  install(TARGETS vs4e_installer RUNTIME DESTINATION .)
endif()
# The games as libraries in build/game/, which the package's program runs in
# its own process (Virtua Striker 4's launcher), instead of programs of their
# own (see games/common/game_library.cpp).
option(VS4E_PACKAGE_GAME_LIBRARY "Build the games as libraries the package's program runs" OFF)

# The games the package builds (only Virtua Striker 4). The package's own
# documents and notices come from the project around the engine.
set(VS4E_PACKAGE_GAMES "vs4" CACHE STRING "The games the package builds (folders in games/), the main game first")
set(package_games ${VS4E_PACKAGE_GAMES})
if(vs4 IN_LIST package_games)
  # Virtua Striker 4's names file, checked without the game.
  if(VS4E_PACKAGE_TOOLS)
    install(TARGETS vs4e_check_names RUNTIME DESTINATION .)
  endif()
  # The example of the names file, with no names in it.
  install(FILES ${PROJECT_SOURCE_DIR}/games/vs4/names_edited.example.toml DESTINATION .)
  # The names that come with it (the squads around 2006), copied into the
  # user folder the first time (the launcher: Game::ensure_names_file).
  install(FILES ${PROJECT_SOURCE_DIR}/games/vs4/names_wm2006.toml DESTINATION .)
  # The graphics pipelines the game needs, made at start-up instead of in a
  # match (video::Renderer::prebuild_pipelines; measured in play).
  install(FILES ${PROJECT_SOURCE_DIR}/games/vs4/pipelines.txt DESTINATION .)
  # The TEV configurations it uses, whose specialised shaders are made first
  # (video/tev_config.h; collected in play with VS4E_COLLECT_TEV=1).
  install(FILES ${PROJECT_SOURCE_DIR}/games/vs4/tev_configs.txt DESTINATION .)
endif()

# Compiling and linking a game: the flags the runtime was built with that
# matter for the generated code (see vs4e_guest_flags), and what SDL3 and
# the runtime need from the system.
set(cxx_flags -std=c++20 -O2 -g0 -ffp-contract=off -fwrapv -fno-strict-aliasing)
if(WIN32)
  set(toolchain_section "
[toolchain]
url = \"${VS4E_LLVM_MINGW_URL}\"
sha256 = \"${VS4E_LLVM_MINGW_SHA256}\"
dir = \"${VS4E_LLVM_MINGW_DIR}\"
cxx = \"bin/x86_64-w64-mingw32-clang++.exe\"
# Only the x86-64 Windows target and the compiler and linker are needed: not
# the other targets, the debugger, clangd and clang-tidy, the Linux runtime
# libraries or busybox (5135 files instead of 5836, 324 MB instead of 468 MB).
exclude = [\"*/aarch64-w64-mingw32/*\", \"*/armv7-w64-mingw32/*\", \"*/i686-w64-mingw32/*\", \"*/python/*\",
           \"*/bin/aarch64-*\", \"*/bin/armv7-*\", \"*/bin/i686-*\", \"*/bin/arm64ec-*\", \"*/bin/*uwp-*\",
           \"*/bin/lldb*\", \"*/bin/liblldb.dll\", \"*/bin/libpython3*\", \"*/bin/clangd.exe\", \"*/bin/clang-tidy.exe\",
           \"*/bin/clang-format.exe\", \"*/bin/llvm-readelf.exe\", \"*/bin/llvm-readobj.exe\", \"*/bin/llvm-objdump.exe\",
           \"*/bin/llvm-pdbutil.exe\", \"*/bin/llvm-cov.exe\", \"*/bin/llvm-profdata.exe\", \"*/bin/*widl.exe\",
           \"*/bin/libomp.dll\", \"*/bin/libclang_rt.asan*\", \"*/lib/clang/*/lib/linux/*\",
           \"*/lib/clang/*/lib/windows/*-i386*\", \"*/lib/clang/*/lib/windows/*-aarch64*\",
           \"*/lib/clang/*/lib/windows/*-arm.a\", \"*/busybox/*\", \"*/share/*\", \"*/lib/libscanbuild/*\",
           \"*/lib/libear/*\"]
")
  list(APPEND cxx_flags -D_CRT_SECURE_NO_WARNINGS)
  set(cxx_candidates)
  set(link_flags -static)
  set(system_libs -ldbghelp -lkernel32 -luser32 -lgdi32 -lwinmm -limm32 -lole32 -loleaut32 -lversion -lws2_32 -liphlpapi
                  -luuid -ladvapi32 -lsetupapi -ldxgi -lshell32 -ldinput8 -lpowrprof
                  -lmfplat -lmfreadwrite -lmfuuid)
  set(executable_suffix .exe)
  set(library_suffix .dll)
  set(link_group true)
elseif(APPLE)
  # Apple's Clang, from the Xcode Command Line Tools; Apple Silicon only.
  set(toolchain_section "")
  set(cxx_candidates clang++ c++)
  set(apple_flags -arch arm64 -mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET})
  list(APPEND cxx_flags ${apple_flags})
  set(link_flags ${apple_flags})
  set(system_libs)
  foreach(framework Cocoa Carbon CoreFoundation Foundation CoreVideo CoreMedia IOKit ForceFeedback CoreAudio
                    AudioToolbox AVFoundation GameController CoreHaptics Metal QuartzCore UniformTypeIdentifiers)
    list(APPEND system_libs -framework ${framework})
  endforeach()
  list(APPEND system_libs -liconv)
  set(executable_suffix "")
  set(library_suffix .dylib)
  set(link_group false)  # Apple's linker finds symbols in any library order
else()
  set(toolchain_section "")
  # The usual names, then versioned ones (Ubuntu 22.04's g++ is GCC 11).
  set(cxx_candidates c++ g++ clang++ g++-20 g++-19 g++-18 g++-17 g++-16 g++-15 g++-14 g++-13 g++-12
                     clang++-25 clang++-24 clang++-23 clang++-22 clang++-21 clang++-20 clang++-19 clang++-18
                     clang++-17 clang++-16)
  set(link_flags -pthread)
  set(system_libs -ldl -lm -lrt)
  set(executable_suffix "")
  set(library_suffix .so)
  set(link_group true)
endif()

function(toml_array out_var)
  set(items)
  foreach(item ${ARGN})
    list(APPEND items "\"${item}\"")
  endforeach()
  list(JOIN items ", " joined)
  set(${out_var} "[${joined}]" PARENT_SCOPE)
endfunction()

set(lib_paths)
foreach(lib ${package_libs})
  list(APPEND lib_paths "lib/$<TARGET_LINKER_FILE_NAME:${lib}>")
endforeach()
toml_array(libs_toml ${lib_paths})
toml_array(cxx_toml ${cxx_candidates})
toml_array(cxx_flags_toml ${cxx_flags})
toml_array(link_flags_toml ${link_flags})
toml_array(system_libs_toml ${system_libs})
toml_array(games_toml ${package_games})
if(VS4E_PACKAGE_GAME_LIBRARY)
  set(game_library true)
else()
  set(game_library false)
endif()
# The commit the runtime is built from: the games say it (--version), and the
# installer builds them again when it differs.
include(${PROJECT_SOURCE_DIR}/cmake/git_commit.cmake)
vs4e_git_commit(${PROJECT_SOURCE_DIR} vs4e_commit)
include(${PROJECT_SOURCE_DIR}/cmake/game_sources.cmake)
toml_array(common_sources_toml ${VS4E_GAME_COMMON_SOURCES})
toml_array(own_sources_toml ${VS4E_GAME_OWN_SOURCES})

file(GENERATE OUTPUT ${CMAKE_BINARY_DIR}/package/package.toml CONTENT "\
# VS4 v.2006 Enhanced ${PROJECT_VERSION}: how the installer builds the games here.
version = \"${PROJECT_VERSION}\"
commit = \"${vs4e_commit}\"
games = ${games_toml}
${toolchain_section}
[build]
cxx = ${cxx_toml}
cxx_flags = ${cxx_flags_toml}
link_flags = ${link_flags_toml}
libs = ${libs_toml}
system_libs = ${system_libs_toml}
executable_suffix = \"${executable_suffix}\"
link_group = ${link_group}
# The games as libraries in build/game/ (games/common/game_library.cpp), run
# by the package's program, or programs of their own.
game_library = ${game_library}
library_suffix = \"${library_suffix}\"
# The hand-written sources of each game: these in sdk/games/common/, then
# these in the game's own folder.
common_sources = ${common_sources_toml}
game_sources = ${own_sources_toml}
")
install(FILES ${CMAKE_BINARY_DIR}/package/package.toml DESTINATION sdk)

# Headers: everything the generated code and the games' sources include.
install(DIRECTORY ${PROJECT_SOURCE_DIR}/runtime/ DESTINATION sdk/include
        FILES_MATCHING PATTERN "*.h" PATTERN "*.inc")
install(DIRECTORY ${PROJECT_SOURCE_DIR}/common/gekko/include/ DESTINATION sdk/include
        FILES_MATCHING PATTERN "*.h" PATTERN "*.inc")

# The games' own files (addresses, names and hand-written code only). A game
# with its own sources.cmake (games/CMakeLists.txt) gets its lists as
# sources.toml, which the installer reads in place of package.toml's.
foreach(game ${package_games})
  set(dir ${PROJECT_SOURCE_DIR}/games/${game})
  set(own_names ${VS4E_GAME_OWN_SOURCES})
  # Its headers, which its sources include.
  file(GLOB headers ${dir}/*.h)
  if(EXISTS ${dir}/sources.cmake)
    set(game_own_sources)
    set(game_common_sources)
    include(${dir}/sources.cmake)
    set(own_names ${game_own_sources})
    toml_array(game_own_toml ${game_own_sources})
    toml_array(game_common_toml ${game_common_sources})
    file(GENERATE OUTPUT ${CMAKE_BINARY_DIR}/package/${game}/sources.toml CONTENT "\
# ${game}'s hand-written sources: these in sdk/games/common/, then these in
# its own folder.
common_sources = ${game_common_toml}
game_sources = ${game_own_toml}
")
    install(FILES ${CMAKE_BINARY_DIR}/package/${game}/sources.toml DESTINATION sdk/games/${game})
  endif()
  set(own)
  foreach(source ${own_names})
    list(APPEND own ${dir}/${source})
  endforeach()
  install(FILES ${dir}/game.toml ${dir}/recomp.toml ${own} ${headers} DESTINATION sdk/games/${game})
  install(FILES ${dir}/config/symbols.txt DESTINATION sdk/games/${game}/config)
  # Its profile for profile-guided optimization (tools/pgo), if it has one.
  if(EXISTS ${dir}/pgo.profdata)
    install(FILES ${dir}/pgo.profdata DESTINATION sdk/games/${game})
  endif()
endforeach()
install(DIRECTORY ${PROJECT_SOURCE_DIR}/games/common/ DESTINATION sdk/games/common)

# The licence (the notices: the project around the engine).
install(FILES ${PROJECT_SOURCE_DIR}/LICENSE DESTINATION .)

# The licences of the third-party code the package and the games it builds
# contain (THIRD-PARTY-NOTICES.md lists them all), from the sources the
# package was built with.
include(FetchContent)
FetchContent_GetProperties(imgui)
FetchContent_GetProperties(SDL3)
install(FILES ${imgui_SOURCE_DIR}/LICENSE.txt DESTINATION licenses RENAME imgui-LICENSE.txt)
install(FILES ${sdl3_SOURCE_DIR}/LICENSE.txt DESTINATION licenses RENAME SDL3-LICENSE.txt)
install(FILES ${sdl3_SOURCE_DIR}/src/hidapi/LICENSE-bsd.txt DESTINATION licenses RENAME SDL3-hidapi-LICENSE.txt)
install(FILES ${sdl3_SOURCE_DIR}/src/video/yuv2rgb/LICENSE DESTINATION licenses RENAME SDL3-yuv2rgb-LICENSE.txt)
install(FILES ${PROJECT_SOURCE_DIR}/thirdparty/tomlplusplus/LICENSE DESTINATION licenses RENAME tomlplusplus-LICENSE.txt)
install(FILES ${PROJECT_SOURCE_DIR}/thirdparty/miniz/LICENSE DESTINATION licenses RENAME miniz-LICENSE.txt)
install(FILES ${PROJECT_SOURCE_DIR}/thirdparty/gc-fonts/LICENSE DESTINATION licenses RENAME gc-fonts-LICENSE.txt)
install(FILES ${PROJECT_SOURCE_DIR}/thirdparty/gc-fonts/README.md DESTINATION licenses RENAME gc-fonts-README.md)
# The menu's typeface (the launcher's too: its install puts the same text in
# the same place).
install(FILES ${PROJECT_SOURCE_DIR}/thirdparty/fonts/mplus-rounded-1c/OFL.txt DESTINATION licenses RENAME MPLUSRounded1c-OFL.txt)
