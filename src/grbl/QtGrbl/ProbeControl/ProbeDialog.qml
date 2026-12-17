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
        title: qsTr("Load probe grid")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Height maps (*.json)")]
        onAccepted: root.probe.load(selectedFile)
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
                width: panelsScroll.availableWidth
                columns: width >= 780 ? 2 : 1
                GridLayout {
                    Layout.row: panels.columns === 1 ? 1 : 0
                    Layout.column: 0
                    Layout.alignment: Qt.AlignTop
                    columns: 3
                    enabled: !GrblEngine.busy
                    Label { text: qsTr("Work origin X / Y") }
                    NumberField { id: originX; text: String(root.probe.dimentions.x) }
                    NumberField { id: originY; text: String(root.probe.dimentions.y) }
                    Label { text: qsTr("Width / height") }
                    NumberField { id: mapWidth; text: String(root.probe.dimentions.width) }
                    NumberField { id: mapHeight; text: String(root.probe.dimentions.height) }
                    Label { text: qsTr("Columns / rows") }
                    CountField { id: columns; text: String(root.probe.gridSize.columns) }
                    CountField { id: rows; text: String(root.probe.gridSize.rows) }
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
                        Layout.maximumWidth: 360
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
                    enabled: GrblSerial.isConnected && !GrblEngine.busy && root.fieldsValid
                             && root.probe.zeroFound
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
