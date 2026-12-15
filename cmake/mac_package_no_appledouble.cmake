# CPack post-build script (macOS): rewrite each .tar.gz without AppleDouble
# entries.
#
# macOS stamps files with extended attributes -- since macOS 15 every file a
# process writes carries com.apple.provenance, which nobody can remove -- and
# the libarchive inside CMake stores a file's attributes as a "._<name>" entry
# beside it. A package built on a Mac therefore held a "._" twin of every file,
# including ds1edit.app/Contents/_CodeSignature/._CodeResources, and
# package_check rejects it as forbidden content. CI runners carry no such
# attributes, so only a package built on a real Mac showed it.
#
# COPYFILE_DISABLE does not reach CMake's libarchive, so the archive is written
# again from the same staging tree with the system tar, which can leave the
# metadata out.

if(NOT CMAKE_HOST_APPLE)
    return()
endif()

find_program(_ds1_bsdtar tar PATHS /usr/bin NO_DEFAULT_PATH)
if(NOT _ds1_bsdtar)
    message(FATAL_ERROR "mac_package_no_appledouble: /usr/bin/tar not found")
endif()

foreach(_pkg IN LISTS CPACK_PACKAGE_FILES)
    if(NOT _pkg MATCHES "\\.tar\\.gz$")
        continue()
    endif()
    get_filename_component(_name "${_pkg}" NAME)
    string(REGEX REPLACE "\\.tar\\.gz$" "" _top "${_name}")
    # CPACK_TEMPORARY_DIRECTORY is the staging root that holds <_top>/.
    set(_stage "${CPACK_TEMPORARY_DIRECTORY}")
    if(NOT IS_DIRECTORY "${_stage}/${_top}")
        get_filename_component(_stage "${CPACK_TEMPORARY_DIRECTORY}" DIRECTORY)
    endif()
    if(NOT IS_DIRECTORY "${_stage}/${_top}")
        message(FATAL_ERROR "mac_package_no_appledouble: no staging tree for ${_name} "
                            "under ${CPACK_TEMPORARY_DIRECTORY}")
    endif()

    set(_tmp "${_pkg}.tmp")
    execute_process(
        COMMAND "${_ds1_bsdtar}" --no-mac-metadata --no-xattrs --no-acls --no-fflags
                -czf "${_tmp}" -C "${_stage}" "${_top}"
        RESULT_VARIABLE _rc)
    if(NOT _rc EQUAL 0)
        file(REMOVE "${_tmp}")
        message(FATAL_ERROR "mac_package_no_appledouble: tar failed (${_rc}) for ${_name}")
    endif()
    file(RENAME "${_tmp}" "${_pkg}")
    message(STATUS "mac_package_no_appledouble: rewrote ${_name} without AppleDouble entries")
endforeach()
