# vs4e-check-names: checks a Virtua Striker 4 names_edited.toml without the
# game (main.cpp).
add_executable(vs4e_check_names main.cpp)
target_link_libraries(vs4e_check_names PRIVATE vs4e_settings vs4e_utf8 vs4e_warnings)
set_target_properties(vs4e_check_names PROPERTIES OUTPUT_NAME vs4e-check-names)
