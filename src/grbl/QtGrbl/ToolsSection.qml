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
import QtCore
import QtQuick
import QtQuick.Controls

import QtGrbl
import BlueprintTheme

// Helpers that need no state policy, folded away until the heading is clicked.
// Probing needs a job file; the probe dialog holds its own policies.
BlueprintSection {
    id: root

    signal importPcbRequested()
    signal probeRequested()

    title: qsTr("Tools")
    note: collapsed ? qsTr("SHOW") : qsTr("HIDE")
    collapsible: true
    collapsed: store.toolsCollapsed
    toggleName: collapsed ? qsTr("Show tools") : qsTr("Hide tools")
    onToggled: store.toolsCollapsed = !store.toolsCollapsed

    // A second line only where the two texts do not fit one.
    Flow {
        width: parent.width
        spacing: Theme.grid
        // Disabled, the button gets no hover: its cell takes it for the tooltip.
        Item {
            width: probeButton.width
            height: probeButton.height
            Button {
                id: probeButton
                objectName: "probeButton"
                text: qsTr("Probe surface…")
                // While probing, the dialog can be opened again whatever becomes of the file.
                enabled: GrblEngine.job.ready || GrblEngine.probe.busy
                onClicked: root.probeRequested()
                ToolTip.visible: probeHover.hovered && !enabled
                ToolTip.text: qsTr("Select a job file first")
            }
            HoverHandler {
                id: probeHover
            }
        }
        Button {
            objectName: "importPcbButton"
            text: qsTr("Import PCB…")
            onClicked: root.importPcbRequested()
        }
    }
    // Kept with the theme and the language.
    Settings {
        id: store
        location: StandardPaths.writableLocation(StandardPaths.AppConfigLocation) + "/appearance.ini"
        category: "appearance"
        property bool toolsCollapsed: true
    }
}
