cmake_minimum_required(VERSION 3.22)
project(ragtime_android LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
foreach(feature APP TESTS HAMLIB PIPEWIRE HEIF RNNOISE BUILD_SOTTO)
    set(RAGTIME_${feature} OFF CACHE BOOL "Not in the Android app" FORCE)
endforeach()
# Inline pictures: JPEG 2000 through OpenJPEG, fetched with git and built
# in, and Cool-chic, which needs no library. Android itself reads the
# pictures an operator picks (JPEG, PNG, WebP, HEIF...), so no libwebp and
# no libheif.
set(RAGTIME_PICTURES ON CACHE BOOL "Inline pictures" FORCE)
set(RAGTIME_FETCH_OPENJPEG ON CACHE BOOL "OpenJPEG alone, built in" FORCE)
get_filename_component(RAGTIME_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)
add_subdirectory("${RAGTIME_ROOT}" ragtime)
# Demo mode's net is the bench's fake data2g-host (tests/FakeHost.*, POSIX
# sockets on loopback) with made-up stations on it: no modem and no radio.
# The engines behind the snapshot are core's client::Station.
add_library(ragtime_jni SHARED Jni.cpp "${RAGTIME_ROOT}/platform/android/AndroidPictures.cpp"
    "${RAGTIME_ROOT}/platform/android/DemoAir.cpp" "${RAGTIME_ROOT}/tests/FakeHost.cpp")
target_include_directories(ragtime_jni PRIVATE "${RAGTIME_ROOT}/platform/android" "${RAGTIME_ROOT}/tests")
target_link_libraries(ragtime_jni PRIVATE ragtime_core ragtime_image ragtime_audio)
ragtime_warnings(ragtime_jni)
target_link_options(ragtime_jni PRIVATE "-Wl,-z,max-page-size=16384")
# Voice messages: libsotto (MIT) and the Codec 2 fork it links (LGPL-2.1),
# built from sotto's pinned commit as two libraries of their own beside
# libragtime_jni in the APK. ragtime_jni never links them: voice::Sotto
# opens libsotto.so at run time, so Codec 2 stays a library an operator
# can swap (docs/ANDROID_LICENSES.md).
include("${RAGTIME_ROOT}/cmake/FetchSotto.cmake")
# The app shows the two licences from checked-in copies (its assets are
# packed before this build runs): they must be the fetched ones.
foreach(pair "${RAGTIME_SOTTO_LICENSE}=sotto-mit.txt" "${RAGTIME_CODEC2_LICENSE}=codec2-lgpl-2.1.txt")
    string(REPLACE "=" ";" pair "${pair}")
    list(GET pair 0 fetched)
    list(GET pair 1 asset)
    file(SHA256 "${fetched}" fetched_hash)
    file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/../assets/licenses/${asset}" asset_hash)
    if(NOT fetched_hash STREQUAL asset_hash)
        message(FATAL_ERROR "android/app/src/main/assets/licenses/${asset} differs from ${fetched}: copy it over")
    endif()
endforeach()
