add_executable(test_decoder test_decoder.cpp)
target_link_libraries(test_decoder PRIVATE gekko_isa doctest vs4e_warnings)
add_test(NAME decoder COMMAND test_decoder)

add_executable(test_semantics test_semantics.cpp)
target_link_libraries(test_semantics PRIVATE ppc_runtime doctest vs4e_warnings)
add_test(NAME semantics COMMAND test_semantics)

# Differential test: fixturegen writes a DOL of test functions, gekkorecomp
# recompiles it, and test_diff compares the recompiled code with the interpreter.
add_executable(fixturegen fixturegen.cpp)
target_link_libraries(fixturegen PRIVATE gekkorecomp_lib gekko_isa vs4e_warnings)

set(FIXTURE_DIR ${CMAKE_CURRENT_BINARY_DIR}/fixture)
add_custom_command(
  OUTPUT ${FIXTURE_DIR}/fixture.dol ${FIXTURE_DIR}/fixture_symbols.txt ${FIXTURE_DIR}/fixture.toml
         ${FIXTURE_DIR}/fixture_cases.inc ${FIXTURE_DIR}/fixture_layout.h
  COMMAND fixturegen ${FIXTURE_DIR}
  DEPENDS fixturegen
  COMMENT "Generating the differential-test fixture"
  VERBATIM)

add_executable(test_diff test_diff.cpp
  ${FIXTURE_DIR}/fixture_cases.inc ${FIXTURE_DIR}/fixture_layout.h)
vs4e_recompile(test_diff
  CONFIG ${FIXTURE_DIR}/fixture.toml
  FILE_COUNT 4
  OUTPUT_DIR ${FIXTURE_DIR}/generated
  DEPENDS ${FIXTURE_DIR}/fixture.dol ${FIXTURE_DIR}/fixture_symbols.txt)
target_include_directories(test_diff PRIVATE ${FIXTURE_DIR})
target_compile_definitions(test_diff PRIVATE
  FIXTURE_DOL="${FIXTURE_DIR}/fixture.dol"
  FIXTURE_GENERATED="${FIXTURE_DIR}/generated")
target_link_libraries(test_diff PRIVATE ppc_runtime doctest vs4e_warnings)
add_test(NAME diff COMMAND test_diff)

add_executable(test_recomp_inputs test_recomp_inputs.cpp)
target_link_libraries(test_recomp_inputs PRIVATE gekkorecomp_lib doctest vs4e_warnings)
add_test(NAME recomp_inputs COMMAND test_recomp_inputs)

add_executable(test_input test_input.cpp)
target_link_libraries(test_input PRIVATE vs4e_machine doctest vs4e_warnings)
add_test(NAME input COMMAND test_input)

add_executable(test_dsp test_dsp.cpp)
target_link_libraries(test_dsp PRIVATE vs4e_machine doctest vs4e_warnings)
add_test(NAME dsp COMMAND test_dsp)

add_executable(test_clock test_clock.cpp)
target_link_libraries(test_clock PRIVATE vs4e_machine doctest vs4e_warnings)
add_test(NAME clock COMMAND test_clock)

add_executable(test_pause test_pause.cpp)
target_link_libraries(test_pause PRIVATE vs4e_machine doctest vs4e_warnings)
add_test(NAME pause COMMAND test_pause)

add_executable(test_disc test_disc.cpp)
target_link_libraries(test_disc PRIVATE vs4e_machine doctest vs4e_warnings)
add_test(NAME disc COMMAND test_disc)

add_executable(test_pipeline_key test_pipeline_key.cpp)
target_link_libraries(test_pipeline_key PRIVATE vs4e_machine doctest vs4e_warnings)
add_test(NAME pipeline_key COMMAND test_pipeline_key)

add_executable(test_baseboard_backup test_baseboard_backup.cpp)
target_link_libraries(test_baseboard_backup PRIVATE vs4e_machine doctest vs4e_warnings)
add_test(NAME baseboard_backup COMMAND test_baseboard_backup)

add_executable(test_region test_region.cpp)
target_link_libraries(test_region PRIVATE vs4e_machine doctest vs4e_warnings)
add_test(NAME region COMMAND test_region)

add_executable(test_vs4_io test_vs4_io.cpp)
target_link_libraries(test_vs4_io PRIVATE vs4e_machine doctest vs4e_warnings)
add_test(NAME vs4_io COMMAND test_vs4_io)

add_executable(test_texture test_texture.cpp)
target_link_libraries(test_texture PRIVATE vs4e_machine doctest vs4e_warnings)
add_test(NAME texture COMMAND test_texture)

