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
import BlueprintTheme

// The user's tools (design 2026-12-27, "Toolkit dialog"): a list, and one tool being edited.
// Changes reach the toolkit on Save only. Needs no machine.
Popup {
    id: root
    objectName: "toolkitDialog"
    property var toolkit: Toolkit
    modal: true
    focus: true
    // Escape asks about unsaved changes: see the content's key handler.
    closePolicy: Popup.NoAutoClose
    onAboutToShow: blank()

    // The tool being edited.
    property string toolId // empty: not saved yet
    property string type
    property string name // empty: the suggested one
    property bool milling: false
    property bool drilling: false
    property var texts: ({ }) // what the fields hold, by code
    property string edited // the code of the field with the focus
    property string before // snapshot() when the editing began

    readonly property var numbers: {
        const values = ({ })
        for (const code in texts) {
            if (texts[code].length && isFinite(Number(texts[code])))
                values[code] = Number(texts[code])
        }
        return values
    }
    readonly property var tool: ({ id: toolId, type: type, name: name, milling: milling,
                                   drilling: drilling, values: numbers })
    // The language: texts from C++ follow it.
    readonly property var parameters: {
        void GrblLanguage.language
        return toolkit.parameters(type)
    }
    readonly property var problems: {
        void GrblLanguage.language
        return toolkit.problems(tool)
    }
    readonly property bool changed: snapshot() !== before
    readonly property bool canSave: toolkit.writable && changed && Object.keys(problems).length === 0

    function snapshot() {
        return JSON.stringify([toolId, type, name, milling, drilling,
                               Object.keys(texts).sort().map(code => [code, texts[code]])
                                                        .filter(entry => entry[1].length)])
    }
    function edit(id, tool) {
        toolId = id
        type = tool.type ?? ""
        // A suggested name goes on following the numbers.
        name = (tool.name ?? "") === toolkit.suggestedName(tool) ? "" : tool.name ?? ""
        milling = tool.milling ?? false
        drilling = tool.drilling ?? false
        const fields = ({ })
        for (const code in tool.values ?? ({ }))
            fields[code] = String(tool.values[code])
        texts = fields
        before = snapshot()
    }
    function blank() {
        edit("", ({ }))
        typeSelector.forceActiveFocus()
    }
    function copy(id) {
        const tool = toolkit.tool(id)
        blank()
        const empty = before
        edit("", tool)
        before = empty // the copy itself is not saved
    }
    function chooseType(newType) {
        if (newType === type)
            return
        // Only these two mean the same for every type.
        const kept = ({ })
        for (const code of ["SD", "OL"]) {
            if (texts[code] !== undefined)
                kept[code] = texts[code]
        }
        texts = kept
        type = newType
        const marks = toolkit.startMarks(newType)
        milling = marks.milling
        drilling = marks.drilling
    }
    function setText(code, text) {
        texts = Object.assign({ }, texts, { [code]: text })
    }
    function save() {
        const id = toolkit.save(tool)
        if (!id.length)
            return false // the toolkit says why
        edit(id, toolkit.tool(id))
        return true
    }
    // Runs the action, but asks first when changes would be lost.
    function leave(action) {
        if (changed)
            question.ask(qsTr("The changes of this tool are not saved."), qsTr("Discard changes"), action)
        else
            action()
    }

    Popup {
        id: question
        objectName: "toolkitQuestion"
        property string text
        property string answer
        property var action
        function ask(newText, newAnswer, newAction) {
            text = newText
            answer = newAnswer
            action = newAction
            open()
        }
        parent: root.contentItem
        anchors.centerIn: parent
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        contentItem: ColumnLayout {
            spacing: Theme.grid
            Label {
                Layout.preferredWidth: 24 * Theme.grid
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: question.text
            }
            RowLayout {
                spacing: Theme.grid
                Item { Layout.fillWidth: true }
                Button {
                    objectName: "toolkitQuestionCancel"
                    focus: true
                    text: qsTr("Cancel")
                    onClicked: question.close()
                }
                Button {
                    objectName: "toolkitQuestionAnswer"
                    text: question.answer
                    onClicked: {
                        question.close()
                        question.action()
                    }
                }
            }
        }
    }

    component Hint: Label {
        Layout.fillWidth: true
        elide: Text.ElideRight
        color: Theme.dimInk
        font { family: Theme.monoFamily; pointSize: Theme.smallFontSize }
    }

    contentItem: ColumnLayout {
        spacing: Theme.grid
        focus: true
        Keys.onEscapePressed: root.leave(() => root.close())

        Label {
            text: qsTr("Toolkit")
            font { family: Theme.handFamily; pointSize: 15 }
        }
        Label {
            objectName: "toolkitError"
            Layout.fillWidth: true
            Layout.preferredWidth: 0
            visible: text.length > 0
            wrapMode: Text.Wrap
            color: Theme.redPencil
            text: root.toolkit.error
        }
        RowLayout {
            spacing: Theme.grid
            ColumnLayout {
                Layout.preferredWidth: 20 * Theme.grid
                Layout.maximumWidth: 20 * Theme.grid
                Layout.fillHeight: true
                spacing: Theme.grid
                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    DashedRect {
                        anchors.fill: parent
                        fillColor: Theme.panel
                    }
                    Label {
                        anchors { fill: parent; margins: Theme.grid }
                        visible: list.count === 0
                        wrapMode: Text.Wrap
                        color: Theme.dimInk
                        text: qsTr("No tools yet. Choose a type to enter the first one.")
                    }
                    ListView {
                        id: list
                        objectName: "toolkitList"
                        anchors { fill: parent; margins: 1 }
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar { }
                        model: root.toolkit
                        delegate: ItemDelegate { // the style has none: drawn here
                            required property string toolId
                            required property string name
                            required property string summary
                            objectName: "toolkitTool-" + toolId
                            width: list.width
                            highlighted: toolId === root.toolId
                            id: entry
                            text: name
                            height: Theme.controlHeight
                            leftPadding: Theme.padding
                            contentItem: Label {
                                color: entry.highlighted ? Theme.paper : Theme.ink
                                text: entry.text
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                                verticalAlignment: Text.AlignVCenter
                            }
                            background: Rectangle {
                                color: entry.highlighted ? Theme.ink
                                    : entry.hovered ? Theme.wash : "transparent"
                            }
                            ToolTip.visible: hovered
                            ToolTip.delay: 600
                            ToolTip.text: summary
                            onClicked: {
                                const id = toolId // the delegate may be gone after the question
                                if (id !== root.toolId)
                                    root.leave(() => root.edit(id, root.toolkit.tool(id)))
                            }
                        }
                    }
                }
                RowLayout {
                    spacing: Theme.padding
                    Button {
                        objectName: "toolkitAdd"
                        text: qsTr("Add")
                        enabled: root.toolkit.writable
                        onClicked: root.leave(root.blank)
                    }
                    Button {
                        objectName: "toolkitCopy"
                        text: qsTr("Copy")
                        enabled: root.toolkit.writable && root.toolId.length > 0
                        onClicked: {
                            const id = root.toolId
                            root.leave(() => root.copy(id))
                        }
                    }
                    Button {
                        objectName: "toolkitDelete"
                        text: qsTr("Delete")
                        enabled: root.toolkit.writable && root.toolId.length > 0
                        onClicked: {
                            const id = root.toolId
                            question.ask(qsTr("Delete %1?").arg(root.toolkit.tool(id).name),
                                         qsTr("Delete"), () => {
                                if (root.toolkit.remove(id))
                                    root.blank()
                            })
                        }
                    }
                }
            }
            ColumnLayout {
                Layout.preferredWidth: 21 * Theme.grid
                Layout.maximumWidth: 21 * Theme.grid
                Layout.alignment: Qt.AlignTop
                enabled: root.toolkit.writable
                spacing: Theme.padding
                RowLayout {
                    spacing: Theme.padding
                    Label {
                        Layout.preferredWidth: 5 * Theme.grid
                        text: qsTr("Type")
                    }
                    ComboBox {
                        id: typeSelector
                        objectName: "toolkitType"
                        readonly property var types: ["vbit", "endmill", "drill"]
                        Layout.fillWidth: true
                        // Its parameters are other ones, so a saved tool keeps it.
                        enabled: root.toolId.length === 0
                        model: [qsTr("V-bit"), qsTr("End mill"), qsTr("Drill")]
                        currentIndex: types.indexOf(root.type)
                        // Another language's list selects its first entry by itself.
                        onModelChanged: currentIndex = Qt.binding(() => types.indexOf(root.type))
                        displayText: currentIndex < 0 ? qsTr("Select…") : currentText
                        onActivated: index => root.chooseType(types[index])
                    }
                }
                ColumnLayout { // a generated name needs the whole width
                    spacing: 0
                    Hint { text: qsTr("Name") }
                    TextField {
                        objectName: "toolkitName"
                        Layout.fillWidth: true
                        selectByMouse: true
                        maximumLength: 100
                        placeholderText: root.toolkit.suggestedName(root.tool)
                        text: root.name
                        onTextEdited: root.name = text
                    }
                }
                Repeater {
                    model: root.parameters
                    ColumnLayout {
                        id: field
                        required property var modelData
                        readonly property string code: modelData.code
                        readonly property bool highlighted: input.activeFocus
                        readonly property string problem:
                            input.text.length ? root.problems[code] ?? "" : ""
                        spacing: 0
                        RowLayout {
                            spacing: Theme.padding
                            Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                color: field.highlighted ? Theme.redPencil : Theme.ink
                                text: field.modelData.marker
                                    ? qsTr("%1 (%2)").arg(field.modelData.label).arg(field.code)
                                    : field.modelData.label
                            }
                            TextField {
                                id: input
                                objectName: "toolkitField-" + field.code
                                Layout.preferredWidth: 6 * Theme.grid
                                selectByMouse: true
                                validator: RegularExpressionValidator { regularExpression: /\d*\.?\d*/ }
                                text: root.texts[field.code] ?? ""
                                onTextEdited: root.setText(field.code, text)
                                onActiveFocusChanged: {
                                    if (activeFocus)
                                        root.edited = field.code
                                    else if (root.edited === field.code)
                                        root.edited = ""
                                }
                            }
                            Label {
                                Layout.preferredWidth: 2 * Theme.grid
                                color: Theme.dimInk
                                text: field.modelData.unit
                            }
                        }
                        Hint {
                            objectName: "toolkitHint-" + field.code
                            color: field.problem.length ? Theme.redPencil : Theme.dimInk
                            text: field.problem.length ? field.problem
                                : input.text.length ? ""
                                : qsTr("%1 to %2").arg(field.modelData.minimum).arg(field.modelData.maximum)
                        }
                    }
                }
                CheckBox {
                    objectName: "toolkitMilling"
                    visible: root.type.length > 0
                    enabled: root.type !== "drill"
                    text: qsTr("Suitable for milling")
                    checked: root.milling
                    onToggled: root.milling = checked
                }
                CheckBox {
                    objectName: "toolkitDrilling"
                    visible: root.type.length > 0
                    text: qsTr("Suitable for drilling")
                    checked: root.drilling
                    onToggled: root.drilling = checked
                }
                Hint {
                    objectName: "toolkitHint-marks"
                    visible: root.type.length > 0
                    color: Theme.redPencil
                    text: root.problems["marks"] ?? ""
                }
            }
            Item {
                Layout.preferredWidth: 18 * Theme.grid
                Layout.preferredHeight: 28 * Theme.grid
                Layout.fillHeight: true // the form may be higher
                DashedRect {
                    anchors.fill: parent
                    fillColor: Theme.panel
                }
                ToolDrawing {
                    objectName: "toolkitDrawing"
                    anchors { fill: parent; margins: Theme.padding / 2 }
                    type: root.type
                    values: root.numbers
                    highlighted: root.edited
                }
            }
        }
        RowLayout {
            spacing: Theme.grid
            Item { Layout.fillWidth: true }
            Button {
                objectName: "toolkitCancel"
                text: qsTr("Cancel changes")
                enabled: root.changed
                onClicked: {
                    if (root.toolId.length)
                        root.edit(root.toolId, root.toolkit.tool(root.toolId))
                    else
                        root.blank()
                }
            }
            Button {
                objectName: "toolkitSaveNext"
                text: qsTr("Save and add next")
                enabled: root.canSave
                onClicked: if (root.save()) root.blank()
            }
            Button {
                objectName: "toolkitSave"
                text: qsTr("Save")
                enabled: root.canSave
                onClicked: root.save()
            }
            Button {
                objectName: "toolkitClose"
                text: qsTr("Close")
                onClicked: root.leave(() => root.close())
            }
        }
    }
}
