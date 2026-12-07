cmake_minimum_required(VERSION 3.21)

find_package(Qt6 COMPONENTS Core Test Qml REQUIRED)

qt_standard_project_setup(REQUIRES 6.10)

add_subdirectory(probecontroller)
add_subdirectory(compensation)
add_subdirectory(probeview)
add_subdirectory(statemachine)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_subdirectory(transport)
endif()
