cmake_minimum_required(VERSION 3.21)  # RUNTIME_DEPENDENCY_SET
project(d2-ds1-edit VERSION 2.3.0 LANGUAGES C)
if(APPLE)
    enable_language(OBJC)  # src/mac_pointer.m
endif()

# C99 everywhere (CODING_STANDARDS.md, Language and portability rule 1).
# Extensions off, so GCC and Clang build with -std=c99 rather than gnu99 and
# reject GNU-only syntax that MSVC wouldn't accept either. -std=c99 hides
# POSIX functions (popen, setenv, strcasecmp), so every POSIX target --
# ds1edit, the tests and the fuzzers -- defines _GNU_SOURCE to get them back.
set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
if(NOT WIN32)
    add_compile_definitions(_GNU_SOURCE)
endif()

# compile_commands.json for clang-tidy (scripts/ci/tidy_changed.py). Ninja and
# Makefile generators write it; Visual Studio ignores the setting.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Pass version to source code
add_compile_definitions(
    DS1EDIT_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
    DS1EDIT_VERSION_MINOR=${PROJECT_VERSION_MINOR}
    DS1EDIT_VERSION_PATCH=${PROJECT_VERSION_PATCH}
    DS1EDIT_VERSION_STR="${PROJECT_VERSION}"
)

# Options
option(USE_SOFTWARE_RENDERER "Force software rendering (no GPU)" OFF)
option(DS1EDIT_PERF_LOG "Enable per-frame perf logging to stderr and perf_log.csv" OFF)
include(cmake/instrumentation.cmake)  # DS1EDIT_ENABLE_SANITIZERS / _COVERAGE

# Find Allegro 5.
# Windows: vcpkg (toolchain set via CMakePresets.json or -DCMAKE_TOOLCHAIN_FILE).
# Linux/macOS: pkg-config against the distro / Homebrew packages, falling back
# to a bare find_library sweep if the .pc files are missing.
# An Allegro installed somewhere other than the system/Homebrew prefix. Set
# -DDS1EDIT_ALLEGRO_PREFIX=<dir> (or the env var of the same name) and its
# pkg-config data is searched first.
#
# macOS no longer needs this for the mouse: src/mac_pointer.m reads the pointer
# from Cocoa, so a Mac with no HID pointing device works on stock Allegro.
set(DS1EDIT_ALLEGRO_PREFIX "$ENV{DS1EDIT_ALLEGRO_PREFIX}"
    CACHE PATH "Prefix of an Allegro 5 install to prefer over the system one")

if(DS1EDIT_ALLEGRO_PREFIX)
    if(NOT EXISTS "${DS1EDIT_ALLEGRO_PREFIX}/lib/pkgconfig/allegro-5.pc")
        message(WARNING
            "DS1EDIT_ALLEGRO_PREFIX=${DS1EDIT_ALLEGRO_PREFIX} has no "
            "lib/pkgconfig/allegro-5.pc; falling back to the system Allegro.")
    else()
        set(ENV{PKG_CONFIG_PATH}
            "${DS1EDIT_ALLEGRO_PREFIX}/lib/pkgconfig:$ENV{PKG_CONFIG_PATH}")
        list(PREPEND CMAKE_PREFIX_PATH "${DS1EDIT_ALLEGRO_PREFIX}")
        message(STATUS "Allegro 5: preferring ${DS1EDIT_ALLEGRO_PREFIX}")
    endif()
endif()

if(NOT WIN32)
    find_package(PkgConfig QUIET)
endif()

if(PKG_CONFIG_FOUND AND NOT WIN32)
    pkg_check_modules(ALLEGRO5 QUIET allegro-5)
    pkg_check_modules(ALLEGRO5_IMAGE QUIET allegro_image-5)
    pkg_check_modules(ALLEGRO5_FONT QUIET allegro_font-5)
    pkg_check_modules(ALLEGRO5_PRIMITIVES QUIET allegro_primitives-5)
    pkg_check_modules(ALLEGRO5_DIALOG QUIET allegro_dialog-5)
    pkg_check_modules(ALLEGRO5_TTF QUIET allegro_ttf-5)
    pkg_check_modules(ALLEGRO5_MAIN QUIET allegro_main-5)
