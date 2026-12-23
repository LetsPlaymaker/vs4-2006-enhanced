# The hand-written sources compiled into the game's executable: one list for
# the source build (games/CMakeLists.txt) and the installer package
# (cmake/package.cmake, which writes it into package.toml for the
# installer). Common: names in games/common/ (the SDK replacements, and the
# arcade library's restart into the test menu); own: in the game's folder.
set(VS4E_GAME_COMMON_SOURCES sdk_hle.cpp arcade.cpp)
set(VS4E_GAME_OWN_SOURCES main.cpp game_log.cpp league.cpp menus.cpp names.cpp panels.cpp patches.cpp rev_a.cpp shirts.cpp stadium.cpp teams.cpp voices.cpp disc_files.cpp adpcm.cpp music.cpp vs2002.cpp boards.cpp titles.cpp balls.cpp random_squads.cpp random_selection.cpp random_menu.cpp scenario.cpp)
