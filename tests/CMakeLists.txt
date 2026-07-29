add_executable(run_tests TestSpeedyXml.cpp)
target_link_libraries(run_tests PRIVATE SpeedyXml)

# Add the test to CTest so it can be run with `ctest`
add_test(NAME SpeedyXmlTests COMMAND run_tests)

add_executable(run_dispatcher_tests TestSpeedyXmlDispatcher.cpp)
target_link_libraries(run_dispatcher_tests PRIVATE SpeedyXml)
add_test(NAME SpeedyXmlDispatcherTests COMMAND run_dispatcher_tests)