endif()

if(ALLEGRO5_FOUND)
    # pkg-config path: carry its -I / -L / -l sets straight through.
    set(ALLEGRO5_INCLUDE_DIR ${ALLEGRO5_INCLUDE_DIRS})
else()
    find_path(ALLEGRO5_INCLUDE_DIR allegro5/allegro.h)
    find_library(ALLEGRO5_LIB allegro)
    find_library(ALLEGRO5_IMAGE_LIB allegro_image)
    find_library(ALLEGRO5_FONT_LIB allegro_font)
    find_library(ALLEGRO5_PRIMITIVES_LIB allegro_primitives)
    find_library(ALLEGRO5_DIALOG_LIB allegro_dialog)
    find_library(ALLEGRO5_TTF_LIB allegro_ttf)
    # allegro_main exists on Windows and macOS but not on Linux.
    find_library(ALLEGRO5_MAIN_LIB allegro_main)

    if(NOT ALLEGRO5_INCLUDE_DIR OR NOT ALLEGRO5_LIB)
        if(WIN32)
            message(FATAL_ERROR
                "Allegro 5 not found. Install via vcpkg, then configure with:\n"
                "  cmake --preset default")
        elseif(APPLE)
            message(FATAL_ERROR
                "Allegro 5 not found. Install via Homebrew:\n"
                "  brew install allegro pkg-config\n"
                "Then configure with:  cmake --preset macos")
        else()
            message(FATAL_ERROR
                "Allegro 5 not found. On Debian/Ubuntu:\n"
                "  sudo apt install liballegro5-dev liballegro-image5-dev "
                "liballegro-ttf5-dev liballegro-dialog5-dev zlib1g-dev\n"
                "Then configure with:  cmake --preset linux")
        endif()
    endif()
endif()

# Allegro's "magic main" on macOS: allegro5/platform/alosx.h rewrites our
# main() to _al_mangled_main and liballegro_main supplies the real main(),
# which then calls back into ours. That callback is resolved through the flat
# namespace, and macOS has used a two-level namespace since 10.1 -- so the
# dylib cannot see the executable's symbol and startup dies with
#   dyld: symbol not found in flat namespace '__al_mangled_main'
#
# Turning the rename off and dropping the wrapper keeps a single ordinary
# main(), which is what every other platform here already does. This has to be
# a directory-scope definition so the test targets agree with the main binary:
# a TU that mangles while the link supplies no wrapper fails with "_main"
# undefined.
if(APPLE)
    add_compile_definitions(ALLEGRO_NO_MAGIC_MAIN)
    set(ALLEGRO5_MAIN_LIBRARIES "")
    set(ALLEGRO5_MAIN_LIB "")
endif()

# Normalised Allegro handle. Discovery populates two different variable
# families (pkg-config's *_LIBRARIES vs find_library's *_LIB), and the test
# targets need the same set the main binary gets, so wrap it once here.
add_library(ds1edit_allegro INTERFACE)
if(ALLEGRO5_FOUND)
    target_include_directories(ds1edit_allegro INTERFACE
        ${ALLEGRO5_INCLUDE_DIRS}
        ${ALLEGRO5_IMAGE_INCLUDE_DIRS}
        ${ALLEGRO5_FONT_INCLUDE_DIRS}
        ${ALLEGRO5_PRIMITIVES_INCLUDE_DIRS}
        ${ALLEGRO5_DIALOG_INCLUDE_DIRS}
        ${ALLEGRO5_TTF_INCLUDE_DIRS})
    target_link_directories(ds1edit_allegro INTERFACE
        ${ALLEGRO5_LIBRARY_DIRS}
        ${ALLEGRO5_IMAGE_LIBRARY_DIRS}
        ${ALLEGRO5_FONT_LIBRARY_DIRS}
        ${ALLEGRO5_PRIMITIVES_LIBRARY_DIRS}
        ${ALLEGRO5_DIALOG_LIBRARY_DIRS}
        ${ALLEGRO5_TTF_LIBRARY_DIRS})
    target_link_libraries(ds1edit_allegro INTERFACE
        ${ALLEGRO5_LIBRARIES}
        ${ALLEGRO5_IMAGE_LIBRARIES}
        ${ALLEGRO5_FONT_LIBRARIES}
        ${ALLEGRO5_PRIMITIVES_LIBRARIES}
        ${ALLEGRO5_DIALOG_LIBRARIES}
        ${ALLEGRO5_TTF_LIBRARIES}
        ${ALLEGRO5_MAIN_LIBRARIES})
