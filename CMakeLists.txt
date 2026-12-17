cmake_minimum_required(VERSION 3.22)
# Optimised unless asked otherwise: without a build type the compilers don't optimise at all, and
# the browser build runs 5-6× slower than CI's (whose Release build is what the Pages preview plays).
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
project(piano LANGUAGES C CXX)   # C (and OBJC/OBJCXX on macOS) for the plugin build
if(APPLE)
  enable_language(OBJC OBJCXX)
endif()

add_subdirectory(synthkit)
include(CTest)

synthkit_add_synth(piano SOURCES src/Synth.cpp)

# The partial bank is written to vectorise: let the browser build use WebAssembly SIMD
# (every current browser has it).
if(SYNTHKIT_WASM)
  target_compile_options(piano_synth PRIVATE -msimd128)
endif()
