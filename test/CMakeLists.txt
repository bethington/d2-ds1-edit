# Unity test framework
add_library(unity STATIC unity/unity.c)
target_include_directories(unity PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/unity)
# Each result line is flushed whole. With stdout buffered, a stderr message from the
# code under test could land inside one, and CI evidence reads those lines.
target_compile_definitions(unity PUBLIC UNITY_USE_FLUSH_STDOUT)

add_executable(test_selection_logic test_selection_logic.c ../src/editor/selection_logic.c)
target_link_libraries(test_selection_logic PRIVATE unity)
target_include_directories(test_selection_logic PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME selection_logic COMMAND test_selection_logic)

add_executable(test_editor_selection test_editor_selection.c
    ../src/editor/tiles.c ../src/editor/selection_logic.c ../src/core/map_state.c)
target_link_libraries(test_editor_selection PRIVATE unity ds1edit_allegro)
target_include_directories(test_editor_selection PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/src/mpq)
add_test(NAME editor_selection COMMAND test_editor_selection)

# Export helpers: screenshot naming regression checks
add_executable(test_export_common test_export_common.c ../src/core/export_common.c)
target_link_libraries(test_export_common PRIVATE unity)
target_include_directories(test_export_common PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME export_common COMMAND test_export_common)

# Glob matcher (used by export preset patterns)
add_executable(test_glob_match test_glob_match.c ../src/core/glob_match.c)
target_link_libraries(test_glob_match PRIVATE unity)
target_include_directories(test_glob_match PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME glob_match COMMAND test_glob_match)

# Export presets parser ([export_presets] section in Ds1edit.ini)
add_executable(test_export_presets test_export_presets.c ../src/core/export_presets.c)
target_link_libraries(test_export_presets PRIVATE unity)
target_include_directories(test_export_presets PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME export_presets COMMAND test_export_presets)

# DC6 header inspection (single-frame check for export filter)
add_executable(test_dc6_header test_dc6_header.c ../src/core/dc6_header.c)
target_link_libraries(test_dc6_header PRIVATE unity)
target_include_directories(test_dc6_header PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME dc6_header COMMAND test_dc6_header)

# APNG writer (used by character composition exports)
add_executable(test_apng_writer test_apng_writer.c ../src/core/apng_writer.c)
target_link_libraries(test_apng_writer PRIVATE unity ZLIB::ZLIB)
target_include_directories(test_apng_writer PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME apng_writer COMMAND test_apng_writer)

# animdata speed -> frame delay converter (pure math, no globals)
add_executable(test_animdata_speed test_animdata_speed.c ../src/core/animdata_math.c)
target_link_libraries(test_animdata_speed PRIVATE unity)
target_include_directories(test_animdata_speed PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME animdata_speed COMMAND test_animdata_speed)

# Compose naming: class code -> full name + filename sanitization
add_executable(test_compose_naming test_compose_naming.c ../src/core/compose_naming.c)
target_link_libraries(test_compose_naming PRIVATE unity)
target_include_directories(test_compose_naming PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME compose_naming COMMAND test_compose_naming)

# Compose index: MonStats / Objects TXT parsers (pure functions tested
# against synthetic fixtures; the MPQ-loading glue is integration-tested
# at runtime).
add_executable(test_compose_index test_compose_index.c ../src/core/compose_index.c)
target_link_libraries(test_compose_index PRIVATE unity)
target_include_directories(test_compose_index PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME compose_index COMMAND test_compose_index)

# Compose mode/weapon presets parser
add_executable(test_compose_presets test_compose_presets.c ../src/core/compose_presets.c)
target_link_libraries(test_compose_presets PRIVATE unity)
target_include_directories(test_compose_presets PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME compose_presets COMMAND test_compose_presets)

# Compose COF byte parser (offline composition; pure logic)
add_executable(test_compose_cof test_compose_cof.c ../src/core/compose_cof.c)
target_link_libraries(test_compose_cof PRIVATE unity)
target_include_directories(test_compose_cof PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME compose_cof COMMAND test_compose_cof)

# Compose DCC path builder (pure string formatting)
add_executable(test_compose_dcc_path test_compose_dcc_path.c ../src/core/compose_dcc_path.c)
target_link_libraries(test_compose_dcc_path PRIVATE unity)
target_include_directories(test_compose_dcc_path PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME compose_dcc_path COMMAND test_compose_dcc_path)

