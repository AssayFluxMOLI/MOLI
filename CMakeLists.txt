cmake_minimum_required(VERSION 3.22)
project(MOLI VERSION 0.1.0 DESCRIPTION "Media Orchestration & Linguistic Intelligence" LANGUAGES CXX)

if(WIN32)
  message(FATAL_ERROR "MOLI currently requires POSIX process and filesystem APIs; a Windows backend is not available yet.")
endif()

option(MOLI_BUILD_TESTS "Build MOLI engine tests" ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(MOLI_JSON_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/Core/Serialization/nlohmann-json/single_include")
add_library(moli_engine STATIC src/engine.cpp src/memory_manager.cpp src/process_runner.cpp src/ffmpeg_workers.cpp src/orbit_worker.cpp)
add_library(MOLI::Engine ALIAS moli_engine)
target_include_directories(moli_engine PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
if(EXISTS "${MOLI_JSON_INCLUDE_DIR}/nlohmann/json.hpp")
  target_include_directories(moli_engine PUBLIC $<BUILD_INTERFACE:${MOLI_JSON_INCLUDE_DIR}>)
else()
  find_package(nlohmann_json 3.2.0 CONFIG REQUIRED)
  target_link_libraries(moli_engine PUBLIC nlohmann_json::nlohmann_json)
endif()
target_compile_features(moli_engine PUBLIC cxx_std_20)

if(MOLI_BUILD_TESTS)
  enable_testing()
  foreach(test_target IN ITEMS engine_tests toolchain_integration_tests memory_manager_tests worker_registry_tests process_runner_tests ffmpeg_worker_tests orbit_worker_tests)
    set(test_executable "moli_${test_target}")
    add_executable(${test_executable} tests/${test_target}.cpp)
    target_link_libraries(${test_executable} PRIVATE MOLI::Engine)
    # Keep assert-based test checks active in Release/NDEBUG configurations.
    target_compile_options(${test_executable} PRIVATE
      $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-UNDEBUG>
      $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>)
    add_test(NAME ${test_executable} COMMAND ${test_executable})
  endforeach()
endif()
message(STATUS "MOLI ${PROJECT_VERSION}: central orchestration engine")
