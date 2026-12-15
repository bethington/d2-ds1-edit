# Unity test framework
find_package(Python3 3.10 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME golden_runner_unit
        COMMAND "${Python3_EXECUTABLE}" -m unittest discover
            -s "${CMAKE_CURRENT_SOURCE_DIR}/python" -p test_golden_runner.py -v)
    set_tests_properties(golden_runner_unit PROPERTIES LABELS portable TIMEOUT 60)
endif()

add_library(unity STATIC unity/unity.c)
target_include_directories(unity PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/unity)

add_executable(test_selection_logic test_selection_logic.c ../src/editor/selection_logic.c)
target_link_libraries(test_selection_logic PRIVATE unity)
target_include_directories(test_selection_logic PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME selection_logic COMMAND test_selection_logic)

add_executable(test_editor_selection test_editor_selection.c
    ../src/editor/tiles.c ../src/editor/selection_logic.c)
target_link_libraries(test_editor_selection PRIVATE unity ds1edit_allegro)
target_include_directories(test_editor_selection PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/src/mpq)
add_test(NAME editor_selection COMMAND test_editor_selection)

# Real map parsing and canonical snapshot adapter; only rendering/asset hooks
# are excluded by the small-map state fixture (see support/editor_test_state.c).
add_library(editor_test_state STATIC support/editor_test_state.c
    ../src/core/ds1_objects.c
    ../src/core/ds1.c ../src/core/ds1_save_io.c ../src/core/project.c ../src/platform.c ../src/globals.c)
