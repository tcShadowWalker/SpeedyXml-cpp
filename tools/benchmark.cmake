# The bench comparison tool (CmpOtherParsers.cpp). Included by CMakeLists.txt when BUILD_BENCHMARK is set.
# All external parsers are optional: bench compiles in and runs whatever is installed.

add_executable(bench ${CMAKE_CURRENT_LIST_DIR}/CmpOtherParsers.cpp ) # LIST_DIR: source sits next to this included file
target_link_libraries(bench PUBLIC SpeedyXml)

find_package(expat)
if(expat_FOUND)
	target_compile_definitions(bench PRIVATE HAVE_EXPAT)
	target_link_libraries(bench PUBLIC expat::expat)
endif()
find_package(pugixml)
if(pugixml_FOUND)
	target_compile_definitions(bench PRIVATE HAVE_PUGIXML)
	target_link_libraries(bench PUBLIC pugixml::pugixml)
endif()
find_package(LibXml2)
if(LibXml2_FOUND)
	target_compile_definitions(bench PRIVATE HAVE_LIBXML2)
	target_link_libraries(bench PUBLIC LibXml2::LibXml2)
endif()
include(CheckIncludeFileCXX)
check_include_file_cxx("rapidxml/rapidxml.hpp" HAVE_RAPIDXML_HEADER) # Header-only, no cmake package
if(HAVE_RAPIDXML_HEADER)
	target_compile_definitions(bench PRIVATE HAVE_RAPIDXML)
endif()
