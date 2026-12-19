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
import BlueprintTheme

// Same layout as the probe dialog: hand-lettered title, a short explanation,
// the content, then a row with the actions on the left and Cancel on the right.
Popup {
    id: root
    modal: true
    // Text settings (grblHAL strings, passwords, addresses); the model checks
    // the length and the address.
    component SettingTextView: SettingUnitView {
        required property var model
        name: model.data.name
        value: model.data.value
        enabled: model.isValid
        isChanged: model.isChanged
        onValueEdited: function (text) {
            model.userValue = text
        }
        onReset: {
            model.userValue = null
        }
    }

    // SettingIntView's limits are 32-bit ints; a grblHAL descriptor may give
    // more (a uint32 mask): clamped, or the validator would refuse every value.
    function intLimit(value) {
        return Math.min(2147483647, Math.max(-2147483648, value))
    }

    // Bitfields and axis masks with labels: the name, then a check box per bit
    // wrapping to the row's width (grblHAL's $10 has twelve); radio buttons: a
    // choice of the labels beside the name. Without labels (GRBL's masks) the
    // value is a number field.
    component SettingOptionsView: Item {
        id: optionsView
        required property var model
        readonly property bool labelled: model.options.length > 0
        readonly property bool radio: model.type === GrblSettingsModel.RadioButtons
        readonly property bool exclusive: model.type === GrblSettingsModel.ExclusiveBitfield
        readonly property int bits: parseInt(model.data.value) || 0
        implicitHeight: labelled && !radio ? Math.max(50, bitsColumn.implicitHeight) : 50
        height: implicitHeight

        SettingIntView {
            anchors.fill: parent
            visible: !optionsView.labelled
            minimum: root.intLimit(optionsView.model.minimum ?? 0)
            maximum: root.intLimit(optionsView.model.maximum ?? 2147483647)
            name: optionsView.model.data.name
            value: optionsView.model.data.value
            enabled: optionsView.model.isValid
            isChanged: optionsView.model.isChanged
            onValueEdited: function (text) {
                optionsView.model.userValue = text
            }
            onReset: {
                optionsView.model.userValue = null
            }
        }
        Label {
            visible: optionsView.labelled && optionsView.radio
            text: optionsView.model.data.name
            anchors {
                left: parent.left
                verticalCenter: parent.verticalCenter
            }
        }
        RoundButton {
            anchors {
                right: choice.left
                verticalCenter: parent.verticalCenter
            }
            icon.source: "qrc:/qtgrbl/res/reload-48.png"
            visible: optionsView.labelled && optionsView.radio && optionsView.model.isChanged
            onClicked: optionsView.model.userValue = null
        }
        ComboBox {
            id: choice
            visible: optionsView.labelled && optionsView.radio
            enabled: optionsView.model.isValid
            anchors {
                right: parent.right
                rightMargin: 100
                verticalCenter: parent.verticalCenter
            }
            model: visible ? optionsView.model.options : []
            currentIndex: optionsView.bits
            onActivated: function (index) {
                optionsView.model.userValue = index
            }
        }
        Column {
            id: bitsColumn
            visible: optionsView.labelled && !optionsView.radio
            anchors {
                left: parent.left
                right: parent.right
                top: parent.top
            }
            topPadding: 6
            bottomPadding: 6
            spacing: 2
            Item {
                width: bitsColumn.width
                height: Math.max(bitsName.implicitHeight, bitsReset.implicitHeight)
                Label {
                    id: bitsName
                    text: optionsView.model.data.name
                    anchors {
                        left: parent.left
                        verticalCenter: parent.verticalCenter
                    }
                }
                RoundButton {
                    id: bitsReset
                    anchors {
                        right: parent.right
                        rightMargin: 100
                        verticalCenter: parent.verticalCenter
                    }
                    icon.source: "qrc:/qtgrbl/res/reload-48.png"
                    visible: optionsView.model.isChanged
                    onClicked: optionsView.model.userValue = null
                }
            }
            Flow {
                width: bitsColumn.width
                enabled: optionsView.model.isValid
                spacing: 6
                Repeater {
                    model: bitsColumn.visible ? optionsView.model.options : []
                    CheckBox {
                        required property int index
                        required property string modelData
                        text: modelData
                        // Shows the model's value; a click asks for the new one.
                        checkable: false
                        checked: (optionsView.bits & (1 << index)) !== 0
                        // An exclusive bitfield (grblHAL): the first bit enables
                        // the others.
                        enabled: !optionsView.exclusive || index === 0
                                 || (optionsView.bits & 1) !== 0
                        onClicked: {
                            let bits = optionsView.bits ^ (1 << index)
                            if (optionsView.exclusive && (bits & 1) === 0)
                                bits = 0
                            optionsView.model.userValue = bits
                        }
                    }
                }
            }
        }
    }

    FileDialog {
        id: saveAsDialog
        title: qsTr("Save GRBL settings")
        acceptLabel: qsTr("Save")
        defaultSuffix: ".sgrbl"
        fileMode: FileDialog.SaveFile
        nameFilters: [ qsTr("GRBL setting files (*.sgrbl)") ]
        onAccepted: function() {
            GrblEngine.saveSettings(saveAsDialog.selectedFile)
            saveAsDialog.selectedFile = "";
        }
    }
    contentItem: ColumnLayout {
        spacing: 10
        Label { text: qsTr("GRBL settings"); font { family: Theme.handFamily; pointSize: 15 } }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Values are read from the controller with $$. Edited values are marked as changed; Apply writes only those and reads the settings back. Save as… stores all settings, edits included, in a .sgrbl file. Cancel discards the edits.")
        }
        ListView {
            id: settingList
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            ScrollBar.vertical: ScrollBar { }

            model: GrblEngine.settings
            DelegateChooser {
                id: chooser
                role: "type"
                DelegateChoice {
                    roleValue: GrblSettingsModel.Bool
                    SettingBoolView {
                        width: settingList.width
                        name: model.data.name
                        value: model.data.value
                        enabled: model.isValid
                        isChanged: model.isChanged
                        onClicked: function(checked) {
                            model.userValue = checked
                        }
                        onReset: {
                            model.userValue = null
                        }
                    }
                }
                DelegateChoice {
                    roleValue: GrblSettingsModel.Integer
                    SettingIntView {
                        width: settingList.width
                        // As GrblSettingsModel::setData() checks them.
                        minimum: root.intLimit(model.minimum ?? -2147483648)
                        maximum: root.intLimit(model.maximum ?? 2147483647)
                        name: model.data.name
                        value: model.data.value
                        unit: model.data.unit
                        enabled: model.isValid
                        isChanged: model.isChanged
                        onValueEdited: function (text) {
                            model.userValue = value
                        }
                        onReset: {
                            model.userValue = null
                        }
                    }
                }
                DelegateChoice {
                    roleValue: GrblSettingsModel.Decimal
                    SettingFloatView {
                        width: settingList.width
                        decimals: model.decimals
                        minimum: model.minimum ?? -Infinity
                        maximum: model.maximum ?? Infinity
                        name: model.data.name
                        value: model.data.value
                        unit: model.data.unit
                        enabled: model.isValid
                        isChanged: model.isChanged
                        onValueEdited: function (text) {
                            model.userValue = value
                        }
                        onReset: {
                            model.userValue = null
                        }
                    }
                }
                DelegateChoice {
                    roleValue: GrblSettingsModel.Bitfield
                    SettingOptionsView { width: settingList.width }
                }
                DelegateChoice {
                    roleValue: GrblSettingsModel.ExclusiveBitfield
                    SettingOptionsView { width: settingList.width }
                }
                DelegateChoice {
                    roleValue: GrblSettingsModel.AxisMask
                    SettingOptionsView { width: settingList.width }
                }
                DelegateChoice {
                    roleValue: GrblSettingsModel.RadioButtons
                    SettingOptionsView { width: settingList.width }
                }
                DelegateChoice {
                    roleValue: GrblSettingsModel.String
                    SettingTextView { width: settingList.width }
                }
                DelegateChoice {
                    roleValue: GrblSettingsModel.Password
                    SettingTextView {
                        width: settingList.width
                        echoMode: TextInput.Password
                    }
                }
                DelegateChoice {
                    roleValue: GrblSettingsModel.IPv4
                    SettingTextView {
                        width: settingList.width
                        validator: RegularExpressionValidator {
                            regularExpression: /^[0-9.]{0,15}$/
                        }
                    }
                }
            }

            delegate: chooser
        }

        RowLayout {
            Button {
                text: qsTr("Apply")
                // Settings are written only while idle or locked (alarm).
                enabled: GrblEngine.settings.hasChanges && !GrblEngine.busy
                         && (GrblEngine.grblStatus.grblState === GrblStatus.Idle
                             || GrblEngine.grblStatus.grblState === GrblStatus.Alarm)
                onClicked: {
                    GrblEngine.applySettings()
                }
            }
            Button {
                text: qsTr("Save as…")
                onClicked: saveAsDialog.open()
            }
            Item { Layout.fillWidth: true }
            Button {
                text: qsTr("Cancel")
                onClicked: root.close()
            }
        }
    }

    onClosed: {
        GrblEngine.settings.resetChanges()
    }
}
