cmake_minimum_required(VERSION 3.21)

# Colors, fonts and drawing primitives shared by the Blueprint controls style
# and the application's own views. Kept apart from the style module so views
# can import the theme without overriding QtQuick.Controls types.
set_source_files_properties(Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(BlueprintTheme
    URI BlueprintTheme
    VERSION 1.0
    QML_FILES
        Theme.qml
        DashedRect.qml
        BlueprintSection.qml
        BlueprintPaper.qml
        BlueprintPanel.qml
    SOURCES
        blueprintgrid.cpp blueprintgrid.h
    OUTPUT_DIRECTORY
        ${CMAKE_BINARY_DIR}/src/grbl/BlueprintTheme
)

target_link_libraries(BlueprintTheme PRIVATE Qt::Quick Qt::QuickShapes)