add_executable(test_vertex_pipeline test_vertex_pipeline.cpp)
target_link_libraries(test_vertex_pipeline PRIVATE vs4e_machine doctest vs4e_warnings)
add_test(NAME vertex_pipeline COMMAND test_vertex_pipeline)

add_executable(test_text test_text.cpp)
target_link_libraries(test_text PRIVATE vs4e_machine doctest vs4e_warnings)
add_test(NAME text COMMAND test_text)

add_executable(test_settings test_settings.cpp)
target_link_libraries(test_settings PRIVATE vs4e_settings doctest vs4e_warnings)
add_test(NAME settings COMMAND test_settings)

add_executable(test_presets test_presets.cpp)
target_link_libraries(test_presets PRIVATE vs4e_settings doctest vs4e_warnings)
add_test(NAME presets COMMAND test_presets)

add_executable(test_refresh test_refresh.cpp)
target_link_libraries(test_refresh PRIVATE vs4e_settings doctest vs4e_warnings)
add_test(NAME refresh COMMAND test_refresh)

add_executable(test_edited_names test_edited_names.cpp)
target_link_libraries(test_edited_names PRIVATE vs4e_settings doctest vs4e_warnings)
add_test(NAME edited_names COMMAND test_edited_names)

add_executable(test_adpcm test_adpcm.cpp ../games/vs4/adpcm.cpp)
target_link_libraries(test_adpcm PRIVATE doctest vs4e_warnings)
add_test(NAME adpcm COMMAND test_adpcm)

add_executable(test_performance test_performance.cpp ../runtime/app/profiler.cpp)
target_include_directories(test_performance PRIVATE ../runtime)
target_link_libraries(test_performance PRIVATE gekko_isa doctest vs4e_warnings)
add_test(NAME performance COMMAND test_performance)

add_executable(test_play_log test_play_log.cpp ../runtime/app/benchmark.cpp)
target_include_directories(test_play_log PRIVATE ../runtime)
target_link_libraries(test_play_log PRIVATE vs4e_machine doctest vs4e_warnings)
add_test(NAME play_log COMMAND test_play_log)

if(TARGET vs4e_input)
  add_executable(test_controls test_controls.cpp)
  target_link_libraries(test_controls PRIVATE vs4e_input doctest vs4e_warnings)
  add_test(NAME controls COMMAND test_controls)
endif()

if(TARGET vs4e_audio)
  add_executable(test_audio test_audio.cpp)
  target_link_libraries(test_audio PRIVATE vs4e_audio doctest vs4e_warnings)
  add_test(NAME audio COMMAND test_audio)
endif()

add_executable(test_display test_display.cpp)
target_link_libraries(test_display PRIVATE vs4e_machine doctest vs4e_warnings)
add_test(NAME display COMMAND test_display)


add_executable(test_link test_link.cpp)
target_link_libraries(test_link PRIVATE vs4e_machine doctest vs4e_warnings)
add_test(NAME link COMMAND test_link)

add_executable(test_paths test_paths.cpp)
target_link_libraries(test_paths PRIVATE vs4e_settings gekkorecomp_lib doctest vs4e_warnings)
add_test(NAME paths COMMAND test_paths)

add_executable(test_installer test_installer.cpp)
target_link_libraries(test_installer PRIVATE vs4e_installer_lib vs4e_miniz doctest vs4e_warnings)
if(WIN32)
  target_link_libraries(test_installer PRIVATE ws2_32)
endif()
add_test(NAME installer COMMAND test_installer)
# The download tests' server is on this computer: curl must not send its requests to a proxy.
set_tests_properties(installer PROPERTIES ENVIRONMENT "no_proxy=127.0.0.1;NO_PROXY=127.0.0.1")

# Crash reports: a probe crashes in several ways; each must leave a report.
add_executable(crash_probe crash_probe.cpp)
target_link_libraries(crash_probe PRIVATE vs4e_machine vs4e_warnings)
add_test(NAME crash_reports
         COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:crash_probe> -DDIR=${CMAKE_CURRENT_BINARY_DIR}/crash_reports
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/check_crash.cmake)
set_tests_properties(crash_reports PROPERTIES ENVIRONMENT "VS4E_NO_CRASH_DIALOG=1")

add_executable(test_random_squads test_random_squads.cpp ../games/vs4/random_squads.cpp)
target_link_libraries(test_random_squads PRIVATE doctest vs4e_warnings)
add_test(NAME random_squads COMMAND test_random_squads)