else()
    target_include_directories(ds1edit_allegro INTERFACE ${ALLEGRO5_INCLUDE_DIR})
    target_link_libraries(ds1edit_allegro INTERFACE
        ${ALLEGRO5_LIB}
        ${ALLEGRO5_IMAGE_LIB}
        ${ALLEGRO5_FONT_LIB}
        ${ALLEGRO5_PRIMITIVES_LIB}
        ${ALLEGRO5_DIALOG_LIB}
        ${ALLEGRO5_TTF_LIB})
    if(ALLEGRO5_MAIN_LIB)
        target_link_libraries(ds1edit_allegro INTERFACE ${ALLEGRO5_MAIN_LIB})
    endif()
endif()

# GL itself, for the one glGetString(GL_RENDERER) call that reports which GPU
# the display actually bound. Allegro links GL for its own backend but does not
# re-export the symbol, so a caller needs it directly. OPTIONAL: a host with no
# GL development files still builds -- it just cannot name the renderer.
find_package(OpenGL)
if(OPENGL_FOUND)
    target_link_libraries(ds1edit_allegro INTERFACE OpenGL::GL)
    target_compile_definitions(ds1edit_allegro INTERFACE DS1EDIT_HAVE_GL)
endif()

# The macOS pointer, and the folder picker beside it. A library rather than a
# SOURCES entry because compat.h reaches it from code the test targets compile
# too; hanging it off ds1edit_allegro gives every one of them the symbols.
if(APPLE)
    add_library(ds1edit_mac_pointer STATIC src/mac_pointer.m src/mac_folder_picker.m)
    target_include_directories(ds1edit_mac_pointer PRIVATE
        src
        $<TARGET_PROPERTY:ds1edit_allegro,INTERFACE_INCLUDE_DIRECTORIES>)
    target_link_libraries(ds1edit_mac_pointer PUBLIC "-framework Cocoa")
    target_link_libraries(ds1edit_allegro INTERFACE ds1edit_mac_pointer)
endif()

