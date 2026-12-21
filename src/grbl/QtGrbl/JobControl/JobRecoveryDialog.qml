/*
 * MIT License
 *
 * Copyright (c) 2026 Alexey Edelev <semlanik@gmail.com>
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
import QtQuick.Controls
import QtQuick.Layouts

import QtGrbl
import PolicyStateMachine
import BlueprintTheme

// Recovers an interrupted job, or starts the selected file from a line (design 2026-12-20
// §6.3). Checkpoint mode shows the machine, the file check, the compensation and the start
// frame; from-line mode only what the machine needs. GrblJobRecovery plans in the
// background: every change of the line or of the re-entry asks for a new preview, and the
// backend checks the machine again at start.
Popup {
    id: root
    objectName: "jobRecoveryDialog"
    property var engine: GrblEngine
    readonly property var recovery: engine.recovery
    readonly property var probe: engine.probe
    // False: recover the checkpoint; true: the selected file from a line, no checkpoint data.
    property bool fromLineMode: false
    property int line: 1
    // Restore the start frame on these axes: X = 1, Y = 2, Z = 4.
    property int restoreAxes: 0

    // Asks the file viewer to pick a line; setPickedLine() answers.
    signal pickLineRequested(int line)

    readonly property bool checkpointMode: !fromLineMode
    // Restoring the start frame needs machine coordinates now and when the job started.
    readonly property bool frameRestorable: engine.homed && recovery.homedAtStart
    readonly property var blockers: {
        let list = []
        if (!startPolicy.enabled)
            list.push(qsTr("Connect to the machine and wait until it is idle."))
        if (engine.homingEnabled && !engine.homed && (line > 1 || restoreAxes !== 0))
            list.push(qsTr("Home the machine ($H) first: the resume moves in machine coordinates."))
        if (checkpointMode && recovery.fileCheck === GrblJobRecovery.Missing)
            list.push(qsTr("The job file is missing."))
        if (checkpointMode && recovery.fileCheck === GrblJobRecovery.Changed && !acceptChanged.checked)
            list.push(qsTr("The job file changed since the job ran: tick \"Start the changed file\" to continue."))
        const rebindNeeded = probe.needsRebind && !probe.rebindPending
        if (checkpointMode && recovery.compensated && !probe.enabled)
            list.push(qsTr("The job ran with surface compensation: turn it on again."))
        else if ((checkpointMode ? recovery.compensated : probe.enabled) && rebindNeeded)
            list.push(qsTr("Z 0 changed since the height map was probed: re-bind the map first."))
        return list
    }
    // A preview or file check still running would only refuse the start.
    readonly property bool startable: startPolicy.enabled && !engine.busy && recovery.planValid
                                      && !recovery.planning && blockers.length === 0
                                      && !(checkpointMode
                                           && recovery.fileCheck === GrblJobRecovery.Checking)

    modal: true
    closePolicy: Popup.CloseOnEscape

    function openForCheckpoint() {
        root.fromLineMode = false
        root.line = Math.max(1, root.recovery.suggestedLine)
        const g92 = root.recovery.startG92
        let axes = 0
        if (root.frameRestorable) {
            if (g92.length === 3 && g92[0] !== 0)
                axes |= 1
            if (g92.length === 3 && g92[1] !== 0)
                axes |= 2
            if (((g92.length === 3 && g92[2] !== 0) || root.recovery.startTlo !== 0)
                    && !root.recovery.rezeroedSinceInterruption)
                axes |= 4
        }
        root.restoreAxes = axes
        acceptChanged.checked = false
        reset()
        root.open()
    }
    function openFromLine(line) {
        root.fromLineMode = true
        root.line = Math.max(1, line)
        root.restoreAxes = 0
        reset()
        root.open()
    }
    // Nothing of an earlier opening (maybe of another file) carries over.
    function reset() {
        safeZField.text = ""
        root.recovery.clearNearest()
    }
    function setPickedLine(line) {
        root.line = Math.max(1, line)
    }
    // Empty safe Z: the plan's default (the highest rapid Z before the line).
    function safeZ() {
        return safeZField.text.trim().length ? Number(safeZField.text) : NaN
    }
    function requestPreview() {
        if (!root.opened)
            return
        root.recovery.preview(root.checkpointMode, root.line, root.safeZ(),
                              Number(marginField.text), Number(plungeField.text),
                              Number(spinupField.text), pauseCheck.checked, root.restoreAxes)
    }
    function number(value) {
        return Number(value).toLocaleString(Qt.locale(), 'f', 3)
    }
    // 54 → "G54", 591 → "G59.1".
    function wcsWord(system) {
        return system > 59 ? "G59." + (system - 590) : "G" + system
    }
    // The entry as G-code words (literal, not translated); "" without a plan.
    function entryText() {
        const e = root.recovery.entry
        if (e.coordinateSystem === undefined)
            return ""
        const axis = (letter, value) => letter + (value === undefined || value === null
                                                  ? "?" : Number(value).toFixed(3))
        const cs = root.wcsWord(e.coordinateSystem)
        const motion = e.motion > 100 ? "G" + (e.motion / 10).toFixed(1) : "G" + e.motion
        let words = [axis("X", e.x), axis("Y", e.y), axis("Z", e.z), "·", cs, "G" + e.plane,
                     e.inches ? "G20" : "G21", e.relative ? "G91" : "G90",
                     e.inverseTime ? "G93" : "G94", motion, "F" + e.feed,
                     "M" + e.spindle, "S" + e.spindleSpeed]
        if (e.mist)
            words.push("M7")
        if (e.flood)
            words.push("M8")
        if (e.tool >= 0)
            words.push("T" + e.tool)
        if (Number.isFinite(e.entryZ) && Math.abs(e.entryZ - (e.z ?? e.entryZ)) > 1e-6)
            words.push("· " + axis("Z", e.entryZ))
        return words.join(" ")
    }

    onOpened: requestPreview()
    onLineChanged: Qt.callLater(requestPreview)
    onRestoreAxesChanged: Qt.callLater(requestPreview)
    onFromLineModeChanged: Qt.callLater(requestPreview)
    // The plan depends on the compensation (entry Z, the compensated tail); a map cannot
    // change while the dialog is open (probing is busy).
    readonly property string compensationState: probe.enabled + "/" + probe.rebindPending
    onCompensationStateChanged: Qt.callLater(requestPreview)

    component NumberField: TextField {
        selectByMouse: true
        Layout.preferredWidth: 7 * Theme.grid
        validator: RegularExpressionValidator { regularExpression: /[-+]?(\d+\.?\d*|\.\d+)/ }
        onEditingFinished: root.requestPreview()
    }
    component AxisCheck: CheckBox {
        required property int bit
        enabled: root.frameRestorable
        checked: (root.restoreAxes & bit) !== 0
        onToggled: root.restoreAxes = checked ? (root.restoreAxes | bit) : (root.restoreAxes & ~bit)
    }

    contentItem: ColumnLayout {
        spacing: Theme.grid
        Label {
            text: root.fromLineMode ? qsTr("Start from a line") : qsTr("Recover the interrupted job")
            font { family: Theme.handFamily; pointSize: 15 }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.dimInk
            text: root.fromLineMode
                  ? qsTr("Runs the selected file from the line below: the modes before it are restored, the tool moves above the entry at safe Z and plunges at the plunge feed.")
                  : qsTr("%1 — stopped at line %2: %3").arg(root.recovery.checkpointPath)
                    .arg(root.recovery.ackedLine).arg(root.recovery.reason)
        }
        ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ColumnLayout {
                width: scroll.availableWidth
                spacing: Theme.grid

                // Machine & frame.
                Label {
                    objectName: "recoveryBlockersText"
                    Layout.fillWidth: true
                    visible: text.length > 0
                    wrapMode: Text.Wrap
                    color: Theme.redPencil
                    text: root.blockers.join("\n")
                }
                Label {
                    Layout.fillWidth: true
                    visible: root.checkpointMode
                             && (root.recovery.interruption === GrblJobRecovery.HostLost
                                 || root.recovery.interruption === GrblJobRecovery.ControllerReset)
                    wrapMode: Text.Wrap
                    color: Theme.redPencil
                    text: qsTr("The controller may have lost power with the tool in the work: free it before homing.")
                }
                Label {
                    objectName: "recoveryLaserWarning"
                    Layout.fillWidth: true
                    visible: root.engine.laserMode
                    wrapMode: Text.Wrap
                    color: Theme.redPencil
                    text: qsTr("Laser mode ($32=1): the restored M3/M4 fires the laser at the entry; check the power and the pause before starting.")
                }
                RowLayout {
                    visible: root.probe.canRebind || root.probe.rebindPending
                    Button {
                        objectName: "recoveryRebindButton"
                        visible: root.probe.canRebind && !root.probe.rebindPending
                        enabled: !root.engine.busy
                        text: qsTr("Re-bind map to new Z 0")
                        onClicked: root.probe.rebind()
                    }
                    Label {
                        visible: root.probe.rebindPending
                        color: Theme.dimInk
                        text: qsTr("Re-bind armed: it is adopted at start.")
                    }
                }
                CheckBox {
                    id: acceptChanged
                    objectName: "recoveryAcceptChangedCheck"
                    visible: root.checkpointMode && root.recovery.fileCheck === GrblJobRecovery.Changed
                    text: qsTr("Start the changed file")
                }
                GridLayout {
                    visible: root.checkpointMode
                    columns: 4
                    columnSpacing: Theme.grid
                    Label {
                        Layout.columnSpan: 4
                        text: qsTr("Start frame (%1): G92 X %2, Y %3, Z %4; tool length %5")
                              .arg(root.wcsWord(root.recovery.coordinateSystem))
                              .arg(root.number(root.recovery.startG92[0] ?? 0))
                              .arg(root.number(root.recovery.startG92[1] ?? 0))
                              .arg(root.number(root.recovery.startG92[2] ?? 0))
                              .arg(root.number(root.recovery.startTlo))
                    }
                    Label { text: qsTr("Restore") }
                    AxisCheck { objectName: "recoveryRestoreXCheck"; bit: 1; text: "X" }
                    AxisCheck { objectName: "recoveryRestoreYCheck"; bit: 2; text: "Y" }
                    AxisCheck { objectName: "recoveryRestoreZCheck"; bit: 4; text: "Z" }
                }

                // Resume point.
                RowLayout {
                    spacing: Theme.grid
                    Label { text: qsTr("Line") }
                    TextField {
                        id: lineField
                        objectName: "recoveryLineField"
                        Layout.preferredWidth: 7 * Theme.grid
                        selectByMouse: true
                        validator: RegularExpressionValidator { regularExpression: /[1-9][0-9]{0,9}/ }
                        text: String(root.line)
                        onEditingFinished: {
                            if (acceptableInput)
                                root.line = Number(text)
                            text = Qt.binding(() => String(root.line))
                        }
                    }
                    Button {
                        visible: root.checkpointMode
                        text: qsTr("Suggested")
                        onClicked: root.line = Math.max(1, root.recovery.suggestedLine)
                    }
                    Button {
                        enabled: root.recovery.previousRetractLine > 0
                        text: qsTr("Previous retract")
                        onClicked: root.line = root.recovery.previousRetractLine
                    }
                    Button {
                        objectName: "recoveryPickButton"
                        text: qsTr("Pick in file…")
                        onClicked: root.pickLineRequested(root.line)
                    }
                }
                RowLayout {
                    spacing: Theme.grid
                    Button {
                        objectName: "recoveryNearestStopButton"
                        visible: root.checkpointMode
                        enabled: root.recovery.hasStopPosition
                        text: qsTr("Near stop position")
                        onClicked: root.recovery.findNearestToStop()
                    }
                    Button {
                        objectName: "recoveryNearestCurrentButton"
                        text: qsTr("Near current position")
                        onClicked: root.recovery.findNearestToCurrent(root.checkpointMode)
                    }
                    Label {
                        color: Theme.dimInk
                        text: root.recovery.searching ? qsTr("Searching…") : ""
                    }
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: Theme.padding
                    Repeater {
                        model: root.recovery.nearest
                        Button {
                            required property var modelData
                            flat: true
                            text: qsTr("line %1 · %2 mm · Z %3").arg(modelData.line)
                                  .arg(root.number(modelData.distance)).arg(root.number(modelData.z))
                            onClicked: root.line = modelData.line
                        }
                    }
                }

                // Re-entry.
                GridLayout {
                    columns: 4
                    columnSpacing: Theme.grid
                    Label { text: qsTr("Safe Z") }
                    NumberField {
                        id: safeZField
                        objectName: "recoverySafeZField"
                        // In the field's own format: a locale comma would not be accepted.
                        placeholderText: Number.isFinite(root.recovery.defaultSafeZ)
                                         ? Number(root.recovery.defaultSafeZ).toFixed(3) : ""
                    }
                    Label { text: qsTr("Approach margin") }
                    NumberField { id: marginField; objectName: "recoveryMarginField"; text: "1" }
                    Label { text: qsTr("Plunge feed (mm/min)") }
                    NumberField { id: plungeField; objectName: "recoveryPlungeFeedField"; text: "100" }
                    Label { text: qsTr("Spin-up (s)") }
                    NumberField { id: spinupField; objectName: "recoverySpinupField"; text: "2" }
                }
                CheckBox {
                    id: pauseCheck
                    objectName: "recoveryPauseCheck"
                    checked: true
                    text: qsTr("Pause above the entry (M0), then Resume to plunge")
                    onToggled: root.requestPreview()
                }

                // Preview.
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: root.recovery.planError.length ? Theme.redPencil : Theme.dimInk
                    text: root.recovery.planning ? qsTr("Planning…")
                        : root.recovery.planError.length ? root.recovery.planError
                        : root.recovery.planValid
                          ? qsTr("Resumes at line %1").arg(root.recovery.planLine) : ""
                }
                Repeater {
                    model: root.recovery.planWarnings
                    Label {
                        required property var modelData
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: Theme.redPencil
                        text: modelData.text // Names its line.
                    }
                }
                Label {
                    objectName: "recoveryEntryText"
                    Layout.fillWidth: true
                    visible: root.recovery.planValid
                    wrapMode: Text.WrapAnywhere
                    font { family: Theme.monoFamily; pointSize: 9 }
                    text: root.entryText()
                }
                Label {
                    objectName: "recoveryPreambleText"
                    Layout.fillWidth: true
                    wrapMode: Text.WrapAnywhere
                    font { family: Theme.monoFamily; pointSize: 9 }
                    text: root.recovery.planValid ? root.recovery.preamble.join("\n") : ""
                }
            }
        }
        RowLayout {
            spacing: Theme.grid
            Item { Layout.fillWidth: true }
            // StatePolicy sets enabled, so it sits on a wrapper.
            Item {
                id: startPolicy
                implicitWidth: startButton.implicitWidth
                implicitHeight: startButton.implicitHeight
                StatePolicy.allowed: "idle"
                Button {
                    id: startButton
                    objectName: "recoveryStartButton"
                    text: qsTr("Start")
                    enabled: root.startable
                    onClicked: {
                        if (root.recovery.start(root.checkpointMode, root.line, root.safeZ(),
                                                Number(marginField.text), Number(plungeField.text),
                                                Number(spinupField.text), pauseCheck.checked,
                                                root.restoreAxes, acceptChanged.checked))
                            root.close()
                    }
                }
            }
            Button {
                objectName: "recoveryCancelButton"
                text: qsTr("Close")
                onClicked: root.close()
            }
        }
    }
}
