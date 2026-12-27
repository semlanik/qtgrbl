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
import QtQuick.Layouts

import QtGrbl
import PolicyStateMachine
import BlueprintTheme

// Makes G-code of a circuit board's Gerber and drill files (design 2026-12-26 6.8). Every
// change converts again in the background; saving writes one file per tool, and a saved file
// can be selected as the job. Nothing is sent to the machine.
Popup {
    id: root
    objectName: "pcbImportDialog"
    property var engine: GrblEngine
    property var toolkit: Toolkit
    property alias controller: pcb
    // The toolkit dialog is the window's: it is opened from the toolbar as well.
    signal toolkitRequested()
    modal: true
    closePolicy: Popup.CloseOnEscape
    onOpened: pcb.activate()
    onClosed: pcb.cancel()

    PcbImportController {
        id: pcb
        toolkit: root.toolkit
    }

    function fileName(path) {
        return String(path).split("/").pop()
    }
    // Asks first when files would be replaced.
    function save(folder) {
        const existing = pcb.existingFiles(folder)
        if (existing.length) {
            replaceDialog.folder = folder
            replaceDialog.names = existing
            replaceDialog.open()
        } else {
            pcb.save(folder, false)
        }
    }

    readonly property var gerberFilters: [
        qsTr("Gerber files (*.gbr *.GBR *.ger *.GER *.gtl *.GTL *.gbl *.GBL *.gm1 *.GM1 *.gko *.GKO *.gml *.GML)"),
        qsTr("All files (*)") ]

    FileDialog {
        id: copperSelection
        title: qsTr("Select the copper layer")
        nameFilters: root.gerberFilters
        onAccepted: pcb.chooseGerber(selectedFile)
    }
    FileDialog {
        id: outlineSelection
        title: qsTr("Select the board outline")
        nameFilters: root.gerberFilters
        onAccepted: pcb.outline = pcb.localPath(selectedFile)
    }
    FileDialog {
        id: drillSelection
        title: qsTr("Add drill files")
        fileMode: FileDialog.OpenFiles
        nameFilters: [ qsTr("Drill files (*.drl *.DRL *.xln *.XLN *.txt *.TXT)"), qsTr("All files (*)") ]
        onAccepted: pcb.addDrills(selectedFiles)
    }
    FolderDialog {
        id: folderSelection
        title: qsTr("Save the G-code files in")
        onAccepted: root.save(selectedFolder)
    }
    Popup {
        id: replaceDialog
        objectName: "pcbReplaceDialog"
        property url folder
        property var names: []
        parent: root.contentItem
        anchors.centerIn: parent
        modal: true
        closePolicy: Popup.CloseOnEscape
        contentItem: ColumnLayout {
            spacing: Theme.grid
            Label {
                Layout.preferredWidth: 26 * Theme.grid
                wrapMode: Text.Wrap
                text: qsTr("Replace these files?") + "\n" + replaceDialog.names.join("\n")
            }
            RowLayout {
                spacing: Theme.grid
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Cancel")
                    onClicked: replaceDialog.close()
                }
                Button {
                    objectName: "pcbReplaceButton"
                    text: qsTr("Replace")
                    onClicked: {
                        replaceDialog.close()
                        pcb.save(replaceDialog.folder, true)
                    }
                }
            }
        }
    }

    component FileRow: RowLayout {
        id: fileRow
        property string name
        property string value
        property bool clearable: false
        property alias selectName: selectButton.objectName
        signal select()
        signal clear()
        Layout.fillWidth: true
        spacing: Theme.padding
        Label {
            Layout.preferredWidth: 6 * Theme.grid
            text: fileRow.name
        }
        Button {
            id: selectButton
            Layout.fillWidth: true
            Layout.preferredWidth: 10 * Theme.grid
            text: fileRow.value.length ? fileRow.value : qsTr("Select…")
            contentItem: Text {
                text: selectButton.text
                font: selectButton.font
                color: Theme.ink
                elide: Text.ElideMiddle
                verticalAlignment: Text.AlignVCenter
            }
            onClicked: fileRow.select()
        }
        Button {
            text: "×"
            visible: fileRow.clearable && fileRow.value.length > 0
            Accessible.name: qsTr("Remove")
            onClicked: fileRow.clear()
        }
    }
    component Caption: Label {
        Layout.fillWidth: true
        Layout.topMargin: Theme.padding
        color: Theme.dimInk
        font { family: Theme.monoFamily; pointSize: Theme.smallFontSize; letterSpacing: 1.5 }
    }
    // A tool of the toolkit, and its numbers as text.
    component ToolRow: ColumnLayout {
        id: toolRow
        required property var tool // as PcbImportController describes it
        property string name: qsTr("Tool")
        property alias selectorName: selector.objectName
        readonly property int index: tool.choices.findIndex(choice => choice.id === tool.selected)
        signal select(string id)
        Layout.fillWidth: true
        spacing: 0
        Label {
            Layout.fillWidth: true
            bottomPadding: Theme.padding / 2
            elide: Text.ElideRight
            text: toolRow.name
        }
        ComboBox { // below its label: a generated name needs the whole width
            id: selector
            Layout.fillWidth: true
            Layout.preferredWidth: 10 * Theme.grid
            enabled: count > 0
            textRole: "name"
            model: toolRow.tool.choices
            currentIndex: toolRow.index
            // A new model selects its first entry by itself.
            onModelChanged: currentIndex = Qt.binding(() => toolRow.index)
            displayText: count === 0 ? qsTr("No suitable tool")
                : currentIndex < 0 ? qsTr("Select…") : currentText
            onActivated: index => toolRow.select(toolRow.tool.choices[index].id)
        }
        Label {
            objectName: selector.objectName + "-summary"
            Layout.fillWidth: true
            Layout.preferredWidth: 0
            topPadding: Theme.padding / 2
            visible: text.length > 0
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            color: Theme.dimInk
            text: toolRow.tool.summary
        }
    }
    component OptionRow: RowLayout {
        id: optionRow
        required property string key
        property string name
        property string unit
        Layout.fillWidth: true
        spacing: Theme.padding
        Label {
            Layout.fillWidth: true
            Layout.preferredWidth: 8 * Theme.grid
            elide: Text.ElideRight
            text: optionRow.name
        }
        TextField {
            objectName: "pcbOption-" + optionRow.key
            Layout.preferredWidth: 5 * Theme.grid
            selectByMouse: true
            validator: RegularExpressionValidator { regularExpression: /\d+\.?\d*|\.\d+/ }
            text: String(Number(pcb.options[optionRow.key].toFixed(4)))
            onTextEdited: if (acceptableInput) pcb.setOption(optionRow.key, Number(text))
            // "0." or nothing changes no option, so the text did not follow: show the value again.
            onEditingFinished: text = Qt.binding(() => String(Number(pcb.options[optionRow.key].toFixed(4))))
            onActiveFocusChanged: if (!activeFocus) editingFinished()
        }
        Label {
            Layout.preferredWidth: 4 * Theme.grid
            color: Theme.dimInk
            text: optionRow.unit
        }
    }

    contentItem: ColumnLayout {
        spacing: Theme.grid
        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Import PCB")
                font { family: Theme.handFamily; pointSize: 15 }
            }
            Button {
                objectName: "pcbToolkitButton"
                text: qsTr("Toolkit")
                onClicked: root.toolkitRequested()
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: Theme.grid
            ScrollView {
                id: scroll
                Layout.preferredWidth: 24 * Theme.grid
                Layout.maximumWidth: 24 * Theme.grid
                Layout.fillHeight: true
                clip: true
                contentWidth: availableWidth
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ColumnLayout {
                    width: scroll.availableWidth - Theme.padding
                    spacing: Theme.padding
                    Caption { text: qsTr("FILES"); Layout.topMargin: 0 }
                    FileRow {
                        name: qsTr("Copper")
                        selectName: "pcbCopperButton"
                        value: root.fileName(pcb.copper)
                        onSelect: copperSelection.open()
                    }
                    FileRow {
                        name: qsTr("Outline")
                        selectName: "pcbOutlineButton"
                        value: root.fileName(pcb.outline)
                        clearable: true
                        onSelect: outlineSelection.open()
                        onClear: pcb.outline = ""
                    }
                    FileRow {
                        name: qsTr("Drill files")
                        selectName: "pcbDrillButton"
                        value: pcb.drills.map(root.fileName).join(", ")
                        clearable: true
                        onSelect: drillSelection.open()
                        onClear: pcb.drills = []
                    }
                    CheckBox {
                        objectName: "pcbBack"
                        text: qsTr("Back side (mirrored left to right)")
                        checked: pcb.back
                        onToggled: pcb.back = checked
                    }

                    Caption { text: qsTr("BOARD") }
                    OptionRow { key: "board-thickness"; name: qsTr("Thickness"); unit: qsTr("mm") }
                    OptionRow { key: "safe-z"; name: qsTr("Safe Z"); unit: qsTr("mm") }
                    OptionRow { key: "spin-up"; name: qsTr("Spindle start"); unit: qsTr("s") }

                    Caption { text: qsTr("ISOLATION") }
                    ToolRow {
                        selectorName: "pcbTool-isolation"
                        tool: pcb.isolationTool
                        onSelect: id => pcb.selectTool(Toolkit.Isolation, id)
                    }
                    OptionRow { key: "depth"; name: qsTr("Depth"); unit: qsTr("mm") }
                    OptionRow { key: "passes"; name: qsTr("Passes") }
                    OptionRow { key: "overlap"; name: qsTr("Overlap"); unit: qsTr("0–0.9") }
                    OptionRow { key: "isolation-feed"; name: qsTr("Feed"); unit: qsTr("mm/min") }
                    OptionRow { key: "isolation-plunge"; name: qsTr("Plunge feed"); unit: qsTr("mm/min") }
                    OptionRow { key: "isolation-speed"; name: qsTr("Spindle speed") }

                    Caption { text: qsTr("DRILLING") }
                    Repeater {
                        model: pcb.drillTools
                        ToolRow {
                            required property var modelData
                            name: qsTr("%1 mm").arg(Number(modelData.hole.toFixed(4)))
                            selectorName: "pcbTool-drill-" + Number(modelData.hole.toFixed(4))
                            tool: modelData
                            onSelect: id => pcb.selectTool(Toolkit.Drilling, id, modelData.hole)
                        }
                    }
                    OptionRow { key: "drill-breakthrough"; name: qsTr("Breakthrough"); unit: qsTr("mm") }
                    OptionRow { key: "peck"; name: qsTr("Peck depth"); unit: qsTr("mm") }
                    OptionRow { key: "drill-feed"; name: qsTr("Feed"); unit: qsTr("mm/min") }
                    OptionRow { key: "drill-speed"; name: qsTr("Spindle speed") }

                    Caption { text: qsTr("OUTLINE") }
                    ToolRow {
                        selectorName: "pcbTool-outline"
                        tool: pcb.outlineTool
                        onSelect: id => pcb.selectTool(Toolkit.Outline, id)
                    }
                    OptionRow { key: "cut-breakthrough"; name: qsTr("Breakthrough"); unit: qsTr("mm") }
                    OptionRow { key: "step"; name: qsTr("Depth step"); unit: qsTr("mm") }
                    OptionRow { key: "tabs"; name: qsTr("Tabs") }
                    OptionRow { key: "tab-width"; name: qsTr("Tab width"); unit: qsTr("mm") }
                    OptionRow { key: "tab-height"; name: qsTr("Tab height"); unit: qsTr("mm") }
                    OptionRow { key: "cut-feed"; name: qsTr("Feed"); unit: qsTr("mm/min") }
                    OptionRow { key: "cut-plunge"; name: qsTr("Plunge feed"); unit: qsTr("mm/min") }
                    OptionRow { key: "cut-speed"; name: qsTr("Spindle speed") }

                    Button {
                        objectName: "pcbResetButton"
                        Layout.topMargin: Theme.padding
                        text: qsTr("Default values")
                        onClicked: pcb.resetOptions()
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: Theme.padding
                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.minimumHeight: 8 * Theme.grid
                    DashedRect {
                        anchors.fill: parent
                        fillColor: Theme.panel
                    }
                    PcbPreview {
                        objectName: "pcbPreview"
                        anchors { fill: parent; margins: Theme.padding }
                        controller: pcb
                        copperColor: Theme.faintInk
                        pathColor: Theme.ink
                        warningColor: Theme.redPencil
                        opacity: pcb.running ? 0.5 : 1
                    }
                    Label {
                        objectName: "pcbStatus"
                        anchors { left: parent.left; bottom: parent.bottom; margins: Theme.padding }
                        color: Theme.dimInk
                        text: pcb.running ? qsTr("Converting…")
                            : !pcb.copper.length ? qsTr("Select the copper layer: the other files are found beside it.")
                            : pcb.boardSize.width > 0
                              ? qsTr("%1 × %2 mm, X0 Y0 at the lower left corner")
                                .arg(pcb.boardSize.width.toFixed(2)).arg(pcb.boardSize.height.toFixed(2))
                            : ""
                    }
                }
                ListView {
                    id: messages
                    objectName: "pcbDiagnostics"
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(contentHeight, 7 * Theme.grid)
                    visible: count > 0
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar { }
                    model: pcb.diagnostics
                    delegate: Label {
                        required property var modelData
                        width: messages.width - Theme.padding
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        color: Theme.redPencil
                        text: modelData.error ? qsTr("Error: %1").arg(modelData.text)
                                              : qsTr("Warning: %1").arg(modelData.text)
                    }
                }
                // The files to come, then the ones saved; each of these can be the job.
                Repeater {
                    model: pcb.files
                    RowLayout {
                        id: output
                        required property var modelData
                        readonly property string savedPath:
                            pcb.savedFiles.find(path => root.fileName(path) === modelData.name) ?? ""
                        Layout.fillWidth: true
                        spacing: Theme.grid
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideMiddle
                            color: output.savedPath.length ? Theme.ink : Theme.dimInk
                            text: qsTr("%1 · %n line(s)", "", output.modelData.lines).arg(output.modelData.name)
                        }
                        // As Select file: idle and nothing running. StatePolicy sets enabled, so
                        // it sits on a wrapper.
                        Item {
                            implicitWidth: useButton.implicitWidth
                            implicitHeight: useButton.implicitHeight
                            StatePolicy.allowed: "idle"
                            Button {
                                id: useButton
                                objectName: "pcbUse-" + output.modelData.name
                                text: qsTr("Use as job")
                                enabled: output.savedPath.length > 0 && !root.engine.busy
                                onClicked: {
                                    root.engine.filePath = output.savedPath
                                    root.close()
                                }
                            }
                        }
                    }
                }
                Label {
                    objectName: "pcbSaveStatus"
                    Layout.fillWidth: true
                    visible: text.length > 0
                    wrapMode: Text.WrapAnywhere
                    color: pcb.saveError.length ? Theme.redPencil : Theme.dimInk
                    text: pcb.saveError.length ? pcb.saveError
                        : pcb.savedFiles.length
                          ? qsTr("Saved in %1").arg(pcb.savedFiles[0].split("/").slice(0, -1).join("/")) : ""
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.grid
            Item { Layout.fillWidth: true }
            Button {
                objectName: "pcbSaveButton"
                text: qsTr("Save beside the Gerbers")
                enabled: pcb.ready
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("In the folder gcode")
                onClicked: root.save(pcb.defaultFolder)
            }
            Button {
                objectName: "pcbSaveToButton"
                text: qsTr("Save in…")
                enabled: pcb.ready
                onClicked: folderSelection.open()
            }
            Button {
                objectName: "pcbCloseButton"
                text: qsTr("Close")
                onClicked: root.close()
            }
        }
    }
}
