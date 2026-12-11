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
                    roleValue: GrblSettingsModel.Int
                    SettingIntView {
                        width: settingList.width
                        // As GrblSettingsModel::setData() checks it.
                        minimum: model.data.code === 0 ? 3 : 0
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
                    roleValue: GrblSettingsModel.Float
                    SettingFloatView {
                        width: settingList.width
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
                    roleValue: GrblSettingsModel.Mask
                    // A bit mask, stored by GRBL in one byte; no unit.
                    SettingIntView {
                        width: settingList.width
                        name: model.data.name
                        value: model.data.value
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
