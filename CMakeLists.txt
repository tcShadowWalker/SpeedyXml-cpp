project(SpeedyXml)
cmake_minimum_required(VERSION 3.20)

set(CMAKE_CXX_STANDARD 20)

set(BUILD_BENCHMARK OFF CACHE BOOL "" )
option(BUILD_TESTS "Build the testing suite" ON)
option(BUILD_TOOLS "Build local testing tools" OFF)
option(BUILD_EXAMPLES "Build example programs" OFF)

add_library(SpeedyXml STATIC src/SpeedyXml.cpp src/SpeedyXmlDispatcher.cpp)
target_include_directories(SpeedyXml PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

if(BUILD_TOOLS)
	add_subdirectory(tools)
endif()

if(BUILD_EXAMPLES)
	add_subdirectory(examples)
endif()

if(BUILD_BENCHMARK)
	include(${CMAKE_CURRENT_SOURCE_DIR}/tools/benchmark.cmake)
endif()

# --- Testing ---
if(BUILD_TESTS)
    enable_testing()
	add_subdirectory(tests)
endif()
