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
import QtQuick3D
import QtGrbl

Rectangle {
    id: root
    property GrblProbeController controller
    property real tilt: -50
    property real azimuth: -30
    property real zoom: 1
    readonly property real heightScale: Number(exaggeration.currentText)
    readonly property real sceneRadius: Math.max(0.001, Math.sqrt(surface.surfaceWidth * surface.surfaceWidth
                    + surface.surfaceHeight * surface.surfaceHeight
                    + Math.pow((surface.maximumHeight - surface.minimumHeight) * heightScale, 2)) / 2)
    function resetView() { tilt = -50; azimuth = -30; zoom = 1 }
    function heightText(value) { return Number(value).toFixed(6) }
    implicitWidth: 420
    implicitHeight: 320
    color: "#18212d"
    radius: 6
    clip: true

    // Range and colors come from the complete stored map, never from display scaling.
    Connections {
        target: root.controller
        function onMapChanged() { root.resetView() }
    }
    component ViewButton: ToolButton {
        id: button
        contentItem: Text {
            text: button.text
            font: button.font
            color: button.enabled ? "#e2e8f0" : "#64748b"
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            radius: 4
            color: button.down ? "#435a73" : button.hovered ? "#2c3e52" : "transparent"
            border.color: button.visualFocus ? "#7dd3fc" : "transparent"
        }
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            Label { text: qsTr("Probe surface"); color: "#f1f5f9"; font.bold: true; Layout.fillWidth: true }
            ViewButton { objectName: "topButton"; text: qsTr("Top"); enabled: surface.hasData; onClicked: { root.tilt = 0; root.azimuth = 0; root.zoom = 1 } }
            ViewButton { text: qsTr("Reset"); enabled: surface.hasData; onClicked: root.resetView() }
        }
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 130
            View3D {
                id: viewport
                objectName: "probeViewport"
                anchors.fill: parent
                camera: surfaceCamera
                environment: SceneEnvironment {
                    backgroundMode: SceneEnvironment.Color
                    clearColor: root.color
                    antialiasingMode: SceneEnvironment.MSAA
                    antialiasingQuality: SceneEnvironment.High
                }
                OrthographicCamera {
                    id: surfaceCamera
                    z: root.sceneRadius * 3
                    clipNear: root.sceneRadius / 100
                    clipFar: root.sceneRadius * 6
                    horizontalMagnification: Math.max(1, Math.min(viewport.width, viewport.height)) / (root.sceneRadius * 2.3) * root.zoom
                    verticalMagnification: horizontalMagnification
                }
                Node {
                    eulerRotation: Qt.vector3d(root.tilt, 0, root.azimuth)
                    Node {
                        scale: Qt.vector3d(1, 1, root.heightScale)
                        Model {
                            geometry: HeightMapSurface { id: surface; controller: root.controller }
                            materials: CustomMaterial {
                                shadingMode: CustomMaterial.Unshaded
                                vertexShader: "probeheatmap.vert"
                                fragmentShader: "probeheatmap.frag"
                                property bool showGrid: grid.checked
                                cullMode: Material.NoCulling
                            }
                        }
                    }
                }
            }
            MouseArea {
                objectName: "probeRotationArea"
                anchors.fill: parent
                enabled: surface.hasData
                // Keep orbit drags when the surrounding ScrollView recognizes a flick.
                preventStealing: true
                acceptedButtons: Qt.LeftButton
                property real previousX
                property real previousY
                onPressed: function(mouse) { previousX = mouse.x; previousY = mouse.y }
                onPositionChanged: function(mouse) {
                    if (pressed) {
                        root.azimuth += (mouse.x - previousX) * 0.5
                        root.tilt = Math.max(-85, Math.min(0, root.tilt + (mouse.y - previousY) * 0.5))
                        previousX = mouse.x; previousY = mouse.y
                    }
                }
                onWheel: function(wheel) {
                    root.zoom = Math.max(0.2, Math.min(8, root.zoom * Math.pow(1.15, wheel.angleDelta.y / 120)))
                    wheel.accepted = true
                }
                onDoubleClicked: root.resetView()
            }
            Label {
                anchors.centerIn: parent
                width: parent.width - 20
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                color: "#cbd5e1"
                visible: !surface.hasData
                text: root.controller && root.controller.hasMap
                      ? qsTr("This grid exceeds the display range.")
                      : qsTr("Probe or load a complete grid to display its surface.")
            }
            Label {
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                visible: surface.hasData
                color: "#cbd5e1"
                text: qsTr("X / Y in mm · Z up\nDrag to rotate · Scroll to zoom")
                font.pixelSize: 11
            }
        }
        RowLayout {
            Layout.fillWidth: true
            CheckBox {
                id: grid
                objectName: "gridToggle"
                text: qsTr("Grid")
                checked: true
                enabled: surface.hasData
                contentItem: Text {
                    text: grid.text
                    font: grid.font
                    color: grid.enabled ? "#e2e8f0" : "#64748b"
                    leftPadding: grid.indicator.width + grid.spacing
                    verticalAlignment: Text.AlignVCenter
                }
            }
            Item { Layout.fillWidth: true }
            Label { text: qsTr("Z scale"); color: "#e2e8f0" }
            ComboBox { id: exaggeration; model: ["1", "2", "5", "10", "20", "50"]; enabled: surface.hasData; implicitWidth: 70 }
        }
        ColumnLayout {
            Layout.fillWidth: true
            visible: surface.hasData
            spacing: 3
            Label { text: qsTr("Surface Z (mm) · range %1").arg(root.heightText(surface.maximumHeight - surface.minimumHeight)); color: "#e2e8f0"; font.pixelSize: 11 }
            Rectangle {
                Layout.fillWidth: true
                height: 10
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: "#0000ff" }
                    GradientStop { position: 0.25; color: "#00ffff" }
                    GradientStop { position: 0.5; color: "#00ff00" }
                    GradientStop { position: 0.75; color: "#ffff00" }
                    GradientStop { position: 1; color: "#ff0000" }
                }
            }
            RowLayout {
                Label { text: root.heightText(surface.minimumHeight); color: "#e2e8f0"; font.pixelSize: 11 }
                Item { Layout.fillWidth: true }
                Label { text: root.heightText(surface.maximumHeight); color: "#e2e8f0"; font.pixelSize: 11 }
            }
        }
    }
}
