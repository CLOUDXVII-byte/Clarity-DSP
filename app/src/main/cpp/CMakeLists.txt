cmake_minimum_required(VERSION 3.22.1)
project(claritydsp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Oboe is consumed as a Prefab package published by com.google.oboe:oboe.
find_package(oboe CONFIG REQUIRED)

add_library(claritydsp SHARED
    engine/AudioEngine.cpp
    engine/DSPProcessor.cpp
    engine/OboeSink.cpp
    jni/NativeBridge.cpp
)

target_include_directories(claritydsp PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(claritydsp PRIVATE oboe::oboe android log)
target_compile_options(claritydsp PRIVATE -Wall -Wextra -Wpedantic)
