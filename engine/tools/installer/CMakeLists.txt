# The installer: builds the games on the player's machine (see installer.h).
# A library, which the launcher (src/) uses, and the command-line program,
# vs4e-cli, for working on the engine on its own.
add_library(vs4e_installer_lib STATIC installer.cpp process.cpp sha256.cpp)
# Included as "installer/installer.h" (this folder's process.h must not hide
# the system's <process.h>).
target_include_directories(vs4e_installer_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(vs4e_installer_lib
  PUBLIC vs4e_settings
  PRIVATE gekkorecomp_lib tomlplusplus vs4e_warnings)

add_executable(vs4e_installer main.cpp)
target_link_libraries(vs4e_installer PRIVATE vs4e_installer_lib vs4e_warnings)
set_target_properties(vs4e_installer PROPERTIES OUTPUT_NAME vs4e-cli)
