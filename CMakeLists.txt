cmake_minimum_required(VERSION 3.25)
# VS4 v.2006 Enhanced: a launcher and package for playing
# Virtua Striker 4 Ver.2006 on a PC, with the engine in engine/. The player's
# own disc image is built into the game on their computer; nothing from the
# game is in the package.
project(VS4Enhanced VERSION 1.4.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(WIN32)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

# The product's name, what it is for, its program's name and the notice
# about the game's owner: here and nowhere else in the code (README.md and
# NOTICE.md say them too). The name is plain text: no logo, no lettering in
# the style of the game's.
set(VS4E_NAME "VS4 v.2006 Enhanced" CACHE STRING "The product's name, as the player sees it")
set(VS4E_SUBTITLE "for Virtua Striker 4 Ver.2006" CACHE STRING "What it is for, after the name")
set(VS4E_EXECUTABLE "vs4-2006-enhanced" CACHE STRING "The launcher's program name (no extension)")
set(VS4E_REPOSITORY "LetsPlaymaker/vs4-2006-enhanced" CACHE STRING "The GitHub repository the launcher looks for newer releases in")
set(VS4E_DISCLAIMER
    "Fan project. Not affiliated with or endorsed by SEGA. Virtua Striker is a trademark of SEGA. Requires your own copy of the game."
    CACHE STRING "The notice the launcher shows")

# The engine (engine/: the recompiler, the runtime, the installer and the
# in-game menu). The package holds Virtua Striker 4 only, with this
# project's documents (VS4E_PACKAGE itself comes from the preset).
set(VS4E_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/engine")
set(VS4E_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(VS4E_BUILD_GAMES OFF CACHE BOOL "" FORCE)
set(VS4E_PACKAGE_GAMES "vs4" CACHE STRING "" FORCE)
# One program: the game is a library the launcher runs in its own process, and
# the launcher does the command-line tools' work (src/play.h, src/tools.h).
set(VS4E_PACKAGE_GAME_LIBRARY ON CACHE BOOL "" FORCE)
set(VS4E_PACKAGE_TOOLS OFF CACHE BOOL "" FORCE)
add_subdirectory(${VS4E_SOURCE_DIR} engine)

include(${VS4E_SOURCE_DIR}/cmake/git_commit.cmake)
vs4e_git_commit(${CMAKE_CURRENT_SOURCE_DIR} VS4E_COMMIT)

add_subdirectory(src)

# The package: the launcher next to the engine's installer and runtime, and
# the documents and notices (LICENSE: engine/cmake/package.cmake).
install(TARGETS vs4_launcher RUNTIME DESTINATION .)
install(FILES README.md NOTICE.md CHANGELOG.md THIRD-PARTY-NOTICES.md DESTINATION .)
install(FILES licenses/ENGINE-NOTICE.md DESTINATION licenses)
install(DIRECTORY docs/ DESTINATION docs FILES_MATCHING PATTERN "*.md")
install(FILES docs/ISO-README.txt DESTINATION ISO RENAME README.txt)
