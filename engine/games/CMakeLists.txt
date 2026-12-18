# Each game is built only when its executable has been extracted into orig/
# (see docs/building.md). Nothing from the games is ever committed.
#
# A game is a directory with:
#   game.toml          id, title, the SHA-1 of the supported main.dol, executable name
#   recomp.toml        the recompiler's settings, patches and hooks
#   config/symbols.txt the decomp-toolkit symbol list
#   patches.cpp        hand-written replacements for recompiled functions
#   status.cpp         what the player is doing, for Discord (common/status.h)
#   sources.cmake      (optional) the game's own source lists, for a game that
#                      does not use the shared code in common/
# The launcher's main() and the code the games share are in common/. The
# installer (tools/installer) builds a game from the same files.

# vs4e_game_dol(<out-var> <game-id> <expected-sha1> <display-name>)
#
# Sets <out-var> to the path of orig/<game-id>/sys/main.dol if it exists and
# has the expected SHA-1, or to "" (with a status message) otherwise.
function(vs4e_game_dol out_var game_id expected_sha1 display_name)
  set(dol "${PROJECT_SOURCE_DIR}/orig/${game_id}/sys/main.dol")
  if(NOT EXISTS "${dol}")
    message(STATUS "${display_name}: orig/${game_id}/sys/main.dol not found, skipping "
                   "(see docs/building.md)")
    set(${out_var} "" PARENT_SCOPE)
    return()
  endif()
  file(SHA1 "${dol}" actual)
  if(NOT actual STREQUAL expected_sha1)
    message(WARNING "${display_name}: orig/${game_id}/sys/main.dol has SHA-1 ${actual}, expected "
                    "${expected_sha1}. Only that revision is supported; skipping.")
    set(${out_var} "" PARENT_SCOPE)
    return()
  endif()
  message(STATUS "${display_name}: found orig/${game_id}/sys/main.dol")
  set(${out_var} "${dol}" PARENT_SCOPE)
endfunction()

# Compile options for recompiled game code: no debug info by default (tens of
# MB of generated C++), and no warnings (the code is machine-generated and
# already checked by the test suite).
function(vs4e_generated_code_options target)
  if(VS4E_TRACE_CALLS)
    target_compile_definitions(${target} PUBLIC PPC_TRACE_CALLS)
  endif()
  if(NOT VS4E_GENERATED_DEBUG_INFO)
    set_property(TARGET ${target} PROPERTY MSVC_DEBUG_INFORMATION_FORMAT "")
    if(NOT CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
      target_compile_options(${target} PRIVATE -g0)
    endif()
  endif()
endfunction()

# vs4e_toml_string(<out-var> <toml text> <key>): a top-level `key = "value"`.
function(vs4e_toml_string out_var text key)
  string(REGEX MATCH "(^|\n)[ \t]*${key}[ \t]*=[ \t]*\"([^\"]*)\"" _ "${text}")
  set(${out_var} "${CMAKE_MATCH_2}" PARENT_SCOPE)
endfunction()

# Hand-written code the games share, compiled into each game's executable
# against that game's generated header (the list the installer uses too).
include(${PROJECT_SOURCE_DIR}/cmake/game_sources.cmake)
list(TRANSFORM VS4E_GAME_COMMON_SOURCES PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/common/ OUTPUT_VARIABLE VS4E_GAMES_COMMON)

# vs4e_game(<dir>): builds the game in <dir> if its main.dol is present.
function(vs4e_game dir)
  set(src ${CMAKE_CURRENT_SOURCE_DIR}/${dir})
  set(bin ${CMAKE_CURRENT_BINARY_DIR}/${dir})
  file(READ ${src}/game.toml manifest)
  vs4e_toml_string(id "${manifest}" id)
  vs4e_toml_string(title "${manifest}" title)
  vs4e_toml_string(dol_sha1 "${manifest}" dol_sha1)
  vs4e_toml_string(executable "${manifest}" executable)
  file(READ ${src}/recomp.toml recomp)
  string(REGEX MATCH "file_count[ \t]*=[ \t]*([0-9]+)" _ "${recomp}")
  set(file_count ${CMAKE_MATCH_1})

  vs4e_game_dol(dol ${id} ${dol_sha1} "${title}")
  if(NOT dol)
    return()
  endif()

  # The recompiled game code, as a library so the launcher and tools can share it.
  add_library(${dir}_recomp STATIC)
  vs4e_recompile(${dir}_recomp
    CONFIG ${src}/recomp.toml
    FILE_COUNT ${file_count}
    OUTPUT_DIR ${bin}/generated
    DOL ${dol}
    SYMBOLS ${src}/config/symbols.txt)
  target_include_directories(${dir}_recomp PUBLIC ${bin}/generated)
  target_link_libraries(${dir}_recomp PUBLIC ppc_runtime)
  vs4e_generated_code_options(${dir}_recomp)

  # A game with its own sources.cmake names its sources itself: game_own_sources
  # (in its directory) and game_common_sources (in common/). The others build
  # the shared lists.
  if(EXISTS ${src}/sources.cmake)
    include(${src}/sources.cmake)
    list(TRANSFORM game_own_sources PREPEND ${src}/ OUTPUT_VARIABLE own_sources)
    list(TRANSFORM game_common_sources PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/common/ OUTPUT_VARIABLE common_sources)
  else()
    list(TRANSFORM VS4E_GAME_OWN_SOURCES PREPEND ${src}/ OUTPUT_VARIABLE own_sources)
    set(common_sources ${VS4E_GAMES_COMMON})
  endif()
  add_executable(${executable} ${own_sources} ${common_sources})
  target_link_libraries(${executable} PRIVATE ${dir}_recomp vs4e_app vs4e_warnings)
  target_include_directories(${executable} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/common)
  target_compile_definitions(${executable} PRIVATE
    VS4E_GAME_ID="${id}"
    VS4E_GAME_TITLE="${title}"
    VS4E_DOL_SHA1="${dol_sha1}"
    VS4E_SYMBOLS="${src}/config/symbols.txt")
  if(VS4E_MARKER)
    target_compile_definitions(${executable} PRIVATE VS4E_MARKER)
  endif()
  set_target_properties(${executable} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${bin})
endfunction()

vs4e_game(vs4)  # Virtua Striker 4 Ver.2006 (Export, GVSJ8P)
