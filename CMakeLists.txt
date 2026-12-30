cmake_minimum_required(VERSION 3.22)
project(flute LANGUAGES C CXX)   # C (and OBJC/OBJCXX on macOS) for the plugin build
if(APPLE)
  enable_language(OBJC OBJCXX)
endif()

add_subdirectory(synthkit)
include(CTest)

synthkit_add_synth(flute SOURCES src/Synth.cpp)

# Tests of the model on its own (native only)
if(NOT SYNTHKIT_WASM AND NOT SYNTHKIT_PLUGIN)
  add_executable(flute_tables_test tests/tables_test.cpp)
  target_compile_features(flute_tables_test PRIVATE cxx_std_20)
  add_test(NAME flute_tables COMMAND flute_tables_test "${CMAKE_CURRENT_SOURCE_DIR}")
endif()
