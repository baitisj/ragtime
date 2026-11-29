cmake_minimum_required(VERSION 3.16)
project(RagtimeSotto LANGUAGES C)
if(NOT APPLE)
    message(FATAL_ERROR "This build produces macOS voice codecs")
endif()
if(NOT EXISTS "${SOTTO_SOURCE}/c/sotto.c")
    message(FATAL_ERROR "Set SOTTO_SOURCE to the pinned sotto checkout")
endif()

# Match the pinned Makefile's v3.8 floating-point variant and tables.
# libsotto needs only libm: its sinusoidal core (sotto_model, sotto_nlp) and
# kiss_fft (BSD-3) are built in. Ragtime loads it at run time.
set(sources sotto sotto_lr sotto_vlr sotto_vlr_dec sotto_vlr_tables
    sotto_codebook sotto_hiss sotto_hiss_tables sotto_model sotto_nlp
    kissfft/kiss_fft kissfft/kiss_fftr)
list(TRANSFORM sources PREPEND "${SOTTO_SOURCE}/c/")
list(TRANSFORM sources APPEND ".c")
add_library(sotto SHARED ${sources})
set_target_properties(sotto PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED YES
    C_VISIBILITY_PRESET hidden VERSION 0.1.0 SOVERSION 0)
target_compile_definitions(sotto PRIVATE SOTTO_V36 SOTTO_PITCH_THIRD SOTTO_V38)
target_compile_options(sotto PRIVATE -ffp-contract=off)
target_include_directories(sotto PRIVATE "${SOTTO_SOURCE}/c")
target_link_libraries(sotto PRIVATE m)
set_target_properties(sotto PROPERTIES MACOSX_RPATH YES
    INSTALL_NAME_DIR "@rpath" BUILD_WITH_INSTALL_NAME_DIR YES
    INSTALL_RPATH "@loader_path" BUILD_WITH_INSTALL_RPATH YES)
install(TARGETS sotto LIBRARY DESTINATION .)
install(FILES "${SOTTO_SOURCE}/LICENSE" DESTINATION licences RENAME sotto.txt)
install(FILES "${SOTTO_SOURCE}/c/kissfft/COPYING" DESTINATION licences RENAME kissfft.txt)