# Compose COF path builder
add_executable(test_compose_cof_path test_compose_cof_path.c ../src/core/compose_cof_path.c)
target_link_libraries(test_compose_cof_path PRIVATE unity)
target_include_directories(test_compose_cof_path PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME compose_cof_path COMMAND test_compose_cof_path)

# Compose canvas/bbox calculator (pure math)
add_executable(test_compose_bbox test_compose_bbox.c ../src/core/compose_bbox.c)
target_link_libraries(test_compose_bbox PRIVATE unity)
target_include_directories(test_compose_bbox PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME compose_bbox COMMAND test_compose_bbox)

# Translucent GPU-path blend convention (memory bitmaps, no display)
add_executable(test_blend_convention test_blend_convention.c)
target_link_libraries(test_blend_convention PRIVATE unity ds1edit_allegro)
target_include_directories(test_blend_convention PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/src/mpq)
add_test(NAME blend_convention COMMAND test_blend_convention)

# The copy that map deletion relies on before removing the original
add_executable(test_file_copy test_file_copy.c ../src/core/file_copy.c)
target_link_libraries(test_file_copy PRIVATE unity)
target_include_directories(test_file_copy PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/test)
add_test(NAME file_copy COMMAND test_file_copy)
set_tests_properties(file_copy PROPERTIES LABELS "portable")

# Finding a map's slot in the raw LvlPrest.txt before a delete changes anything
add_executable(test_lvlprest_text test_lvlprest_text.c ../src/core/lvlprest_text.c)
target_link_libraries(test_lvlprest_text PRIVATE unity)
target_include_directories(test_lvlprest_text PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/test)
add_test(NAME lvlprest_text COMMAND test_lvlprest_text)
set_tests_properties(lvlprest_text PROPERTIES LABELS "portable")

# Creating, registering and backing up maps in a project folder
add_executable(test_map_ops test_map_ops.c
    support/test_tmp.c
    ../src/core/map_ops.c ../src/core/lvlprest_text.c ../src/core/file_copy.c
    ../src/core/project.c ../src/core/preferences.c ../src/platform.c)
target_link_libraries(test_map_ops PRIVATE unity ds1edit_allegro)
target_include_directories(test_map_ops PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/test)
target_compile_definitions(test_map_ops PRIVATE DS1EDIT_VERSION_STR="${PROJECT_VERSION}")
add_test(NAME map_ops COMMAND test_map_ops)
set_tests_properties(map_ops PROPERTIES LABELS "portable")

# What Build MPQ takes, what it refuses, and the archive it writes over a base
add_executable(test_mpq_build test_mpq_build.c support/test_tmp.c
    ../src/core/mpq_build.c ../src/core/mpq_crypt.c ../src/core/mpq_write.c
    ../src/core/map_ops.c ../src/core/lvlprest_text.c ../src/core/file_copy.c
    ../src/core/project.c ../src/core/preferences.c ../src/platform.c
    ../src/mpq/MpqView.c ../src/mpq/Explode.c ../src/mpq/Dcl_tbl.c ../src/mpq/Wav_unp.c)
target_link_libraries(test_mpq_build PRIVATE unity ds1edit_allegro ZLIB::ZLIB)
target_include_directories(test_mpq_build PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/src/mpq ${CMAKE_SOURCE_DIR}/test)
target_compile_definitions(test_mpq_build PRIVATE DS1EDIT_VERSION_STR="${PROJECT_VERSION}")
add_test(NAME mpq_build COMMAND test_mpq_build)
set_tests_properties(mpq_build PROPERTIES LABELS "portable")

# The launch profile, the install into a test copy, and starting the game. fake_game
# stands in for the game and writes what it was given to fake_game.out.
add_executable(fake_game support/fake_game.c)
add_executable(test_game_launch test_game_launch.c
    support/test_tmp.c
    ../src/core/game_launch.c ../src/core/mpq_build.c ../src/core/mpq_write.c
    ../src/core/mpq_crypt.c ../src/core/map_ops.c ../src/core/lvlprest_text.c
    ../src/core/file_copy.c
    ../src/core/project.c ../src/core/preferences.c ../src/platform.c)
add_dependencies(test_game_launch fake_game)
target_link_libraries(test_game_launch PRIVATE unity ds1edit_allegro ZLIB::ZLIB)
target_include_directories(test_game_launch PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/test)
target_compile_definitions(test_game_launch PRIVATE DS1EDIT_VERSION_STR="${PROJECT_VERSION}"
    FAKE_GAME_PATH="$<TARGET_FILE:fake_game>")
