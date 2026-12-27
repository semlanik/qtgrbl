cmake_minimum_required(VERSION 3.21)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 COMPONENTS Core Quick QuickControls2 QuickShapes LinguistTools SerialPort Scxml Quick3D REQUIRED)

qt_standard_project_setup(REQUIRES 6.10)

qt_add_executable(qtgrbl
    main.cpp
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
        res/toolkit-48.png
        res/view-48.png
)

qt_add_resources(qtgrbl app_icon
    PREFIX "/qtgrbl"
    FILES
        res/icon/qtgrbl-16.png
        res/icon/qtgrbl-32.png
        res/icon/qtgrbl-48.png
        res/icon/qtgrbl-64.png
        res/icon/qtgrbl-128.png
        res/icon/qtgrbl-256.png
)

qt_add_library(QtGrblCommon SHARED
    grblabstractdatamodel.cpp grblabstractdatamodel.h
    qtgrblcommon.h
)

target_link_libraries(QtGrblCommon PUBLIC Qt::Core)
target_include_directories(QtGrblCommon INTERFACE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>)

add_subdirectory(BlueprintTheme)
add_subdirectory(Blueprint)
add_subdirectory(QtGrbl)

target_link_libraries(qtgrbl PRIVATE Qt::Core Qt::Quick Qt::QuickControls2 Qt::SerialPort PolicyStateMachine
    BlueprintTheme BlueprintStyle QtGrbl QtGrblCommon)

# lupdate scans the app, its QML modules and libraries; the .qm files are
# embedded under :/qtgrbl/i18n and loaded for the system locale in main.cpp.
# Run the update_translations target after changing user-visible text, and add
# a language as i18n/qtgrbl_<lang>.ts here.
qt_add_translations(TARGETS qtgrbl
    SOURCE_TARGETS qtgrbl QtGrbl BlueprintTheme BlueprintStyle QtGrblCommon PcbCam
    TS_FILES i18n/qtgrbl_en.ts i18n/qtgrbl_ru.ts i18n/qtgrbl_de.ts
    RESOURCE_PREFIX /qtgrbl/i18n
    LUPDATE_OPTIONS -no-obsolete -locations relative
)

