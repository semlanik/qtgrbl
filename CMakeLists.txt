cmake_minimum_required(VERSION 3.21)

project(qtgrbl LANGUAGES CXX)

include(CTest)

add_subdirectory(src/policystatemachine)
add_subdirectory(src/grbl)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