# Source files
set(SOURCES
    src/main.c
    src/globals.c
    src/config.c
    src/error.c
    src/misc.c
    src/platform.c
    src/mac_platform.c   # self-guarded; compiles to nothing off macOS
    # cli/
    src/cli/cli.c
    # core/
    src/core/apng_writer.c
    src/core/compose_apng.c
    src/core/compose_bbox.c
    src/core/compose_blit.c
    src/core/compose_cof.c
    src/core/compose_cof_path.c
    src/core/compose_dcc_path.c
    src/core/compose_index.c
    src/core/compose_index_build.c
    src/core/compose_iter.c
    src/core/compose_iter_config.c
    src/core/compose_iter_probe.c
    src/core/compose_naming.c
    src/core/compose_palette.c
    src/core/compose_palette_index.c
    src/core/compose_presets.c
    src/core/compose_render.c
    src/core/compose_scale.c
    src/core/monstats2.c
    src/core/monstats2_build.c
    src/core/area_browser.c
    src/core/area_metadata.c
    src/core/d2install.c
    src/core/ds1.c
    src/core/ds1_save_io.c
    src/core/ds1_manager.c
    src/core/file_copy.c
    src/core/lvlprest_text.c
    src/core/game_launch.c
    src/core/map_ops.c
    src/core/mpq_build.c
    src/core/mpq_crypt.c
    src/core/mpq_write.c
    src/core/asset_export.c
    src/core/upscale.c
    src/core/dt1.c
    src/core/dt1_draw.c
    src/core/dt1_decode.c
    src/core/cof.c
    src/core/resource_load.c
    src/core/animdata.c
    src/core/animdata_math.c
    src/core/dcc.c
    src/core/dc6.c
    src/core/dc6_header.c
    src/core/export_common.c
    src/core/export_presets.c
    src/core/export_progress.c
    src/core/glob_match.c
    src/core/index_frame.c
    src/core/mpq_index.c
    src/core/mpq_index_query.c
    src/core/palette.c
    src/core/preferences.c
    src/core/project.c
    src/core/map_state.c
    src/core/rgba_cache.c
    src/core/txtread.c
    # render/
    src/render/preview.c
    src/render/gfx.c
    # editor/
    src/editor/tiles.c
    src/editor/selection_logic.c
    src/editor/objects.c
    src/editor/paths.c
    src/editor/undo.c
    # ui/
    src/ui/input.c
    src/ui/interface.c
    src/ui/selftest_verdict.c
    src/ui/dialogs.c
    src/ui/edit_window.c
    src/ui/bits_window.c
    src/ui/props_panel.c
    src/ui/props_panel_rules.c
    src/ui/tile_picker.c
    src/ui/ui_scale.c
    src/ui/project_menu.c
    src/ui/commands.c
    src/ui/menu_bar.c
    src/ui/map_dialog.c
    src/ui/fields_dialog.c
    src/ui/map_save_ui.c
    src/ui/export_type_picker.c
    src/ui/upscale_mode_picker.c
    src/ui/compose_category_picker.c
    src/ui/compose_mode_modal.c
    src/ui/compose_preset_picker.c
    src/ui/multi_select_picker.c
    src/ui/preset_picker.c
    src/ui/scope_picker.c
    src/ui/text_input_modal.c
    src/ui/win_folder_picker.c
    # mpq/
    src/mpq/Dcl_tbl.c
    src/mpq/Explode.c
    src/mpq/MpqView.c
    src/mpq/Wav_unp.c
)

# zlib (for the APNG writer's compress2/crc32; transitively a dep of
# Allegro 5's image addon, but we want it as a direct dep so calls to
# core/apng_writer.c link cleanly).
find_package(ZLIB REQUIRED)

# Main executable
add_executable(ds1edit ${SOURCES})

target_include_directories(ds1edit PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/mpq
    ${ALLEGRO5_INCLUDE_DIR}
)

# ds1edit links Allegro directly rather than through ds1edit_allegro, so the
# GL handle has to be attached here too or ds1edit_report_display_driver()
# silently compiles out its renderer probe.
#
# macOS deprecated the whole OpenGL API in 10.14 and warns on every call. It is
# still the backend Allegro uses there, so the probe is exactly as valid as the
# renderer it is asking about; silence the notice rather than let it bury the
# warnings that mean something.
if(OPENGL_FOUND)
    target_link_libraries(ds1edit PRIVATE OpenGL::GL)
    target_compile_definitions(ds1edit PRIVATE DS1EDIT_HAVE_GL)
    if(APPLE)
        target_compile_definitions(ds1edit PRIVATE GL_SILENCE_DEPRECATION)
    endif()
endif()

# Platform-specific configuration
if(WIN32)
    target_compile_definitions(ds1edit PRIVATE WIN32 USE_CONSOLE)

    target_link_libraries(ds1edit PRIVATE
        ${ALLEGRO5_LIB}
        ${ALLEGRO5_IMAGE_LIB}
        ${ALLEGRO5_FONT_LIB}
        ${ALLEGRO5_PRIMITIVES_LIB}
        ${ALLEGRO5_MAIN_LIB}
        ${ALLEGRO5_DIALOG_LIB}
        ${ALLEGRO5_TTF_LIB}
        ZLIB::ZLIB
        user32 gdi32 ole32 winmm shlwapi advapi32 comctl32 comdlg32 shell32 uuid
    )

    # Whole-program optimization for Release builds
    target_compile_options(ds1edit PRIVATE
        $<$<CONFIG:Release>:/GL>
        $<$<CONFIG:RelWithDebInfo>:/GL>
    )
    target_link_options(ds1edit PRIVATE
        $<$<CONFIG:Release>:/LTCG>
        $<$<CONFIG:RelWithDebInfo>:/LTCG>
    )
