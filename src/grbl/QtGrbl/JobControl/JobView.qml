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
import QtQuick.Dialogs

import QtGrbl

import PolicyStateMachine
import BlueprintTheme

// The job panel: the selected file (its full path is the button that selects
// another), a button that opens it in the viewer, and what the file asks of
// the machine. GrblJobFile scans it in the background; nothing of it is kept
// in memory but the statistics and a sparse line index.
Column {
    id: root
    readonly property GrblJobFile job: GrblEngine.job
    readonly property var stats: job.statistics
    readonly property int nameWidth: 8 * Theme.grid

    signal viewRequested()
    // Job recovery (design 2026-12-20 §6.4): open JobRecoveryDialog for the checkpoint, or
    // for the selected file from a line.
    signal recoverRequested()
    signal startFromLineRequested()

    spacing: Theme.grid

    function count(value) {
        return Number(value).toLocaleString(Qt.locale(), 'f', 0)
    }
    function number(value) {
        return Number(value).toLocaleString(Qt.locale(), 'f', 3)
    }
    function size(bytes) {
        if (bytes < 1024)
            return qsTr("%1 B").arg(bytes)
        const units = [qsTr("KiB"), qsTr("MiB"), qsTr("GiB")]
        let value = bytes / 1024
        let unit = 0
        while (value >= 1024 && unit < units.length - 1) {
            value /= 1024
            ++unit
        }
        return Number(value).toLocaleString(Qt.locale(), 'f', 1) + " " + units[unit]
    }
    function range(axis) {
        if (!stats.hasExtents)
            return "—"
        return qsTr("%1 <-> %2 mm").arg(number(stats.minimum[axis])).arg(number(stats.maximum[axis]))
    }

    function spindle() {
        let on = []
        if (stats.spindleClockwise)
            on.push(qsTr("M3 clockwise"))
        if (stats.spindleCounterClockwise)
            on.push(qsTr("M4 counter-clockwise"))
        if (on.length === 0)
            return qsTr("not started")
        return stats.maxSpindleSpeed > 0
                ? qsTr("%1, up to S%2").arg(on.join(", ")).arg(count(stats.maxSpindleSpeed))
                : on.join(", ")
    }
    // Feed moves at their F; rapids at $110-$112 once GRBL reported them.
    // A dash, as for Feed, without timed moves.
    function runTime() {
        const rates = GrblEngine.maxRates
        const rapids = stats.rapidDistance.some(distance => distance > 0)
        const rapidSeconds = stats.rapidSeconds(rates)
        if (!rapids || rapidSeconds > 0) {
            const seconds = stats.feedSeconds + rapidSeconds
            return seconds > 0 ? Duration.approximate(seconds) : "—"
        }
        return stats.feedSeconds > 0
                ? qsTr("%1 + rapids").arg(Duration.approximate(stats.feedSeconds)) : "—"
    }
    function coolant() {
        let on = []
        if (stats.floodCoolant)
            on.push(qsTr("flood (M8)"))
        if (stats.mistCoolant)
            on.push(qsTr("mist (M7)"))
        return on.length ? on.join(", ") : qsTr("none")
    }

    FileDialog {
        id: fileSelection
        title: qsTr("Select G-code file")
        fileMode: FileDialog.OpenFile
        nameFilters: [ qsTr("G-code files (*.nc *.NC *.ngc *.NGC *.gcode *.GCODE *.gc *.GC *.tap *.TAP *.cnc *.CNC *.txt *.TXT)"),
                       qsTr("All files (*)") ]
        onAccepted: {
            GrblEngine.filePath = fileSelection.selectedFile;
        }
    }

    // The selected file and its viewer side by side, one cell apart. The
    // path is the select button's text, elided in the middle to one line;
    // its tooltip holds the whole path.
    Item {
        objectName: "jobFileRow"
        width: parent.width
        height: Math.max(selectFileButton.height, viewFileButton.height)
        // Idle, and no operation (snapshot, probing) running, or GrblEngine
        // refuses the selection: as Find Z 0. StatePolicy sets enabled, so it
        // sits on a wrapper.
        Item {
            objectName: "selectFilePolicy"
            width: Math.max(0, viewFileButton.x - Theme.grid)
            height: selectFileButton.height
            StatePolicy.allowed: "idle"
            Button {
                id: selectFileButton
                objectName: "selectFileButton"
                width: parent.width
                text: GrblEngine.filePath.length ? GrblEngine.filePath : qsTr("Select file…")
                enabled: !GrblEngine.busy
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: GrblEngine.filePath.length ? GrblEngine.filePath
                                                         : qsTr("Select the G-code file to run")
                contentItem: Text {
                    text: selectFileButton.text
                    font: selectFileButton.font
                    color: selectFileButton.icon.color
                    elide: Text.ElideMiddle
                    verticalAlignment: Text.AlignVCenter
                }
                onClicked: {
                    fileSelection.open()
                }
            }
        }
        // An eye, so the path has the room; the tooltip names it.
        Button {
            id: viewFileButton
            objectName: "viewFileButton"
            x: parent.width - width
            width: 3 * Theme.grid
            icon.source: "qrc:/qtgrbl/res/view-48.png"
            enabled: root.job.ready && root.stats.lines > 0
            Accessible.name: qsTr("View file")
            ToolTip.visible: viewHover.hovered
            ToolTip.delay: 600
            ToolTip.text: qsTr("View file")
            onClicked: root.viewRequested()
        }
        // Disabled items get no hover: this one, over the eye, always does.
        Item {
            x: viewFileButton.x
            width: viewFileButton.width
            height: viewFileButton.height
            HoverHandler { id: viewHover }
        }
    }

    Button {
        objectName: "startFromLineButton"
        text: qsTr("Start from…")
        enabled: !GrblEngine.busy && root.job.ready
        onClicked: root.startFromLineRequested()
    }

    // The interrupted job: Recover… and Discard while nothing runs (no state policy: the
    // dialog explains what else is missing). Whole grid rows.
    Rectangle {
        id: recoveryStrip
        objectName: "jobRecoveryStrip"
        readonly property var recovery: GrblEngine.recovery
        visible: recovery.available
        width: parent.width
        height: Theme.snapUp(stripRow.implicitHeight + Theme.padding)
        color: "transparent"
        border.color: Theme.redPencil
        border.width: 1
        Row {
            id: stripRow
            anchors.verticalCenter: parent.verticalCenter
            x: Theme.padding
            width: parent.width - 2 * Theme.padding
            spacing: Theme.grid
            Label {
                width: Math.max(0, stripRow.width - recoverButton.width - discardButton.width
                                - 2 * stripRow.spacing)
                anchors.verticalCenter: parent.verticalCenter
                elide: Text.ElideMiddle
                color: Theme.redPencil
                text: qsTr("Interrupted · %1 · line %2")
                      .arg(recoveryStrip.recovery.checkpointPath.split("/").pop())
                      .arg(recoveryStrip.recovery.ackedLine)
            }
            Button {
                id: recoverButton
                objectName: "recoverButton"
                text: qsTr("Recover…")
                enabled: !GrblEngine.busy
                onClicked: root.recoverRequested()
            }
            Button {
                id: discardButton
                objectName: "discardRecoveryButton"
                text: qsTr("Discard")
                enabled: !GrblEngine.busy
                onClicked: GrblEngine.recovery.discard()
            }
        }
    }

    Label {
        objectName: "jobWarnings"
        width: parent.width
        visible: text.length > 0
        wrapMode: Text.Wrap
        // Whole grid rows, so the sections below stay on the grid.
        lineHeight: Theme.grid
        lineHeightMode: Text.FixedHeight
        height: Theme.snapUp(implicitHeight)
        verticalAlignment: Text.AlignVCenter
        color: Theme.redPencil
        text: {
            if (root.job.error.length)
                return root.job.error
            if (!root.job.ready)
                return ""
            let warnings = []
            if (root.stats.exceedsJobLimits) {
                warnings.push(qsTr("Larger than one job can be (%1, %2 commands): Start will refuse it.")
                              .arg(root.size(root.stats.maximumFileSize)).arg(root.stats.maximumCommands))
            }
            if (root.stats.refusedLines > 0) {
                warnings.push(qsTr("%n line(s) longer than %1's %2-character buffer or holding NUL bytes: Start will refuse the file.",
                                   "", root.stats.refusedLines)
                              .arg(root.stats.dialectName).arg(root.stats.lineBufferChars))
            }
            if (root.stats.unsupportedLines > 0) {
                const examples = root.stats.unsupportedCommands.join(", ")
                warnings.push(examples.length
                              ? qsTr("%n line(s) %1 does not support (%2): the job will stop there.",
                                     "", root.stats.unsupportedLines)
                                .arg(root.stats.dialectName).arg(examples)
                              : qsTr("%n line(s) %1 rejects: the job will stop there.",
                                     "", root.stats.unsupportedLines).arg(root.stats.dialectName))
            }
            // Not an error: the job runs them, the figures below leave them out.
            if (root.stats.unmodelledLines > 0) {
                warnings.push(qsTr("%n line(s) such as canned cycles are not in the extents and times.",
                                   "", root.stats.unmodelledLines))
            }
            return warnings.join("\n")
        }
    }

    // Boxed like the G-code state panel. Shown without a file too: dashes
    // stand in for the values; the note tells the scan's progress.
    BlueprintPanel {
        objectName: "jobStatistics"
        width: parent.width
        title: qsTr("File statistics")
        note: root.job.scanning ? qsTr("READING %1%").arg(Math.round(root.job.scanProgress * 100))
            : root.job.error.length ? qsTr("ERROR")
            : root.job.ready ? "" : qsTr("NO FILE")
        Column {
            width: parent.width
            Repeater {
                model: [
                    { name: qsTr("Size"), value: root.size(root.stats.fileSize) },
                    { name: qsTr("Lines"), value: root.count(root.stats.lines) },
                    { name: qsTr("Commands"), value: root.stats.systemCommands > 0
                            ? qsTr("%1 (%2 $ lines)").arg(root.count(root.stats.commands)).arg(root.count(root.stats.systemCommands))
                            : root.count(root.stats.commands) },
                    { name: qsTr("Tools"), value: root.stats.tools.length
                            ? root.stats.tools.map(t => "T" + t).join(", ") : qsTr("none") },
                    { name: qsTr("Tool changes"), value: root.stats.toolChanges > 0
                            ? qsTr("%1 (M6)").arg(root.count(root.stats.toolChanges)) : qsTr("none") },
                    { name: qsTr("Spindle"), value: root.spindle() },
                    { name: qsTr("Coolant"), value: root.coolant() },
                    { name: qsTr("Feed"), value: root.stats.hasFeed
                            ? qsTr("%1 … %2 mm/min").arg(root.count(root.stats.minFeed)).arg(root.count(root.stats.maxFeed))
                            : "—" },
                    { name: qsTr("Moves"), value: qsTr("G0 %1 · G1 %2 · G2/G3 %3")
                            .arg(root.count(root.stats.rapidMoves)).arg(root.count(root.stats.linearMoves))
                            .arg(root.count(root.stats.arcMoves)) },
                    { name: qsTr("Run time"), value: root.runTime() },
                    { name: qsTr("Probing"), value: root.stats.probeMoves > 0
                            ? qsTr("%1 (G38)").arg(root.count(root.stats.probeMoves)) : qsTr("none") },
                    { name: qsTr("Dwells"), value: root.stats.dwells > 0
                            ? qsTr("%1 (G4)").arg(root.count(root.stats.dwells)) : qsTr("none") },
                    { name: qsTr("Units"), value: root.stats.usesMillimetres && root.stats.usesInches
                            ? qsTr("mm (G21) and inch (G20)")
                            : root.stats.usesInches ? qsTr("inch (G20)")
                            : root.stats.usesMillimetres ? qsTr("mm (G21)") : qsTr("not set") },
                    { name: "X", value: root.range(0) },
                    { name: "Y", value: root.range(1) },
                    { name: "Z", value: root.range(2) },
                    { name: qsTr("Program end"), value: root.stats.programEnd ? "M2/M30" : qsTr("none") }
                ]
                GCodeStateItem {
                    id: statRow
                    required property var modelData
                    labelWidth: root.nameWidth
                    wrap: true
                    maximumLineCount: 2
                    label: modelData.name.toUpperCase()
                    value: root.job.ready ? modelData.value : "-"
                    ToolTip.visible: statHover.hovered && statRow.truncated
                    ToolTip.delay: 600
                    ToolTip.text: statRow.value
                    HoverHandler { id: statHover }
                }
            }
        }
    }
}
