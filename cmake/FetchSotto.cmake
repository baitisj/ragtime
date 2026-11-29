# Fetches sotto with git at the commit packaging/sotto.sh pins and builds
# libsotto into this build, as the target ragtime_sotto (libsotto.so), with
# the Codec 2 fork it links built beside it (libcodec2.so). For the Android
# app, which carries both in the APK and loads libsotto at run time
# (ragtime/voice/Sotto.h): sotto is MIT, Codec 2 LGPL-2.1, so neither is
# ever linked into Ragtime's own code (docs/ANDROID_LICENSES.md).
#
# libsotto is built as sotto's c/Makefile builds it for VARIANT=v3.8 (the
# same sources, defines and floating-point rules), since its frames must
# match every other Ragtime's. Codec 2 is built by its own CMake as an
# external project: cross-compiling, it builds its code generator for the
# build machine first, so the build machine needs a C compiler and make.
include(ExternalProject)
include(FetchContent)
enable_language(C)

# The pin, read from packaging/sotto.sh so there is only one.
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/../packaging/sotto.sh" _sotto_commit REGEX "^SOTTO_COMMIT=")
string(REGEX REPLACE "^SOTTO_COMMIT=" "" RAGTIME_SOTTO_COMMIT "${_sotto_commit}")
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/../packaging/sotto.sh" _sotto_repo REGEX "^SOTTO_REPO=")
string(REGEX REPLACE "^SOTTO_REPO=\\$\\{SOTTO_REPO:-([^}]*)\\}$" "\\1" RAGTIME_SOTTO_REPO "${_sotto_repo}")
if(NOT RAGTIME_SOTTO_COMMIT MATCHES "^[0-9a-f]+$" OR NOT RAGTIME_SOTTO_REPO MATCHES "^https://")
    message(FATAL_ERROR "Could not read sotto's pin from packaging/sotto.sh")
endif()

FetchContent_Declare(ragtime_sotto_source
    GIT_REPOSITORY ${RAGTIME_SOTTO_REPO}
    GIT_TAG ${RAGTIME_SOTTO_COMMIT})
# Populate only: sotto builds with make, and has no CMakeLists.txt.
if(POLICY CMP0169)
    cmake_policy(SET CMP0169 OLD)
endif()
FetchContent_GetProperties(ragtime_sotto_source)
if(NOT ragtime_sotto_source_POPULATED)
    FetchContent_Populate(ragtime_sotto_source)
endif()
set(_sotto ${ragtime_sotto_source_SOURCE_DIR})

# Codec 2's library only, for the same machine as this build. Where this
# build puts its libraries (the Android Gradle plugin names a folder, and
# packs what is in it), libcodec2 goes too, beside libsotto.
set(_codec2 ${CMAKE_CURRENT_BINARY_DIR}/sotto-codec2)
set(_codec2_lib ${_codec2}/src)
set(_codec2_args -DCMAKE_BUILD_TYPE=Release -DUNITTEST=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON)
if(CMAKE_LIBRARY_OUTPUT_DIRECTORY)
    set(_codec2_lib ${CMAKE_LIBRARY_OUTPUT_DIRECTORY})
    list(APPEND _codec2_args "-DCMAKE_LIBRARY_OUTPUT_DIRECTORY=${_codec2_lib}")
endif()
foreach(var CMAKE_TOOLCHAIN_FILE ANDROID_ABI ANDROID_PLATFORM ANDROID_NDK CMAKE_C_COMPILER)
    if(DEFINED ${var} AND NOT "${${var}}" STREQUAL "")
        list(APPEND _codec2_args "-D${var}=${${var}}")
    endif()
endforeach()
if(ANDROID)
    # Android 15's 16 KB pages, as Raggety's own library.
    list(APPEND _codec2_args "-DCMAKE_SHARED_LINKER_FLAGS=-Wl,-z,max-page-size=16384")
endif()
ExternalProject_Add(ragtime_codec2_build
    SOURCE_DIR ${_sotto}/codec/codec2
    BINARY_DIR ${_codec2}
    # Make, so Codec 2's own build of its code generator for the build
    # machine finds its build tool on the path.
    CMAKE_GENERATOR "Unix Makefiles"
    CMAKE_ARGS ${_codec2_args}
    BUILD_COMMAND ${CMAKE_COMMAND} --build ${_codec2} --target codec2
    INSTALL_COMMAND ""
    BUILD_BYPRODUCTS ${_codec2_lib}/libcodec2${CMAKE_SHARED_LIBRARY_SUFFIX})
add_library(ragtime_codec2 SHARED IMPORTED)
set_target_properties(ragtime_codec2 PROPERTIES
    IMPORTED_LOCATION ${_codec2_lib}/libcodec2${CMAKE_SHARED_LIBRARY_SUFFIX})
add_dependencies(ragtime_codec2 ragtime_codec2_build)

# libsotto: sotto's c/Makefile's libsotto.so for VARIANT=v3.8.
add_library(ragtime_sotto SHARED
    ${_sotto}/c/sotto.c
    ${_sotto}/c/sotto_lr.c
    ${_sotto}/c/sotto_vlr.c
    ${_sotto}/c/sotto_vlr_dec.c
    ${_sotto}/c/sotto_vlr_tables.c
    ${_sotto}/c/sotto_codebook.c
    ${_sotto}/c/sotto_hiss.c
    ${_sotto}/c/sotto_hiss_tables.c
    ${_sotto}/c/sotto_prog.c)
set_target_properties(ragtime_sotto PROPERTIES OUTPUT_NAME sotto
    C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
    C_VISIBILITY_PRESET hidden POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(ragtime_sotto PRIVATE SOTTO_V36 SOTTO_PITCH_THIRD SOTTO_V38)
# -ffp-contract=off as sotto builds it: no fused multiply-adds, so its
# frames come out as on every other machine.
target_compile_options(ragtime_sotto PRIVATE -O2 -ffp-contract=off -Wno-unused-parameter)
target_include_directories(ragtime_sotto PRIVATE ${_sotto}/c ${_sotto}/codec/codec2/src ${_codec2})
target_link_libraries(ragtime_sotto PRIVATE ragtime_codec2 m)
add_dependencies(ragtime_sotto ragtime_codec2_build)
if(ANDROID)
    target_link_options(ragtime_sotto PRIVATE "-Wl,-z,max-page-size=16384")
endif()
# Where the licences are, for the app's notices.
set(RAGTIME_SOTTO_LICENSE ${_sotto}/LICENSE)
set(RAGTIME_CODEC2_LICENSE ${_sotto}/codec/codec2/COPYING)
