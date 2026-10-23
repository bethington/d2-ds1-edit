# Software 8-bit renderer (docs/superpowers/specs/2026-10-22-software-renderer-design.md).
#
# Pure units link no Allegro and no editor globals. Units that read the editor's
# structs or call Allegro go through ds1edit_visual_test(... ALLEGRO ...) from
# visuals.cmake, which also appends them to DS1EDIT_ALLEGRO_TESTS so the DLL
# copy covers them. Every test here is portable (authored bytes, no game data)
# unless its label says otherwise.

set(_sw ${CMAKE_SOURCE_DIR}/src/render)
set(_core ${CMAKE_SOURCE_DIR}/src/core)

function(ds1edit_sw_pure_test name)
    add_executable(${name} ${ARGN})
    target_link_libraries(${name} PRIVATE unity)
    target_include_directories(${name} PRIVATE ${CMAKE_SOURCE_DIR}/src)
    if(NOT MSVC)
        target_link_libraries(${name} PRIVATE m)
    endif()
endfunction()

macro(ds1edit_sw_add_test test_name target)
    add_test(NAME ${test_name} COMMAND ${target})
    set_tests_properties(${test_name} PROPERTIES LABELS portable TIMEOUT 120)
endmacro()

# --- Task 1: canvas primitives ---------------------------------------------
ds1edit_sw_pure_test(test_render_canvas test_render_canvas.c ${_sw}/canvas.c ${_core}/file_replace.c)
ds1edit_sw_add_test(render_canvas test_render_canvas)

# --- Task 11 fix: streamed BMP output for banded headless renders -------------
ds1edit_sw_pure_test(test_render_bmp_stream test_render_bmp_stream.c ${_sw}/bmp_stream.c
    ${_core}/file_replace.c)
ds1edit_sw_add_test(render_bmp_stream test_render_bmp_stream)

# --- Task 11 fix round 4: atomic output replacement (core/file_replace.c) -----
ds1edit_sw_pure_test(test_file_replace test_file_replace.c ${_core}/file_replace.c)
ds1edit_sw_add_test(file_replace test_file_replace)

# --- Task 2: RLE encoding and zoom copies ------------------------------------
ds1edit_sw_pure_test(test_render_rle test_render_rle.c
    ${_sw}/spritecache.c ${_core}/dt1_decode.c)
ds1edit_sw_add_test(render_rle test_render_rle)

# --- Task 3: RLE blits -------------------------------------------------------
ds1edit_sw_pure_test(test_render_blit test_render_blit.c
    ${_sw}/canvas.c ${_core}/file_replace.c ${_sw}/spritecache.c ${_core}/dt1_decode.c)
ds1edit_sw_add_test(render_blit test_render_blit)

# --- Task 4: sprite cache ----------------------------------------------------
ds1edit_sw_pure_test(test_render_spritecache test_render_spritecache.c
    ${_sw}/spritecache.c ${_core}/dt1_decode.c)
ds1edit_sw_add_test(render_spritecache test_render_spritecache)

# DCC decoding needs dcc.c, which reaches the editor globals and Allegro, so
# this one goes through the visual-test harness. index_frame.c supplies
# dc6_decode_indices and is linked with dcc.c as every decoder test does.
ds1edit_visual_test(test_render_spritecache_fixtures ALLEGRO SOURCES
    test_render_spritecache_fixtures.c ${_sw}/spritecache.c ${_sw}/canvas.c ${_core}/file_replace.c
    ${_core}/dcc.c ${_core}/index_frame.c ${_core}/dt1_decode.c
    ${_vsup} ${_vglobals})
ds1edit_sw_add_test(render_spritecache_fixtures test_render_spritecache_fixtures)

# --- Task 5: D2CMP colour tables --------------------------------------------
ds1edit_sw_pure_test(test_render_sw_tables test_render_sw_tables.c
    ${_sw}/sw_tables.c ${_core}/palette.c)
ds1edit_sw_add_test(render_sw_tables test_render_sw_tables)
# --- Task 6: present ---------------------------------------------------------
ds1edit_visual_test(test_render_present ALLEGRO SOURCES test_render_present.c
    ${_sw}/present.c ${_sw}/canvas.c ${_core}/file_replace.c ${_vsup} ${_vglobals})
ds1edit_sw_add_test(render_present test_render_present)

# Display readback of the locked present path, one run per driver. Windowed
# only; each prints IGNORED when no display can be created.
ds1edit_visual_test(test_render_present_readback ALLEGRO SOURCES test_render_present_readback.c
    ${_sw}/present.c ${_sw}/canvas.c ${_core}/file_replace.c ${_vglobals})
add_test(NAME render_present_readback_d3d COMMAND test_render_present_readback d
         WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_test(NAME render_present_readback_opengl COMMAND test_render_present_readback g
         WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
set_tests_properties(render_present_readback_d3d render_present_readback_opengl
    PROPERTIES LABELS display TIMEOUT 180 RESOURCE_LOCK display)

# --- Task 7: renderer selection ----------------------------------------------
ds1edit_sw_pure_test(test_render_select test_render_select.c ${_sw}/render_select.c)
ds1edit_sw_add_test(render_select test_render_select)

# --- Task 8: shared view geometry --------------------------------------------
ds1edit_visual_test(test_render_view_geom ALLEGRO SOURCES test_render_view_geom.c
    ${_sw}/view_geom.c ${_vsup} ${_vglobals})
ds1edit_sw_add_test(render_view_geom test_render_view_geom)

# --- Tasks 9-10: the map compositor ------------------------------------------
set(_map_sw_sources ${_sw}/map_sw.c ${_sw}/view_geom.c ${_sw}/canvas.c ${_core}/file_replace.c
    ${_sw}/spritecache.c ${_sw}/sw_tables.c ${_core}/palette.c ${_core}/dt1_decode.c
    ${_vsup} ${_vglobals})
ds1edit_visual_test(test_render_map_sw ALLEGRO SOURCES test_render_map_sw.c ${_map_sw_sources})
ds1edit_sw_add_test(render_map_sw test_render_map_sw)
ds1edit_visual_test(test_render_map_sw_objects ALLEGRO SOURCES
    test_render_map_sw_objects.c ${_map_sw_sources})
ds1edit_sw_add_test(render_map_sw_objects test_render_map_sw_objects)

# --- Task 12: frame-time statistics -------------------------------------------
ds1edit_sw_pure_test(test_render_frame_stats test_render_frame_stats.c ${_sw}/frame_stats.c)
ds1edit_sw_add_test(render_frame_stats test_render_frame_stats)
