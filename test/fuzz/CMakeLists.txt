# libFuzzer harnesses for the game-file readers. Built only with
# -DDS1EDIT_ENABLE_FUZZING=ON and Clang (cmake/instrumentation.cmake checks
# both). Each harness links the reader under test and the test stubs that
# keep the Allegro display and the rest of the editor out of the link.
#
#   cmake --build <build> --target fuzzers
#   python3 test/fuzz/run_fuzzers.py --build <build> --seconds 60
#
# See BUILDING.md, "Fuzzing".

set(DS1EDIT_FUZZ_FLAGS
    -fsanitize=fuzzer,address,undefined
    -fno-sanitize-recover=undefined
    -fno-omit-frame-pointer
    -g
    -O1)

add_custom_target(fuzzers)

set(_src ${CMAKE_SOURCE_DIR}/src)
set(_core ${_src}/core)
set(_mpq ${_src}/mpq)
set(_test ${CMAKE_SOURCE_DIR}/test)

function(ds1edit_fuzzer name)
    cmake_parse_arguments(F "" "" "SOURCES;LIBS" ${ARGN})
    add_executable(${name} ${F_SOURCES})
    target_compile_options(${name} PRIVATE ${DS1EDIT_FUZZ_FLAGS})
    target_link_options(${name} PRIVATE ${DS1EDIT_FUZZ_FLAGS})
    target_include_directories(${name} PRIVATE ${_src} ${_mpq} ${_test})
    target_link_libraries(${name} PRIVATE ${F_LIBS})
    set_target_properties(${name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    add_dependencies(fuzzers ${name})
endfunction()

# Sprites: the decoders call nothing in Allegro, but dcc.h reaches its headers
# through ui/compat.h.
ds1edit_fuzzer(fuzz_dcc SOURCES fuzz_dcc.c ${_core}/dcc.c ${_core}/index_frame.c
    ${_src}/globals.c LIBS ds1edit_allegro)
ds1edit_fuzzer(fuzz_dc6 SOURCES fuzz_dc6.c ${_core}/index_frame.c ${_core}/dc6_header.c)

# MPQ: the archive reader and its decompressors. structs.h needs the Allegro
# headers; nothing calls into Allegro.
ds1edit_fuzzer(fuzz_mpq
    SOURCES fuzz_mpq.c ${_mpq}/MpqView.c ${_mpq}/Explode.c ${_mpq}/Dcl_tbl.c
        ${_mpq}/Wav_unp.c
    LIBS ds1edit_allegro ZLIB::ZLIB)

# DT1: memory bitmaps only (Allegro initialised without a display). The same
# stubs test_adversarial_codecs uses supply the globals and archive hooks.
ds1edit_fuzzer(fuzz_dt1
    SOURCES fuzz_dt1.c ${_core}/dt1.c ${_core}/dt1_decode.c ${_core}/dt1_draw.c
        ${_core}/rgba_cache.c ${_test}/visual_test_support.c ${_src}/globals.c
    LIBS ds1edit_allegro ZLIB::ZLIB)

# DS1: the map-integrity package's reader sources (test/cmake/map_integrity.cmake)
# and the support files that stand in for the rest of the editor. Its fixture
# encoder and expectation checks are left out: they need Unity.
if(NOT DEFINED DS1EDIT_PKGC_PRODUCTION)
    message(FATAL_ERROR "fuzz_ds1 needs test/cmake/map_integrity.cmake's source lists")
endif()
ds1edit_fuzzer(fuzz_ds1
    SOURCES fuzz_ds1.c ${DS1EDIT_PKGC_PRODUCTION}
        ${_test}/support/test_tmp.c
        ${_test}/support/editor_test_state.c
        ${_test}/support/ds1_test_stubs.c
    LIBS ds1edit_allegro)
