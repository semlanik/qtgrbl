cmake_minimum_required(VERSION 3.21)

qt_standard_project_setup(REQUIRES 6.10)

find_package(Qt6 COMPONENTS Qml REQUIRED)

set(test_source_dir "${CMAKE_SOURCE_DIR}/src/grbl/QtGrbl/ProbeControl")
add_executable(test_probecontroller test_probecontroller.cpp
    "${test_source_dir}/grblheightmap.cpp" "${test_source_dir}/grblheightmap.h"
    "${test_source_dir}/grblheightmapstore.cpp" "${test_source_dir}/grblheightmapstore.h"
    "${test_source_dir}/grblprobecontroller.cpp" "${test_source_dir}/grblprobecontroller.h"
    "${test_source_dir}/grblprobefit.cpp" "${test_source_dir}/grblprobefit.h"
    "${test_source_dir}/grblprobesession.cpp" "${test_source_dir}/grblprobesession.h"
    "${CMAKE_SOURCE_DIR}/src/grbl/QtGrbl/machine/probesession.h"
    "${test_source_dir}/grblmachinesnapshot.cpp" "${test_source_dir}/grblmachinesnapshot.h"
    # The snapshot reads settings with the backend's parser.
    "${CMAKE_SOURCE_DIR}/src/grbl/QtGrbl/machine/grblparsers.cpp"
    "${CMAKE_SOURCE_DIR}/src/grbl/QtGrbl/machine/grblparsers.h"
)

target_include_directories(test_probecontroller PRIVATE "${test_source_dir}"
    "${CMAKE_SOURCE_DIR}/src/grbl/QtGrbl") # grblresponse.h (header-only)
target_link_libraries(test_probecontroller PRIVATE QtGrblCommon Qt6::Qml Qt6::Test)

add_test(NAME probecontroller COMMAND test_probecontroller)
set_tests_properties(probecontroller PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_probefit test_probefit.cpp)
target_link_libraries(test_probefit PRIVATE QtGrbl QtGrblCommon Qt6::Qml Qt6::Test)
add_test(NAME probefit COMMAND test_probefit)
