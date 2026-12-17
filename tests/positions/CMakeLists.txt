cmake_minimum_required(VERSION 3.21)

qt_standard_project_setup(REQUIRES 6.10)

set(test_source_dir "${CMAKE_SOURCE_DIR}/src/grbl/QtGrbl/JogControl")
add_executable(test_positions test_positions.cpp
    "${test_source_dir}/grblpositiontravel.cpp" "${test_source_dir}/grblpositiontravel.h"
    "${test_source_dir}/grblpositionlist.cpp" "${test_source_dir}/grblpositionlist.h"
)

target_include_directories(test_positions PRIVATE "${test_source_dir}"
    "${CMAKE_SOURCE_DIR}/src/grbl/QtGrbl/ProbeControl") # grblnumeric.h (header-only)
target_link_libraries(test_positions PRIVATE Qt6::Core Qt6::Test)

add_test(NAME positions COMMAND test_positions)
set_tests_properties(positions PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
