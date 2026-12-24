cmake_minimum_required(VERSION 3.22)

project(DirectorXVision
    VERSION 0.1.0
    DESCRIPTION "AssayFlux Director-X Vision native video AI platform"
    LANGUAGES CXX
)

option(DXV_BUILD_TESTS "Build Director-X Vision tests" ON)
option(DXV_ENABLE_FFMPEG "Enable FFmpeg adapter when implemented" OFF)
option(DXV_ENABLE_OPENCV "Enable OpenCV adapter when implemented" OFF)
option(DXV_ENABLE_ONNXRUNTIME "Enable ONNX Runtime adapter when implemented" OFF)
option(DXV_ENABLE_WHISPER_CPP "Enable whisper.cpp adapter when implemented" OFF)
option(DXV_ENABLE_MEDIAPIPE "Enable MediaPipe adapter when implemented" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(dxv_core INTERFACE)
add_library(DirectorXVision::Core ALIAS dxv_core)

target_include_directories(dxv_core INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_compile_features(dxv_core INTERFACE cxx_std_20)

if(DXV_BUILD_TESTS)
    enable_testing()
    message(STATUS "Tests enabled; test targets will be added with implementation.")
endif()

message(STATUS "Director-X Vision ${PROJECT_VERSION}")
message(STATUS "Foundation adapters remain disabled until pinned and audited.")