target_include_directories(editor_test_state PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(editor_test_state PUBLIC ds1edit_allegro)
target_compile_definitions(editor_test_state PRIVATE DS1EDIT_VERSION_STR="${PROJECT_VERSION}")
add_executable(test_ds1_format test_ds1_format.c)
target_link_libraries(test_ds1_format PRIVATE unity editor_test_state)
target_compile_definitions(test_ds1_format PRIVATE DS1_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/test/fixtures/ds1")
add_test(NAME ds1_format COMMAND test_ds1_format)
add_executable(test_ds1_objects test_ds1_objects.c)
target_link_libraries(test_ds1_objects PRIVATE unity editor_test_state)
add_test(NAME ds1_objects COMMAND test_ds1_objects)
add_executable(test_ds1_save test_ds1_save.c)
target_link_libraries(test_ds1_save PRIVATE unity editor_test_state)
add_test(NAME ds1_save COMMAND test_ds1_save)
add_executable(test_editor_undo test_editor_undo.c
    ../src/editor/tiles.c ../src/editor/undo.c ../src/editor/selection_logic.c)
target_link_libraries(test_editor_undo PRIVATE unity editor_test_state)
add_test(NAME editor_undo COMMAND test_editor_undo)
add_library(editor_object_test_state STATIC support/editor_test_state.c
    ../src/core/ds1_objects.c
    ../src/core/ds1.c ../src/core/ds1_save_io.c ../src/core/project.c ../src/platform.c ../src/globals.c)
target_include_directories(editor_object_test_state PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(editor_object_test_state PUBLIC ds1edit_allegro)
target_compile_definitions(editor_object_test_state PRIVATE
    EDITOR_TEST_REAL_OBJECTS DS1EDIT_VERSION_STR="${PROJECT_VERSION}")
add_executable(test_object_path_edits test_object_path_edits.c
    ../src/editor/objects.c ../src/editor/paths.c ../src/editor/selection_logic.c
    ../src/ui/input.c ../src/core/palette.c)
target_link_libraries(test_object_path_edits PRIVATE unity editor_object_test_state)
if(NOT MSVC)
    target_compile_options(test_object_path_edits PRIVATE -ffunction-sections -fdata-sections)
    if(APPLE)
        target_link_options(test_object_path_edits PRIVATE -Wl,-dead_strip)
    else()
        target_link_options(test_object_path_edits PRIVATE -Wl,--gc-sections)
    endif()
endif()
add_test(NAME object_path_edits COMMAND test_object_path_edits)
add_executable(test_ds1_reference_probe test_ds1_reference_probe.c)
target_link_libraries(test_ds1_reference_probe PRIVATE editor_test_state)
# Shared ordered source scope: both CMake and the corpus launcher read this list.
file(READ "${CMAKE_SOURCE_DIR}/test/equivalence/ds1-probe-sources.json" _ds1_sources)
string(JSON _ds1_source_count LENGTH "${_ds1_sources}")
math(EXPR _ds1_source_last "${_ds1_source_count} - 1")
set(_ds1_source_state "")
foreach(_index RANGE 0 ${_ds1_source_last})
    string(JSON _source GET "${_ds1_sources}" ${_index})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/${_source}")
    file(SHA256 "${CMAKE_SOURCE_DIR}/${_source}" _source_sha)
    string(APPEND _ds1_source_state "${_source}:${_source_sha}\n")
endforeach()
string(SHA256 _ds1_source_digest "${_ds1_source_state}")
target_compile_definitions(test_ds1_reference_probe PRIVATE
    PROBE_COMPILER_ID="${CMAKE_C_COMPILER_ID}"
    PROBE_COMPILER_VERSION="${CMAKE_C_COMPILER_VERSION}"
    PROBE_CONFIG="$<CONFIG>"
    PROBE_SYSTEM="${CMAKE_SYSTEM_NAME}"
    PROBE_SOURCE_DIGEST="${_ds1_source_digest}")
if(Python3_Interpreter_FOUND)
    add_test(NAME ds1_cases
        COMMAND "${Python3_EXECUTABLE}" -m scripts.equivalence.ds1_cases
            --probe "$<TARGET_FILE:test_ds1_reference_probe>"
            --fixtures "${CMAKE_SOURCE_DIR}/test/fixtures/ds1"
            --out-dir "${CMAKE_BINARY_DIR}/ds1-case-results")
    set_tests_properties(ds1_cases PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" LABELS portable TIMEOUT 60)
    add_test(NAME ds1_save_cases
        COMMAND "${Python3_EXECUTABLE}" -m scripts.equivalence.ds1_save_cases
            --probe "$<TARGET_FILE:test_ds1_reference_probe>"
            --fixtures "${CMAKE_SOURCE_DIR}/test/fixtures/ds1"
            --out-dir "${CMAKE_BINARY_DIR}/ds1-save-results")
    set_tests_properties(ds1_save_cases PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" LABELS portable TIMEOUT 60)
endif()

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
add_executable(test_apng_writer test_apng_writer.c support/apng_writer_test_unit.c)
target_link_libraries(test_apng_writer PRIVATE unity ZLIB::ZLIB)
target_include_directories(test_apng_writer PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME apng_writer COMMAND test_apng_writer)
add_executable(test_export_image_probe test_export_image_probe.c ../src/core/apng_writer.c
    test_asset_export_stubs.c ../src/core/asset_export.c ../src/core/dc6.c ../src/core/dcc.c
    ../src/core/index_frame.c ../src/core/dc6_header.c ../src/core/glob_match.c ../src/platform.c)
target_link_libraries(test_export_image_probe PRIVATE ZLIB::ZLIB ds1edit_allegro)
target_include_directories(test_export_image_probe PRIVATE ${CMAKE_SOURCE_DIR}/src)
file(READ "${CMAKE_SOURCE_DIR}/test/equivalence/export-probe-sources.json" _export_sources)
string(JSON _export_source_count LENGTH "${_export_sources}")
math(EXPR _export_source_last "${_export_source_count} - 1")
set(_export_source_state "")
foreach(_index RANGE 0 ${_export_source_last})
    string(JSON _source GET "${_export_sources}" ${_index})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/${_source}")
    file(SHA256 "${CMAKE_SOURCE_DIR}/${_source}" _source_sha)
    string(APPEND _export_source_state "${_source}:${_source_sha}\n")
endforeach()
string(SHA256 _export_source_digest "${_export_source_state}")
target_compile_definitions(test_export_image_probe PRIVATE
    DC6_FIXTURE_PATH="${CMAKE_SOURCE_DIR}/test/fixtures/visual/dc6-multi.dc6"
    DCC_DELTA_FIXTURE_PATH="${CMAKE_SOURCE_DIR}/test/fixtures/visual/dcc-flat-delta.dcc"
    PROBE_COMPILER_ID="${CMAKE_C_COMPILER_ID}"
    PROBE_COMPILER_VERSION="${CMAKE_C_COMPILER_VERSION}"
    PROBE_CONFIG="$<CONFIG>" PROBE_SYSTEM="${CMAKE_SYSTEM_NAME}"
    PROBE_SOURCE_DIGEST="${_export_source_digest}")
if(Python3_Interpreter_FOUND)
    add_test(NAME export_authored_replay
        COMMAND "${Python3_EXECUTABLE}" -m scripts.equivalence.export_cases
            --profile "${CMAKE_SOURCE_DIR}/test/equivalence/fixtures/export-authored.json"
            --probe "$<TARGET_FILE:test_export_image_probe>"
            --out-dir "${CMAKE_BINARY_DIR}/test-results/export-authored")
    set_tests_properties(export_authored_replay PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" LABELS portable TIMEOUT 60)
endif()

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

# Compose RGBA blit primitive (pure pixel ops)
add_executable(test_compose_blit test_compose_blit.c ../src/core/compose_blit.c)
target_link_libraries(test_compose_blit PRIVATE unity)
target_include_directories(test_compose_blit PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)
add_test(NAME compose_blit COMMAND test_compose_blit)
add_executable(test_compose_render test_compose_render.c ../src/core/compose_render.c
    ../src/core/compose_cof.c ../src/core/compose_cof_path.c ../src/core/compose_dcc_path.c
    ../src/core/compose_bbox.c ../src/core/compose_blit.c ../src/core/dcc.c ../src/core/dc6.c
    ../src/core/index_frame.c ../src/globals.c ../src/core/build_info.c)
target_link_libraries(test_compose_render PRIVATE unity ds1edit_allegro)
target_include_directories(test_compose_render PRIVATE ${CMAKE_SOURCE_DIR}/src "${CMAKE_BINARY_DIR}/generated")
target_compile_definitions(test_compose_render PRIVATE DS1EDIT_BUILD_CONFIG="$<CONFIG>")
add_test(NAME compose_render COMMAND test_compose_render)
add_executable(test_export_progress test_export_progress.c ../src/core/export_progress.c ../src/globals.c)
target_link_libraries(test_export_progress PRIVATE unity ds1edit_allegro)
target_include_directories(test_export_progress PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME export_progress COMMAND test_export_progress)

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
    ../src/core/dc6.c
    ../src/core/dcc.c
    ../src/core/index_frame.c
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
    DCC_DELTA_FIXTURE_PATH="${CMAKE_SOURCE_DIR}/test/fixtures/visual/dcc-flat-delta.dcc"
    TEST_BUILD_DIR="$<TARGET_FILE_DIR:test_asset_export_smoke>"
    DS1EDIT_BIN_EXE="$<TARGET_FILE:ds1edit>"
)
add_test(NAME asset_export_smoke COMMAND test_asset_export_smoke)

# Phase 1: Palette abstraction layer tests
add_executable(test_palette_reference_probe test_palette_reference_probe.c ../src/core/palette.c)
target_include_directories(test_palette_reference_probe PRIVATE ${CMAKE_SOURCE_DIR}/src)
# Embed the exact relevant source state, including dirty changes, into the probe.
# Keep this ordered list synchronized with scripts/equivalence/replay.py.
set(_probe_source_state "")
foreach(_source src/core/palette.c src/core/palette.h test/test_palette_reference_probe.c CMakeLists.txt test/CMakeLists.txt)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/${_source}")
    file(SHA256 "${CMAKE_SOURCE_DIR}/${_source}" _source_sha)
    string(APPEND _probe_source_state "${_source}:${_source_sha}\n")
endforeach()
string(SHA256 _probe_source_digest "${_probe_source_state}")
target_compile_definitions(test_palette_reference_probe PRIVATE
    PROBE_COMPILER_ID="${CMAKE_C_COMPILER_ID}"
    PROBE_COMPILER_VERSION="${CMAKE_C_COMPILER_VERSION}"
    PROBE_CONFIG="$<CONFIG>"
    PROBE_SYSTEM="${CMAKE_SYSTEM_NAME}"
    PROBE_SOURCE_DIGEST="${_probe_source_digest}")
if(Python3_Interpreter_FOUND)
    add_test(NAME equivalence_palette_replay
        COMMAND "${Python3_EXECUTABLE}" -m scripts.equivalence.replay
            --contract "${CMAKE_SOURCE_DIR}/test/equivalence/contracts/palette-nearest-113c.json"
            --baseline "${CMAKE_SOURCE_DIR}/test/equivalence/fixtures/palette-nearest-baseline.json"
            --capture "${CMAKE_SOURCE_DIR}/test/equivalence/fixtures/palette-nearest-reference.json"
            --probe "$<TARGET_FILE:test_palette_reference_probe>"
            --out-dir "${CMAKE_BINARY_DIR}/equivalence-results")
    set_tests_properties(equivalence_palette_replay PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" LABELS portable TIMEOUT 60)
endif()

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

add_executable(test_d2install test_d2install.c ../src/core/d2install.c)
target_link_libraries(test_d2install PRIVATE unity editor_test_state)
if(WIN32)
    target_link_libraries(test_d2install PRIVATE advapi32)
endif()
add_test(NAME d2install COMMAND test_d2install)

add_executable(test_resource_resolution test_resource_resolution.c
    ../src/core/resource_resolution.c support/txtread_test_unit.c)
target_include_directories(test_resource_resolution PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_resource_resolution PRIVATE unity ds1edit_allegro)
add_test(NAME resource_resolution COMMAND test_resource_resolution)

add_executable(test_tile_properties test_tile_properties.c)
target_link_libraries(test_tile_properties PRIVATE unity editor_test_state)
add_test(NAME tile_properties COMMAND test_tile_properties)
add_executable(test_animdata_lookup test_animdata_lookup.c
    ../src/core/animdata.c ../src/core/animdata_math.c)
target_include_directories(test_animdata_lookup PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_animdata_lookup PRIVATE unity ds1edit_allegro)
target_compile_definitions(test_animdata_lookup PRIVATE
    ANIMDATA_FIXTURE_PATH="${CMAKE_SOURCE_DIR}/test/equivalence/fixtures/animdata-authored.bin")
add_test(NAME animdata_lookup COMMAND test_animdata_lookup)

add_executable(test_data_reference_probe test_data_reference_probe.c
    ../src/core/animdata.c ../src/core/animdata_math.c ../src/core/compose_cof.c)
target_include_directories(test_data_reference_probe PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_data_reference_probe PRIVATE ds1edit_allegro)
file(READ "${CMAKE_SOURCE_DIR}/test/equivalence/data-probe-sources.json" _data_sources)
string(JSON _data_count LENGTH "${_data_sources}")
math(EXPR _data_last "${_data_count} - 1")
set(_data_state "")
foreach(_index RANGE 0 ${_data_last})
    string(JSON _source GET "${_data_sources}" ${_index})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/${_source}")
    file(SHA256 "${CMAKE_SOURCE_DIR}/${_source}" _source_sha)
    string(APPEND _data_state "${_source}:${_source_sha}\n")
endforeach()
string(SHA256 _data_digest "${_data_state}")
target_compile_definitions(test_data_reference_probe PRIVATE
    PROBE_COMPILER_ID="${CMAKE_C_COMPILER_ID}" PROBE_COMPILER_VERSION="${CMAKE_C_COMPILER_VERSION}"
    PROBE_CONFIG="$<CONFIG>" PROBE_SYSTEM="${CMAKE_SYSTEM_NAME}" PROBE_SOURCE_DIGEST="${_data_digest}")
if(Python3_Interpreter_FOUND)
    add_test(NAME adversarial_core
        COMMAND "${Python3_EXECUTABLE}" -m scripts.equivalence.adversarial
            --profile "${CMAKE_SOURCE_DIR}/test/equivalence/profiles/adversarial-core.json"
            --ds1-probe "$<TARGET_FILE:test_ds1_reference_probe>"
            --visual-probe "$<TARGET_FILE:test_visual_reference_probe>"
            --data-probe "$<TARGET_FILE:test_data_reference_probe>"
            --out-dir "${CMAKE_BINARY_DIR}/adversarial-results")
    set_tests_properties(adversarial_core PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" LABELS "portable;robustness" TIMEOUT 240)
endif()

add_executable(test_dc6_decode test_dc6_decode.c ../src/core/dc6.c ../src/core/index_frame.c ../src/globals.c)
target_include_directories(test_dc6_decode PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_dc6_decode PRIVATE unity ds1edit_allegro)
add_test(NAME dc6_decode COMMAND test_dc6_decode)
add_executable(test_dcc_decode test_dcc_decode.c ../src/core/dcc.c ../src/core/index_frame.c ../src/globals.c)
target_include_directories(test_dcc_decode PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_dcc_decode PRIVATE unity ds1edit_allegro)
target_compile_definitions(test_dcc_decode PRIVATE
    DCC_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/test/fixtures/visual")
add_test(NAME dcc_decode COMMAND test_dcc_decode)
add_executable(test_dt1_load test_dt1_load.c ../src/core/dt1.c
    ../src/core/dt1_draw.c ../src/core/dt1_decode.c ../src/core/rgba_cache.c ../src/globals.c)
target_include_directories(test_dt1_load PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_dt1_load PRIVATE unity ds1edit_allegro)
add_test(NAME dt1_load COMMAND test_dt1_load)
add_executable(test_visual_reference_probe test_visual_reference_probe.c
    ../src/core/dcc.c ../src/core/dc6.c ../src/core/index_frame.c ../src/core/dt1.c
    ../src/core/dt1_draw.c ../src/core/dt1_decode.c ../src/core/rgba_cache.c ../src/globals.c)
target_include_directories(test_visual_reference_probe PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_visual_reference_probe PRIVATE ds1edit_allegro)
file(READ "${CMAKE_SOURCE_DIR}/test/equivalence/visual-probe-sources.json" _visual_sources)
string(JSON _visual_source_count LENGTH "${_visual_sources}")
math(EXPR _visual_source_last "${_visual_source_count} - 1")
set(_visual_source_state "")
foreach(_index RANGE 0 ${_visual_source_last})
    string(JSON _source GET "${_visual_sources}" ${_index})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/${_source}")
    file(SHA256 "${CMAKE_SOURCE_DIR}/${_source}" _source_sha)
    string(APPEND _visual_source_state "${_source}:${_source_sha}\n")
endforeach()
string(SHA256 _visual_source_digest "${_visual_source_state}")
target_compile_definitions(test_visual_reference_probe PRIVATE
    PROBE_COMPILER_ID="${CMAKE_C_COMPILER_ID}"
    PROBE_COMPILER_VERSION="${CMAKE_C_COMPILER_VERSION}"
    PROBE_CONFIG="$<CONFIG>"
    PROBE_SYSTEM="${CMAKE_SYSTEM_NAME}"
    PROBE_SOURCE_DIGEST="${_visual_source_digest}")
if(Python3_Interpreter_FOUND)
    add_test(NAME decoder_authored_replay
        COMMAND "${Python3_EXECUTABLE}" -m scripts.equivalence.decoder_cases
            --profile "${CMAKE_SOURCE_DIR}/test/fixtures/visual/authored-cases.json"
            --probe "$<TARGET_FILE:test_visual_reference_probe>"
            --out-dir "${CMAKE_BINARY_DIR}/test-results/decoder-authored")
    set_tests_properties(decoder_authored_replay PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" LABELS portable TIMEOUT 120)
endif()

add_executable(test_resource_probe test_resource_probe.c
    ../src/core/resource_resolution.c ../src/core/d2install.c ../src/platform.c
    ../src/mpq/MpqView.c ../src/mpq/Dcl_tbl.c ../src/mpq/Explode.c ../src/mpq/Wav_unp.c)
target_include_directories(test_resource_probe PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_resource_probe PRIVATE ds1edit_allegro ZLIB::ZLIB)
if(WIN32)
    target_link_libraries(test_resource_probe PRIVATE advapi32)
endif()
file(READ "${CMAKE_SOURCE_DIR}/test/equivalence/resource-probe-sources.json" _resource_sources)
string(JSON _resource_source_count LENGTH "${_resource_sources}")
math(EXPR _resource_source_last "${_resource_source_count} - 1")
set(_resource_source_state "")
foreach(_index RANGE 0 ${_resource_source_last})
    string(JSON _source GET "${_resource_sources}" ${_index})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/${_source}")
    file(SHA256 "${CMAKE_SOURCE_DIR}/${_source}" _source_sha)
    string(APPEND _resource_source_state "${_source}:${_source_sha}\n")
endforeach()
string(SHA256 _resource_source_digest "${_resource_source_state}")
target_compile_definitions(test_resource_probe PRIVATE
    PROBE_COMPILER_ID="${CMAKE_C_COMPILER_ID}"
    PROBE_COMPILER_VERSION="${CMAKE_C_COMPILER_VERSION}"
    PROBE_CONFIG="$<CONFIG>"
    PROBE_SYSTEM="${CMAKE_SYSTEM_NAME}"
    PROBE_SOURCE_DIGEST="${_resource_source_digest}")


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

# Copy the Allegro DLLs next to the test executables so they run from the
# build tree.
#
# This has to happen exactly once, and before anything links. Each of these
# tests used to copy the whole directory itself in POST_BUILD, all into this
# same destination, while vcpkg's z-applocal read and wrote the same files
# during every Allegro-linking link step. Under Ninja those overlapped and the
# Windows build failed with "open_for_read(...allegro-5.2.dll): permission
# denied" -- on test_input_edges, the one target that had no copy of its own.
if(WIN32 AND DEFINED ALLEGRO5_BIN_DIR AND EXISTS "${ALLEGRO5_BIN_DIR}")
    add_custom_target(test_allegro_dlls
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${ALLEGRO5_BIN_DIR}"
            "$<TARGET_FILE_DIR:test_ds1_reference_probe>"
        COMMENT "Copying Allegro DLLs to the test output directory"
    )

    foreach(_t test_rgba_cache test_asset_export_smoke test_project test_d2install test_resource_resolution test_resource_probe test_input_edges
            test_editor_selection test_ds1_format test_ds1_objects test_ds1_save test_ds1_reference_probe
            test_editor_undo test_object_path_edits test_tile_properties test_animdata_lookup test_dc6_decode test_dcc_decode test_dt1_load
            test_visual_reference_probe test_compose_render test_export_progress test_export_image_probe test_data_reference_probe)
        if(TARGET ${_t})
            add_dependencies(${_t} test_allegro_dlls)
        endif()
    endforeach()
endif()