add_test(NAME game_launch COMMAND test_game_launch)
set_tests_properties(game_launch PROPERTIES LABELS "portable")

# The editor's own MPQ writer, read back through the editor's own reader
add_executable(test_mpq_write test_mpq_write.c support/test_tmp.c
    ../src/core/mpq_crypt.c ../src/core/mpq_write.c ../src/core/file_copy.c
    ../src/mpq/MpqView.c ../src/mpq/Explode.c ../src/mpq/Dcl_tbl.c ../src/mpq/Wav_unp.c
    ../src/platform.c)
target_link_libraries(test_mpq_write PRIVATE unity ds1edit_allegro ZLIB::ZLIB)
target_include_directories(test_mpq_write PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/src/mpq ${CMAKE_SOURCE_DIR}/test)
add_test(NAME mpq_write COMMAND test_mpq_write)
set_tests_properties(mpq_write PROPERTIES LABELS "portable")

# GTK backend choice for Allegro's native dialogs
add_executable(test_platform_dialogs test_platform_dialogs.c)
target_link_libraries(test_platform_dialogs PRIVATE unity)
target_include_directories(test_platform_dialogs PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/test)
add_test(NAME platform_dialogs COMMAND test_platform_dialogs)

# Command table: bindings, conflicts, availability, menu navigation
add_executable(test_commands test_commands.c ../src/ui/commands.c)
target_link_libraries(test_commands PRIVATE unity ds1edit_allegro)
target_include_directories(test_commands PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/test)
add_test(NAME commands COMMAND test_commands)
set_tests_properties(commands PROPERTIES LABELS "portable")

# Compose RGBA blit primitive (pure pixel ops)
add_executable(test_compose_blit test_compose_blit.c ../src/core/compose_blit.c)
target_link_libraries(test_compose_blit PRIVATE unity)
target_include_directories(test_compose_blit PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME compose_blit COMMAND test_compose_blit)

# Compose palette resolution. v2 joins via compose_index (for the
# Code -> MonStatsEx mapping) and compose_palette_index (for the
# MonStatsEx -> Act mapping from Levels.txt). The MPQ-loading glue
# in compose_index_build / compose_palette_index_build pulls in
# misc_load_mpq_file which we don't link for unit tests; the parser
# code in compose_index.c / compose_palette_index.c is fine to link
# directly because it doesn't reach for MPQs at file scope.
#
# However compose_palette_index.c DOES define compose_palette_index_build
# inline (calling extern misc_load_mpq_file) -- but the build fn isn't
# called by any test path, so the linker sees it as referenced only
# if dead-code-elimination is off. To keep this clean, the test stubs
# misc_load_mpq_file with a no-op below.
add_executable(test_compose_palette
    test_compose_palette.c
    ../src/core/compose_palette.c
    ../src/core/compose_palette_index.c
    ../src/core/compose_index.c
)
target_link_libraries(test_compose_palette PRIVATE unity)
target_include_directories(test_compose_palette PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME compose_palette COMMAND test_compose_palette)

# Compose iteration helpers: default lists + output path builder. The
# pure helpers live in compose_iter.c; the MPQ/COF probe lives in
# compose_iter_probe.c and is intentionally not linked here.
add_executable(test_compose_iter
    test_compose_iter.c
    ../src/core/compose_iter.c
    ../src/core/compose_naming.c
)
target_link_libraries(test_compose_iter PRIVATE unity)
target_include_directories(test_compose_iter PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/mpq
)
add_test(NAME compose_iter COMMAND test_compose_iter)

# MonStats2 parser: pure logic tested against synthetic fixtures; the
# MPQ-loading glue lives in monstats2_build.c and is not linked here.
add_executable(test_monstats2 test_monstats2.c ../src/core/monstats2.c)
target_link_libraries(test_monstats2 PRIVATE unity)
target_include_directories(test_monstats2 PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME monstats2 COMMAND test_monstats2)

# Compose nearest-neighbour RGBA scaler: pure pixel ops, no externals.
add_executable(test_compose_scale test_compose_scale.c ../src/core/compose_scale.c)
target_link_libraries(test_compose_scale PRIVATE unity)
target_include_directories(test_compose_scale PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME compose_scale COMMAND test_compose_scale)

