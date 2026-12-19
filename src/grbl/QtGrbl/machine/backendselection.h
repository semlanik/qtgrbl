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

#pragma once

#include "machinebackendregistry.h"
#include "qmlsingletonebase.h"

#include <QObject>
#include <QPointer>
#include <QVariantList>
#include <QtQmlIntegration>

namespace QtGrbl {

// The firmware choice of the connection controls (QML BackendSelection): Auto or a forced
// dialect, saved in appearance.ini (connection/backend), and what the connected controller
// says it is (design §5.4).
class BackendSelection : public QObject
{
    Q_OBJECT
    // [{ id, name }], "auto" first.
    Q_PROPERTY(QVariantList choices READ choices CONSTANT)
    Q_PROPERTY(QString selected READ selected WRITE setSelected NOTIFY selectedChanged)
    Q_PROPERTY(int selectedIndex READ selectedIndex WRITE setSelectedIndex NOTIFY selectedChanged)
    // The detected firmware's display name; empty while not identified.
    Q_PROPERTY(QString detected READ detected NOTIFY detectedChanged)
    // A warning when a forced choice differs from the detected firmware; empty otherwise.
    Q_PROPERTY(QString mismatch READ mismatch NOTIFY detectedChanged)
public:
    static BackendSelection *instance()
    {
        static BackendSelection instance;
        return &instance;
    }

    // Follows backend: forwards the choice, listens to identified() and disconnects.
    // A mismatch is noted (GrblConsole::writeNote) on the first identified() of a connection:
    // m_detectedId is empty then, and disconnect clears it, so a re-identification after a
    // controller reset does not note it again.
    void attach(MachineBackend *backend);
    void detach();

    QVariantList choices() const;
    QString selected() const { return m_selected; }
    void setSelected(const QString &id);
    int selectedIndex() const;
    void setSelectedIndex(int index);
    QString detected() const;
    QString mismatch() const;

    // The settings file (tests); defaults to GrblLanguage::settingsPath().
    void setSettingsPath(const QString &path);

signals:
    void selectedChanged();
    void detectedChanged();

private:
    BackendSelection();
    void load();

    QString m_settingsPath;
    QString m_selected = QStringLiteral("auto");
    QString m_detectedId; // MachineIdentity::detectedDialectId; empty while not identified
    QPointer<MachineBackend> m_backend;
};

class QmlBackendSelection : public QmlSingletoneBase<BackendSelection>
{
    Q_GADGET
    QML_FOREIGN(BackendSelection)
    QML_SINGLETON
    QML_NAMED_ELEMENT(BackendSelection)
};

} // namespace QtGrbl
