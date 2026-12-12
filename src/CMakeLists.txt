# The launcher, the package's one program: one window to set the game up from
# the player's disc image, choose a preset, change the settings and controls
# (the same pages and files as the game's own menu), check the names file and
# play, the game then running in its process (play.h); and the same work on
# the command line (tools.h).
add_executable(vs4_launcher WIN32
  main.cpp
  launcher.cpp
  game.cpp
  pages.cpp
  play.cpp
  tools.cpp
  update.cpp
  # Whether Virtua Striker 4 (Rev A) or Virtua Striker 2002 lies beside the game's image (the Sound page's "Music").
  ${PROJECT_SOURCE_DIR}/engine/games/vs4/rev_a.cpp
  ${PROJECT_SOURCE_DIR}/engine/games/vs4/vs2002.cpp)
target_include_directories(vs4_launcher PRIVATE ${PROJECT_SOURCE_DIR}/engine/games/vs4)
if(WIN32)
  configure_file(version.rc.in ${CMAKE_CURRENT_BINARY_DIR}/version.rc @ONLY)
  target_sources(vs4_launcher PRIVATE icon.rc ${CMAKE_CURRENT_BINARY_DIR}/version.rc)
endif()
target_link_libraries(vs4_launcher PRIVATE vs4e_app vs4e_installer_lib imgui)
target_compile_definitions(vs4_launcher PRIVATE
  VS4E_NAME="${VS4E_NAME}"
  VS4E_SUBTITLE="${VS4E_SUBTITLE}"
  VS4E_EXECUTABLE="${VS4E_EXECUTABLE}"
  VS4E_DISCLAIMER="${VS4E_DISCLAIMER}"
  VS4E_VERSION="${PROJECT_VERSION}"
  VS4E_COMMIT="${VS4E_COMMIT}"
  VS4E_REPOSITORY="${VS4E_REPOSITORY}")
set_target_properties(vs4_launcher PROPERTIES OUTPUT_NAME ${VS4E_EXECUTABLE})
