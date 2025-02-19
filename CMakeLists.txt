project(SpeedyXml)
cmake_minimum_required(VERSION 3.20)

set(CMAKE_CXX_STANDARD 20)

set(BUILD_BENCHMARK OFF CACHE BOOL "" )

add_library(SpeedyXml STATIC SpeedyXml.cpp)

add_executable(XmlParser_Stream_Fast XmlParser_Stream_Fast.cpp )
target_link_libraries(XmlParser_Stream_Fast PUBLIC SpeedyXml)

if(BUILD_BENCHMARK)
	find_package(expat)
	find_package(pugixml)

	add_executable(bench CmpOtherParsers.cpp )
	target_link_libraries(bench PUBLIC SpeedyXml
		expat::expat
		pugixml::pugixml
	)
endif()