else()
    # POSIX. The WIN32 define is deliberately absent -- it is what every
    # #ifdef WIN32 in src/ keys off, so leaving it unset selects the POSIX
    # branches throughout.
    target_compile_definitions(ds1edit PRIVATE USE_CONSOLE)

    if(ALLEGRO5_FOUND)
        # pkg-config gave us full -l / -L sets for each addon.
        target_include_directories(ds1edit PRIVATE
            ${ALLEGRO5_INCLUDE_DIRS}
            ${ALLEGRO5_IMAGE_INCLUDE_DIRS}
            ${ALLEGRO5_FONT_INCLUDE_DIRS}
            ${ALLEGRO5_PRIMITIVES_INCLUDE_DIRS}
            ${ALLEGRO5_DIALOG_INCLUDE_DIRS}
            ${ALLEGRO5_TTF_INCLUDE_DIRS}
        )
        target_link_directories(ds1edit PRIVATE
            ${ALLEGRO5_LIBRARY_DIRS}
            ${ALLEGRO5_IMAGE_LIBRARY_DIRS}
            ${ALLEGRO5_FONT_LIBRARY_DIRS}
            ${ALLEGRO5_PRIMITIVES_LIBRARY_DIRS}
            ${ALLEGRO5_DIALOG_LIBRARY_DIRS}
            ${ALLEGRO5_TTF_LIBRARY_DIRS}
        )
        target_link_libraries(ds1edit PRIVATE
            ${ALLEGRO5_LIBRARIES}
            ${ALLEGRO5_IMAGE_LIBRARIES}
            ${ALLEGRO5_FONT_LIBRARIES}
            ${ALLEGRO5_PRIMITIVES_LIBRARIES}
            ${ALLEGRO5_DIALOG_LIBRARIES}
            ${ALLEGRO5_TTF_LIBRARIES}
            ${ALLEGRO5_MAIN_LIBRARIES}
            ZLIB::ZLIB
            m
        )
    else()
        target_link_libraries(ds1edit PRIVATE
            ${ALLEGRO5_LIB}
            ${ALLEGRO5_IMAGE_LIB}
            ${ALLEGRO5_FONT_LIB}
            ${ALLEGRO5_PRIMITIVES_LIB}
            ${ALLEGRO5_DIALOG_LIB}
            ${ALLEGRO5_TTF_LIB}
            ZLIB::ZLIB
            m
        )
        # Present on macOS, absent on Linux -- link only if it was found.
        if(ALLEGRO5_MAIN_LIB)
            target_link_libraries(ds1edit PRIVATE ${ALLEGRO5_MAIN_LIB})
        endif()
    endif()

    # mac_platform.c calls IOHIDCheckAccess/IOHIDRequestAccess to ask for
    # Input Monitoring, without which Allegro's mouse driver finds no mouse.
    if(APPLE)
        target_link_libraries(ds1edit PRIVATE "-framework IOKit" ds1edit_mac_pointer)
    endif()

    target_compile_options(ds1edit PRIVATE
        -Wall
        -Wextra
        -Wshadow
        # The codebase predates a lot of -W pedantry; keep the build readable
        # rather than drowning the real errors.
        -Wno-unused-but-set-variable
        -Wno-unused-result
        -Wno-format-truncation
    )
endif()

