cmake_minimum_required(VERSION 3.21)

qt_add_qml_module(QtGrbl
    URI QtGrbl
    VERSION 1.0
    QML_FILES
        GrblStateMachine/GrblStateMachine.qml
        JogControl/ButtonJog.qml
        JogControl/JogTextInput.qml
        JogControl/PositionsView.qml
        JobControl/JobView.qml
        JobControl/JobFileDialog.qml
        JobControl/JobRecoveryDialog.qml
        GCodeStateView.qml
        OperationView.qml
        ConsoleOutput.qml
        Main.qml
        GrblStatusView.qml
        SideToolbar.qml
        ToolsSection.qml
        BookmarkTab.qml
        ThemeSelector.qml
        LanguageSelector.qml
        WindowControls.qml
        DigitalNumberDisplay.qml
        GCodeStateItem.qml
        GrblStatusIndicator.qml
        GrblPopup.qml
        GrblMessagePopup.qml
        Settings/GrblSettingsView.qml
        Settings/SettingIntView.qml
        Settings/SettingUnitView.qml
        Settings/SettingFloatView.qml
        Settings/SettingBoolView.qml
        ProbeControl/ProbeView.qml
        ProbeControl/ProbeDialog.qml
        PcbImport/PcbImportDialog.qml
        Toolkit/ToolDrawing.qml
        Toolkit/ToolkitDialog.qml
        WorkEnvelopeView.qml
        Duration.js
    SOURCES
        JogControl/grbljogcontroller.cpp JogControl/grbljogcontroller.h
        JogControl/grblmachinereference.h
        JogControl/grbljogsequencer.cpp JogControl/grbljogsequencer.h
        JogControl/grblpositiontravel.cpp JogControl/grblpositiontravel.h
        JogControl/grblpositionlist.cpp JogControl/grblpositionlist.h
        JobControl/grblgcodestatistics.cpp JobControl/grblgcodestatistics.h
        JobControl/grbljobfile.cpp JobControl/grbljobfile.h
        JobControl/grbljobcheckpoint.cpp JobControl/grbljobcheckpoint.h
        JobControl/grbljobrecovery.cpp JobControl/grbljobrecovery.h
        JobControl/grbljobresume.cpp JobControl/grbljobresume.h
        grblserial.cpp grblserial.h
        grblconnection.cpp grblconnection.h
        grblresponse.h
        grblpositiontracker.cpp grblpositiontracker.h
        grblgcodestate.cpp grblgcodestate.h
        grblconsolerecord.h
        grblstatus.cpp grblstatus.h
        grblengine.cpp grblengine.h
        grblactivity.h
        grblconsole.cpp grblconsole.h
        grblsettingsmodel.h grblsettingsmodel.cpp
        grblerrorcodemapper.h grblerrorcodemapper.cpp
        grblalarmcodemapper.h grblalarmcodemapper.cpp
        grbllanguage.h grbllanguage.cpp
        digitalnumberdisplay.h digitalnumberdisplay.cpp
        ProbeControl/grblprobecontroller.cpp ProbeControl/grblprobecontroller.h
        ProbeControl/grblprobesession.cpp ProbeControl/grblprobesession.h
        ProbeControl/grblnumeric.h
        ProbeControl/grblmachinesnapshot.cpp ProbeControl/grblmachinesnapshot.h
        ProbeControl/grblgcodecompensator.cpp ProbeControl/grblgcodecompensator.h
        ProbeControl/grblheightmap.h ProbeControl/grblheightmap.cpp
        ProbeControl/grblheightmapstore.h ProbeControl/grblheightmapstore.cpp
        ProbeControl/grblheightmapsurface.h ProbeControl/grblheightmapsurface.cpp
        ProbeControl/grblprobetypes.h
        ProbeControl/grblprobefit.h ProbeControl/grblprobefit.cpp
        PcbImport/pcbimportcontroller.cpp PcbImport/pcbimportcontroller.h
        PcbImport/pcbpreview.cpp PcbImport/pcbpreview.h
        Toolkit/tool.cpp Toolkit/tool.h
        Toolkit/toolfile.cpp Toolkit/toolfile.h
        Toolkit/toolkit.cpp Toolkit/toolkit.h
        machine/machinetypes.h machine/machinetypes.cpp
        machine/machinebackend.h
        machine/probesession.h
        machine/grbldialect.h machine/grbldialects.h
        machine/grbl11dialect.cpp machine/grblhaldialect.cpp
        machine/grblparsers.h machine/grblparsers.cpp
        machine/grblbuiltinsettings.h machine/grblbuiltinsettings.cpp
        machine/grblcodetexts.h machine/grblcodetexts.cpp
        machine/machinebackendregistry.h machine/machinebackendregistry.cpp
        machine/machinebackendhost.h machine/machinebackendhost.cpp
        machine/backendselection.h machine/backendselection.cpp
        machine/grbljobrules.h machine/grbljobrules.cpp
        machine/grblfamilybackend.h machine/grblfamilybackend.cpp
)

# CustomMaterial consumes shader snippets as resources at runtime.
qt_add_resources(QtGrbl probe_heatmap_shaders
    PREFIX "/qt/qml/QtGrbl"
    FILES ProbeControl/probeheatmap.vert ProbeControl/probeheatmap.frag
)

target_link_libraries(QtGrbl PUBLIC PcbCam PRIVATE QtGrblCommon Qt::SerialPort Qt::Quick3D BlueprintTheme)
target_include_directories(QtGrbl
    PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/machine>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/JogControl>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/JobControl>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/ProbeControl>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/PcbImport>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/Toolkit>
)
