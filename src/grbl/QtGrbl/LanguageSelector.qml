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

import BlueprintTheme
import QtGrbl

// Language choice beside the theme: one two-cell button per language, labelled
// with its own two-letter code in its own script. The current one is filled.
Row {
    id: root
    // Native codes and names: they read the same in every interface language.
    readonly property var labels: ({ en: "EN", de: "DE", ru: "РУ" })
    readonly property var names: ({ en: "English", de: "Deutsch", ru: "Русский" })
    height: Theme.controlHeight
    Repeater {
        model: GrblLanguage.languages
        Button {
            required property string modelData
            objectName: "language_" + modelData
            width: 2 * Theme.grid
            leftPadding: 0
            rightPadding: 0
            text: root.labels[modelData] ?? modelData.toUpperCase()
            checkable: true
            checked: GrblLanguage.language === modelData
            // Keep the binding: the language, not the click, decides what is checked.
            onClicked: {
                GrblLanguage.language = modelData
                checked = Qt.binding(() => GrblLanguage.language === modelData)
            }
            Accessible.name: root.names[modelData] ?? text
            ToolTip.visible: hovered
            ToolTip.text: Accessible.name
        }
    }
}
