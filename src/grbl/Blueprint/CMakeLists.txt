cmake_minimum_required(VERSION 3.21)

# "Blueprint" Qt Quick Controls style: white ink on blueprint paper. Controls
# it does not define fall back to the Basic style (IMPORTS below).
qt_add_qml_module(BlueprintStyle
    URI Blueprint
    VERSION 1.0
    QML_FILES
        ButtonFrame.qml
        Button.qml
        ToolButton.qml
        RoundButton.qml
        ToolTip.qml
        ToolBar.qml
        Label.qml
        TextField.qml
        ComboBox.qml
        Switch.qml
        CheckBox.qml
        ProgressBar.qml
        Popup.qml
        ScrollBar.qml
    IMPORTS
        QtQuick.Controls.Basic
        BlueprintTheme
    OUTPUT_DIRECTORY
        ${CMAKE_BINARY_DIR}/src/grbl/Blueprint
)

target_link_libraries(BlueprintStyle PRIVATE Qt::Quick Qt::QuickControls2 Qt::QuickShapes BlueprintTheme)
