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
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.impl
import QtQuick.Controls.Basic.impl
import QtQuick.Templates as T
// ItemDelegate and ScrollIndicator are not part of this style: use Basic's.
import QtQuick.Controls.Basic
import BlueprintTheme

T.ComboBox {
    id: control

    implicitWidth: Theme.snapUp(Math.max(implicitBackgroundWidth + leftInset + rightInset,
                                         implicitContentWidth + leftPadding + rightPadding))
    implicitHeight: Theme.snapUp(Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             implicitContentHeight + topPadding + bottomPadding,
                             implicitIndicatorHeight + topPadding + bottomPadding))

    font.family: Theme.monoFamily
    font.pointSize: Theme.fontSize

    leftPadding: padding + (!control.mirrored || !indicator || !indicator.visible ? 0 : indicator.width + spacing)
    rightPadding: padding + (control.mirrored || !indicator || !indicator.visible ? 0 : indicator.width + spacing)

    delegate: ItemDelegate {
        required property var model
        required property int index

        width: ListView.view.width
        text: model[control.textRole]
        font.family: Theme.monoFamily
        font.pointSize: Theme.fontSize
        highlighted: control.highlightedIndex === index
        hoverEnabled: control.hoverEnabled

        background: Rectangle {
            anchors.fill: parent
            color: highlighted ? Theme.ink : "transparent"
        }

        contentItem: Text {
            text: model[control.textRole]
            font.family: Theme.monoFamily
            font.pointSize: Theme.fontSize
            color: highlighted ? Theme.paper : Theme.ink
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
        }
    }

    indicator: ColorImage {
        x: control.mirrored ? control.padding : control.width - width - control.padding
        y: control.topPadding + (control.availableHeight - height) / 2
        color: Theme.ink
        defaultColor: "#353637"
        source: "qrc:/qt-project.org/imports/QtQuick/Controls/Basic/images/double-arrow.png"
    }

    contentItem: T.TextField {
        implicitHeight: contentHeight + topPadding + bottomPadding
        leftPadding: !control.mirrored ? 12 : control.editable && activeFocus ? 3 : 1
        rightPadding: control.mirrored ? 12 : control.editable && activeFocus ? 3 : 1
        topPadding: 6 - control.padding
        bottomPadding: 6 - control.padding

        text: control.editable ? control.editText : control.displayText
        clip: true // a long text ends before the arrow

        enabled: control.editable
        autoScroll: control.editable
        readOnly: control.down
        inputMethodHints: control.inputMethodHints
        validator: control.validator
        selectByMouse: control.selectTextByMouse

        font.family: Theme.monoFamily
        font.pointSize: Theme.fontSize

        color: Theme.ink
        selectionColor: Theme.ink
        selectedTextColor: Theme.paper
        verticalAlignment: Text.AlignVCenter

        ContextMenu.menu: TextEditingContextMenu {
            editor: parent
        }

        background: Rectangle {
            visible: control.enabled && control.editable && !control.flat
            border.width: parent && parent.activeFocus ? Theme.lineStrong : Theme.line
            border.color: Theme.ink
            color: "transparent"
        }
    }

    opacity: enabled ? 1 : Theme.disabledOpacity

    background: DashedRect {
        implicitWidth: 9 * Theme.grid
        implicitHeight: Theme.controlHeight
        strokeColor: control.enabled ? Theme.ink : Theme.faintInk
        strokeWidth: control.visualFocus ? Theme.lineStrong : Theme.line
        dashed: !control.enabled
        fillColor: control.down || control.hovered ? Theme.controlHover : Theme.control
    }

    popup: T.Popup {
        y: control.height
        width: control.width
        height: Math.min(contentItem.implicitHeight, control.Window.height - topMargin - bottomMargin)
        topMargin: 6
        bottomMargin: 6
        font.family: Theme.monoFamily
        font.pointSize: Theme.fontSize

        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: control.delegateModel
            currentIndex: control.highlightedIndex
            highlightMoveDuration: 0

            Rectangle {
                z: 10
                width: parent.width
                height: parent.height
                color: "transparent"
                border.color: Theme.ink
            }

            // Show a contour around the highlighted item in high contrast mode
            Rectangle {
                property Item highlightedItem: parent ? parent.itemAtIndex(control.highlightedIndex) : null
                visible: Qt.styleHints.accessibility.contrastPreference === Qt.HighContrast && highlightedItem
                z: 11
                x: highlightedItem ? highlightedItem.x : 0
                y: highlightedItem ? highlightedItem.y : 0
                width: highlightedItem ? highlightedItem.width : 0
                height: highlightedItem ? highlightedItem.height : 0
                color: "transparent"
                border.color: Theme.ink
            }

            T.ScrollIndicator.vertical: ScrollIndicator { }
        }

        background: Rectangle {
            color: Theme.paperDark
            border.color: Theme.ink
            border.width: Theme.line
        }
    }
}
