cmake_minimum_required(VERSION 3.21)

project(PcbCam LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 COMPONENTS Core REQUIRED)

qt_standard_project_setup(REQUIRES 6.10)

# Gerber/Excellon to G-code; no QML, serial port or machine access.
qt_add_library(PcbCam STATIC
    pcbjob.cpp pcbjob.h
    optionfields.cpp optionfields.h
    options.cpp
    geometry.cpp geometry.h
    parseerror.h
    macroexpression.cpp macroexpression.h
    aperture.cpp aperture.h
    aperturemacro.cpp
    gerberlexer.cpp gerberlexer.h
    gerberdrawing.cpp gerberdrawing.h
    gerberparser.cpp gerberparser.h
    excellonparser.cpp excellonparser.h
    boardoutline.cpp boardoutline.h
    toolpaths.h
    translation.h
    ordering.cpp
    isolation.cpp
    narrowgaps.cpp
    outlinecut.cpp
    outlinetabs.cpp outlinetabs.h
    gcodewriter.cpp gcodewriter.h
)
set_target_properties(PcbCam PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(PcbCam PUBLIC Qt6::Core PRIVATE Clipper2)
# The command-line tool.
qt_add_executable(qtgrbl-pcb cli/main.cpp)
target_link_libraries(qtgrbl-pcb PRIVATE PcbCam)

target_include_directories(PcbCam PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>)