# MSVC's counterpart of -Wall -Wextra -Wshadow (C4456-C4459 are its shadowing
# warnings). Old code still warns; the Warnings workflow fails a pull request
# only on warnings on the lines it changes (scripts/ci/changed_warnings.py).
#
# C4996 asks for fopen_s/strncpy_s, which glibc and macOS don't have. Unsafe
# string calls are clang-tidy's job (.clang-tidy, insecureAPI checks).
if(MSVC)
    target_compile_options(ds1edit PRIVATE /W4)
    target_compile_definitions(ds1edit PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# Debug/Release definitions
target_compile_definitions(ds1edit PRIVATE
    $<$<CONFIG:Debug>:_DEBUG>
    $<$<CONFIG:Release>:NDEBUG>
    $<$<CONFIG:RelWithDebInfo>:NDEBUG>
)

if(USE_SOFTWARE_RENDERER)
    target_compile_definitions(ds1edit PRIVATE DS1EDIT_SOFTWARE_RENDERER)
endif()

if(DS1EDIT_PERF_LOG)
    target_compile_definitions(ds1edit PRIVATE DS1EDIT_PERF_LOG)
endif()

# Output to bin/ directory
set_target_properties(ds1edit PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/bin
    RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_SOURCE_DIR}/bin
    RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_SOURCE_DIR}/bin
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${CMAKE_SOURCE_DIR}/bin
    OUTPUT_NAME "ds1edit"
)

# Clean bin/ target — removes everything except Ds1edit.ini (user config)
add_custom_target(clean-bin
    COMMAND ${CMAKE_COMMAND} -E echo "Cleaning bin/ (preserving Ds1edit.ini)..."
    COMMAND ${CMAKE_COMMAND} -P "${CMAKE_SOURCE_DIR}/cmake/clean-bin.cmake"
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    COMMENT "Removing bin/ contents except Ds1edit.ini"
)

# The asset set the editor loads at runtime, named once so the post-build copy
# to bin/ and the install rules below cannot drift apart. They already did:
# making the copy explicit (to stop it mirroring the user's assets/tiles/ into
# bin/) dropped the area .ini files, which the install rule still had -- so
# packages worked and `ds1edit assets/act5_town.ini` from bin/ did not.
file(GLOB DS1EDIT_AREA_INIS "${CMAKE_SOURCE_DIR}/assets/*.ini")

# Copy runtime data files to bin/ at build time
add_custom_command(TARGET ds1edit POST_BUILD
    # Only the subtrees the editor loads. Copying all of assets/ also mirrors
    # assets/tiles/ -- the user's extracted game data -- into bin/ on every
    # build, which is most of why bin/ grows to several GB.
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/assets/ui" "${CMAKE_SOURCE_DIR}/bin/assets/ui"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/assets/editor" "${CMAKE_SOURCE_DIR}/bin/assets/editor"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_SOURCE_DIR}/bin/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${DS1EDIT_AREA_INIS} "${CMAKE_SOURCE_DIR}/bin/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/Ds1edit.ini.sample" "${CMAKE_SOURCE_DIR}/bin/Ds1edit.ini.sample"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/allegro5.cfg" "${CMAKE_SOURCE_DIR}/bin/allegro5.cfg"
    COMMAND ${CMAKE_COMMAND}
        -DSRC=${CMAKE_SOURCE_DIR}/Ds1edit.ini.sample
        -DDST=${CMAKE_SOURCE_DIR}/bin/Ds1edit.ini
        -P ${CMAKE_SOURCE_DIR}/cmake/copy-if-missing.cmake
    COMMENT "Copying assets to bin/"
)

