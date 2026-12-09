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
import QtQuick.Controls.impl

import QtGrbl

import PolicyStateMachine
import BlueprintTheme

// Jog panel on the drafting grid: a "Jog to" row with one field per axis,
// then the XY cross and the Z pair as 3x3-cell buttons.
Column {
    id: root
    readonly property int jogButtonSize: 3 * Theme.grid
    StatePolicy.allowed: "idle|jog"
    spacing: Theme.grid
    Row {
        Button {
            anchors.verticalCenter: parent.verticalCenter
            width: 5 * Theme.grid
            text: qsTr("Jog to")
            onClicked: {
                GrblEngine.jog.jog(jogX.value, jogY.value, jogZ.value)
            }
            enabled: jogX.isValid && jogY.isValid && jogZ.isValid && GrblEngine.jog.limitsKnown
        }
        Item { width: Theme.grid; height: 1 }
        Text {
            width: Theme.grid
            anchors.verticalCenter: parent.verticalCenter
            horizontalAlignment: Text.AlignHCenter
            color: Theme.ink
            font.family: Theme.monoFamily
            text: "x"
        }
        JogTextInput {
            id: jogX
            upperLimit: GrblEngine.jog.xUpperLimit
            lowerLimit: GrblEngine.jog.xLowerLimit
        }
        Text {
            width: Theme.grid
            anchors.verticalCenter: parent.verticalCenter
            horizontalAlignment: Text.AlignHCenter
            color: Theme.ink
            font.family: Theme.monoFamily
            text: "y"
        }
        JogTextInput {
            id: jogY
            upperLimit: GrblEngine.jog.yUpperLimit
            lowerLimit: GrblEngine.jog.yLowerLimit
        }
        Text {
            width: Theme.grid
            anchors.verticalCenter: parent.verticalCenter
            horizontalAlignment: Text.AlignHCenter
            color: Theme.ink
            font.family: Theme.monoFamily
            text: "z"
        }
        JogTextInput {
            id: jogZ
            upperLimit: GrblEngine.jog.zUpperLimit
            lowerLimit: GrblEngine.jog.zLowerLimit
        }
    }
    Item {
        // XY cross in cells 0-8, Z pair in cells 12-14; centred on whole cells.
        x: Theme.snap((parent.width - width) / 2)
        width: 15 * Theme.grid
        height: 3 * root.jogButtonSize
        Button {
            id: jogBack
            x: 3 * Theme.grid
            y: 0 * Theme.grid
            width: root.jogButtonSize
            height: root.jogButtonSize
            icon.source: "qrc:/qtgrbl/res/jog-up-48.png"
            onPressedChanged: {
                if (pressed)
                    GrblEngine.jog.jog(GrblJogController.Back)
                else
                    GrblEngine.jog.cancel()
            }
        }
        Button {
            id: jogLeft
            x: 0 * Theme.grid
            y: 3 * Theme.grid
            width: root.jogButtonSize
            height: root.jogButtonSize
            icon.source: "qrc:/qtgrbl/res/jog-left-48.png"
            onPressedChanged: {
                if (pressed)
                    GrblEngine.jog.jog(GrblJogController.Left)
                else
                    GrblEngine.jog.cancel()
            }
        }
        Button {
            id: jogRight
            x: 6 * Theme.grid
            y: 3 * Theme.grid
            width: root.jogButtonSize
            height: root.jogButtonSize
            icon.source: "qrc:/qtgrbl/res/jog-right-48.png"
            onPressedChanged: {
                if (pressed)
                    GrblEngine.jog.jog(GrblJogController.Right)
                else
                    GrblEngine.jog.cancel()
            }
        }
        Button {
            id: jogFront
            x: 3 * Theme.grid
            y: 6 * Theme.grid
            width: root.jogButtonSize
            height: root.jogButtonSize
            icon.source: "qrc:/qtgrbl/res/jog-down-48.png"
            onPressedChanged: {
                if (pressed)
                    GrblEngine.jog.jog(GrblJogController.Front)
                else
                    GrblEngine.jog.cancel()
            }
        }
        Button {
            id: jogUp
            x: 12 * Theme.grid
            y: 0 * Theme.grid
            width: root.jogButtonSize
            height: root.jogButtonSize
            icon.source: "qrc:/qtgrbl/res/jog-up-48.png"
            onPressedChanged: {
                if (pressed)
                    GrblEngine.jog.jog(GrblJogController.Up)
                else
                    GrblEngine.jog.cancel()
            }
        }
        Button {
            id: jogDown
            x: 12 * Theme.grid
            y: 6 * Theme.grid
            width: root.jogButtonSize
            height: root.jogButtonSize
            icon.source: "qrc:/qtgrbl/res/jog-down-48.png"
            onPressedChanged: {
                if (pressed)
                    GrblEngine.jog.jog(GrblJogController.Down)
                else
                    GrblEngine.jog.cancel()
            }
        }

        Item { id: xyCentre; x: 3 * Theme.grid; y: 3 * Theme.grid; width: root.jogButtonSize; height: root.jogButtonSize }
        IconImage {
            source: "qrc:/qtgrbl/res/x-y-axis-48.png"
            sourceSize: Qt.size(40, 40)
            color: Theme.dimInk
            anchors.centerIn: xyCentre
        }

        Item { id: zCentre; x: 12 * Theme.grid; y: 3 * Theme.grid; width: root.jogButtonSize; height: root.jogButtonSize }
        IconImage {
            source: "qrc:/qtgrbl/res/z-axis-48.png"
            sourceSize: Qt.size(40, 40)
            color: Theme.dimInk
            anchors.centerIn: zCentre
        }
    }
}
