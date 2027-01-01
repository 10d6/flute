cmake_minimum_required(VERSION 3.22)
project(flute LANGUAGES C CXX)   # C (and OBJC/OBJCXX on macOS) for the plugin build
if(APPLE)
  enable_language(OBJC OBJCXX)
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)   # without one nothing is optimised
endif()
# The browser: WebAssembly SIMD (Chrome, Edge, Firefox; Safari from 16.4), for src/model/Simd.h.
set(SYNTHKIT_WASM_SIMD ON)
add_subdirectory(synthkit)
include(CTest)

synthkit_add_synth(flute SOURCES src/Synth.cpp src/model/Flute.cpp src/model/Jet.cpp)

# Tests of the model on its own (native only)
if(NOT SYNTHKIT_WASM AND NOT SYNTHKIT_PLUGIN)
  add_executable(flute_tables_test tests/tables_test.cpp)
  target_compile_features(flute_tables_test PRIVATE cxx_std_20)
  add_test(NAME flute_tables COMMAND flute_tables_test "${CMAKE_CURRENT_SOURCE_DIR}")
  add_executable(flute_model_test tests/model_test.cpp src/model/Flute.cpp src/model/Jet.cpp)
  target_compile_features(flute_model_test PRIVATE cxx_std_20)
  add_test(NAME flute_model COMMAND flute_model_test "${CMAKE_CURRENT_SOURCE_DIR}")
  add_executable(flute_play tools/play.cpp src/model/Flute.cpp src/model/Jet.cpp)   # the model on its own
  target_compile_features(flute_play PRIVATE cxx_std_20)
endif()