# macOS: wrap the same binary in bin/ds1edit.app.
#
# The bundle is not a second build -- it is the one ds1edit executable plus an
# Info.plist. It exists because TCC identifies a bundle by its identifier and
# shows it by name, so the user can grant ds1edit.app Input Monitoring on its
# own instead of granting it to whatever terminal happens to launch the CLI
# binary (mac_platform.c has the detail).
#
# bin/ds1edit stays exactly where it was: the CLI verbs, --headless and the
# tests all still use it. The bundle chdir's to its own parent at startup, so
# both entry points read the same bin/assets and bin/Ds1edit.ini.
if(APPLE)
    set(DS1EDIT_BUNDLE "${CMAKE_SOURCE_DIR}/bin/ds1edit.app")
    configure_file(
        "${CMAKE_SOURCE_DIR}/cmake/macos/Info.plist.in"
        "${CMAKE_BINARY_DIR}/Info.plist"
        @ONLY)

    add_custom_command(TARGET ds1edit POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${DS1EDIT_BUNDLE}/Contents/MacOS"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_BINARY_DIR}/Info.plist" "${DS1EDIT_BUNDLE}/Contents/Info.plist"
        COMMAND ${CMAKE_COMMAND} -E copy
            "$<TARGET_FILE:ds1edit>" "${DS1EDIT_BUNDLE}/Contents/MacOS/ds1edit"
        # Ad-hoc signature. TCC keys a grant to the code identity, and an
        # unsigned bundle gives it nothing stable to hold on to.
        COMMAND codesign --force --sign - "${DS1EDIT_BUNDLE}"
        COMMENT "Assembling bin/ds1edit.app"
        VERBATIM)
endif()

# Copy required DLLs to output directory (vcpkg puts them next to the libs)
if(WIN32)
    get_filename_component(ALLEGRO5_BIN_DIR "${ALLEGRO5_LIB}" DIRECTORY)
    get_filename_component(ALLEGRO5_BIN_DIR "${ALLEGRO5_BIN_DIR}/../bin" ABSOLUTE)
    if(EXISTS "${ALLEGRO5_BIN_DIR}")
        file(GLOB ALLEGRO5_DLLS "${ALLEGRO5_BIN_DIR}/*.dll")
        foreach(DLL ${ALLEGRO5_DLLS})
            get_filename_component(DLL_NAME ${DLL} NAME)
            configure_file(${DLL} ${CMAKE_SOURCE_DIR}/bin/${DLL_NAME} COPYONLY)
        endforeach()
    endif()
endif()

# Unit tests
enable_testing()
add_subdirectory(test)

# ---- Packaging (CPack) ----
set(CPACK_PACKAGE_NAME "DS1Edit")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Diablo II DS1 Map Editor")
set(CPACK_PACKAGE_VENDOR "bethington")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSE")
if(WIN32)
    set(CPACK_GENERATOR "ZIP")
    set(CPACK_SYSTEM_NAME "win32")
elseif(APPLE)
    set(CPACK_GENERATOR "TGZ")
    set(CPACK_SYSTEM_NAME "macos-${CMAKE_SYSTEM_PROCESSOR}")
else()
    set(CPACK_GENERATOR "TGZ")
    set(CPACK_SYSTEM_NAME "linux-${CMAKE_SYSTEM_PROCESSOR}")
endif()

# Install rules for packaging
if(NOT WIN32)
    install(TARGETS ds1edit RUNTIME DESTINATION .)
endif()
# assets/ also holds the user's extracted game tiles (assets/tiles/, hundreds
# of MB, gitignored) and any local assets/excel/ copies. CPack does not read
# .gitignore, so a FILES_MATCHING glob over the whole tree happily sweeps both
# into the package -- a *.dt1 pattern here briefly produced a 234 MB ZIP full
# of Blizzard tiles. Name the three subtrees that should ship instead.
install(FILES ${DS1EDIT_AREA_INIS} DESTINATION assets)

install(DIRECTORY ${CMAKE_SOURCE_DIR}/assets/ui/ DESTINATION assets/ui)

install(DIRECTORY ${CMAKE_SOURCE_DIR}/assets/editor/
    DESTINATION assets/editor
    PATTERN "pal*.bin"  EXCLUDE   # extracted from the user's MPQs at runtime
    PATTERN "cmap*.bin" EXCLUDE   # computed from those palettes
    PATTERN "gamma.dat" EXCLUDE   # generated in code
    PATTERN "version"   EXCLUDE   # build stamp ds1edit_init() writes at startup
)
install(FILES ${CMAKE_SOURCE_DIR}/Ds1edit.ini.sample DESTINATION .)
install(FILES ${CMAKE_SOURCE_DIR}/LICENSE DESTINATION .)
install(FILES ${CMAKE_SOURCE_DIR}/NOTICE DESTINATION .)
install(FILES ${CMAKE_SOURCE_DIR}/README.md DESTINATION .)

