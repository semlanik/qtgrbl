cmake_minimum_required(VERSION 3.21)

qt_standard_project_setup(REQUIRES 6.10)

# The travel plan holds JogRequests, compared as GrblParsers::formatJog() writes them: the
# parsers need the dialects, so link the library rather than compiling its sources one by one.
add_executable(test_positions test_positions.cpp)
target_include_directories(test_positions PRIVATE
    "${CMAKE_SOURCE_DIR}/src/grbl/QtGrbl/JogControl"
    "${CMAKE_SOURCE_DIR}/src/grbl/QtGrbl/ProbeControl"
    "${CMAKE_SOURCE_DIR}/src/grbl/QtGrbl/machine")
target_link_libraries(test_positions PRIVATE QtGrbl QtGrblCommon Qt6::Core Qt6::Test)

add_test(NAME positions COMMAND test_positions)
set_tests_properties(positions PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
