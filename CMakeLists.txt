# Host build of the platform-independent DSP core plus the native unit tests.
# The Android build lives in app/src/main/cpp/CMakeLists.txt.
cmake_minimum_required(VERSION 3.22)
project(claritydsp_host LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

add_library(claritydsp_core STATIC
    app/src/main/cpp/engine/AudioEngine.cpp
    app/src/main/cpp/engine/DSPProcessor.cpp
)
target_include_directories(claritydsp_core PUBLIC app/src/main/cpp)
target_compile_options(claritydsp_core PRIVATE -Wall -Wextra -Wpedantic)
find_package(Threads REQUIRED)
target_link_libraries(claritydsp_core PUBLIC Threads::Threads)

include(FetchContent)
FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.15.0.tar.gz
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

enable_testing()
foreach(test_name test_ring_buffer test_resampler test_dsp_processor test_audio_engine)
    add_executable(${test_name} native-tests/${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE claritydsp_core GTest::gtest_main)
    target_compile_options(${test_name} PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME ${test_name} COMMAND ${test_name})
endforeach()
