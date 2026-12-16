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
import QtCore

import QtGrbl

import PolicyStateMachine
import BlueprintTheme

// Saved machine positions (GrblEngine.positions, MPos in mm): Save adds the
// current one; each row has an editable name, Go, Keep (persistent) and
// delete over its MPos and WPos in the report units. Go raises Z to the top,
// then moves XY (GrblEngine.goToPosition()); when that ends without an error,
// a prompt offers Find Z 0 there (GrblEngine.findZeroAtPosition()). The two
// are separate operations: nothing runs while the prompt is open.
// The section is the left panel's last: its list takes the rest of the panel
// (room) in whole rows and scrolls, while its implicit height counts one row
// (the window's minimum). The heading collapses it; that choice is kept.
Item {
    id: root
    objectName: "positionsSection"
    // GrblEngine, or a test's stand-in.
    property var engine: GrblEngine
    // Height the section may take below its top (the rest of the panel).
    property int room: 0
    readonly property bool collapsed: store.positionsCollapsed
    // The prompt, for Main's focus handling.
    readonly property alias probeNowPopup: probeNowPopup
    // The entry of the last travel started from here, for the prompt and the
    // Operation panel.
    property int travelRow: -1
    property string travelName
    // The activity before the current one ended: the prompt follows a travel.
    property int lastActivity: GrblActivity.None
    // mm per reported unit ($13); entries are mm.
    readonly property real scale: engine.jog.reportInches ? 25.4 : 1
    readonly property int decimals: engine.jog.reportInches ? 4 : 3
    // A row: the name line (two cells) over MPos and WPos (one cell); one
    // empty cell between rows.
    readonly property int rowHeight: 3 * Theme.grid
    readonly property int rowPitch: rowHeight + Theme.grid
    // Where the list starts, below the heading and the Save row.
    readonly property int listY: section.bodyY + Theme.controlHeight + Theme.grid
    readonly property int fittingRows: Math.max(1, Math.floor((room - listY + Theme.grid) / rowPitch))

    implicitHeight: collapsed ? section.bodyY - Theme.grid
                              : listY + (list.count > 0 ? rowHeight : Theme.grid)

    // Why Go is off for an entry at machine (x, y, z) mm, or "" when the
    // entry is reachable. The policy wrapper adds idle on top.
    function goBlocker(x, y, z) {
        if (root.engine.busy)
            return qsTr("Wait for the current operation to finish")
        if (!root.engine.homed)
            return qsTr("Home the machine first")
        if (!root.engine.jog.limitsKnown)
            return qsTr("The machine limits are not known yet")
        // GRBL's envelope is [-travel, 0]; the jog limits are named by
        // magnitude, so the upper one is -travel.
        const jog = root.engine.jog
        if (!(x >= jog.xUpperLimit && x <= 0 && y >= jog.yUpperLimit && y <= 0
              && z >= jog.zUpperLimit && z <= 0)) {
            return qsTr("Outside the machine travel")
        }
        return ""
    }
    function format(value) {
        return Number.isFinite(value) ? value.toFixed(root.decimals) : "-----"
    }
    function showPrompt() {
        probeNowPopup.headerText = qsTr("Plate in place, clip on?")
        probeNowPopup.detailsText = qsTr("Probe now lowers the tool above %1 and finds Z 0 there.")
                                    .arg(root.travelName)
        probeNowPopup.open()
    }

    // Kept with the theme and the language.
    Settings {
        id: store
        location: StandardPaths.writableLocation(StandardPaths.AppConfigLocation) + "/appearance.ini"
        category: "appearance"
        property bool positionsCollapsed: false
    }

    Connections {
        target: root.engine
        // GrblController sets the error before it ends an operation: a
        // cancelled or failed travel has one, a finished one none.
        function onBusyChanged() {
            const travelled = root.lastActivity === GrblActivity.GoToPosition
                            && root.engine.activity === GrblActivity.None
            root.lastActivity = root.engine.activity
            if (travelled && root.engine.error.length === 0 && root.travelRow >= 0)
                root.showPrompt()
        }
    }
    // The texts are set when shown: show them again in a new language.
    Connections {
        target: GrblLanguage
        function onLanguageChanged() {
            if (probeNowPopup.opened)
                root.showPrompt()
        }
    }

    BlueprintSection {
        id: section
        width: parent.width
        title: qsTr("Positions")
        note: root.collapsed ? qsTr("SHOW") : qsTr("HIDE")

        Item {
            width: parent.width
            height: root.collapsed ? 0 : root.listY - section.bodyY + list.height
            visible: !root.collapsed
            Button {
                id: saveButton
                objectName: "savePositionButton"
                width: 12 * Theme.grid
                height: Theme.controlHeight
                text: qsTr("Save position")
                enabled: root.engine.homed && root.engine.grblStatus.mPosKnown
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("Save the current machine position (MPos)")
                onClicked: {
                    const mPos = root.engine.grblStatus.mPos
                    const row = root.engine.positions.add(mPos.x * root.scale, mPos.y * root.scale,
                                                          mPos.z * root.scale)
                    // The new entry is the last row: show it.
                    if (row >= 0)
                        list.positionViewAtIndex(row, ListView.End)
                }
            }
            // The legend of the rows' second line, as in the Position panel.
            Row {
                anchors { right: parent.right; verticalCenter: saveButton.verticalCenter }
                spacing: Theme.padding
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("MPOS")
                    color: Theme.ink
                    font { family: Theme.monoFamily; pointSize: Theme.smallFontSize; letterSpacing: 1.5 }
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("/ WPOS")
                    color: Theme.dimInk
                    font { family: Theme.monoFamily; pointSize: Theme.captionFontSize; letterSpacing: 1.5 }
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.engine.jog.reportInches ? qsTr("IN") : qsTr("MM")
                    color: Theme.dimInk
                    font { family: Theme.monoFamily; pointSize: Theme.captionFontSize; letterSpacing: 1.5 }
                }
            }
            Text {
                y: root.listY - section.bodyY
                visible: list.count === 0
                width: parent.width
                height: Theme.grid
                verticalAlignment: Text.AlignVCenter
                text: qsTr("No saved positions")
                color: Theme.dimInk
                font { family: Theme.monoFamily; pointSize: Theme.fontSize }
            }
            ListView {
                id: list
                objectName: "positionsList"
                y: root.listY - section.bodyY
                visible: count > 0
                width: parent.width
                height: Math.max(0, Math.min(count, root.fittingRows) * root.rowPitch - spacing)
                spacing: Theme.grid
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: root.engine.positions
                ScrollBar.vertical: ScrollBar { }
                delegate: Item {
                    id: entry
                    required property int index
                    required property var model
                    readonly property string blocker: root.goBlocker(model.x, model.y, model.z)
                    // MPos in the report units, then WPos = MPos - WCO, the
                    // offset as GrblStatus reports it now (MPos - WPos);
                    // dashes until both are known.
                    readonly property var status: root.engine.grblStatus
                    readonly property var machine: [model.x / root.scale, model.y / root.scale,
                                                    model.z / root.scale]
                    readonly property var work: status.mPosKnown && status.wPosKnown
                        ? [machine[0] - (status.mPos.x - status.wPos.x),
                           machine[1] - (status.mPos.y - status.wPos.y),
                           machine[2] - (status.mPos.z - status.wPos.z)]
                        : [NaN, NaN, NaN]
                    width: ListView.view.width
                    height: root.rowHeight

                    TextField {
                        id: nameField
                        objectName: "positionName"
                        width: parent.width - goWrapper.width - keepButton.width
                               - deleteButton.width
                        height: Theme.controlHeight
                        text: entry.model.name
                        selectByMouse: true
                        onEditingFinished: {
                            const name = text.trim()
                            if (name.length === 0) {
                                text = Qt.binding(() => entry.model.name)
                            } else if (name !== entry.model.name) {
                                root.engine.positions.rename(entry.index, name)
                            }
                        }
                    }
                    // Moves the machine: idle only. StatePolicy sets enabled,
                    // so it sits on a wrapper; the button follows the entry.
                    Item {
                        id: goWrapper
                        x: nameField.width
                        width: 5 * Theme.grid
                        height: Theme.controlHeight
                        StatePolicy.allowed: "idle"
                        Button {
                            objectName: "goButton"
                            anchors.fill: parent
                            text: qsTr("Go")
                            enabled: entry.blocker.length === 0
                            // Shown over the disabled button too (goHover).
                            ToolTip.visible: goHover.hovered
                            ToolTip.delay: 600
                            ToolTip.text: entry.blocker.length > 0 ? entry.blocker
                                        : !goWrapper.enabled ? qsTr("The machine must be idle")
                                        : qsTr("Raise Z to the top, then move X and Y here")
                            onClicked: {
                                if (root.engine.goToPosition(entry.index)) {
                                    root.travelRow = entry.index
                                    root.travelName = entry.model.name
                                }
                            }
                        }
                    }
                    // Disabled items get no hover: this one, over Go, always does.
                    Item {
                        x: goWrapper.x
                        width: goWrapper.width
                        height: goWrapper.height
                        HoverHandler {
                            id: goHover
                        }
                    }
                    Button {
                        id: keepButton
                        objectName: "keepButton"
                        x: goWrapper.x + goWrapper.width
                        width: 5 * Theme.grid
                        height: Theme.controlHeight
                        text: qsTr("Keep")
                        highlighted: entry.model.persistent
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Keep this position after a restart; turn off to delete it")
                        onClicked: {
                            root.engine.positions.setPersistent(entry.index, !entry.model.persistent)
                        }
                    }
                    Button {
                        id: deleteButton
                        objectName: "deleteButton"
                        x: keepButton.x + keepButton.width
                        width: 2 * Theme.grid
                        height: Theme.controlHeight
                        text: "×"
                        // A kept entry is deleted in two steps (Keep off, then
                        // this); rows keep their numbers while a travel runs.
                        enabled: !entry.model.persistent && !root.engine.busy
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Delete")
                        onClicked: {
                            root.engine.positions.remove(entry.index)
                        }
                    }
                    // X, Y, Z of MPos (ink), then of WPos (dimmed), four cells each.
                    Row {
                        y: Theme.controlHeight
                        height: Theme.grid
                        Repeater {
                            model: entry.machine.concat(entry.work)
                            Text {
                                required property int index
                                required property real modelData
                                width: 4 * Theme.grid
                                height: Theme.grid
                                verticalAlignment: Text.AlignVCenter
                                horizontalAlignment: Text.AlignRight
                                text: root.format(modelData)
                                color: index < 3 ? Theme.ink : Theme.dimInk
                                font { family: Theme.monoFamily; pointSize: Theme.smallFontSize }
                            }
                        }
                    }
                }
            }
        }
    }

    // The heading shows or hides the section.
    AbstractButton {
        objectName: "positionsToggle"
        width: parent.width
        height: Theme.grid
        Accessible.name: root.collapsed ? qsTr("Show positions") : qsTr("Hide positions")
        onClicked: store.positionsCollapsed = !store.positionsCollapsed
    }

    GrblPopup {
        id: probeNowPopup
        objectName: "probeNowPopup"
        // Centred in the window, not in this section.
        parent: Overlay.overlay
        buttonText: qsTr("Probe now")
        secondaryButtonText: qsTr("Not now")
        // As Find Z 0: idle with the spindle and coolant off.
        confirmAllowed: "accessoriesOff"
        confirmEnabled: !root.engine.busy
        onClicked: {
            close()
            root.engine.findZeroAtPosition(root.travelRow)
        }
        onSecondaryClicked: close()
    }
}
