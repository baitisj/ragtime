# Fetches sotto with git at the commit packaging/sotto.sh pins and builds
# libsotto into this build, as the target ragtime_sotto (libsotto.so). For
# the Android app, which carries it in the APK and loads it at run time
# (ragtime/voice/Sotto.h), as the desktop does. sotto is MIT, with kiss_fft
# (BSD-3) built in, and needs only libm (docs/ANDROID_LICENSES.md).
#
# libsotto is built as sotto's c/Makefile builds it for VARIANT=v3.8 (the
# same sources, defines and floating-point rules), since its frames must
# match every other Ragtime's.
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
    ${_sotto}/c/sotto_prog.c
    ${_sotto}/c/sotto_model.c
    ${_sotto}/c/sotto_nlp.c
    ${_sotto}/c/kissfft/kiss_fft.c
    ${_sotto}/c/kissfft/kiss_fftr.c)
set_target_properties(ragtime_sotto PROPERTIES OUTPUT_NAME sotto
    C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
    C_VISIBILITY_PRESET hidden POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(ragtime_sotto PRIVATE SOTTO_V36 SOTTO_PITCH_THIRD SOTTO_V38)
# -ffp-contract=off as sotto builds it: no fused multiply-adds, so its
# frames come out as on every other machine.
target_compile_options(ragtime_sotto PRIVATE -O2 -ffp-contract=off -Wno-unused-parameter)
target_include_directories(ragtime_sotto PRIVATE ${_sotto}/c)
target_link_libraries(ragtime_sotto PRIVATE m)
if(ANDROID)
    target_link_options(ragtime_sotto PRIVATE "-Wl,-z,max-page-size=16384")
endif()
# Where the licences are, for the app's notices.
set(RAGTIME_SOTTO_LICENSE ${_sotto}/LICENSE)
set(RAGTIME_KISSFFT_LICENSE ${_sotto}/c/kissfft/COPYING)
