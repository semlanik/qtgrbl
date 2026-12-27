/*
 * MIT License
 *
 * Copyright (c) 2020 Alexey Edelev <semlanik@gmail.com>
 *
 * This file is part of QtGrbl project https://github.com/semlanik/qtgrbl
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this
 * software and associated documentation files (the "Software"), to deal in the Software
 * without restriction, including without limitation the rights to use, copy, modify,
 * merge, publish, distribute, sublicense, and/or sell copies of the Software, and
 * to permit persons to whom the Software is furnished to do so, subject to the following
 * conditions:
 *
 * The above copyright notice and this permission notice shall be included in all copies
 * or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
 * PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE
 * FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
 * OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Layouts
import QtQml.Models

import QtGrbl
import "GrblStateMachine"
import "JogControl"
import "JobControl"
import "Settings"
import "ProbeControl"

import PolicyStateMachine
import BlueprintTheme

Window {
    id: root
    width: 1280
    height: 800
    title: qsTr("QtGrbl")
    // Re-check the selected job file when returning from another window (e.g.
    // CAM export on a network share without local filesystem events).
    onActiveChanged: if (active) GrblEngine.job.refresh()

    // Typing goes to the console after a button click, but another text
    // field (jog target, dialog) keeps its focus, and so does an open modal
    // popup. Decide once the focus change has settled.
    onActiveFocusItemChanged: Qt.callLater(root.reclaimConsoleFocus)
    function reclaimConsoleFocus() {
        if (consoleInput.activeFocus || !consoleInput.enabled)
            return
        const focused = root.activeFocusItem
        if (focused !== null && focused.cursorPosition !== undefined)
            return
        // A button that loses focus while pressed cancels the press: no
        // clicked, and a held jog stops. Take focus back once released.
        if (focused !== null && focused.pressed === true) {
            pressedControl.target = focused
            return
        }
        // An open dialog keeps the keyboard: Escape closes it, and Enter
        // must not send a console line behind it (or behind an alarm).
        if (messagePopup.opened || settings.opened || probeControl.opened || jobFileDialog.opened
                || jobRecoveryDialog.opened || pcbImportDialog.opened || toolkitDialog.opened
                || positionsView.probeNowPopup.opened) {
            return
        }
        consoleInput.forceActiveFocus()
    }
    Connections {
        id: pressedControl
        target: null
        ignoreUnknownSignals: true
        function onPressedChanged() {
            if (target.pressed)
                return
            target = null
            Qt.callLater(root.reclaimConsoleFocus)
        }
    }
    color: Theme.paper
    // No system frame: the window controls, the move area and the resize
    // edges are drawn by the app (WindowControls, windowMoveArea, edge handles).
    flags: Qt.Window | Qt.FramelessWindowHint
    // The main toolbar is centred and the window controls sit on the right
    // border: keep at least two empty cells between them. The toolbar is
    // centred, so the window needs that room (controls + gap) on both sides.
    minimumWidth: toolBar.width + 2 * (windowControls.width + 2 * Theme.grid)
    // Neither side panel scrolls: the window is at least as tall as the left
    // panel's sections down to Jog and as the right panel's with the work log
    // at its fewest rows. The saved positions below Jog and the log take any
    // height beyond, and scroll their rows. Whole grid cells.
    minimumHeight: Theme.snapUp(Math.max(leftToolbar.heightFor(jogSection.y + jogSection.height),
                                         rightToolbar.heightFor(consoleSection.y + consoleSection.bodyY
                                                                + consoleOutput.minimumHeight)))
    // Controls the Blueprint style does not define fall back to Basic, which
    // draws from the palette: keep them in blueprint ink as well.
    palette {
        window: Theme.paperDark
        windowText: Theme.ink
        base: Theme.paperDark
        alternateBase: Theme.paper
        text: Theme.ink
        button: Theme.paper
        buttonText: Theme.ink
        brightText: Theme.paper
        highlight: Theme.ink
        highlightedText: Theme.paper
        placeholderText: Theme.dimInk
        light: Theme.wash
        midlight: Theme.faintInk
        mid: Theme.faintInk
        dark: Theme.ink
        shadow: Theme.paperDark
        toolTipBase: Theme.paperDark
        toolTipText: Theme.ink
        link: Theme.ink
    }

    BlueprintPaper {
        anchors.fill: parent
    }

    SideToolbar {
        id: leftToolbar
        objectName: "leftPanel"
        position: "left"
        content: ObjectModel {
            GCodeStateView {}
            GrblStatusView {}
            BlueprintSection {
                objectName: "workZeroSection"
                width: parent ? parent.width : 0
                title: qsTr("Work zero")
                // One row of three buttons, so the jog section below stays in
                // view in a short window.
                Item {
                    width: parent.width
                    height: Theme.controlHeight
                    readonly property int third: Theme.snap(width / 3)
                    Button {
                        id: reset0Button
                        anchors.left: parent.left
                        width: parent.third
                        objectName: "reset0Button"
                        text: qsTr("Reset to 0")
                        StatePolicy.allowed: "idle"
                        onClicked: {
                            GrblEngine.resetToZero();
                        }
                    }
                    Button {
                        id: return0Button
                        x: reset0Button.width
                        width: parent.third
                        objectName: "return0Button"
                        text: qsTr("Return to 0")
                        StatePolicy.allowed: "idle"
                        onClicked: {
                            GrblEngine.returnToZero();
                        }
                    }
                    // Idle, and not while Start or a scan reads the machine
                    // state (GRBL still reports Idle then). StatePolicy sets
                    // enabled, so it sits on a wrapper.
                    Item {
                        x: return0Button.x + return0Button.width
                        width: parent.width - x
                        height: parent.height
                        StatePolicy.allowed: "accessoriesOff" // Idle, spindle and coolant off.
                        Button {
                            anchors.fill: parent
                            objectName: "findZeroButton"
                            text: qsTr("Find Z 0")
                            enabled: !GrblEngine.busy
                            ToolTip.visible: hovered
                            ToolTip.delay: 600
                            ToolTip.text: qsTr("Probe down at most %1 mm here, set work Z = %2 at the contact and retract to Z %3 (set in the probe dialog)")
                                          .arg(GrblEngine.probe.zeroDistance).arg(GrblEngine.probe.plateThickness)
                                          .arg(GrblEngine.probe.safeZ)
                            onClicked: {
                                GrblEngine.findZero();
                            }
                        }
                    }
                }
            }
            BlueprintSection {
                id: jogSection
                objectName: "jogSection"
                width: parent ? parent.width : 0
                title: qsTr("Jog")
                ButtonJog {
                    width: parent.width
                }
            }
            // The last section, outside the minimum height: it takes the rest
            // of the panel.
            PositionsView {
                id: positionsView
                width: parent ? parent.width : 0
                room: leftToolbar.availableHeight - y
            }
        }
    }

    SideToolbar {
        id: rightToolbar
        objectName: "rightPanel"
        position: "right"
        // Progress, the last error and Cancel stay reachable.
        keepFooter: GrblEngine.busy || GrblEngine.error.length > 0
                    || stateMachine.connectionError.length > 0
        content: ObjectModel {
            // Theme and language side by side, one cell apart.
            Item {
                objectName: "appearanceRow"
                width: parent ? parent.width : 0
                height: Math.max(themeSection.height, languageSection.height)
                BlueprintSection {
                    id: themeSection
                    objectName: "themeSection"
                    width: parent.width - languageSection.width - Theme.grid
                    title: qsTr("Theme")
                    ThemeSelector {
                        width: parent.width
                    }
                }
                BlueprintSection {
                    id: languageSection
                    objectName: "languageSection"
                    x: parent.width - width
                    width: languageSelector.width
                    title: qsTr("Language")
                    LanguageSelector {
                        id: languageSelector
                    }
                }
            }
            BlueprintSection {
                objectName: "jobSection"
                width: parent ? parent.width : 0
                title: qsTr("Job")
                // In the heading: another row would raise the window's minimum height. No state
                // policy: converting needs no machine.
                headerContent: AbstractButton {
                    id: importPcbButton
                    objectName: "importPcbButton"
                    height: Theme.grid
                    text: qsTr("Import PCB…")
                    contentItem: Text {
                        text: importPcbButton.text
                        verticalAlignment: Text.AlignVCenter
                        color: Theme.ink
                        opacity: importPcbButton.down ? Theme.disabledOpacity : 1
                        font {
                            family: Theme.monoFamily
                            pointSize: Theme.smallFontSize
                            underline: true
                            bold: importPcbButton.hovered || importPcbButton.visualFocus
                        }
                    }
                    onClicked: pcbImportDialog.open()
                }
                JobView {
                    width: parent.width
                    onViewRequested: jobFileDialog.open()
                    // A checkpoint of another file selects that file first, unless it is gone
                    // (the dialog shows that as a blocker).
                    onRecoverRequested: {
                        const recovery = GrblEngine.recovery
                        if (recovery.fileCheck !== GrblJobRecovery.Missing
                                && recovery.checkpointPath !== GrblEngine.filePath)
                            GrblEngine.filePath = recovery.checkpointPath
                        jobRecoveryDialog.openForCheckpoint()
                    }
                    onStartFromLineRequested: jobRecoveryDialog.openFromLine(1)
                }
            }
            // The last section takes the rest of the panel: the log shrinks
            // (to its fewest rows, see minimumHeight) rather than the panel
            // scrolling.
            BlueprintSection {
                id: consoleSection
                objectName: "consoleSection"
                width: parent ? parent.width : 0
                title: qsTr("Work log")
                ConsoleOutput {
                    id: consoleOutput
                    objectName: "consoleOutput"
                    width: parent.width
                    height: rightToolbar.availableHeight - consoleSection.y - consoleSection.bodyY
                }
            }
        }
        footer: OperationView {
            connectionError: stateMachine.connectionError
            travelName: positionsView.travelName
        }
    }

    Item {
        id: preview
        objectName: "preview"
        // One empty cell between the frame and each panel's content: the
        // panels already keep a cell inside their inner edge, so the frame
        // meets that edge, and keeps a cell from the window edge where a
        // panel is collapsed.
        WorkEnvelopeView {
            objectName: "workEnvelope"
            anchors {
                fill: parent
                topMargin: Theme.grid
                bottomMargin: Theme.grid
                leftMargin: leftToolbar.collapsed ? Theme.grid : 0
                rightMargin: rightToolbar.collapsed ? Theme.grid : 0
            }
        }
        anchors {
            left: leftToolbar.right
            right: rightToolbar.left
            top: toolBar.bottom
            bottom: commandLine.top
        }
    }

    GrblSettingsView {
        id: settings
        objectName: "settingsDialog"
        x: Theme.snap((parent.width - width) / 2)
        y: Theme.snap((parent.height - height) / 2)
        // Same height rule as the probe dialog.
        contentHeight: Theme.snap(Math.min(560, parent.height - 4 * Theme.grid))
        contentWidth: 37 * Theme.grid
        focus: true
        onClosed: Qt.callLater(root.reclaimConsoleFocus)
    }

    ProbeDialog {
        id: probeControl
        objectName: "probeDialog"
        x: Theme.snap((parent.width - width) / 2)
        y: Theme.snap((parent.height - height) / 2)
        contentHeight: Theme.snap(Math.min(560, parent.height - 4 * Theme.grid))
        contentWidth: Theme.snap(Math.min(912, parent.width - 4 * Theme.grid))
        focus: true
        onClosed: Qt.callLater(root.reclaimConsoleFocus)
    }

    JobRecoveryDialog {
        id: jobRecoveryDialog
        x: Theme.snap((parent.width - width) / 2)
        y: Theme.snap((parent.height - height) / 2)
        contentHeight: Theme.snap(Math.min(720, parent.height - 4 * Theme.grid))
        contentWidth: Theme.snap(Math.min(760, parent.width - 4 * Theme.grid))
        onClosed: Qt.callLater(root.reclaimConsoleFocus)
        // The viewer picks the line and hands it back; this dialog stays open.
        onPickLineRequested: line => {
            jobFileDialog.pickingLine = true
            jobFileDialog.open()
            jobFileDialog.jumpTo(line)
        }
    }

    PcbImportDialog {
        id: pcbImportDialog
        x: Theme.snap((parent.width - width) / 2)
        y: Theme.snap((parent.height - height) / 2)
        contentHeight: Theme.snap(Math.min(720, parent.height - 4 * Theme.grid))
        contentWidth: Theme.snap(Math.min(912, parent.width - 4 * Theme.grid))
        focus: true
        onClosed: Qt.callLater(root.reclaimConsoleFocus)
        onToolkitRequested: toolkitDialog.open()
    }

    ToolkitDialog {
        id: toolkitDialog
        x: Theme.snap((parent.width - width) / 2)
        y: Theme.snap((parent.height - height) / 2)
        onClosed: Qt.callLater(root.reclaimConsoleFocus)
    }

    JobFileDialog {
        id: jobFileDialog
        objectName: "jobFileDialog"
        x: Theme.snap((parent.width - width) / 2)
        y: Theme.snap((parent.height - height) / 2)
        contentHeight: Theme.snap(Math.min(720, parent.height - 4 * Theme.grid))
        contentWidth: Theme.snap(Math.min(912, parent.width - 4 * Theme.grid))
        focus: true
        onClosed: Qt.callLater(root.reclaimConsoleFocus)
        onStartFromLineRequested: line => jobRecoveryDialog.openFromLine(line)
        onLinePicked: line => jobRecoveryDialog.setPickedLine(line)
    }

    BlueprintSection {
        id: commandLine
        objectName: "commandLineSection"
        title: qsTr("Command line")
        width: Theme.snap(parent.width / 4)
        height: implicitHeight
        x: Theme.snap((parent.width - width) / 2)
        // At least one empty cell below it.
        y: Theme.snap(parent.height - height - Theme.grid)
        TextField {
            id: consoleInput
            focus: true
            objectName: "consoleInput"
            // Check mode ($C) is entered and left from the console.
            StatePolicy.allowed: "idle|alarm|check"
            // Disabled while jogging or running, the console cannot take focus
            // when a button is released: take it once enabled again, or the
            // button keeps it and Space presses it (a jog) again.
            onEnabledChanged: if (enabled) Qt.callLater(root.reclaimConsoleFocus)
            width: parent.width
            height: Theme.controlHeight

            Keys.onUpPressed: {
                consoleInput.text = GrblConsole.moveHistoryUp()
            }

            Keys.onDownPressed: {
                consoleInput.text = GrblConsole.moveHistoryDown()
            }

            onTextEdited: {
                GrblConsole.recentInput = text;
            }

            onAccepted: {
                GrblConsole.sendCommand(consoleInput.text)
                consoleInput.text = "";
            }
        }
    }

    // The top row of the drawing is the title bar: drag it to move the window,
    // double-click it to maximize or restore. Controls on it take their own
    // presses first.
    Item {
        id: windowMoveArea
        objectName: "windowMoveArea"
        width: parent.width
        height: Theme.controlHeight
        DragHandler {
            target: null
            grabPermissions: PointerHandler.CanTakeOverFromAnything
            onActiveChanged: if (active) root.startSystemMove()
        }
        TapHandler {
            onDoubleTapped: windowControls.maximized ? root.showNormal() : root.showMaximized()
        }
    }

    WindowControls {
        id: windowControls
        objectName: "windowControls"
        window: root
        // Always flush with the window's right border, on or off the grid.
        x: parent.width - width
        y: 0
        z: 2
    }

    // Resize handles along the edges and corners; none while maximized.
    Repeater {
        model: windowControls.maximized ? [] : [
            { edges: Qt.LeftEdge, cursor: Qt.SizeHorCursor },
            { edges: Qt.RightEdge, cursor: Qt.SizeHorCursor },
            { edges: Qt.TopEdge, cursor: Qt.SizeVerCursor },
            { edges: Qt.BottomEdge, cursor: Qt.SizeVerCursor },
            { edges: Qt.TopEdge | Qt.LeftEdge, cursor: Qt.SizeFDiagCursor },
            { edges: Qt.BottomEdge | Qt.RightEdge, cursor: Qt.SizeFDiagCursor },
            { edges: Qt.TopEdge | Qt.RightEdge, cursor: Qt.SizeBDiagCursor },
            { edges: Qt.BottomEdge | Qt.LeftEdge, cursor: Qt.SizeBDiagCursor }
        ]
        Item {
            id: edgeHandle
            required property var modelData
            readonly property int band: 6
            readonly property bool atLeft: modelData.edges & Qt.LeftEdge
            readonly property bool atRight: modelData.edges & Qt.RightEdge
            readonly property bool atTop: modelData.edges & Qt.TopEdge
            readonly property bool atBottom: modelData.edges & Qt.BottomEdge
            readonly property bool corner: (atLeft || atRight) && (atTop || atBottom)
            z: corner ? 11 : 10
            x: atRight ? root.width - width : 0
            y: atBottom ? root.height - height : 0
            width: atLeft || atRight ? (corner ? 2 * band : band) : root.width
            height: atTop || atBottom ? (corner ? 2 * band : band) : root.height
            HoverHandler { cursorShape: edgeHandle.modelData.cursor }
            DragHandler {
                target: null
                grabPermissions: PointerHandler.CanTakeOverFromAnything
                onActiveChanged: if (active) root.startSystemResize(edgeHandle.modelData.edges)
            }
        }
    }

    ToolBar {
        id: toolBar
        objectName: "mainToolBar"
        x: Theme.snap((parent.width - width) / 2)
        y: 0
        width: Theme.snapUp(toolBarContent.width)
        height: Theme.controlHeight
        Row {
            id: toolBarContent
            GrblStatusIndicator {
                id: grblTransferStatus
            }
            // The firmware choice. A mismatch shows while connected, when the selector is
            // disabled and gets no hover: its cell takes the hover for the tooltip.
            Item {
                width: backendSelector.width
                height: backendSelector.height
                ComboBox {
                    id: backendSelector
                    objectName: "backendSelector"
                    readonly property bool mismatched: BackendSelection.mismatch.length > 0
                    width: 5 * Theme.grid
                    model: BackendSelection.choices
                    textRole: "name"
                    currentIndex: BackendSelection.selectedIndex
                    StatePolicy.allowed: "disconnected"
                    onActivated: index => BackendSelection.selectedIndex = index
                    ToolTip.visible: backendHover.hovered && mismatched
                    ToolTip.text: BackendSelection.mismatch
                    Binding {
                        when: backendSelector.mismatched
                        target: backendSelector.background
                        property: "strokeColor"
                        value: Theme.redPencil
                    }
                    Binding {
                        when: backendSelector.mismatched
                        target: backendSelector.contentItem
                        property: "color"
                        value: Theme.redPencil
                    }
                }
                HoverHandler {
                    id: backendHover
                }
            }
            ComboBox {
                id: portSelector
                objectName: "portSelector"
                model: GrblSerial.portList
                StatePolicy.allowed: "disconnected"
                onCurrentIndexChanged: {
                    GrblSerial.selectedPort = portSelector.currentIndex
                }
            }
            ToolButton {
                objectName: "updateButton"
                text: qsTr("Update")
                StatePolicy.allowed: "disconnected"
                onClicked: {
                    GrblSerial.updatePortList()
                }
            }
            ToolButton {
                objectName: "connectButton"
                text: stateMachine.currentState === "disconnected" ? qsTr("Connect") : qsTr("Disconnect")
                onClicked: {
                    stateMachine.toggleConnect()
                }
            }
            ToolButton {
                objectName: "homeButton"
                text: qsTr("Find home")
                StatePolicy.allowed: "idle|alarm"
                onClicked: {
                    GrblEngine.home();
                }
            }
            ToolButton {
                objectName: "startButton"
                text: qsTr("Start")
                visible: enabled
                StatePolicy.allowed: "idle"
                onClicked: {
                    GrblEngine.start();
                }
            }
            ToolButton {
                objectName: "stopButton"
                text: qsTr("Stop")
                visible: enabled
                StatePolicy.allowed: "running"
                onClicked: {
                    GrblEngine.stop();
                }
            }
            ToolButton {
                objectName: "resetAlarmButton"
                text: qsTr("Reset Alarm")
                StatePolicy.allowed: "alarm"
                onClicked: {
                    GrblEngine.resetAlarm();
                }
            }
            ToolButton {
                objectName: "holdButton"
                text: qsTr("Hold")
                // Hold acts while GRBL runs, jogs or idles (blocking streaming);
                // kept for an unparsed report, as a safety control.
                StatePolicy.allowed: "idle|running|jog|unknown"
                onClicked: {
                    GrblEngine.hold();
                }
            }
            ToolButton {
                objectName: "resumeButton"
                text: qsTr("Resume")
                // Door:0 (closed) also waits for cycle start; GRBL ignores it while ajar.
                StatePolicy.allowed: "hold|door"
                onClicked: {
                    GrblEngine.resume();
                }
            }
            ToolButton {
                objectName: "resetButton"
                text: qsTr("Reset")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Soft reset (Ctrl-X): the only exit from Sleep and the abort for homing")
                StatePolicy.allowed: "connected"
                onClicked: {
                    GrblEngine.reset();
                }
            }
            ToolButton {
                objectName: "settingsButton"
                icon.source: "qrc:/qtgrbl/res/services-48.png"
                ToolTip.visible: hovered
                ToolTip.text: qsTr("GRBL settings")
                onClicked: {
                    settings.open()
                }
            }
            ToolButton {
                objectName: "probeButton"
                icon.source: "qrc:/qtgrbl/res/z-probe-48.png"
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Build probe mesh")
                onClicked: {
                    probeControl.open()
                }
            }
            ToolButton {
                objectName: "toolkitButton"
                icon.source: "qrc:/qtgrbl/res/toolkit-48.png"
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Toolkit")
                onClicked: {
                    toolkitDialog.open()
                }
            }
        }
    }

    GrblMessagePopup {
        id: messagePopup
        onClosed: Qt.callLater(root.reclaimConsoleFocus)
    }
    Connections {
        target: positionsView.probeNowPopup
        function onClosed() {
            Qt.callLater(root.reclaimConsoleFocus)
        }
    }

    GrblStateMachine {
        id: stateMachine
    }

    Component.onCompleted: {
        showMaximized()
    }
}
