# Copyright 2026 MusicAdept
# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.16)
project(metronome_core LANGUAGES CXX)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  set(METRONOME_CORE_TOP_LEVEL ON)
else()
  set(METRONOME_CORE_TOP_LEVEL OFF)
endif()
option(METRONOME_CORE_BUILD_TESTS "Build the regression tests" ${METRONOME_CORE_TOP_LEVEL})
option(METRONOME_CORE_BUILD_EXAMPLES "Build the native example" ${METRONOME_CORE_TOP_LEVEL})

# Single-config generators: default to an optimized build. Multi-config generators
# (Visual Studio, Xcode) choose at build time with --config.
get_property(is_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(METRONOME_CORE_TOP_LEVEL AND NOT is_multi_config AND NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
  set(metronome_core_warnings /W3 /utf-8)
else()
  set(metronome_core_warnings -Wall -Wextra)
endif()

add_library(metronome_core STATIC src/metronome_core.cpp include/metronome_core.h)
target_include_directories(metronome_core PUBLIC include)
target_compile_features(metronome_core PUBLIC cxx_std_17)
target_compile_options(metronome_core PRIVATE ${metronome_core_warnings})
if(MSVC)
  target_compile_definitions(metronome_core PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

if(METRONOME_CORE_BUILD_TESTS OR METRONOME_CORE_BUILD_EXAMPLES)
  enable_testing()
endif()

if(METRONOME_CORE_BUILD_TESTS)
  # The earlier implementation has the same C symbols. They are renamed here so that both can be
  # linked into one test program and compared sample for sample.
  add_library(metronome_core_legacy OBJECT test/legacy/legacy_metronome_core.cpp)
  target_compile_features(metronome_core_legacy PRIVATE cxx_std_17)
  target_compile_options(metronome_core_legacy PRIVATE ${metronome_core_warnings})
  target_compile_definitions(metronome_core_legacy PRIVATE
    MetronomeCore=LegacyCore
    metronome_core_create=legacy_create
    metronome_core_destroy=legacy_destroy
    metronome_core_set_sound=legacy_set_sound
    metronome_core_start=legacy_start
    metronome_core_next_beat_frames=legacy_next_beat_frames
    metronome_core_render=legacy_render
    metronome_core_render_s16=legacy_render_s16)

  add_executable(metronome_core_test test/metronome_core_test.cpp $<TARGET_OBJECTS:metronome_core_legacy>)
  target_link_libraries(metronome_core_test PRIVATE metronome_core)
  target_compile_options(metronome_core_test PRIVATE ${metronome_core_warnings})
  if(MSVC)
    target_compile_definitions(metronome_core_test PRIVATE _CRT_SECURE_NO_WARNINGS)
  endif()
  add_test(NAME regression COMMAND metronome_core_test)
endif()

if(METRONOME_CORE_BUILD_EXAMPLES)
  add_executable(render_wav examples/render_wav/main.cpp)
  target_link_libraries(render_wav PRIVATE metronome_core)
  # Runs the example (it fails unless 441000 frames were written), then checks the file itself.
  add_test(NAME render_wav COMMAND ${CMAKE_COMMAND}
    -DEXE=$<TARGET_FILE:render_wav> -DDIR=${CMAKE_CURRENT_BINARY_DIR}/render_wav_test
    -P ${CMAKE_CURRENT_SOURCE_DIR}/examples/render_wav/check_output.cmake)
endif()
