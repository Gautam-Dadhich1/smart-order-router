cmake_minimum_required(VERSION 3.20)
project(smart_order_router LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
add_compile_options(-Wall -Wextra -Wpedantic)

find_package(Boost 1.81 REQUIRED CONFIG COMPONENTS json)
find_package(OpenSSL REQUIRED)
find_package(Threads REQUIRED)

add_library(sor INTERFACE)
target_include_directories(sor INTERFACE include)

add_library(sor_feeds src/feeds.cpp)
target_link_libraries(sor_feeds PUBLIC sor Boost::json)

add_executable(sor_live apps/live.cpp)
target_link_libraries(sor_live PRIVATE sor_feeds OpenSSL::SSL OpenSSL::Crypto Threads::Threads)

include(CTest)
if(BUILD_TESTING)
  find_package(GTest REQUIRED)
  include(GoogleTest)
  add_executable(sor_tests tests/router_test.cpp tests/feeds_test.cpp)
  target_link_libraries(sor_tests PRIVATE sor_feeds GTest::gtest_main)
  gtest_discover_tests(sor_tests)
endif()

add_executable(sor_bench bench/bench.cpp)
target_link_libraries(sor_bench PRIVATE sor)