# Install the runtime DLLs.
#
# History: this was a hand-maintained list plus a few globs, which silently
# missed vcpkg transitives and shipped a package that would not start. The fix
# for that globbed *.dll instead, which worked but dragged in 32 libraries the
# editor never loads -- FLAC, OpenAL, Theora, Vorbis and friends -- roughly
# 7 MB of dead weight.
#
# Let CMake walk the actual import tables instead, so the package carries the
# real closure and stays correct when the dependency set changes.
if(WIN32)
    # RUNTIME_DEPENDENCY_SET has to precede the artifact options.
    install(TARGETS ds1edit
        RUNTIME_DEPENDENCY_SET ds1edit_deps
        RUNTIME DESTINATION .)

    install(RUNTIME_DEPENDENCY_SET ds1edit_deps
        DIRECTORIES "${ALLEGRO5_BIN_DIR}"
        PRE_EXCLUDE_REGEXES  "api-ms-win-.*" "ext-ms-.*"
        POST_EXCLUDE_REGEXES ".*[Ss]ystem32.*" ".*[Ww]indows.*"
        DESTINATION .)

    # The MSVC runtime. ds1edit and every vcpkg DLL link the CRT dynamically
    # and import VCRUNTIME140.dll, which is not part of Windows -- it comes
    # from the Visual C++ Redistributable. The dependency walk above resolves
    # it to System32/SysWOW64 on a developer machine and so excludes it, which
    # is how the 2.x packages shipped without it and only started on machines
    # that already had the redistributable.
    #
    # InstallRequiredSystemLibraries finds the toolchain's own redist folder
    # for the target architecture (VC/Redist/MSVC/<ver>/x86/Microsoft.VC143.CRT
    # for this Win32 build), which is where the app-local copies are meant to
    # come from. It lists the whole C++ runtime; this is a C program, so keep
    # only vcruntime. If a C++ dependency ever joins the closure,
    # scripts/equivalence/package_check.py fails on the missing MSVCP140.dll
    # instead of the package silently depending on the host. The UCRT
    # (api-ms-win-crt-*, ucrtbase) is part of Windows 10 and later.
    if(MSVC)
        set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
        include(InstallRequiredSystemLibraries)
        set(DS1EDIT_MSVC_RUNTIME ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS})
        list(FILTER DS1EDIT_MSVC_RUNTIME INCLUDE REGEX "/vcruntime140(_1)?\\.dll$")
        if(DS1EDIT_MSVC_RUNTIME)
            message(STATUS "Packaging MSVC runtime: ${DS1EDIT_MSVC_RUNTIME}")
            install(PROGRAMS ${DS1EDIT_MSVC_RUNTIME} DESTINATION .)
        else()
            message(WARNING
                "No MSVC redistributable vcruntime140.dll found for this "
                "toolchain; a package built here will not start on a machine "
                "without the Visual C++ Redistributable.")
        endif()
    endif()
endif()

# macOS: ship the app bundle next to the CLI binary, as bin/ has it.
#
# The bundle is the entry point Input Monitoring is granted to (see the
# bundle rule above), and ds1_mac_fix_working_directory() chdir's from
# ds1edit.app/Contents/MacOS to the directory holding the bundle -- so it has
# to sit at the package root beside assets/ and Ds1edit.ini.sample. Installed
# as a plain directory copy so the ad-hoc signature codesign applied in bin/
# is carried over byte for byte; install(TARGETS) could rewrite the binary.
if(APPLE)
    install(DIRECTORY "${DS1EDIT_BUNDLE}"
        DESTINATION .
        USE_SOURCE_PERMISSIONS)
    # Leave the "._" AppleDouble twins of every file out of the .tar.gz.
    set(CPACK_POST_BUILD_SCRIPTS "${CMAKE_SOURCE_DIR}/cmake/mac_package_no_appledouble.cmake")
endif()

include(CPack)
