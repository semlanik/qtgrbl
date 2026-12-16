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
import PolicyStateMachine
import BlueprintTheme

Popup {
    id: root
    property alias headerText: header.text
    property alias detailsText: details.text
    property alias buttonText: confirmButton.text
    // A second button, left of the first, shown while it has a text.
    property alias secondaryButtonText: secondaryButton.text
    // StatePolicy.allowed for the first button (on its wrapper, so that the
    // button's own enabled stays free for confirmEnabled); empty allows it.
    property string confirmAllowed: ""
    property alias confirmEnabled: confirmButton.enabled

    // Line colour of the frame and header; alarm and error popups use red pencil.
    property color accent: Theme.ink

    signal clicked()
    signal secondaryClicked()

    // Whole cells (Popup padding is one cell), centred on a grid line.
    x: parent ? Theme.snap((parent.width - width) / 2) : 0
    y: parent ? Theme.snap((parent.height - height) / 2) : 0
    contentWidth: 18 * Theme.grid
    contentHeight: 12 * Theme.grid
    modal: true
    focus: true
    closePolicy: Popup.NoAutoClose
    background: DashedRect {
        fillColor: Theme.paperDark
        strokeColor: root.accent
        strokeWidth: Theme.lineStrong
    }
    onClosed: root.clear()
    contentItem: Item {
        Text {
            id: header
            anchors {
                left: parent.left
                right: parent.right
            }
            height: implicitHeight
            wrapMode: Text.WordWrap
            color: root.accent
            font { family: Theme.handFamily; pointSize: 14 }
        }
        Text {
            id: details
            anchors {
                verticalCenter: parent.verticalCenter
                left: parent.left
                right: parent.right
            }
            height: implicitHeight
            wrapMode: Text.WordWrap
            horizontalAlignment: Text.AlignHCenter
            color: Theme.ink
            font { family: Theme.monoFamily; pointSize: Theme.fontSize }
        }

        // The buttons side by side, one cell apart, centred on a grid line.
        Row {
            x: Theme.snap((parent.width - width) / 2)
            anchors.bottom: parent.bottom
            spacing: Theme.grid
            Button {
                id: secondaryButton
                objectName: "secondaryButton"
                visible: text.length > 0
                onClicked: root.secondaryClicked()
            }
            Item {
                width: confirmButton.width
                height: confirmButton.height
                StatePolicy.allowed: root.confirmAllowed
                Button {
                    id: confirmButton
                    objectName: "confirmButton"
                    onClicked: root.clicked()
                }
            }
        }
    }

    function clear()
    {
        details.text = ""
        header.text = ""
    }
}
