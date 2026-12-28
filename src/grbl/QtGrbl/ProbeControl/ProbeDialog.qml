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
import QtQuick.Dialogs
import QtGrbl
import PolicyStateMachine
import BlueprintTheme

Popup {
    id: root
    // Modal while idle, so a press outside closes it without clicking what is
    // under it. While probing it lets presses through, so the toolbar's Hold,
    // Resume and Reset stay reachable, and only Escape or Close close it: the
    // probing goes on, shown in the Operation panel, and the dialog can be
    // opened again at any time.
    modal: !GrblEngine.busy
    property var probe: GrblEngine.probe
    property var job: GrblEngine.job
    // The file and the suggestion last put into the grid fields, as plain values; null when none.
    // Edits stay until the file suggests something else.
    property var filled: null
    readonly property var suggestion: root.probe.fit(root.job.statistics.area)
    // The scan runs in the active coordinate system; the file may select another.
    readonly property bool otherSystem: root.job.statistics.coordinateSystem !== 0
                                        && GrblEngine.gcodeState.isValid
                                        && GrblEngine.gcodeState.coordinateSystem !== root.job.statistics.coordinateSystem
    // The file's area is known, wherever the tool stands before the job.
    readonly property bool hasFileArea: root.job.ready && root.job.statistics.hasArea
                                        && !root.job.statistics.relativeStart
                                        && !root.job.statistics.movesWorkZero
                                        && root.job.statistics.unmodelledLines === 0
    readonly property bool hasSuggestion: root.hasFileArea && root.suggestion.valid
    // An emptied field is no area yet: Number("") is 0.
    readonly property bool areaEntered: [originX, originY, mapWidth, mapHeight].every(
                                            f => f.text.trim().length > 0 && Number.isFinite(Number(f.text)))
                                        && Number(mapWidth.text) > 0 && Number(mapHeight.text) > 0
    readonly property bool areaTooSmall: hasFileArea && areaEntered
                                         && !root.probe.covers(Qt.rect(Number(originX.text), Number(originY.text),
                                                                       Number(mapWidth.text), Number(mapHeight.text)),
                                                               root.job.statistics.area)
    readonly property bool mapTooSmall: hasFileArea && root.probe.hasMap
                                        && !root.probe.covers(root.probe.dimentions, root.job.statistics.area)
    function setGrid(rect, size, digits) {
        const plain = value => String(Number(value.toFixed(digits)))
        originX.text = plain(rect.x)
        originY.text = plain(rect.y)
        mapWidth.text = plain(rect.width)
        mapHeight.text = plain(rect.height)
        columns.text = String(size.columns)
        rows.text = String(size.rows)
    }
    function currentSuggestion() {
        const rect = root.suggestion.rect
        const size = root.suggestion.gridSize
        return {
            path: root.job.path, x: rect.x, y: rect.y, width: rect.width, height: rect.height,
            columns: size.columns, rows: size.rows
        }
    }
    function useFileArea() {
        // The margin takes up the rounding.
        setGrid(root.suggestion.rect, root.suggestion.gridSize, 3)
        filled = currentSuggestion()
    }
    function followFile() {
        if (filled !== null && filled.path !== root.job.path)
            filled = null
        // A scan reports twice, not ready first: what was filled in must outlast that.
        if (GrblEngine.busy || !hasSuggestion)
            return
        const current = currentSuggestion()
        if (filled === null || Object.keys(current).some(key => current[key] !== filled[key]))
            useFileArea()
    }
    // The file's X and Y ranges, or why they suggest no grid.
    function fileAreaText() {
        if (root.job.error.length)
            return root.job.error
        if (root.job.path.length === 0)
            return qsTr("Select a job file to see the area it needs")
        if (!root.job.ready)
            return qsTr("Reading the file…")
        const name = root.job.path.split("/").pop()
        const statistics = root.job.statistics
        // First: it disables Probe grid.
        if (root.otherSystem) {
            const state = GrblEngine.gcodeState
            return qsTr("%3 runs in %1, but %2 is active: select %1 before probing")
                .arg(state.wcsWord(statistics.coordinateSystem))
                .arg(state.wcsWord(state.coordinateSystem)).arg(name)
        }
        if (statistics.movesWorkZero)
            return qsTr("%1 changes its work zero (G92, G10 or G55): enter the area by hand").arg(name)
        if (statistics.unmodelledLines > 0)
            return qsTr("%1 has moves that are not followed, as canned cycles: enter the area by hand").arg(name)
        if (statistics.relativeStart)
            return qsTr("%1 moves from an unknown position, as after G91: enter the area by hand").arg(name)
        if (!statistics.hasArea)
            return qsTr("%1 has no moves in X and Y: enter the area by hand").arg(name)
        if (!root.hasSuggestion)
            return qsTr("%1 needs an area too large to probe").arg(name)
        const number = value => String(Number(value.toFixed(3)))
        const area = statistics.area
        // The name last: it may hold a % of its own.
        return qsTr("%5: X %1 to %2, Y %3 to %4 mm")
            .arg(number(area.x)).arg(number(area.x + area.width))
            .arg(number(area.y)).arg(number(area.y + area.height)).arg(name)
    }
    // The distance between points that the fields give, "—" while they give none.
    function spacingText() {
        const width = Number(mapWidth.text)
        const height = Number(mapHeight.text)
        const across = Number(columns.text)
        const down = Number(rows.text)
        if (!(width > 0 && height > 0 && across >= 2 && down >= 2)
                || !Number.isFinite(width / across) || !Number.isFinite(height / down))
            return "—"
        return qsTr("%1 x %2 mm").arg((width / (across - 1)).toFixed(1)).arg((height / (down - 1)).toFixed(1))
    }
    // Later: the bindings above may hear of a scan after these handlers.
    Component.onCompleted: Qt.callLater(root.followFile)
    Connections {
        target: root.job
        function onStatisticsChanged() { Qt.callLater(root.followFile) }
    }
    Connections {
        target: GrblEngine
        function onBusyChanged() { Qt.callLater(root.followFile) }
    }
    // Number("") is 0: an emptied clearance or origin must not become 0, and
    // Number() of anything it cannot read is NaN.
    readonly property bool zeroFieldsValid: [clearance, plateThickness, zeroDistance, feed].every(
                                                 f => f.acceptableInput && f.text.trim().length > 0
                                                      && Number.isFinite(Number(f.text)))
                                             && Math.abs(Number(clearance.text)) <= 1e9
                                             && Number(plateThickness.text) >= 0
                                             && Number(plateThickness.text) <= 1000
                                             && root.probe.clearanceError(Number(clearance.text),
                                                                         Number(plateThickness.text)) === ""
                                             && Number(zeroDistance.text) >= 0.001
                                             && Number(zeroDistance.text) <= 1000
                                             && Number(feed.text) >= 0.000001
                                             && Number(feed.text) <= 1e9
    readonly property bool fieldsValid: [originX, originY, mapWidth, mapHeight, columns, rows,
                                         clearance, depth, feed].every(
                                            f => f.acceptableInput && f.text.trim().length > 0
                                                 && Number.isFinite(Number(f.text)))
    closePolicy: GrblEngine.busy ? Popup.CloseOnEscape : Popup.CloseOnEscape | Popup.CloseOnPressOutside
    // The fields are read with Number(): plain C numbers only. Double- and
    // IntValidator accept group separators in every locale, even "C"
    // ("1,000" is NaN to Number(), and "1.000" is 1).
    component NumberField: TextField {
        selectByMouse: true
        Layout.preferredWidth: 105
        validator: RegularExpressionValidator { regularExpression: /[-+]?(\d+\.?\d*|\.\d+)/ }
    }
    component CountField: TextField {
        Layout.preferredWidth: 105
        // 2 to 1000 points per axis.
        validator: RegularExpressionValidator { regularExpression: /[2-9]|[1-9]\d{1,2}|1000/ }
    }
    FileDialog {
        id: saveMap
        title: qsTr("Save probe grid")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("Height maps (*.json)")]
        defaultSuffix: "json"
        onAccepted: root.probe.save(selectedFile)
    }
    FileDialog {
        id: loadMap
        objectName: "probeLoadMap"
        title: qsTr("Load probe grid")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Height maps (*.json)")]
        onAccepted: {
            // Six digits, as the coordinates are sent, so that the edges do not move inwards.
            if (root.probe.load(selectedFile))
                root.setGrid(root.probe.dimentions, root.probe.gridSize, 6)
        }
    }
    contentItem: ColumnLayout {
        spacing: 10
        Label { text: qsTr("Probe surface and compensate G-code"); font { family: Theme.handFamily; pointSize: 15 } }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("All values are in mm. Choose a clearance above the whole surface and a depth below contact. G-code Z=0 follows the measured surface. Keep the same work offset and tool when reusing a map.")
        }
        ScrollView {
            id: panelsScroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            GridLayout {
                id: panels
                objectName: "probePanels"
                width: panelsScroll.availableWidth
                columns: width >= 780 ? 2 : 1
                GridLayout {
                    Layout.row: panels.columns === 1 ? 1 : 0
                    Layout.column: 0
                    Layout.alignment: Qt.AlignTop
                    columns: 3
                    enabled: !GrblEngine.busy
                    Label {
                        objectName: "probeFileArea"
                        Layout.columnSpan: 3
                        Layout.maximumWidth: 420
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText // It holds a file name.
                        text: root.fileAreaText()
                    }
                    Button {
                        objectName: "probeUseFileArea"
                        Layout.columnSpan: 3
                        text: qsTr("Use file's area")
                        enabled: root.hasSuggestion && !GrblEngine.busy
                        onClicked: root.useFileArea()
                    }
                    Label { text: qsTr("Work origin X / Y") }
                    NumberField { id: originX; objectName: "probeOriginX"; text: String(root.probe.dimentions.x) }
                    NumberField { id: originY; objectName: "probeOriginY"; text: String(root.probe.dimentions.y) }
                    Label { text: qsTr("Width / height") }
                    NumberField { id: mapWidth; objectName: "probeWidth"; text: String(root.probe.dimentions.width) }
                    NumberField { id: mapHeight; objectName: "probeHeight"; text: String(root.probe.dimentions.height) }
                    Label { text: qsTr("Columns / rows") }
                    CountField { id: columns; objectName: "probeColumns"; text: String(root.probe.gridSize.columns) }
                    CountField { id: rows; objectName: "probeRows"; text: String(root.probe.gridSize.rows) }
                    Label { text: qsTr("Point spacing") }
                    Label {
                        objectName: "probeSpacing"
                        Layout.columnSpan: 2
                        text: root.spacingText()
                    }
                    Label {
                        Layout.columnSpan: 3
                        Layout.maximumWidth: 420
                        wrapMode: Text.WordWrap
                        text: qsTr("Every point must land on the workpiece: make the area smaller where the file cuts beyond it.")
                    }
                    Label { text: qsTr("Clearance Z / depth Z") }
                    NumberField {
                        id: clearance
                        objectName: "probeClearance"
                        text: String(root.probe.safeZ)
                        // Kept at once, like the Find Z 0 fields below: Find Z 0
                        // retracts to clearance without this dialog.
                        onEditingFinished: {
                            if (acceptableInput && text.trim().length > 0)
                                root.probe.safeZ = Number(text)
                            text = Qt.binding(() => String(root.probe.safeZ))
                        }
                        onActiveFocusChanged: if (!activeFocus) text = Qt.binding(() => String(root.probe.safeZ))
                    }
                    NumberField { id: depth; objectName: "probeDepth"; text: String(root.probe.probeDepth) }
                    Label { text: qsTr("Probe feed (mm/min)") }
                    NumberField {
                        id: feed
                        objectName: "probeFeed"
                        text: String(root.probe.feedRate)
                        // Kept at once, like the Find Z 0 fields below: the
                        // toolbar's Find Z 0 uses it without this dialog.
                        onEditingFinished: {
                            root.probe.feedRate = Number(text)
                            text = Qt.binding(() => String(root.probe.feedRate))
                        }
                        onActiveFocusChanged: if (!activeFocus) text = Qt.binding(() => String(root.probe.feedRate))
                    }
                    Item { }
                    Label { text: qsTr("Maximum segment (mm)") }
                    NumberField {
                        objectName: "probeSegment"
                        text: String(root.probe.maximumSegmentLength)
                        // The controller ignores a value out of range; show what it kept.
                        onEditingFinished: {
                            root.probe.maximumSegmentLength = Number(text)
                            text = Qt.binding(() => String(root.probe.maximumSegmentLength))
                        }
                        onActiveFocusChanged: if (!activeFocus) text = Qt.binding(() => String(root.probe.maximumSegmentLength))
                    }
                    Item { }
                    Label {
                        Layout.columnSpan: 3
                        Layout.topMargin: 6
                        Layout.maximumWidth: 420
                        wrapMode: Text.WordWrap
                        text: qsTr("Find Z 0 at the current XY (uses the probe feed, then retracts to clearance Z)")
                    }
                    Label { text: qsTr("Plate thickness / probe distance") }
                    // Kept as soon as edited: the toolbar's Find Z 0 uses them
                    // without this dialog. The controller ignores a value out
                    // of range; show what it kept.
                    NumberField {
                        id: plateThickness
                        objectName: "zeroPlateThickness"
                        text: String(root.probe.plateThickness)
                        onEditingFinished: {
                            root.probe.plateThickness = Number(text)
                            text = Qt.binding(() => String(root.probe.plateThickness))
                        }
                        onActiveFocusChanged: if (!activeFocus) text = Qt.binding(() => String(root.probe.plateThickness))
                    }
                    NumberField {
                        id: zeroDistance
                        objectName: "zeroDistance"
                        text: String(root.probe.zeroDistance)
                        onEditingFinished: {
                            root.probe.zeroDistance = Number(text)
                            text = Qt.binding(() => String(root.probe.zeroDistance))
                        }
                        onActiveFocusChanged: if (!activeFocus) text = Qt.binding(() => String(root.probe.zeroDistance))
                    }
                    CheckBox {
                        Layout.columnSpan: 3
                        text: qsTr("Apply surface compensation to G-code files")
                        enabled: root.probe.hasMap && !GrblEngine.busy
                        checked: root.probe.enabled
                        onToggled: root.probe.enabled = checked
                    }
                    Label {
                        Layout.columnSpan: 3
                        text: root.probe.hasMap ? qsTr("Complete grid available") : qsTr("No completed grid")
                    }
                    Label {
                        objectName: "probeZeroState"
                        Layout.columnSpan: 3
                        Layout.maximumWidth: 420
                        wrapMode: Text.WordWrap
                        text: root.probe.zeroFound
                              ? qsTr("Z zero found: the grid scan probes its spot again first")
                              : qsTr("Run Find Z 0 before probing the grid")
                    }
                }
                // The 3D view (View3D, height-map mesh, multisampled
                // offscreen target) exists only while the dialog is shown.
                Loader {
                    Layout.row: 0
                    Layout.column: panels.columns - 1
                    Layout.fillWidth: true
                    Layout.minimumWidth: 300
                    Layout.preferredHeight: 360
                    active: root.visible
                    sourceComponent: ProbeView {
                        objectName: "probeView"
                        controller: root.probe
                    }
                }
            }
        }
        Label {
            objectName: "probeAreaWarning"
            Layout.fillWidth: true
            visible: root.areaTooSmall
            wrapMode: Text.WordWrap
            color: Theme.redPencil
            text: qsTr("The area entered does not cover the file: a compensated job will be refused.")
        }
        Label {
            objectName: "probeMapWarning"
            Layout.fillWidth: true
            visible: root.mapTooSmall
            wrapMode: Text.WordWrap
            color: Theme.redPencil
            text: qsTr("The stored grid does not cover the file: probe again before compensating it.")
        }
        ProgressBar { Layout.fillWidth: true; from: 0; to: 1; value: root.probe.progress }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.redPencil
            text: GrblEngine.error.length ? GrblEngine.error : root.probe.error
        }
        RowLayout {
            // Like Start: only once connected and idle, never during the
            // handshake. StatePolicy sets enabled, so it sits on a wrapper.
            Item {
                objectName: "probeGridPolicy"
                StatePolicy.allowed: "accessoriesOff" // Idle, spindle and coolant off.
                implicitWidth: probeGrid.implicitWidth
                implicitHeight: probeGrid.implicitHeight
                Button {
                    id: probeGrid
                    anchors.fill: parent
                    text: qsTr("Probe grid")
                    objectName: "probeGridButton"
                    // Clearance and depth are work Z: only against a found zero.
                    // The grid is probed for a job file, so the job must be ready, and in its system.
                    enabled: GrblSerial.isConnected && !GrblEngine.busy && root.fieldsValid
                             && root.probe.zeroFound && root.job.ready && !root.otherSystem
                    onClicked: {
                        if (!root.fieldsValid)
                            return
                        if (root.probe.configure(Number(originX.text), Number(originY.text), Number(mapWidth.text), Number(mapHeight.text),
                                                 Number(columns.text), Number(rows.text), Number(clearance.text), Number(depth.text), Number(feed.text)))
                            GrblEngine.startProbing()
                    }
                }
            }
            Item {
                objectName: "probeFindZeroPolicy"
                StatePolicy.allowed: "accessoriesOff" // Idle, spindle and coolant off.
                implicitWidth: findZero.implicitWidth
                implicitHeight: findZero.implicitHeight
                Button {
                    id: findZero
                    anchors.fill: parent
                    text: qsTr("Find Z 0")
                    objectName: "probeFindZeroButton"
                    enabled: GrblSerial.isConnected && !GrblEngine.busy && root.zeroFieldsValid
                    onClicked: {
                        if (!root.zeroFieldsValid)
                            return
                        const safe = Number(clearance.text)
                        const thickness = Number(plateThickness.text)
                        const distance = Number(zeroDistance.text)
                        const speed = Number(feed.text)
                        root.probe.safeZ = safe
                        root.probe.plateThickness = thickness
                        root.probe.zeroDistance = distance
                        root.probe.feedRate = speed
                        // The controller ignores a value out of range: probe
                        // only with what was entered, and show what it kept.
                        const accepted = root.probe.safeZ === safe
                                && root.probe.plateThickness === thickness
                                && root.probe.zeroDistance === distance
                                && root.probe.feedRate === speed
                        clearance.text = Qt.binding(() => String(root.probe.safeZ))
                        plateThickness.text = Qt.binding(() => String(root.probe.plateThickness))
                        zeroDistance.text = Qt.binding(() => String(root.probe.zeroDistance))
                        feed.text = Qt.binding(() => String(root.probe.feedRate))
                        if (accepted)
                            GrblEngine.findZero()
                    }
                }
            }
            Button { text: qsTr("Cancel"); enabled: GrblEngine.busy; onClicked: GrblEngine.cancelOperation() }
            Button { text: qsTr("Save grid…"); enabled: root.probe.hasMap && !GrblEngine.busy; onClicked: saveMap.open() }
            Button { text: qsTr("Load grid…"); enabled: !GrblEngine.busy; onClicked: loadMap.open() }
            Item { Layout.fillWidth: true }
            Button { objectName: "probeCloseButton"; text: qsTr("Close"); onClicked: root.close() }
        }
    }
}
