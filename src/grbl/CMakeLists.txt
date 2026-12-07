cmake_minimum_required(VERSION 3.21)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 COMPONENTS Core Quick QuickControls2 QuickShapes LinguistTools SerialPort Scxml Quick3D REQUIRED)

qt_standard_project_setup(REQUIRES 6.10)

set(ts_files qtgrbl_en_US.ts)

qt_add_executable(qtgrbl
    main.cpp
    grblremotemessagebuffer.cpp grblremotemessagebuffer.h
    qmlsingletonebase.h
)

qt_add_resources(qtgrbl fonts
    PREFIX "/qtgrbl"
    FILES
        fonts/DSEG14.ttf
        fonts/IBMPlexMono-Regular.ttf
        fonts/IBMPlexMono-Medium.ttf
        fonts/IBMPlexMono-SemiBold.ttf
        fonts/ArchitectsDaughter-Regular.ttf
)

qt_add_resources(qtgrbl res
    PREFIX "/qtgrbl"
    FILES
        res/services-48.png
        res/reload-48.png
        res/arrow-right-48.png
        res/arrow-left-48.png
        res/jog-left-48.png
        res/jog-right-48.png
        res/jog-up-48.png
        res/jog-down-48.png
        res/x-y-axis-48.png
        res/z-axis-48.png
        res/z-probe-48.png
)

qt_add_library(QtGrblCommon SHARED
    universallistmodel.cpp universallistmodel.h
    universallistmodelbase.cpp
    grblabstractdatamodel.cpp grblabstractdatamodel.h
    qtgrblcommon.h
    qtgrblcommon.cpp
)

target_link_libraries(QtGrblCommon PUBLIC Qt::Core)
target_include_directories(QtGrblCommon INTERFACE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>)

add_subdirectory(BlueprintTheme)
add_subdirectory(Blueprint)
add_subdirectory(QtGrbl)

target_link_libraries(qtgrbl PRIVATE Qt::Core Qt::Quick Qt::QuickControls2 Qt::SerialPort PolicyStateMachine
    BlueprintTheme BlueprintStyle QtGrbl QtGrblCommon)

qt_create_translation(QM_FILES ${CMAKE_SOURCE_DIR} ${ts_files})

