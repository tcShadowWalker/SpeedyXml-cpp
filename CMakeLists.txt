project(SpeedyXml)
cmake_minimum_required(VERSION 3.20)

set(CMAKE_CXX_STANDARD 20)

set(BUILD_BENCHMARK OFF CACHE BOOL "" )
option(BUILD_TESTS "Build the testing suite" ON)

add_library(SpeedyXml STATIC src/SpeedyXml.cpp)
target_include_directories(SpeedyXml PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

add_executable(XmlParser_Stream_Fast XmlParser_Stream_Fast.cpp )
target_link_libraries(XmlParser_Stream_Fast PUBLIC SpeedyXml)

add_subdirectory(tools)

if(BUILD_BENCHMARK)
	find_package(expat)
	find_package(pugixml)
	find_package(LibXml2) # Optional: compiled in when present, run with 'bench --libxml2'

	add_executable(bench CmpOtherParsers.cpp )
	target_link_libraries(bench PUBLIC SpeedyXml
		expat::expat
		pugixml::pugixml
	)
	if(LibXml2_FOUND)
		target_compile_definitions(bench PRIVATE HAVE_LIBXML2)
		target_link_libraries(bench PUBLIC LibXml2::LibXml2)
	endif()
endif()

# --- Testing ---
if(BUILD_TESTS)
    enable_testing()
	add_subdirectory(tests)
endif()
