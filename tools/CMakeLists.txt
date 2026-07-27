
add_executable(CopyXml CopyXml.cpp )
target_link_libraries(CopyXml PUBLIC SpeedyXml)

add_executable(XmlParser_Stream_Fast XmlParser_Stream_Fast.cpp )
target_link_libraries(XmlParser_Stream_Fast PUBLIC SpeedyXml)
