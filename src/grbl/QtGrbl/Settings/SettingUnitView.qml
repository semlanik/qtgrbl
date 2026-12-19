/*
 * MIT License
 *
 * Copyright (c) 2025 Alexey Edelev <semlanik@gmail.com>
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

Item {
    id: root
    property alias validator: valueField.validator
    property alias echoMode: valueField.echoMode
    property alias unit: unitLabel.text
    property alias name: nameLabel.text
    property alias value: valueField.text
    property bool isChanged: true

    signal valueEdited(text: string)
    signal reset()

    height: 50
    Label {
        id: nameLabel
        anchors {
            left: parent.left
            verticalCenter: parent.verticalCenter
        }
    }
    RoundButton {
        id: restoreButton
        anchors {
            right: valueField.left
            verticalCenter: parent.verticalCenter
        }
        icon.source: "qrc:/qtgrbl/res/reload-48.png"
        visible: root.isChanged
        onClicked: root.reset()
    }
    TextField {
        id: valueField
        width: 120
        anchors {
            right: unitLabel.left
            rightMargin: 10
            verticalCenter: parent.verticalCenter
        }

        enabled: root.enabled
        onTextEdited: root.valueEdited(valueField.text)
    }
    Label {
        id: unitLabel
        width: 100
        anchors {
            right: parent.right
            verticalCenter: parent.verticalCenter
        }
    }
}
