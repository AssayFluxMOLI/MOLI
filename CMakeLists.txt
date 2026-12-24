cmake_minimum_required(VERSION 3.22)
project(MOLI VERSION 0.1.0 DESCRIPTION "Media Orchestration & Linguistic Intelligence" LANGUAGES CXX)

option(MOLI_BUILD_TESTS "Build MOLI engine tests" ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(MOLI_JSON_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/upstream/MOLI 12 - NLOHMANN-JSON/single_include")
add_library(moli_engine STATIC src/engine.cpp src/memory_manager.cpp)
add_library(MOLI::Engine ALIAS moli_engine)
target_include_directories(moli_engine PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<BUILD_INTERFACE:${MOLI_JSON_INCLUDE_DIR}>
  $<INSTALL_INTERFACE:include>)
target_compile_features(moli_engine PUBLIC cxx_std_20)

if(MOLI_BUILD_TESTS)
  enable_testing()
  add_executable(moli_engine_tests tests/engine_tests.cpp)
  target_link_libraries(moli_engine_tests PRIVATE MOLI::Engine)
  add_test(NAME moli_engine_tests COMMAND moli_engine_tests)

  add_executable(moli_toolchain_integration_tests tests/toolchain_integration_tests.cpp)
  target_link_libraries(moli_toolchain_integration_tests PRIVATE MOLI::Engine)
  add_test(NAME moli_toolchain_integration_tests COMMAND moli_toolchain_integration_tests)

  add_executable(moli_memory_manager_tests tests/memory_manager_tests.cpp)
  target_link_libraries(moli_memory_manager_tests PRIVATE MOLI::Engine)
  add_test(NAME moli_memory_manager_tests COMMAND moli_memory_manager_tests)
endif()

message(STATUS "MOLI ${PROJECT_VERSION}: central orchestration engine")