# CLI dispatcher smoke test. Shells out to the built ds1edit.exe and
# validates exit codes + help output for the verbs that don't need an
# MPQ chain. Depends on the main ds1edit target being built first.
add_executable(test_cli_smoke test_cli_smoke.c)
target_link_libraries(test_cli_smoke PRIVATE unity)
target_include_directories(test_cli_smoke PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
target_compile_definitions(test_cli_smoke PRIVATE
    DS1EDIT_BIN_EXE="$<TARGET_FILE:ds1edit>"
)
add_dependencies(test_cli_smoke ds1edit)
add_test(NAME cli_smoke COMMAND test_cli_smoke)

add_executable(test_asset_export_smoke
    test_asset_export_smoke.c
    test_asset_export_stubs.c
    ../src/core/asset_export.c
    ../src/core/dc6_header.c
    ../src/core/glob_match.c
    ../src/platform.c
)
target_link_libraries(test_asset_export_smoke PRIVATE unity ds1edit_allegro)
target_include_directories(test_asset_export_smoke PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/mpq
    ${ALLEGRO5_INCLUDE_DIR}
)
target_compile_definitions(test_asset_export_smoke PRIVATE
    TEST_BUILD_DIR="$<TARGET_FILE_DIR:test_asset_export_smoke>"
    DS1EDIT_BIN_EXE="$<TARGET_FILE:ds1edit>"
)
add_test(NAME asset_export_smoke COMMAND test_asset_export_smoke)

# Phase 1: Palette abstraction layer tests
add_executable(test_palette test_palette.c ../src/core/palette.c)
target_link_libraries(test_palette PRIVATE unity)
target_include_directories(test_palette PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/mpq
)
add_test(NAME palette COMMAND test_palette)

add_executable(test_area_metadata test_area_metadata.c ../src/core/area_metadata.c)
target_link_libraries(test_area_metadata PRIVATE unity)
target_include_directories(test_area_metadata PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME area_metadata COMMAND test_area_metadata)

# Phase 1: RGBA cache tests (needs Allegro 5 for cache_tile_to_a5_bitmap)
add_executable(test_rgba_cache test_rgba_cache.c ../src/core/rgba_cache.c)
target_link_libraries(test_rgba_cache PRIVATE unity ds1edit_allegro)
target_include_directories(test_rgba_cache PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/mpq
    ${ALLEGRO5_INCLUDE_DIR}
)
add_test(NAME rgba_cache COMMAND test_rgba_cache)

# Phase 2: DT1 sub-tile decoder tests (no Allegro dependency)
add_executable(test_dt1_decode test_dt1_decode.c ../src/core/dt1_decode.c)
target_link_libraries(test_dt1_decode PRIVATE unity)
target_include_directories(test_dt1_decode PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME dt1_decode COMMAND test_dt1_decode)

# MPQ integration Phase 3: preset index reverse lookup
add_executable(test_mpq_index
    test_mpq_index.c
    ../src/core/mpq_index_query.c
)
target_link_libraries(test_mpq_index PRIVATE unity)
target_include_directories(test_mpq_index PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME mpq_index COMMAND test_mpq_index)

# MPQ integration Phase 2a: preferences + project model
add_executable(test_project
    test_project.c
    ../src/core/preferences.c
    ../src/core/project.c
)
target_link_libraries(test_project PRIVATE unity ds1edit_allegro)
target_include_directories(test_project PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/mpq
    ${ALLEGRO5_INCLUDE_DIR}
)
target_compile_definitions(test_project PRIVATE DS1EDIT_VERSION_STR="${PROJECT_VERSION}")
add_test(NAME project COMMAND test_project)


# Input edge detection and modal isolation. Guards the two rules the old
# Allegro 4 spin-waits enforced by blocking -- fire once per press, and do not
# let the keypress that opens a modal act inside it.
add_executable(test_input_edges test_input_edges.c ../src/ui/input.c)
target_link_libraries(test_input_edges PRIVATE unity ds1edit_allegro)
target_include_directories(test_input_edges PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/mpq
)
add_test(NAME input_edges COMMAND test_input_edges)

# How the UI scale is chosen.
add_executable(test_ui_scale test_ui_scale.c)
target_link_libraries(test_ui_scale PRIVATE unity)
target_include_directories(test_ui_scale PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME ui_scale COMMAND test_ui_scale)

# The macOS pointer. Needs a window, so it skips (exit 77) on a host without one.
if(APPLE)
    add_executable(test_mac_pointer test_mac_pointer.m)
    target_link_libraries(test_mac_pointer PRIVATE unity ds1edit_allegro)
    target_include_directories(test_mac_pointer PRIVATE ${CMAKE_SOURCE_DIR}/src)
    add_test(NAME mac_pointer COMMAND test_mac_pointer)
    set_tests_properties(mac_pointer PROPERTIES
        LABELS "check;display" SKIP_RETURN_CODE 77)
endif()

# --selftest frame-timing verdict: the editor's own CPU cost per frame fails it,
# a loaded host making frames wait for a core does not.
add_executable(test_selftest_verdict test_selftest_verdict.c ../src/ui/selftest_verdict.c)
target_link_libraries(test_selftest_verdict PRIVATE unity)
target_include_directories(test_selftest_verdict PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME selftest_verdict COMMAND test_selftest_verdict)
set_tests_properties(selftest_verdict PROPERTIES LABELS "portable")

# Which row the properties panel shows and edits, and which DS1 header fields it
# won't let you edit
add_executable(test_props_panel_rules test_props_panel_rules.c ../src/ui/props_panel_rules.c)
target_link_libraries(test_props_panel_rules PRIVATE unity ds1edit_allegro)
target_include_directories(test_props_panel_rules PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME props_panel_rules COMMAND test_props_panel_rules)
set_tests_properties(props_panel_rules PROPERTIES LABELS "portable")

# Release-qualification test packages. Each package keeps its targets in its
# own file so the packages can evolve independently. A package that links
# Allegro appends its target names to DS1EDIT_ALLEGRO_TESTS so the DLL copy
# below covers it.
set(DS1EDIT_ALLEGRO_TESTS test_props_panel_rules test_rgba_cache test_asset_export_smoke test_project
    test_input_edges test_editor_selection test_blend_convention test_commands
    test_map_ops test_game_launch test_mpq_build)
find_package(Python3 COMPONENTS Interpreter)
# CTest cuts the output it keeps for a passed test at 1 KiB. The CI evidence
# (scripts/equivalence/ci_evidence.py) reads per-test lines (Unity PASS lines,
# unittest results) from `ctest --output-junit`, so keep all of it.
file(WRITE "${CMAKE_BINARY_DIR}/CTestCustom.cmake"
"set(CTEST_CUSTOM_MAXIMUM_PASSED_TEST_OUTPUT_SIZE 4000000)
set(CTEST_CUSTOM_MAXIMUM_FAILED_TEST_OUTPUT_SIZE 4000000)
")
# python last: it points py_* tests at probe targets defined by the others.
# sanitizers: control for the instrumented lane (only with DS1EDIT_ENABLE_SANITIZERS).
# tiers last: it labels every test the packages above registered.
foreach(_pkg map_integrity visuals equivalence robustness release python perf pd2 golden sanitizers tiers)
    include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/${_pkg}.cmake OPTIONAL)
endforeach()

# libFuzzer harnesses for the game-file readers (DS1EDIT_ENABLE_FUZZING, Clang
# only). After the packages above: the DS1 harness reuses map_integrity's
# source lists.
if(DS1EDIT_ENABLE_FUZZING)
    add_subdirectory(fuzz)
endif()

# Copy the Allegro DLLs next to the test executables so they run from the
# build tree.
#
# This has to happen exactly once, and before anything links. Each of these
# tests used to copy the whole directory itself in POST_BUILD, all into this
# same destination, while vcpkg's z-applocal read and wrote the same files
# during every Allegro-linking link step. Under Ninja those overlapped and the
# Windows build failed with "open_for_read(...allegro-5.2.dll): permission
# denied" -- on test_input_edges, the one target that had no copy of its own.
#
# Multi-config generators (Visual Studio) put the executables in a per-config
# subdirectory. CTest happened to find DLLs in its working directory, but a
# probe launched from anywhere else (the Python runners) needs them beside the
# executable, or Windows stops it with a "DLL not found" dialog.
get_property(_ds1_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_ds1_multi_config)
    set(_ds1_test_bin_dir "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>")
else()
    set(_ds1_test_bin_dir "${CMAKE_CURRENT_BINARY_DIR}")
endif()
if(WIN32 AND DEFINED ALLEGRO5_BIN_DIR AND EXISTS "${ALLEGRO5_BIN_DIR}")
    add_custom_target(test_allegro_dlls
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${ALLEGRO5_BIN_DIR}"
            "${_ds1_test_bin_dir}"
        COMMENT "Copying Allegro DLLs to the test output directory"
    )

    foreach(_t ${DS1EDIT_ALLEGRO_TESTS})
        if(TARGET ${_t})
            add_dependencies(${_t} test_allegro_dlls)
        endif()
    endforeach()
endif()
