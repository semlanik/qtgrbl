cmake_minimum_required(VERSION 3.21)

find_package(Qt6 COMPONENTS Core Test Qml REQUIRED)

qt_standard_project_setup(REQUIRES 6.10)

add_subdirectory(probecontroller)
add_subdirectory(compensation)
add_subdirectory(probeview)
add_subdirectory(statemachine)
add_subdirectory(console)
add_subdirectory(jobfile)
add_subdirectory(positions)
add_subdirectory(response)
add_subdirectory(backend)
add_subdirectory(dialect)
add_subdirectory(jobrules)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_subdirectory(transport)
    # Local regression tests for the code review; not in the repository.
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/review/CMakeLists.txt)
        add_subdirectory(review)
    endif()
endif()
